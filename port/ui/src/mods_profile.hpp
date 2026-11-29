#pragma once
// Written for Demon's Souls. A mod profile in me3's format (docs/143 section 2c, docs/184 stage 8): the TOML file
// that me3, the mod loader of the later PC games of this series, launches with, and that mod managers write. For
// Soulbrandt, the mods folder's soulbrandt.me3 (or DES_MODS_PROFILE) says which mods are on and in which order, in
// place of load_order.txt:
//
//   profileVersion = "v1"
//   [[supports]]
//   game = "demonssouls"
//   [[packages]]
//   id = "armour"
//   path = 'Armour'      # relative to the profile's folder, or absolute
//   [[packages]]
//   path = 'D:/Mods/Textures'
//   load_after = [{ id = "armour", optional = true }]
//   [[natives]]
//   path = 'natives/plugin.dll'
//
// As in me3: packages load in the file's order, load_after and load_before move them, and where two have the same
// file, the one that loads later gives it (me3 maps each file to the last package that has it). Soulbrandt's own
// order is the other way round (the first mod gives a file), so the packages come out reversed: the last to load
// first. `enabled = false` turns a package off. Natives are listed but not loaded (Soulbrandt has no plugins yet).
// Keys me3 has for its own games (savefile, start_online, debug_properties, ...) are noted and not used.
//
// Read with a small TOML reader: comments, bare and quoted keys, basic and literal strings, booleans, integers,
// arrays (over several lines too), inline tables, [table] and [[array of tables]] headers. Not: multi-line strings,
// dotted keys, dates. Header-only, so every target that builds mods.cpp has it.
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace ui::mods_profile {

inline constexpr const char* kFile = "soulbrandt.me3";

struct Package {
    std::string id;
    std::filesystem::path path;
    bool enabled = true;
};
struct Native {
    std::filesystem::path path;
    bool enabled = true;
};
struct Profile {
    std::filesystem::path file;
    std::vector<Package> packages;   // the first one gives a file the others also have (me3's last to load)
    std::vector<Native> natives;
    std::vector<std::string> notes;  // what the profile has that isn't used here, for the log
    std::string problem;             // why it can't be used ("" when it can)
};

namespace detail {

struct Value {
    enum Kind { None, String, Bool, Int, Array, Table } kind = None;
    std::string s;
    bool b = false;
    long long i = 0;
    std::vector<Value> items;   // an array's
    std::vector<Value> keys;    // a table's, each with its name
    std::string name;           // (a table's key: its name)
    const Value* get(const std::string& k) const {
        for (const Value& v : keys)
            if (v.name == k) return &v;
        return nullptr;
    }
    void add(const std::string& k, Value v) {
        v.name = k;
        keys.push_back(std::move(v));
    }
};

class Reader {
public:
    explicit Reader(const std::string& text) : t_(text) {}

    // The document: a table of the top-level keys, [table]s and [[array of tables]].
    bool document(Value& root, std::string& why) {
        root = Value{};
        root.kind = Value::Table;
        Value* table = &root;
        while (skip_space(true), at_ < t_.size()) {
            if (t_[at_] == '[') {
                const bool many = at_ + 1 < t_.size() && t_[at_ + 1] == '[';
                at_ += many ? 2 : 1;
                std::string name;
                if (!key(name)) return fail(why, "a table's name");
                skip_space(false);
                if (t_.compare(at_, many ? 2 : 1, many ? "]]" : "]") != 0) return fail(why, "a ']'");
                at_ += many ? 2 : 1;
                Value* slot = const_cast<Value*>(root.get(name));
                if (!slot) {
                    root.add(name, Value{});
                    slot = &root.keys.back();
                    slot->kind = many ? Value::Array : Value::Table;
                }
                if (many) {
                    if (slot->kind != Value::Array) return fail(why, "[[" + name + "]] after [" + name + "]");
                    Value v;
                    v.kind = Value::Table;
                    slot->items.push_back(std::move(v));
                    table = &slot->items.back();
                } else {
                    table = slot;
                }
                if (!line_end()) return fail(why, "the end of the line");
                continue;
            }
            std::string k;
            if (!key(k)) return fail(why, "a key");
            skip_space(false);
            if (at_ >= t_.size() || t_[at_] != '=') return fail(why, "'=' after " + k);
            ++at_;
            Value v;
            if (!value(v, why)) return false;
            table->add(k, std::move(v));
            if (!line_end()) return fail(why, "the end of the line");
        }
        return true;
    }

private:
    const std::string& t_;
    std::size_t at_ = 0;

    bool fail(std::string& why, const std::string& wanted) {
        std::size_t line = 1;
        for (std::size_t i = 0; i < at_ && i < t_.size(); ++i) line += t_[i] == '\n';
        why = "line " + std::to_string(line) + ": " + wanted + " was expected";
        return false;
    }
    // Spaces, and with `lines` new lines and comments too.
    void skip_space(bool lines) {
        while (at_ < t_.size()) {
            const char c = t_[at_];
            if (c == ' ' || c == '\t' || (lines && (c == '\n' || c == '\r'))) {
                ++at_;
            } else if (c == '#' && lines) {
                while (at_ < t_.size() && t_[at_] != '\n') ++at_;
            } else {
                break;
            }
        }
    }
    bool line_end() {
        skip_space(false);
        if (at_ < t_.size() && t_[at_] == '#')
            while (at_ < t_.size() && t_[at_] != '\n') ++at_;
        if (at_ < t_.size() && t_[at_] == '\r') ++at_;
        if (at_ >= t_.size()) return true;
        if (t_[at_] != '\n') return false;
        ++at_;
        return true;
    }
    bool key(std::string& out) {
        skip_space(false);
        if (at_ < t_.size() && (t_[at_] == '"' || t_[at_] == '\'')) {
            Value v;
            std::string why;
            if (!string(v, why)) return false;
            out = v.s;
            return true;
        }
        const std::size_t from = at_;
        while (at_ < t_.size() && (std::isalnum(static_cast<unsigned char>(t_[at_])) || t_[at_] == '_' ||
                                   t_[at_] == '-'))
            ++at_;
        out = t_.substr(from, at_ - from);
        return !out.empty();
    }
    static void utf8(std::string& out, unsigned long cp) {
        if (cp < 0x80) {
            out.push_back(char(cp));
        } else if (cp < 0x800) {
            out.push_back(char(0xC0 | (cp >> 6)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(char(0xE0 | (cp >> 12)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(char(0xF0 | (cp >> 18)));
            out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(char(0x80 | (cp & 0x3F)));
        }
    }
    bool string(Value& v, std::string& why) {
        const char q = t_[at_];
        if (t_.compare(at_, 3, std::string(3, q)) == 0) return fail(why, "a one-line string (not \"\"\" or ''')");
        ++at_;
        v.kind = Value::String;
        while (at_ < t_.size() && t_[at_] != q && t_[at_] != '\n') {
            char c = t_[at_++];
            if (c == '\\' && q == '"' && at_ < t_.size()) {
                c = t_[at_++];
                switch (c) {
                case 'n': v.s.push_back('\n'); continue;
                case 't': v.s.push_back('\t'); continue;
                case 'r': v.s.push_back('\r'); continue;
                case 'b': v.s.push_back('\b'); continue;
                case 'f': v.s.push_back('\f'); continue;
                case '"': case '\\': v.s.push_back(c); continue;
                case 'u': case 'U': {
                    const std::size_t n = c == 'u' ? 4 : 8;
                    if (at_ + n > t_.size()) return fail(why, "a \\u escape");
                    utf8(v.s, std::strtoul(t_.substr(at_, n).c_str(), nullptr, 16));
                    at_ += n;
                    continue;
                }
                default: return fail(why, "a known escape after '\\'");
                }
            }
            v.s.push_back(c);
        }
        if (at_ >= t_.size() || t_[at_] != q) return fail(why, "the string's closing quote");
        ++at_;
        return true;
    }
    bool value(Value& v, std::string& why) {
        skip_space(false);
        if (at_ >= t_.size()) return fail(why, "a value");
        const char c = t_[at_];
        if (c == '"' || c == '\'') return string(v, why);
        if (c == '[') {
            ++at_;
            v.kind = Value::Array;
            for (;;) {
                skip_space(true);
                if (at_ < t_.size() && t_[at_] == ']') {
                    ++at_;
                    return true;
                }
                Value item;
                if (!value(item, why)) return false;
                v.items.push_back(std::move(item));
                skip_space(true);
                if (at_ < t_.size() && t_[at_] == ',') {
                    ++at_;
                    continue;
                }
                if (at_ < t_.size() && t_[at_] == ']') {
                    ++at_;
                    return true;
                }
                return fail(why, "',' or ']' in an array");
            }
        }
        if (c == '{') {
            ++at_;
            v.kind = Value::Table;
            skip_space(false);
            if (at_ < t_.size() && t_[at_] == '}') {
                ++at_;
                return true;
            }
            for (;;) {
                std::string k;
                if (!key(k)) return fail(why, "a key in an inline table");
                skip_space(false);
                if (at_ >= t_.size() || t_[at_] != '=') return fail(why, "'=' in an inline table");
                ++at_;
                Value item;
                if (!value(item, why)) return false;
                v.add(k, std::move(item));
                skip_space(false);
                if (at_ < t_.size() && t_[at_] == ',') {
                    ++at_;
                    continue;
                }
                if (at_ < t_.size() && t_[at_] == '}') {
                    ++at_;
                    return true;
                }
                return fail(why, "',' or '}' in an inline table");
            }
        }
        if (t_.compare(at_, 4, "true") == 0) {
            at_ += 4;
            v.kind = Value::Bool;
            v.b = true;
            return true;
        }
        if (t_.compare(at_, 5, "false") == 0) {
            at_ += 5;
            v.kind = Value::Bool;
            return true;
        }
        const std::size_t from = at_;
        if (at_ < t_.size() && (t_[at_] == '+' || t_[at_] == '-')) ++at_;
        while (at_ < t_.size() && (std::isdigit(static_cast<unsigned char>(t_[at_])) || t_[at_] == '_')) ++at_;
        if (at_ == from) return fail(why, "a value");
        std::string digits;
        for (std::size_t i = from; i < at_; ++i)
            if (t_[i] != '_') digits.push_back(t_[i]);
        v.kind = Value::Int;
        v.i = std::strtoll(digits.c_str(), nullptr, 10);
        return true;
    }
};

inline std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

inline std::filesystem::path from_utf8(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

// A load_after or load_before list: me3's { id = "x", optional = true } tables, or plain names.
inline std::vector<std::pair<std::string, bool>> ids(const Value* v) {
    std::vector<std::pair<std::string, bool>> out;
    if (!v || v->kind != Value::Array) return out;
    for (const Value& item : v->items) {
        if (item.kind == Value::String) {
            out.push_back({item.s, false});
        } else if (item.kind == Value::Table) {
            const Value* id = item.get("id");
            const Value* opt = item.get("optional");
            if (id && id->kind == Value::String) out.push_back({id->s, opt && opt->kind == Value::Bool && opt->b});
        }
    }
    return out;
}

}  // namespace detail

// The profile's text, read: `base` is the folder its relative paths start from (the profile's own).
inline Profile parse(const std::string& text, const std::filesystem::path& base) {
    using detail::Value;
    Profile p;
    Value root;
    std::string why;
    if (!detail::Reader(text).document(root, why)) {
        p.problem = "it can't be read (" + why + ")";
        return p;
    }
    const Value* version = root.get("profileVersion");
    if (!version || version->kind != Value::String || version->s != "v1") {
        p.problem = "its profileVersion isn't \"v1\"";
        return p;
    }
    // [[supports]]: none, or Demon's Souls among them.
    if (const Value* sup = root.get("supports"); sup && sup->kind == Value::Array && !sup->items.empty()) {
        std::string games;
        bool ours = false;
        for (const Value& s : sup->items) {
            const Value* g = s.get("game");
            if (!g || g->kind != Value::String) continue;
            const std::string name = detail::lower(g->s);
            ours = ours || name == "demonssouls" || name == "des" || name == "demons-souls" || name == "demonsouls";
            games += (games.empty() ? "" : ", ") + g->s;
        }
        if (!ours) {
            p.problem = "it is for other games (" + games + ")";
            return p;
        }
    }
    for (const Value& v : root.keys)
        if (v.name != "profileVersion" && v.name != "supports" && v.name != "packages" && v.name != "natives")
            p.notes.push_back(v.name + " (a key for me3's games)");

    // [[packages]], in me3's load order: the file's, moved by load_after and load_before.
    struct Item {
        Package pkg;
        std::vector<std::pair<std::string, bool>> after, before;
    };
    std::vector<Item> items;
    if (const Value* pk = root.get("packages"); pk && pk->kind == Value::Array) {
        for (const Value& t : pk->items) {
            const Value* path = t.get("path");
            if (!path) path = t.get("source");   // (me3's older name)
            if (!path || path->kind != Value::String || path->s.empty()) {
                p.problem = "a package has no path";
                return p;
            }
            Item it;
            const std::filesystem::path given = detail::from_utf8(path->s);
            it.pkg.path = given.is_absolute() ? given : base / given;
            if (const Value* id = t.get("id"); id && id->kind == Value::String) it.pkg.id = id->s;
            if (it.pkg.id.empty()) it.pkg.id = path->s;   // (me3 names an unnamed package by its path)
            if (const Value* en = t.get("enabled"); en && en->kind == Value::Bool) it.pkg.enabled = en->b;
            it.after = detail::ids(t.get("load_after"));
            it.before = detail::ids(t.get("load_before"));
            items.push_back(std::move(it));
        }
    }
    const std::size_t n = items.size();
    std::vector<std::vector<std::size_t>> next(n);   // i -> the packages that load after i
    std::vector<std::size_t> waits(n, 0);
    auto find = [&](const std::string& id) {
        for (std::size_t i = 0; i < n; ++i)
            if (items[i].pkg.id == id) return i;
        return n;
    };
    for (std::size_t i = 0; i < n; ++i) {
        for (const auto& [id, optional] : items[i].after) {
            const std::size_t j = find(id);
            if (j == n) {
                if (optional) continue;
                p.problem = "package " + items[i].pkg.id + " loads after " + id + ", which it doesn't list";
                return p;
            }
            next[j].push_back(i);
            ++waits[i];
        }
        for (const auto& [id, optional] : items[i].before) {
            const std::size_t j = find(id);
            if (j == n) {
                if (optional) continue;
                p.problem = "package " + items[i].pkg.id + " loads before " + id + ", which it doesn't list";
                return p;
            }
            next[i].push_back(j);
            ++waits[j];
        }
    }
    std::vector<std::size_t> order;
    std::vector<bool> done(n, false);
    while (order.size() < n) {
        std::size_t pick = n;
        for (std::size_t i = 0; i < n && pick == n; ++i)
            if (!done[i] && waits[i] == 0) pick = i;   // (the first in the file that can load now)
        if (pick == n) {
            p.problem = "its load_after and load_before go round in a circle";
            return p;
        }
        done[pick] = true;
        order.push_back(pick);
        for (const std::size_t j : next[pick]) --waits[j];
    }
    // Soulbrandt's order: the last to load first, since it gives the files the others also have.
    for (auto it = order.rbegin(); it != order.rend(); ++it) p.packages.push_back(items[*it].pkg);

    if (const Value* nv = root.get("natives"); nv && nv->kind == Value::Array)
        for (const Value& t : nv->items) {
            const Value* path = t.get("path");
            if (!path || path->kind != Value::String) continue;
            Native x;
            const std::filesystem::path given = detail::from_utf8(path->s);
            x.path = given.is_absolute() ? given : base / given;
            if (const Value* en = t.get("enabled"); en && en->kind == Value::Bool) x.enabled = en->b;
            p.natives.push_back(std::move(x));
        }
    return p;
}

// The profile in use for a mods folder: DES_MODS_PROFILE, else the folder's soulbrandt.me3; empty when there is none.
inline std::filesystem::path file_for(const std::filesystem::path& modsFolder) {
    std::error_code ec;
    if (const char* given = std::getenv("DES_MODS_PROFILE"); given && *given) {
        const std::filesystem::path p = detail::from_utf8(given);
        return std::filesystem::is_regular_file(p, ec) ? p : std::filesystem::path();
    }
    if (modsFolder.empty()) return {};
    const std::filesystem::path p = modsFolder / kFile;
    return std::filesystem::is_regular_file(p, ec) ? p : std::filesystem::path();
}

inline Profile read(const std::filesystem::path& file) {
    std::ifstream f(file, std::ios::binary);
    Profile p;
    if (!f) {
        p.file = file;
        p.problem = "it can't be opened";
        return p;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    std::string text = ss.str();
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);   // (a byte order mark)
    p = parse(text, file.parent_path());
    p.file = file;
    return p;
}

}  // namespace ui::mods_profile
