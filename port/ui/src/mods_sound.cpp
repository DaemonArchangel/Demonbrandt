// Written for Demon's Souls. A mod's music in an open format (docs/184 stage 4a, docs/185 8.6): a mod ships
// sound/<bank>/<entry>.wav (or .flac, .ogg, .opus), and it plays in place of that entry of sound/<bank>.mowb, the
// game's ATRAC3plus music.
//
// At each start, for the mods in use (mods.cpp's in_use; the first mod that has a file gives it): each bank with such
// files is written again with a stand-in for each one, in <data folder>\mod_sound\files, first in PS3_VFS_MODS. The
// bank is the first mod's that has it, else the disc's. A stand-in is the entry's own ATRAC3plus header (its fmt
// chunk: rate and channels) with the new track's length and loop, an "SBst" chunk naming the file, and a data chunk
// of zero bytes that is never decoded: the runtime's ATRAC decoder (ps3recomp cellAtrac.c) reads the file instead,
// at the entry's rate. The data chunk is as long as the track's frames, and never under kStreamMin, because the game
// sets a loop count only on a track bigger than its first read (100 KB), one it streams in as it plays. The bank's
// index (its entry 0) gets each stand-in's size.
//
// The loop: sound/<bank>/<entry>.loop, one line, "none" or "<start> <end>" (the file's own samples, the end
// included). Without one, a track loops whole when the game's did.
//
// The length is read from the file's header: WAV, FLAC, Ogg Vorbis, Opus. The runtime reads a WAV itself, and FLAC,
// Ogg and Opus through FFmpeg's readers (libavformat and libswresample beside the game); without those they are
// silent.
//
// DES_MODS_MUSIC=0 gives the game the mods' banks as they are.
#include "mods_sound.hpp"

#include "mods.hpp"
#include "path_utf8.hpp"
#include "report.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <system_error>
#include <vector>

extern "C" void ps3_setenv(const char* name, const char* value);   // ps3recomp: the runtime's environment

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

namespace ui::mods_sound {
namespace {

constexpr std::uint32_t kFrame = 2048;   // ATRAC3plus samples a frame
constexpr std::uint32_t kDelay = 0x170;  // its decoder's delay (cellAtrac.c)
constexpr std::uint32_t kStreamMin = 512 * 1024;   // a stand-in's data chunk at least (see the top)

std::uint32_t be32(const Bytes& b, std::size_t at) {
    return std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | b[at + 3];
}
void put_be32(Bytes& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; i++) b[at + i] = std::uint8_t(v >> (24 - 8 * i));
}
std::uint32_t le32(const std::uint8_t* p) {
    return p[0] | p[1] << 8 | p[2] << 16 | std::uint32_t(p[3]) << 24;
}
std::uint64_t le64(const std::uint8_t* p) {
    return le32(p) | std::uint64_t(le32(p + 4)) << 32;
}
void add_le32(Bytes& b, std::uint32_t v) {
    for (int i = 0; i < 4; i++) b.push_back(std::uint8_t(v >> (8 * i)));
}
void add_tag(Bytes& b, const char* t) {
    b.insert(b.end(), t, t + 4);
}

std::string utf8(const fs::path& p) {
    std::string s = path_utf8(p);   // (never throws: path_utf8.hpp)
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}
fs::path from_utf8(const std::string& s) {
    return fs::path(std::u8string(s.begin(), s.end()));
}
std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

bool read_file(const fs::path& p, Bytes& out, std::size_t most = std::size_t(1) << 31) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const std::streamoff n = f.tellg();
    if (n < 0 || std::size_t(n) > most) return false;
    out.resize(std::size_t(n));
    f.seekg(0);
    return n == 0 || bool(f.read(reinterpret_cast<char*>(out.data()), n));
}

bool write_file(const fs::path& p, const Bytes& data) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    const fs::path tmp = p.string() + ".part";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f || !f.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()))) return false;
    }
    fs::rename(tmp, p, ec);
    if (ec) fs::remove(tmp, ec);
    return !ec;
}

// The start and end of a file, for the length readers (an Ogg's last page is at its end).
struct Ends {
    Bytes head, tail;
    std::uint64_t size = 0;
};
bool read_ends(const fs::path& p, Ends& e) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const std::streamoff n = f.tellg();
    if (n <= 0) return false;
    e.size = std::uint64_t(n);
    const std::streamoff h = std::min<std::streamoff>(n, 1 << 16), t = std::min<std::streamoff>(n, 1 << 16);
    e.head.resize(std::size_t(h));
    e.tail.resize(std::size_t(t));
    f.seekg(0);
    if (!f.read(reinterpret_cast<char*>(e.head.data()), h)) return false;
    f.seekg(n - t);
    return bool(f.read(reinterpret_cast<char*>(e.tail.data()), t));
}

// A sound file's length in samples and its rate, from its header. False for a file this doesn't know.
bool sound_length(const fs::path& p, std::uint64_t& samples, std::uint32_t& rate, std::string& kind) {
    Ends e;
    if (!read_ends(p, e) || e.head.size() < 12) return false;
    const std::uint8_t* h = e.head.data();
    if (!std::memcmp(h, "RIFF", 4) && !std::memcmp(h + 8, "WAVE", 4)) {
        kind = "WAV";
        std::uint32_t align = 0;
        for (std::size_t o = 12; o + 8 <= e.head.size();) {
            const std::uint32_t cs = le32(h + o + 4);
            if (!std::memcmp(h + o, "fmt ", 4) && o + 24 <= e.head.size()) {
                rate = le32(h + o + 12);
                align = h[o + 20] | h[o + 21] << 8;
            } else if (!std::memcmp(h + o, "data", 4)) {
                if (!align || !rate) return false;
                const std::uint64_t data = std::min<std::uint64_t>(cs, e.size - (o + 8));
                samples = data / align;
                return true;
            }
            o += 8 + cs + (cs & 1);
        }
        return false;
    }
    if (!std::memcmp(h, "fLaC", 4) && e.head.size() >= 42 && (h[4] & 0x7F) == 0) {   // STREAMINFO first
        kind = "FLAC";
        const std::uint8_t* si = h + 8;
        rate = std::uint32_t(si[10]) << 12 | std::uint32_t(si[11]) << 4 | si[12] >> 4;
        samples = std::uint64_t(si[13] & 0x0F) << 32 | std::uint64_t(si[14]) << 24 | std::uint64_t(si[15]) << 16 |
                  std::uint64_t(si[16]) << 8 | si[17];
        return rate && samples;
    }
    if (!std::memcmp(h, "OggS", 4) && e.head.size() >= 28) {
        // The first packet: Vorbis's identification header or OpusHead; the length is the last page's granule.
        const std::size_t segs = h[26], body = 27 + segs;
        if (body + 19 > e.head.size()) return false;
        const std::uint8_t* pk = h + body;
        std::uint64_t skip = 0;
        if (!std::memcmp(pk, "\x01vorbis", 7)) {
            kind = "Ogg Vorbis";
            rate = le32(pk + 12);
        } else if (!std::memcmp(pk, "OpusHead", 8)) {
            kind = "Opus";
            rate = 48000;   // (Opus decodes at 48 kHz, whatever its input was)
            skip = pk[10] | pk[11] << 8;
        } else {
            return false;
        }
        for (std::size_t i = e.tail.size() >= 14 ? e.tail.size() - 14 : 0;; i--) {
            if (!std::memcmp(e.tail.data() + i, "OggS", 4)) {
                const std::uint64_t g = le64(e.tail.data() + i + 6);
                if (g == ~std::uint64_t(0) || g <= skip) return false;
                samples = g - skip;
                return rate != 0;
            }
            if (i == 0) return false;
        }
    }
    return false;
}

// ---- The bank: BND3 format 0 (big-endian, 12-byte entries: flags, size, offset), entry 0 its wave index ----

struct Bank {
    Bytes head;                      // its header, up to its first file (the entries are written again)
    std::vector<std::uint32_t> flags;
    std::vector<Bytes> files;
};

bool bank_read(const Bytes& b, Bank& out) {
    if (b.size() < 0x20 || std::memcmp(b.data(), "BND3", 4) || b[0xC] != 0) return false;
    const std::uint32_t n = be32(b, 0x10);
    if (n < 2 || n > 100000 || 0x20 + std::size_t(n) * 12 > b.size()) return false;
    const std::size_t hend = be32(b, 0x14);
    if (hend < 0x20 + std::size_t(n) * 12 || hend > b.size()) return false;
    out.head.assign(b.begin(), b.begin() + std::ptrdiff_t(hend));
    for (std::uint32_t i = 0; i < n; i++) {
        const std::size_t e = 0x20 + std::size_t(i) * 12;
        const std::size_t size = be32(b, e + 4), off = be32(b, e + 8);
        if (off + size > b.size()) return false;
        out.flags.push_back(be32(b, e));
        out.files.emplace_back(b.begin() + off, b.begin() + off + size);
    }
    return true;
}

Bytes bank_write(const Bank& k) {
    const std::uint32_t n = std::uint32_t(k.files.size());
    const std::size_t hend = k.head.size();
    Bytes out(k.head.begin(), k.head.end());
    std::size_t at = hend;
    for (std::uint32_t i = 0; i < n; i++) {
        const std::size_t e = 0x20 + std::size_t(i) * 12;
        put_be32(out, e, k.flags[i]);
        put_be32(out, e + 4, std::uint32_t(k.files[i].size()));
        put_be32(out, e + 8, std::uint32_t(at));
        at += k.files[i].size();
        at = (at + 0xF) & ~std::size_t(0xF);
    }
    for (std::uint32_t i = 0; i < n; i++) {
        out.insert(out.end(), k.files[i].begin(), k.files[i].end());
        out.resize((out.size() + 0xF) & ~std::size_t(0xF), 0);
    }
    return out;
}

// An entry's RIFF chunks (id -> body).
std::map<std::string, Bytes> riff_chunks(const Bytes& r) {
    std::map<std::string, Bytes> out;
    if (r.size() < 12 || std::memcmp(r.data(), "RIFF", 4) || std::memcmp(r.data() + 8, "WAVE", 4)) return out;
    for (std::size_t o = 12; o + 8 <= r.size();) {
        const std::uint32_t cs = le32(r.data() + o + 4);
        const std::string id(reinterpret_cast<const char*>(r.data() + o), 4);
        if (o + 8 + cs > r.size()) break;
        out.emplace(id, Bytes(r.begin() + std::ptrdiff_t(o + 8), r.begin() + std::ptrdiff_t(o + 8 + cs)));
        if (id == "data") break;
        o += 8 + cs + (cs & 1);
    }
    return out;
}

struct Loop {
    bool on = false;
    std::uint64_t start = 0, end = 0;   // the track's samples, the end included
};

// A stand-in for an entry: its fmt chunk, the new length and loop, SBst naming the file. Empty when the entry isn't
// an ATRAC3plus track.
Bytes standin(const Bytes& entry, std::uint64_t samples, const Loop& loop, const std::string& guest) {
    const auto c = riff_chunks(entry);
    const auto fmt = c.find("fmt "), fact = c.find("fact");
    if (fmt == c.end() || fmt->second.size() < 40 || (fmt->second[0] | fmt->second[1] << 8) != 0xFFFE) return {};
    std::uint32_t off1 = 0, off2 = 0;
    if (fact != c.end() && fact->second.size() >= 8) {
        off1 = le32(fact->second.data() + 4);
        off2 = fact->second.size() >= 12 ? le32(fact->second.data() + 8) : off1;
    }
    if (samples > 0x7FFFFFFFull - off1 - kDelay - kFrame) return {};
    const std::uint32_t total = std::uint32_t(samples);
    const std::uint32_t frames = (off1 + kDelay + total + kFrame - 1) / kFrame;
    const std::uint32_t align = std::uint32_t(fmt->second[12] | fmt->second[13] << 8);
    if (!align) return {};
    const std::uint64_t silent = std::max<std::uint64_t>(std::uint64_t(frames) * align,
                                                         (kStreamMin + align - 1) / align * std::uint64_t(align));
    if (silent > 0x7FFFFFFFull) return {};
    Bytes body;
    add_tag(body, "WAVE");
    add_tag(body, "fmt ");
    add_le32(body, std::uint32_t(fmt->second.size()));
    body.insert(body.end(), fmt->second.begin(), fmt->second.end());
    if (fmt->second.size() & 1) body.push_back(0);
    add_tag(body, "fact");
    add_le32(body, 12);
    add_le32(body, total);
    add_le32(body, off1);
    add_le32(body, off2);
    if (loop.on) {
        add_tag(body, "smpl");
        add_le32(body, 60);
        for (int i = 0; i < 7; i++) add_le32(body, 0);
        add_le32(body, 1);   // one loop
        add_le32(body, 0);
        for (std::uint32_t v : {0u, 0u, off2 + std::uint32_t(loop.start), off2 + std::uint32_t(loop.end), 0u, 0u})
            add_le32(body, v);
    }
    const std::uint32_t plen = std::uint32_t(guest.size()) + 1, clen = 8 + ((plen + 3) & ~3u);
    add_tag(body, "SBst");
    add_le32(body, clen);
    add_le32(body, 1);   // version
    add_le32(body, frames);
    const std::size_t at = body.size();
    body.resize(at + clen - 8, 0);
    std::memcpy(body.data() + at, guest.data(), guest.size());
    add_tag(body, "data");
    add_le32(body, std::uint32_t(silent));
    body.resize(body.size() + std::size_t(silent), 0);
    Bytes out;
    add_tag(out, "RIFF");
    add_le32(out, std::uint32_t(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

// sound/<bank>/<entry>.loop: "none", or "<start> <end>" in the file's samples. False when there is none (or it can't
// be read: logged).
bool read_loop(const fs::path& p, Loop& loop, std::uint32_t srcRate, std::uint32_t rate, std::uint64_t length) {
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return false;
    Bytes b;
    if (!read_file(p, b, 4096)) return false;
    const std::string s(b.begin(), b.end());
    if (lower(s).find("none") != std::string::npos) {
        loop.on = false;
        return true;
    }
    unsigned long long a = 0, z = 0;
    if (std::sscanf(s.c_str(), "%llu %llu", &a, &z) != 2 || z < a) {
        std::fprintf(stderr, "[mods] music: %s isn't \"none\" or \"<start> <end>\"; the track loops whole\n",
                     utf8(p).c_str());
        return false;
    }
    loop.on = true;
    loop.start = a * rate / srcRate;
    loop.end = std::min<std::uint64_t>(z * rate / srcRate, length ? length - 1 : 0);
    if (loop.start > loop.end) loop.start = loop.end;
    return true;
}

fs::path disc_usrdir() {
    const char* root = std::getenv("PS3_VFS_ROOT");
    if (!root || !*root) return {};
    std::error_code ec;
    for (const fs::path& p : {from_utf8(root) / "PS3_GAME" / "USRDIR", from_utf8(root) / "USRDIR"})
        if (fs::is_directory(p, ec)) return p;
    return {};
}

void prune(const fs::path& dir, const std::set<std::string>& keep) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    std::vector<fs::path> gone;
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec))
        if (it->is_regular_file(ec) && !keep.count(utf8(fs::relative(it->path(), dir, ec)))) gone.push_back(it->path());
    for (const fs::path& p : gone) fs::remove(p, ec);
}

}  // namespace

fs::path folder() {
    if (const char* given = std::getenv("DES_MODS_MUSIC_DIR"); given && *given) return from_utf8(given);
    const fs::path data = report::data_dir();
    return data.empty() ? fs::path() : data / "mod_sound";
}

std::size_t make_bank(const fs::path& bankFile, const std::map<unsigned, std::pair<fs::path, std::string>>& tracks,
                      const fs::path& out, std::vector<std::string>& lines) {
    Bytes raw;
    Bank bank;
    if (!read_file(bankFile, raw) || !bank_read(raw, bank)) {
        lines.push_back(utf8(bankFile) + ": not a sound bank this reads");
        return 0;
    }
    std::size_t made = 0;
    Bytes& index = bank.files[0];
    for (const auto& [entry, file] : tracks) {
        const auto& [path, rel] = file;
        const std::string name = rel.substr(rel.rfind('/') + 1);
        if (entry >= bank.files.size()) {
            lines.push_back(name + ": the bank has no entry " + std::to_string(entry));
            continue;
        }
        const std::size_t at = 0x38 + 0x20 * std::size_t(entry - 1);
        if (at + 4 > index.size() || be32(index, at) != bank.files[entry].size()) {
            lines.push_back(name + ": the bank's index doesn't match its entry " + std::to_string(entry));
            continue;
        }
        const auto c = riff_chunks(bank.files[entry]);
        const auto fmt = c.find("fmt ");
        if (fmt == c.end() || fmt->second.size() < 8) {
            lines.push_back(name + ": entry " + std::to_string(entry) + " isn't a track");
            continue;
        }
        const std::uint32_t rate = le32(fmt->second.data() + 4);
        std::uint64_t srcSamples = 0;
        std::uint32_t srcRate = 0;
        std::string kind;
        if (!sound_length(path, srcSamples, srcRate, kind) || !rate) {
            lines.push_back(name + ": not a WAV, FLAC, Ogg Vorbis or Opus file this reads");
            continue;
        }
        const std::uint64_t length = srcSamples * rate / srcRate;
        Loop loop;
        fs::path loopFile = path;
        loopFile.replace_extension(".loop");
        if (!read_loop(loopFile, loop, srcRate, rate, length)) {
            loop.on = c.count("smpl") != 0;   // (the game's track looped: so does this one, whole)
            loop.start = 0;
            loop.end = length ? length - 1 : 0;
        }
        const Bytes s = standin(bank.files[entry], length, loop, "/dev_bdvd/PS3_GAME/USRDIR/" + rel);
        if (s.empty()) {
            lines.push_back(name + ": entry " + std::to_string(entry) + " isn't an ATRAC3plus track");
            continue;
        }
        bank.files[entry] = s;
        put_be32(index, at, std::uint32_t(s.size()));
        made++;
        char d[200];
        std::snprintf(d, sizeof d, "%s, %s, %.1f s%s", name.c_str(), kind.c_str(), double(srcSamples) / srcRate,
                      loop.on ? ", loops" : "");
        lines.push_back(d);
    }
    if (made && !write_file(out, bank_write(bank))) {
        lines.push_back(utf8(out) + ": can't be written");
        return 0;
    }
    return made;
}

void run() {
    const auto& mods = ui::mods::in_use();
    if (mods.empty()) return;
    if (const char* v = std::getenv("DES_MODS_MUSIC"); v && std::strcmp(v, "0") == 0) return;
    const fs::path dir = folder(), usr = disc_usrdir();
    if (dir.empty() || usr.empty()) return;
    const fs::path files = dir / "files";

    // The tracks by bank ("ds_bgm_m01" -> entry -> (file, its path below USRDIR)), the first mod's
    std::map<std::string, std::map<unsigned, std::pair<fs::path, std::string>>> banks;
    std::set<std::string> seen;
    std::error_code ec;
    for (const ui::mods::Mod& m : mods) {
        if (m.root.empty()) continue;
        const fs::path sound = m.root / "sound";
        if (!fs::is_directory(sound, ec)) continue;
        for (auto it = fs::recursive_directory_iterator(sound, ec); !ec && it != fs::recursive_directory_iterator();
             it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const std::string rel = utf8(fs::relative(it->path(), m.root, ec));
            std::string bank;
            unsigned entry = 0;
            if (!ui::mods::music_file(rel, &bank, &entry) || lower(rel).ends_with(".loop")) continue;
            if (!seen.insert(bank + "/" + std::to_string(entry)).second) continue;
            banks[bank][entry] = {it->path(), rel};
        }
    }
    std::set<std::string> keep;
    std::size_t tracks = 0;
    std::vector<std::string> lines;
    for (const auto& [bank, entries] : banks) {
        // The bank the game would open: the first mod's, else the disc's
        const std::string rel = "sound/" + bank + ".mowb";
        fs::path src;
        for (const ui::mods::Mod& m : mods)
            if (!m.root.empty() && fs::is_regular_file(m.root / from_utf8(rel), ec)) {
                src = m.root / from_utf8(rel);
                break;
            }
        if (src.empty()) src = usr / from_utf8(rel);
        if (!fs::is_regular_file(src, ec)) {
            lines.push_back(rel + ": the game has no such bank");
            continue;
        }
        if (const std::size_t n = make_bank(src, entries, files / from_utf8(rel), lines)) {
            tracks += n;
            keep.insert(rel);
        }
    }
    prune(files, keep);
    for (const std::string& l : lines) std::fprintf(stderr, "[mods] music: %s\n", l.c_str());
    if (!tracks) return;
    const char* given = std::getenv("PS3_VFS_MODS");
    const std::string list = utf8(files) + (given && *given ? std::string("|") + given : std::string());
    ps3_setenv("PS3_VFS_MODS", list.c_str());
    std::fprintf(stderr, "[mods] music: %zu track%s in place of the game's, in %zu bank%s\n", tracks,
                 tracks == 1 ? "" : "s", keep.size(), keep.size() == 1 ? "" : "s");
}

}  // namespace ui::mods_sound

// des_ui.h: for des_vram.cpp, after the mods in use are known and before the game opens a file.
extern "C" void des_ui_mods_sound(void) {
    if (const char* v = std::getenv("DES_UI"); v && !std::strcmp(v, "0")) return;
    ui::mods_sound::run();
}
