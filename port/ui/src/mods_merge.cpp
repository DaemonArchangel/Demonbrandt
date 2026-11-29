// Written for Demon's Souls. Gameplay mods that change the same param file (docs/184 stage 7): until now the first
// mod in the order gave the whole file, so a second mod's weapon changes were lost when the first changed armour in
// the same archive. Now each mod's file is compared with the disc's, value by value, and the changes of all of them
// go into one merged file.
//
// At each start, for the mods in use (mods.cpp's in_use), each param file (mods::merged_file: param/.../*.parambnd,
// *.parambnd.dcx, *.param, when the disc has it) that two or more of them have:
//   - the disc's file and each mod's are read (a DCX unpacked, DFLT or EDGE);
//   - in a param archive (a BND3), each entry the mods change is merged on its own. A PARAM is merged by row and by
//     value, with the layouts of the disc's PARAMDEFs (paramdef/paramdef.paramdefbnd.dcx): a row is found by its ID
//     (and, for an ID the file has twice, which one), and a value is one field of the row. Rows a mod adds are added,
//     rows it removes removed. Any other entry, or a PARAM whose layout isn't the disc's, is taken whole;
//   - where two mods change the same value differently, the one higher in the order gives it (as it gives a whole
//     file when files aren't merged), and the log names the value;
//   - rows stay in the disc's order, and new rows go where their ID sorts when the disc's rows are sorted;
//   - the merged file is written to <data folder>\mod_merged\files (laid out as USRDIR is), packed as a DFLT DCX when
//     the disc's is a DCX (the game reads DFLT, docs/185 8.5), and that folder goes first in PS3_VFS_MODS.
// A file that can't be merged (a mod's isn't a param file) is left to the first mod, whole, as before, with a log
// line. Files of the folder that this start doesn't write are removed.
//
// Knobs: DES_MODS_MERGE=0 leaves every file to the first mod, whole; DES_MODS_MERGE_DIR=<folder> keeps the merged
// files elsewhere (a test's).
#include "mods_merge.hpp"

#include "mods.hpp"
#include "path_utf8.hpp"
#include "report.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <system_error>
#include <utility>

#include <stb_image.h>   // stbi_zlib_decode_* (stb_impl.cpp)

extern "C" unsigned char* stbi_zlib_compress(unsigned char* data, int data_len, int* out_len,
                                             int quality);   // stb_image_write.h (stb_impl.cpp)
extern "C" void ps3_setenv(const char* name, const char* value);   // ps3recomp: the runtime's environment

namespace fs = std::filesystem;

namespace ui::mods_merge {
namespace {

// ---- Bytes ----

std::uint32_t be32(const Bytes& b, std::size_t at) {
    return std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | b[at + 3];
}
std::uint16_t be16(const Bytes& b, std::size_t at) {
    return std::uint16_t(b[at] << 8 | b[at + 1]);
}
void put32(Bytes& b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; i++) b[at + i] = std::uint8_t(v >> (24 - 8 * i));
}
void put16(Bytes& b, std::size_t at, std::uint16_t v) {
    b[at] = std::uint8_t(v >> 8);
    b[at + 1] = std::uint8_t(v);
}
void add32(Bytes& b, std::uint32_t v) {
    b.resize(b.size() + 4);
    put32(b, b.size() - 4, v);
}
// A NUL-ended string at `at`, at most `max` bytes.
std::string cstr(const Bytes& b, std::size_t at, std::size_t max) {
    std::string s;
    for (std::size_t i = at; i < b.size() && i < at + max && b[i]; i++) s.push_back(char(b[i]));
    return s;
}
std::string trim(std::string s) {
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s;
}
std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}
bool same(const Bytes& a, std::size_t at, const Bytes& b, std::size_t bt, std::size_t n) {
    return std::memcmp(&a[at], &b[bt], n) == 0;
}

std::string utf8(const fs::path& p) {
    std::string s = path_utf8(p);   // (never throws: path_utf8.hpp)
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}
fs::path from_utf8(const std::string& s) {
    return fs::path(std::u8string(s.begin(), s.end()));
}

bool read_file(const fs::path& p, Bytes& out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    f.seekg(0, std::ios::end);
    const std::streamoff n = f.tellg();
    if (n < 0 || n > (std::streamoff(1) << 31)) return false;
    out.resize(std::size_t(n));
    f.seekg(0);
    return f.read(reinterpret_cast<char*>(out.data()), n).good() || n == 0;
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

// ---- DCX: the game's compressed files ----
// "DCX\0" at 0, "DCS\0" at 0x18 with the unpacked and packed sizes, "DCP\0" at 0x24 with the kind at 0x28, "DCA\0"
// at 0x44 with the data's offset from it. DFLT: one zlib stream. EDGE: a table ("EgdT" at 0x4C) of 64 KB chunks,
// each raw deflate or stored.

bool is_dcx(const Bytes& b) {
    return b.size() >= 4 && std::memcmp(b.data(), "DCX\0", 4) == 0;
}

bool undcx(const Bytes& b, Bytes& out) {
    if (b.size() < 0x50 || !is_dcx(b) || std::memcmp(&b[0x44], "DCA\0", 4) != 0) return false;
    const std::uint32_t usize = be32(b, 0x1C), csize = be32(b, 0x20);
    const std::size_t data = 0x44 + std::size_t(be32(b, 0x48));
    if (usize > (1u << 30) || data > b.size()) return false;
    out.assign(usize, 0);
    if (std::memcmp(&b[0x28], "DFLT", 4) == 0) {
        if (csize > b.size() - data) return false;
        const int got = stbi_zlib_decode_buffer(reinterpret_cast<char*>(out.data()), int(usize),
                                                reinterpret_cast<const char*>(&b[data]), int(csize));
        return got == int(usize);
    }
    if (std::memcmp(&b[0x28], "EDGE", 4) != 0 || std::memcmp(&b[0x4C], "EgdT", 4) != 0 || b.size() < 0x6C)
        return false;
    // (Each chunk into a buffer of its own: mods' packers often fill the last chunk out to the full 64 KB, past the
    // file's size, and the game takes that.)
    const std::uint32_t hsize = be32(b, 0x54), esize = be32(b, 0x58), chunk = be32(b, 0x5C), n = be32(b, 0x68);
    if (chunk == 0 || chunk > (1u << 24)) return false;
    Bytes one(chunk);
    std::size_t at = 0;
    for (std::uint32_t i = 0; i < n && at < usize; i++) {
        const std::size_t e = 0x4C + std::size_t(hsize) + std::size_t(i) * esize;
        if (e + 16 > b.size()) return false;
        const std::size_t off = data + be32(b, e + 4), sz = be32(b, e + 8);
        const bool packed = be32(b, e + 12) != 0;
        if (off + sz > b.size()) return false;
        std::size_t got = sz;
        const std::uint8_t* from = &b[off];
        if (packed) {
            const int n2 = stbi_zlib_decode_noheader_buffer(reinterpret_cast<char*>(one.data()), int(chunk),
                                                            reinterpret_cast<const char*>(&b[off]), int(sz));
            if (n2 < 0) return false;
            got = std::size_t(n2);
            from = one.data();
        }
        got = std::min(got, usize - at);
        std::memcpy(&out[at], from, got);
        at += got;
    }
    return at == usize;
}

// A DFLT DCX, as the game's own (docs/185 8.5).
bool dflt(const Bytes& plain, Bytes& out) {
    int zlen = 0;
    unsigned char* z = stbi_zlib_compress(const_cast<unsigned char*>(plain.data()), int(plain.size()), &zlen, 8);
    if (!z) return false;
    out.clear();
    out.insert(out.end(), {'D', 'C', 'X', 0});
    for (std::uint32_t v : {0x10000u, 0x18u, 0x24u, 0x24u, 0x2Cu}) add32(out, v);
    out.insert(out.end(), {'D', 'C', 'S', 0});
    add32(out, std::uint32_t(plain.size()));
    add32(out, std::uint32_t(zlen));
    out.insert(out.end(), {'D', 'C', 'P', 0, 'D', 'F', 'L', 'T'});
    for (std::uint32_t v : {0x20u, 0x09000000u, 0u, 0u, 0u, 0x00010100u}) add32(out, v);
    out.insert(out.end(), {'D', 'C', 'A', 0});
    add32(out, 8);
    out.insert(out.end(), z, z + zlen);
    std::free(z);
    return true;
}

// ---- BND3 (format 0x2E, the game's: big-endian, 0x18-byte entries with IDs, names and unpacked sizes) ----

struct BndFile {
    std::uint32_t flags = 0, id = 0;
    std::string name;
    Bytes data;
};

bool bnd_read(const Bytes& b, Bytes& head, std::vector<BndFile>& files) {
    if (b.size() < 0x20 || std::memcmp(b.data(), "BND3", 4) != 0 || b[0xC] != 0x2E) return false;
    const std::uint32_t n = be32(b, 0x10);
    if (n > 100000 || 0x20 + std::size_t(n) * 0x18 > b.size()) return false;
    head.assign(b.begin(), b.begin() + 0x10);
    files.clear();
    for (std::uint32_t i = 0; i < n; i++) {
        const std::size_t e = 0x20 + std::size_t(i) * 0x18;
        BndFile f;
        f.flags = be32(b, e);
        const std::size_t size = be32(b, e + 4), off = be32(b, e + 8), noff = be32(b, e + 16);
        f.id = be32(b, e + 12);
        if (off + size > b.size() || noff >= b.size()) return false;
        f.name = cstr(b, noff, b.size() - noff);
        f.data.assign(b.begin() + off, b.begin() + off + size);
        files.push_back(std::move(f));
    }
    return true;
}

// As the disc's: the header's end at 0x14 (the names' end), each entry's data at a 16-byte boundary.
Bytes bnd_write(const Bytes& head, const std::vector<BndFile>& files) {
    const std::size_t n = files.size();
    std::size_t names = 0;
    for (const BndFile& f : files) names += f.name.size() + 1;
    const std::size_t hend = 0x20 + n * 0x18 + names;
    auto up = [](std::size_t v) { return (v + 0xF) & ~std::size_t(0xF); };
    Bytes out(head.begin(), head.end());
    add32(out, std::uint32_t(n));
    add32(out, std::uint32_t(hend));
    add32(out, 0);
    add32(out, 0);
    std::size_t noff = 0x20 + n * 0x18, at = up(hend);
    for (const BndFile& f : files) {
        for (std::uint32_t v : {f.flags, std::uint32_t(f.data.size()), std::uint32_t(at), f.id, std::uint32_t(noff),
                                std::uint32_t(f.data.size())})
            add32(out, v);
        noff += f.name.size() + 1;
        at = up(at + f.data.size());
    }
    for (const BndFile& f : files) {
        out.insert(out.end(), f.name.begin(), f.name.end());
        out.push_back(0);
    }
    for (const BndFile& f : files) {
        out.resize(up(out.size()), 0);
        out.insert(out.end(), f.data.begin(), f.data.end());
    }
    return out;
}

// The entry's name without its folders ("N:\...\EquipParamWeapon.param" -> "EquipParamWeapon.param").
std::string base_name(const std::string& name) {
    const std::size_t at = name.find_last_of("\\/");
    return at == std::string::npos ? name : name.substr(at + 1);
}

// ---- PARAM (the PS3's: big-endian) ----
// 0x00 the end of the rows' data, rounded up to 16 (in all but one of the disc's: not rounded); 0x04 (16 bits) where the data starts; 0x06, 0x08 (16 bits each,
// kept); 0x0A (16 bits) the row count; 0x0C the type (32 bytes); 0x2C 0xFF (big-endian) and three bytes kept. Then
// per row its ID, its data's offset and its name's offset (0: none), 32 zero bytes, the rows' data one after the
// other, the names (NUL-ended, in the rows' order) and zeros as many as the rounding at 0x00 adds. A merged file is
// written as the disc's (rounded or not), and the disc's own PARAMs come out byte for byte.

struct Row {
    std::uint32_t id = 0;
    Bytes data;
    std::string name;
    bool named = false;
};
struct Param {
    Bytes head;   // the first 0x30 bytes
    std::string type;
    std::uint32_t rowSize = 0;
    bool rounded = true;   // 0x00 rounded up to 16
    const std::vector<Field>* fields = nullptr;
    std::vector<Row> rows;
};

bool param_read(const Bytes& p, const Layouts& layouts, Param& out) {
    if (p.size() < 0x30 || p[0x2C] != 0xFF) return false;
    const std::size_t n = be16(p, 0x0A);
    if (0x30 + n * 12 > p.size()) return false;
    out.head.assign(p.begin(), p.begin() + 0x30);
    out.type = trim(cstr(p, 0x0C, 0x20));
    const auto lay = layouts.find(out.type);
    if (lay == layouts.end()) return false;
    out.fields = &lay->second;
    out.rowSize = 0;
    for (const Field& f : lay->second) out.rowSize = std::max(out.rowSize, f.at + f.size);
    if (!out.rowSize) return false;
    out.rows.clear();
    out.rows.reserve(n);
    for (std::size_t i = 0; i < n; i++) {
        const std::size_t e = 0x30 + i * 12;
        Row r;
        r.id = be32(p, e);
        const std::size_t data = be32(p, e + 4), name = be32(p, e + 8);
        if (data + out.rowSize > p.size() || name >= p.size()) return false;
        // (each row's data right after the one before: otherwise this isn't the layout the disc's PARAMDEF gives)
        if (i > 0 && data != be32(p, e - 12 + 4) + out.rowSize) return false;
        r.data.assign(p.begin() + data, p.begin() + data + out.rowSize);
        r.named = name != 0;
        if (r.named) r.name = cstr(p, name, p.size() - name);
        out.rows.push_back(std::move(r));
    }
    const std::size_t end = n ? be32(p, 0x30 + 4) + n * std::size_t(out.rowSize) : std::size_t(be16(p, 4));
    out.rounded = be32(p, 0) != end || end % 16 == 0;
    return true;
}

// False when the rows don't fit the format's 16-bit fields.
bool param_write(const Param& p, Bytes& out) {
    const std::size_t n = p.rows.size(), start = 0x30 + n * 12 + 0x20;
    if (n > 0xFFFF || start > 0xFFFF) return false;
    const std::size_t end = start + n * p.rowSize, rounded = p.rounded ? (end + 0xF) & ~std::size_t(0xF) : end;
    out = p.head;
    put32(out, 0, std::uint32_t(rounded));
    put16(out, 4, std::uint16_t(start));
    put16(out, 0x0A, std::uint16_t(n));
    std::size_t name = end;
    for (std::size_t i = 0; i < n; i++) {
        const Row& r = p.rows[i];
        add32(out, r.id);
        add32(out, std::uint32_t(start + i * p.rowSize));
        add32(out, r.named ? std::uint32_t(name) : 0u);
        if (r.named) name += r.name.size() + 1;
    }
    out.resize(start, 0);
    for (const Row& r : p.rows) out.insert(out.end(), r.data.begin(), r.data.end());
    for (const Row& r : p.rows)
        if (r.named) {
            out.insert(out.end(), r.name.begin(), r.name.end());
            out.push_back(0);
        }
    out.resize(out.size() + (rounded - end), 0);
    return true;
}

// ---- PARAMDEF (the PS3's, version 102: big-endian, 0xAC bytes a field) ----
// 0x04 (16 bits) the header's size; 0x08 the field count; 0x0A a field's size; 0x0C the param's type (32 bytes); 0x2C
// 0xFF (big-endian). Per field: its display name (0x40), type (8), format (8), default, min, max and step (floats),
// edit flags, its size in bytes at 0x64, the description's offset, the internal type (32) and its name at 0x8C (32).

bool paramdef_read(const Bytes& d, Layouts& out) {
    if (d.size() < 0x30 || d[0x2C] != 0xFF) return false;
    const std::size_t hs = be16(d, 4), n = be16(d, 8), fs_ = be16(d, 0x0A);
    if (fs_ < 0xAC || hs + n * fs_ > d.size()) return false;
    const std::string type = trim(cstr(d, 0x0C, 0x20));
    std::vector<Field> fields;
    std::uint32_t at = 0;
    for (std::size_t i = 0; i < n; i++) {
        const std::size_t f = hs + i * fs_;
        Field x;
        x.size = be32(d, f + 0x64);
        x.name = trim(cstr(d, f + 0x8C, 0x20));
        x.at = at;
        if (x.size == 0 || x.size > 0x10000) return false;
        at += x.size;
        fields.push_back(std::move(x));
    }
    if (type.empty() || fields.empty()) return false;
    out[type] = std::move(fields);
    return true;
}

// ---- Merging ----

struct Merger {
    const Layouts& layouts;
    Result& r;
    std::string file;   // the entry being merged, for the clashes

    void clash(std::size_t kept, std::size_t lost, std::uint32_t row, std::string what) {
        r.clashes.push_back({kept, lost, file, row, std::move(what)});
    }

    // One entry taken whole: the first mod whose bytes differ from the disc's gives it.
    Bytes whole(const Bytes& disc, const std::vector<std::pair<std::size_t, const Bytes*>>& mods) {
        const Bytes* winner = nullptr;
        std::size_t by = 0;
        for (const auto& [m, data] : mods) {
            if (*data == disc) continue;
            if (!winner) {
                winner = data;
                by = m;
                r.used[m]++;
            } else if (*data != *winner) {
                clash(by, m, 0, "the whole file");
            }
        }
        return winner ? *winner : disc;
    }

    // One PARAM: false when one of the mods' isn't the disc's layout (then it is taken whole).
    bool param(const Bytes& discBytes, const std::vector<std::pair<std::size_t, const Bytes*>>& mods, Bytes& out) {
        Param disc;
        if (!param_read(discBytes, layouts, disc)) return false;
        std::vector<std::pair<std::size_t, Param>> theirs;
        for (const auto& [m, data] : mods) {
            if (*data == discBytes) continue;
            Param p;
            if (!param_read(*data, layouts, p) || p.type != disc.type || p.rowSize != disc.rowSize) return false;
            theirs.emplace_back(m, std::move(p));
        }
        if (theirs.empty()) {
            out = discBytes;
            return true;
        }
        const std::vector<Field>& fields = *disc.fields;
        const std::size_t nf = fields.size(), none = std::size_t(-1);

        // A row's key: its ID and which one of the rows with that ID it is.
        using Key = std::pair<std::uint32_t, std::uint32_t>;
        auto keys = [](const Param& p) {
            std::map<Key, std::size_t> k;
            std::map<std::uint32_t, std::uint32_t> seen;
            for (std::size_t i = 0; i < p.rows.size(); i++) k[{p.rows[i].id, seen[p.rows[i].id]++}] = i;
            return k;
        };
        const std::map<Key, std::size_t> discKeys = keys(disc);

        Param merged = disc;
        std::vector<std::size_t> owner(disc.rows.size() * (nf + 1), none);   // per row: each field's mod, then its name's
        std::vector<std::size_t> removedBy(disc.rows.size(), none);
        std::map<Key, std::pair<std::size_t, Row>> added;   // rows the disc doesn't have: the mod that gave each
        std::vector<Key> addedOrder;

        auto row_owner = [&](std::size_t i) {
            for (std::size_t f = 0; f <= nf; f++)
                if (owner[i * (nf + 1) + f] != none) return owner[i * (nf + 1) + f];
            return none;
        };

        for (const auto& [m, p] : theirs) {
            const std::map<Key, std::size_t> mine = keys(p);
            for (const auto& [key, at] : mine) {
                const Row& row = p.rows[at];
                const auto d = discKeys.find(key);
                if (d == discKeys.end()) {
                    const auto [it, isNew] = added.try_emplace(key, m, row);
                    if (isNew) {
                        addedOrder.push_back(key);
                        r.used[m]++;
                    } else if (it->second.second.data != row.data || it->second.second.name != row.name) {
                        clash(it->second.first, m, key.first, "the row");
                    }
                    continue;
                }
                const std::size_t i = d->second;
                const Row& base = disc.rows[i];
                Row& to = merged.rows[i];
                if (removedBy[i] != none) {
                    if (row.data != base.data || row.name != base.name) clash(removedBy[i], m, key.first, "the row");
                    continue;
                }
                for (std::size_t f = 0; f < nf; f++) {
                    const Field& fd = fields[f];
                    if (same(row.data, fd.at, base.data, fd.at, fd.size)) continue;
                    std::size_t& o = owner[i * (nf + 1) + f];
                    if (o == none) {
                        std::memcpy(&to.data[fd.at], &row.data[fd.at], fd.size);
                        o = m;
                        r.used[m]++;
                    } else if (!same(row.data, fd.at, to.data, fd.at, fd.size)) {
                        clash(o, m, key.first, fd.name);
                    }
                }
                // (A row's name is for editors: the game doesn't read it. The first mod's that changes it, and no
                // clash: mods made with other tools often name every row their own way.)
                if (row.name != base.name || row.named != base.named) {
                    std::size_t& o = owner[i * (nf + 1) + nf];
                    if (o == none) {
                        to.name = row.name;
                        to.named = row.named;
                        o = m;
                    }
                }
            }
            // The disc's rows this mod doesn't have: removed, unless a mod higher up changed them.
            for (const auto& [key, i] : discKeys) {
                if (mine.count(key) || removedBy[i] != none) continue;
                if (const std::size_t o = row_owner(i); o != none) {
                    clash(o, m, key.first, "the row");
                } else {
                    removedBy[i] = m;
                    r.used[m]++;
                }
            }
        }

        // The rows: the disc's in its order, less the removed ones; the added ones where their IDs sort, when the
        // disc's rows are sorted (the game may look a row up by halving), else after them.
        std::vector<Row> rows;
        for (std::size_t i = 0; i < merged.rows.size(); i++)
            if (removedBy[i] == none) rows.push_back(std::move(merged.rows[i]));
        if (!addedOrder.empty()) {
            const bool sorted = std::is_sorted(disc.rows.begin(), disc.rows.end(),
                                               [](const Row& a, const Row& b) { return a.id < b.id; });
            std::vector<Row> extra;
            for (const Key& k : addedOrder) extra.push_back(added[k].second);
            if (sorted) {
                std::stable_sort(extra.begin(), extra.end(), [](const Row& a, const Row& b) { return a.id < b.id; });
                std::vector<Row> both;
                std::size_t e = 0;
                for (Row& row : rows) {
                    while (e < extra.size() && extra[e].id < row.id) both.push_back(std::move(extra[e++]));
                    both.push_back(std::move(row));
                }
                while (e < extra.size()) both.push_back(std::move(extra[e++]));
                rows = std::move(both);
            } else {
                for (Row& row : extra) rows.push_back(std::move(row));
            }
        }
        merged.rows = std::move(rows);
        return param_write(merged, out);
    }

    // One entry or loose file: a PARAM merged by value, anything else taken whole.
    Bytes entry(const Bytes& disc, const std::vector<std::pair<std::size_t, const Bytes*>>& mods) {
        bool changed = false;
        for (const auto& [m, data] : mods) changed = changed || *data != disc;
        if (!changed) return disc;
        Bytes out;
        const std::vector<std::size_t> usedBefore = r.used;
        const std::size_t clashesBefore = r.clashes.size();
        if (param(disc, mods, out)) return out;
        r.used = usedBefore;   // (a PARAM in another layout: the counts and clashes of the try are dropped)
        r.clashes.resize(clashesBefore);
        return whole(disc, mods);
    }
};

}  // namespace

bool read_layouts(const Bytes& file, Layouts& out) {
    Bytes plain;
    const Bytes& b = is_dcx(file) && undcx(file, plain) ? plain : file;
    Bytes head;
    std::vector<BndFile> files;
    if (!bnd_read(b, head, files)) return paramdef_read(b, out);
    bool any = false;
    for (const BndFile& f : files) any = paramdef_read(f.data, out) || any;
    return any;
}

bool merge(const Bytes& discFile, const std::vector<Bytes>& modFiles, const Layouts& layouts, Result& r) {
    r = Result{};
    r.used.assign(modFiles.size(), 0);
    const bool dcx = is_dcx(discFile);
    Bytes disc;
    if (dcx ? !undcx(discFile, disc) : (disc = discFile, false)) {
        r.error = "the disc's file can't be unpacked";
        return false;
    }
    std::vector<Bytes> mods(modFiles.size());
    for (std::size_t m = 0; m < modFiles.size(); m++)
        if (is_dcx(modFiles[m]) ? !undcx(modFiles[m], mods[m]) : (mods[m] = modFiles[m], false)) {
            r.error = "mod " + std::to_string(m + 1) + "'s file can't be unpacked";
            return false;
        }

    Merger mg{layouts, r, ""};
    Bytes plain;
    Bytes head;
    std::vector<BndFile> discFiles;
    if (bnd_read(disc, head, discFiles)) {
        // A param archive: each entry on its own, found by its name (any case).
        std::vector<std::map<std::string, BndFile>> theirs(mods.size());
        for (std::size_t m = 0; m < mods.size(); m++) {
            Bytes h;
            std::vector<BndFile> files;
            if (!bnd_read(mods[m], h, files)) {
                r.error = "mod " + std::to_string(m + 1) + "'s file isn't an archive like the disc's";
                return false;
            }
            for (BndFile& f : files) {
                std::string key = lower(f.name);
                theirs[m].emplace(std::move(key), std::move(f));
            }
        }
        std::vector<BndFile> out;
        std::set<std::string> known;
        for (const BndFile& d : discFiles) {
            const std::string key = lower(d.name);
            known.insert(key);
            std::vector<std::pair<std::size_t, const Bytes*>> versions;
            for (std::size_t m = 0; m < mods.size(); m++)
                if (const auto it = theirs[m].find(key); it != theirs[m].end()) versions.emplace_back(m, &it->second.data);
            mg.file = base_name(d.name);
            BndFile f = d;
            f.data = mg.entry(d.data, versions);
            out.push_back(std::move(f));
        }
        // Entries the disc's archive doesn't have: the first mod's that has one gives it.
        for (std::size_t m = 0; m < mods.size(); m++)
            for (const auto& [key, f] : theirs[m]) {
                if (known.count(key)) continue;
                known.insert(key);
                out.push_back(f);
                r.used[m]++;
                for (std::size_t later = m + 1; later < mods.size(); later++)
                    if (const auto it = theirs[later].find(key); it != theirs[later].end() && it->second.data != f.data)
                        r.clashes.push_back({m, later, base_name(f.name), 0, "the whole file"});
            }
        plain = bnd_write(head, out);
    } else {
        Param probe;
        if (!param_read(disc, layouts, probe)) {
            r.error = "the disc's file isn't a param file this knows";
            return false;
        }
        std::vector<std::pair<std::size_t, const Bytes*>> versions;
        for (std::size_t m = 0; m < mods.size(); m++) versions.emplace_back(m, &mods[m]);
        plain = mg.entry(disc, versions);
    }
    if (dcx ? !dflt(plain, r.out) : (r.out = std::move(plain), false)) {
        r.error = "the merged file can't be packed";
        return false;
    }
    return true;
}

namespace {

fs::path disc_usrdir() {
    const char* root = std::getenv("PS3_VFS_ROOT");
    if (!root || !*root) return {};
    std::error_code ec;
    for (const fs::path& p : {from_utf8(root) / "PS3_GAME" / "USRDIR", from_utf8(root) / "USRDIR"})
        if (fs::is_directory(p, ec)) return p;
    return {};
}

// Removes the folder's files that `keep` doesn't name (below the folder, '/', lowercase), and the folders left empty.
void prune(const fs::path& dir, const std::set<std::string>& keep) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    std::vector<fs::path> gone;
    for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec))
        if (it->is_regular_file(ec) && !keep.count(lower(utf8(fs::relative(it->path(), dir, ec)))))
            gone.push_back(it->path());
    for (const fs::path& p : gone) fs::remove(p, ec);
    for (int pass = 0; pass < 8; pass++) {
        std::vector<fs::path> empty;
        for (auto it = fs::recursive_directory_iterator(dir, ec); !ec && it != fs::recursive_directory_iterator();
             it.increment(ec))
            if (it->is_directory(ec) && fs::is_empty(it->path(), ec)) empty.push_back(it->path());
        if (empty.empty()) break;
        for (const fs::path& p : empty) fs::remove(p, ec);
    }
}

std::string join_names(const std::vector<std::string>& names) {
    std::string s;
    for (std::size_t i = 0; i < names.size(); i++) s += (i ? ", " : "") + names[i];
    return s;
}

}  // namespace

fs::path folder() {
    if (const char* given = std::getenv("DES_MODS_MERGE_DIR"); given && *given) return from_utf8(given);
    const fs::path data = report::data_dir();
    return data.empty() ? fs::path() : data / "mod_merged";
}

void run() {
    const auto& inUse = mods::in_use();
    const fs::path dir = folder();
    if (dir.empty()) return;
    const fs::path files = dir / "files", clashFile = dir / "clashes.txt";
    std::error_code ec;
    if (inUse.size() < 2) {
        prune(files, {});
        fs::remove(clashFile, ec);
        return;
    }
    if (const char* v = std::getenv("DES_MODS_MERGE"); v && std::strcmp(v, "0") == 0) {
        std::fprintf(stderr, "[mods] params: not merged (DES_MODS_MERGE=0), the first mod's file is used whole\n");
        prune(files, {});
        fs::remove(clashFile, ec);
        return;
    }
    const fs::path usr = disc_usrdir();
    if (usr.empty()) return;
    const auto started = std::chrono::steady_clock::now();

    // The param files each mod has (by their path below USRDIR, lowercase), in the mods' order.
    struct Have {
        std::size_t mod;
        fs::path path;
        std::string rel;
    };
    std::map<std::string, std::vector<Have>> owners;
    for (std::size_t m = 0; m < inUse.size(); m++) {
        const mods::Mod& mod = inUse[m];
        if (mod.root.empty()) continue;
        for (auto it = fs::recursive_directory_iterator(mod.root, ec); !ec && it != fs::recursive_directory_iterator();
             it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const std::string rel = utf8(fs::relative(it->path(), mod.root, ec));
            if (!mods::merged_file(rel)) continue;
            owners[lower(rel)].push_back({m, it->path(), rel});
        }
    }

    Layouts layouts;
    bool layoutsRead = false;
    std::set<std::string> written;
    std::map<std::pair<std::string, std::string>, std::size_t> pairs;   // (lost, kept) -> values
    std::size_t merged = 0;
    for (const auto& [low, have] : owners) {
        if (have.size() < 2) continue;
        const fs::path discFile = usr / from_utf8(have[0].rel);
        Bytes disc;
        if (!read_file(discFile, disc)) continue;
        if (!layoutsRead) {
            layoutsRead = true;
            Bytes defs;
            for (const char* name : {"paramdef/paramdef.paramdefbnd.dcx", "paramdef/paramdef.paramdefbnd"})
                if (read_file(usr / name, defs) && read_layouts(defs, layouts)) break;
            if (layouts.empty())
                std::fprintf(stderr, "[mods] params: the disc's param layouts (paramdef) can't be read: files that "
                                     "hold params are taken whole\n");
        }
        std::vector<Bytes> theirs(have.size());
        std::vector<std::string> names;
        bool readAll = true;
        for (std::size_t k = 0; k < have.size(); k++) {
            readAll = read_file(have[k].path, theirs[k]) && readAll;
            names.push_back(inUse[have[k].mod].name);
        }
        Result r;
        if (!readAll || !merge(disc, theirs, layouts, r)) {
            std::fprintf(stderr, "[mods] %s: not merged (%s): %s's is used whole\n", have[0].rel.c_str(),
                         readAll ? r.error.c_str() : "a mod's file can't be read", names[0].c_str());
            continue;
        }
        if (!write_file(files / from_utf8(have[0].rel), r.out)) {
            std::fprintf(stderr, "[mods] %s: the merged file can't be written in %s: %s's is used whole\n",
                         have[0].rel.c_str(), utf8(files).c_str(), names[0].c_str());
            continue;
        }
        written.insert(low);
        merged++;
        std::string counts;
        for (std::size_t k = 0; k < have.size(); k++)
            counts += (k ? ", " : "") + names[k] + " " + std::to_string(r.used[k]);
        std::fprintf(stderr, "[mods] %s: merged from %s (changes used: %s)%s\n", have[0].rel.c_str(),
                     join_names(names).c_str(), counts.c_str(),
                     r.clashes.empty() ? "" : (", " + std::to_string(r.clashes.size()) +
                                               " values that two change: the higher one's kept").c_str());
        const std::size_t shown = 12;
        for (std::size_t c = 0; c < r.clashes.size() && c < shown; c++) {
            const Clash& x = r.clashes[c];
            std::fprintf(stderr, "[mods]   %s%s%s: %s's kept, %s's left out\n", x.file.c_str(),
                         x.file.empty() ? "" : " ",
                         (x.what == "the whole file" ? std::string("(whole)")
                                                     : "row " + std::to_string(x.row) + " " + x.what).c_str(),
                         names[x.kept].c_str(), names[x.lost].c_str());
        }
        if (r.clashes.size() > shown)
            std::fprintf(stderr, "[mods]   ... and %zu more\n", r.clashes.size() - shown);
        for (const Clash& x : r.clashes) pairs[{names[x.lost], names[x.kept]}]++;
    }
    prune(files, written);

    std::string s;
    for (const auto& [pair, n] : pairs) s += pair.first + "\t" + pair.second + "\t" + std::to_string(n) + "\n";
    if (s.empty()) fs::remove(clashFile, ec);
    else write_file(clashFile, Bytes(s.begin(), s.end()));

    if (!merged) return;
    const char* given = std::getenv("PS3_VFS_MODS");
    const std::string list = utf8(files) + (given && *given ? std::string("|") + given : std::string());
    ps3_setenv("PS3_VFS_MODS", list.c_str());
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    std::fprintf(stderr, "[mods] params: %zu file%s merged (%.2f s), read from %s first\n", merged,
                 merged == 1 ? "" : "s", secs, utf8(files).c_str());
}

std::vector<Pair> last_clashes() {
    std::vector<Pair> out;
    const fs::path dir = folder();
    if (dir.empty()) return out;
    std::ifstream f(dir / "clashes.txt", std::ios::binary);
    std::string line;
    while (std::getline(f, line)) {
        const std::size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
        if (b == std::string::npos) continue;
        out.push_back({line.substr(0, a), line.substr(a + 1, b - a - 1),
                       std::size_t(std::strtoull(line.c_str() + b + 1, nullptr, 10))});
    }
    return out;
}

}  // namespace ui::mods_merge

// des_ui.h: for des_vram.cpp, after the mods in use are known and before the game opens a file.
extern "C" void des_ui_mods_merge(void) {
    if (const char* v = std::getenv("DES_UI"); v && !std::strcmp(v, "0")) return;
    ui::mods_merge::run();
}
