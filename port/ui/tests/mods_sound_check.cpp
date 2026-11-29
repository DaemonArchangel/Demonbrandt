// mods_sound.cpp on its own (docs/184 stage 4a): which mod paths are music (mods.cpp's music_file), and a made-up
// bank with a made-up WAV for one entry written again by make_bank: the stand-in (its fmt chunk, the new length at
// the entry's rate, the loop, SBst naming the file, no audio), the bank's index, and the other entries as they were.
//
// Runs in a made-up folder under the system's temporary folder, removed at the end. Prints one line a case and
// "mods_sound_check: N passed, M failed"; exit 1 on a failure. The same on every platform (CI runs it on Windows and
// Linux, host.yml). Built on demand: cmake --build <build> --target mods_sound_check.
#include "mods.hpp"
#include "mods_sound.hpp"
#include "report.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

// boot_main.cpp's and report.cpp's, for mods.cpp and mods_sound.cpp.
extern "C" void ps3_setenv(const char*, const char*) {}
namespace ui::report {
const std::filesystem::path& data_dir() {
    static const std::filesystem::path none;
    return none;
}
}  // namespace ui::report

namespace {

int g_passed = 0, g_failed = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    (ok ? g_passed : g_failed)++;
}

void be(Bytes& b, std::uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) b.push_back(std::uint8_t(v >> s));
}
void le(Bytes& b, std::uint32_t v) {
    for (int s = 0; s < 32; s += 8) b.push_back(std::uint8_t(v >> s));
}
void le16(Bytes& b, std::uint32_t v) {
    b.push_back(std::uint8_t(v));
    b.push_back(std::uint8_t(v >> 8));
}
void tag(Bytes& b, const char* t) {
    b.insert(b.end(), t, t + 4);
}
std::uint32_t rbe(const Bytes& b, std::size_t at) {
    return std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | b[at + 3];
}
std::uint32_t rle(const Bytes& b, std::size_t at) {
    return b[at] | b[at + 1] << 8 | b[at + 2] << 16 | std::uint32_t(b[at + 3]) << 24;
}

// An ATRAC3plus track as the disc's: fmt (EXTENSIBLE, 48 kHz stereo), fact, smpl (one loop), data.
Bytes track(std::uint32_t dataBytes, std::uint8_t fill) {
    Bytes body;
    tag(body, "WAVE");
    tag(body, "fmt ");
    le(body, 52);
    le16(body, 0xFFFE); le16(body, 2); le(body, 48000); le(body, 48000 * 4); le16(body, 0x230); le16(body, 0);
    le16(body, 34); le16(body, 0); le(body, 3);
    const std::uint8_t guid[16] = {0xBF, 0xAA, 0x23, 0xE9, 0x58, 0xCB, 0x71, 0x44,
                                   0xA1, 0x19, 0xFF, 0xFA, 0x01, 0xE4, 0xCE, 0x62};
    body.insert(body.end(), guid, guid + 16);
    body.resize(body.size() + 12, 0);
    tag(body, "fact");
    le(body, 12); le(body, 100000); le(body, 1024); le(body, 2048);
    tag(body, "smpl");
    le(body, 60);
    for (int i = 0; i < 7; i++) le(body, 0);
    le(body, 1); le(body, 0);
    for (std::uint32_t v : {0u, 0u, 2048u, 102047u, 0u, 0u}) le(body, v);
    tag(body, "data");
    le(body, dataBytes);
    body.resize(body.size() + dataBytes, fill);
    Bytes r;
    tag(r, "RIFF");
    le(r, std::uint32_t(body.size()));
    r.insert(r.end(), body.begin(), body.end());
    return r;
}

// A bank: BND3 format 0, entry 0 the index (a 32-byte record per wave, its size at 0x38 + 0x20 * (wave - 1)).
Bytes bank(const std::vector<Bytes>& waves) {
    const std::uint32_t n = std::uint32_t(waves.size()) + 1;
    Bytes index(0x38 + 0x20 * waves.size(), 0);
    std::memcpy(index.data(), "MOWV", 4);
    for (std::size_t i = 0; i < waves.size(); i++) {
        const std::size_t at = 0x38 + 0x20 * i;
        for (int s = 0; s < 4; s++) index[at + s] = std::uint8_t(waves[i].size() >> (24 - 8 * s));
    }
    std::vector<const Bytes*> files = {&index};
    for (const Bytes& w : waves) files.push_back(&w);
    const std::uint32_t hend = 0x20 + n * 12;
    Bytes out = {'B', 'N', 'D', '3', '0', '6', 'H', '8', 'V', '3', '6', 0, 0, 1, 1, 0};
    be(out, n);
    be(out, hend);
    be(out, 0);
    be(out, 0);
    std::uint32_t at = hend;
    for (const Bytes* f : files) {
        be(out, 0x02000000);
        be(out, std::uint32_t(f->size()));
        be(out, at);
        at += std::uint32_t(f->size());
    }
    for (const Bytes* f : files) out.insert(out.end(), f->begin(), f->end());
    return out;
}

Bytes wav(std::uint32_t rate, std::uint32_t samples) {
    Bytes w;
    tag(w, "RIFF");
    le(w, 36 + samples * 4);
    tag(w, "WAVE");
    tag(w, "fmt ");
    le(w, 16); le16(w, 1); le16(w, 2); le(w, rate); le(w, rate * 4); le16(w, 4); le16(w, 16);
    tag(w, "data");
    le(w, samples * 4);
    w.resize(w.size() + samples * 4, 0x11);
    return w;
}

bool write(const fs::path& p, const Bytes& b) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary);
    return bool(f.write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size())));
}
Bytes read(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return Bytes(std::istreambuf_iterator<char>(f), {});
}

// A bank's entry i.
Bytes entry(const Bytes& b, std::uint32_t i) {
    const std::size_t e = 0x20 + std::size_t(i) * 12;
    return Bytes(b.begin() + rbe(b, e + 8), b.begin() + rbe(b, e + 8) + rbe(b, e + 4));
}

// A RIFF's chunk body ("" when it has none).
Bytes chunk(const Bytes& r, const char* id) {
    for (std::size_t o = 12; o + 8 <= r.size();) {
        const std::uint32_t cs = rle(r, o + 4);
        if (!std::memcmp(&r[o], id, 4)) return Bytes(r.begin() + o + 8, r.begin() + o + 8 + cs);
        o += 8 + cs + (cs & 1);
    }
    return {};
}

}  // namespace

int main() {
    using ui::mods::music_file;
    using ui::mods::movie_file;
    {
        std::string o;
        check(movie_file("Movie/DS_Title.WebM", &o) && o == "movie/ds_title.pam", "movie/<name>.webm replaces <name>.pam");
        check(!movie_file("movie/.webm") && !movie_file("movie/x/y.webm") && !movie_file("movie/x.mp4") &&
                  !movie_file("sound/x.webm"),
              "nothing else is a movie in an open format");
    }
    std::string b;
    unsigned e = 0;
    check(music_file("sound/ds_bgm_m01/1.wav", &b, &e) && b == "ds_bgm_m01" && e == 1, "sound/<bank>/1.wav is music");
    check(music_file("Sound/DS_BGM_M01/12.FLAC", &b, &e) && b == "ds_bgm_m01" && e == 12, "any case, .flac");
    check(music_file("sound/x/3.ogg") && music_file("sound/x/3.opus") && music_file("sound/x/3.loop"),
          ".ogg, .opus and .loop");
    check(!music_file("sound/x/0.wav") && !music_file("sound/x/a.wav") && !music_file("sound/x/1.mp3") &&
              !music_file("sound/1.wav") && !music_file("sound/x/y/1.wav") && !music_file("menu/x/1.wav"),
          "entry 0, names, other formats and other folders are not");

    const fs::path root = fs::temp_directory_path() / ("mods_sound_check_" + std::to_string(getpid()));
    std::error_code ec;
    fs::remove_all(root, ec);
    const Bytes t1 = track(4000, 0xA1), t2 = track(3000, 0xB2);
    write(root / "disc/sound/b.mowb", bank({t1, t2}));
    write(root / "mod/sound/b/1.wav", wav(44100, 44100 * 3));   // 3 s at 44.1 kHz
    write(root / "mod/sound/b/1.loop", Bytes{'4', '4', '1', '0', '0', ' ', '8', '8', '1', '9', '9'});

    std::vector<std::string> lines;
    const std::map<unsigned, std::pair<fs::path, std::string>> tracks = {
        {1, {root / "mod/sound/b/1.wav", "sound/b/1.wav"}}};
    const std::size_t made = ui::mods_sound::make_bank(root / "disc/sound/b.mowb", tracks, root / "out/b.mowb", lines);
    for (const std::string& l : lines) std::printf("     (%s)\n", l.c_str());
    check(made == 1, "one stand-in made");
    const Bytes out = read(root / "out/b.mowb");
    check(out.size() > 0x20 && !std::memcmp(out.data(), "BND3", 4) && rbe(out, 0x10) == 3, "the bank is written");
    const Bytes s = entry(out, 1);
    const Bytes fact = chunk(s, "fact"), smpl = chunk(s, "smpl"), sb = chunk(s, "SBst"), data = chunk(s, "data");
    check(chunk(s, "fmt ") == chunk(t1, "fmt "), "the stand-in keeps the track's fmt chunk");
    check(fact.size() == 12 && rle(fact, 0) == 144000 && rle(fact, 4) == 1024 && rle(fact, 8) == 2048,
          "its length is the WAV's at the track's rate (3 s at 48 kHz), its offsets the track's");
    check(smpl.size() == 60 && rle(smpl, 28) == 1 && rle(smpl, 44) == 2048 + 48000 && rle(smpl, 48) == 2048 + 95998,
          "its loop is the .loop file's (1 s to 2 s of the WAV), at the track's rate");
    const std::uint32_t frames = (1024 + 0x170 + 144000 + 2047) / 2048;
    check(sb.size() >= 8 + 33 && rle(sb, 0) == 1 && rle(sb, 4) == frames &&
              !std::strcmp(reinterpret_cast<const char*>(sb.data() + 8), "/dev_bdvd/PS3_GAME/USRDIR/sound/b/1.wav"),
          "SBst: version 1, the frames, the file's guest path");
    check(data.size() == std::max<std::uint32_t>(frames, (512 * 1024 + 0x22F) / 0x230) * 0x230 &&
              std::all_of(data.begin(), data.end(), [](std::uint8_t b) { return b == 0; }),
          "no audio: zero bytes, as long as the frames and at least 512 KB (so the game streams it and loops it)");
    const Bytes index = entry(out, 0);
    check(rbe(index, 0x38) == s.size() && rbe(index, 0x58) == t2.size(), "the index has the stand-in's size");
    check(entry(out, 2) == t2, "the other track is as it was");
    check(rbe(out, 0x20 + 12 + 8) % 16 == 0 && rbe(out, 0x20 + 24 + 8) % 16 == 0, "entries at 16-byte boundaries");

    // No .loop: the track's loop (the game's looped) covers the whole new one
    fs::remove(root / "mod/sound/b/1.loop", ec);
    lines.clear();
    ui::mods_sound::make_bank(root / "disc/sound/b.mowb", tracks, root / "out/b2.mowb", lines);
    const Bytes smpl2 = chunk(entry(read(root / "out/b2.mowb"), 1), "smpl");
    check(smpl2.size() == 60 && rle(smpl2, 44) == 2048 && rle(smpl2, 48) == 2048 + 143999,
          "without a .loop file, the whole track loops, as the game's did");

    // Not a sound file
    write(root / "mod/sound/b/2.wav", Bytes(100, 7));
    lines.clear();
    const std::map<unsigned, std::pair<fs::path, std::string>> bad = {
        {2, {root / "mod/sound/b/2.wav", "sound/b/2.wav"}}, {9, {root / "mod/sound/b/1.wav", "sound/b/9.wav"}}};
    check(ui::mods_sound::make_bank(root / "disc/sound/b.mowb", bad, root / "out/b3.mowb", lines) == 0 &&
              lines.size() == 2 && !fs::exists(root / "out/b3.mowb"),
          "a file that isn't sound, or an entry the bank hasn't: a line each, no bank");

    fs::remove_all(root, ec);
    std::printf("mods_sound_check: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
