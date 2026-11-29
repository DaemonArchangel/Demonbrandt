// mods.cpp on its own (docs/143): which of a mod's files change how the game plays, where in a mod folder the game's
// files are (laid out flat, in a wrapper folder, or in PS3_GAME\USRDIR), what makes a mod unusable, the order and the
// files two mods share, and the PS3_VFS_MODS that apply() sets from the mods that are on.
//
// Each case runs in made-up folders under the system's temporary folder, removed at the end. Prints one line a case
// and "mods_check: N passed, M failed"; exit 1 on a failure. The same on every platform (CI runs it on Windows and
// Linux, host.yml). Built on demand: cmake --build <build> --target mods_check.
#include "mods.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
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
using namespace ui::mods;

// boot_main.cpp's, for mods.cpp: the process's environment here.
extern "C" void ps3_setenv(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value ? value : "");
#else
    if (value && *value) setenv(name, value, 1);
    else unsetenv(name);
#endif
}

namespace {

int g_passed = 0, g_failed = 0;
fs::path g_root;

void write(const fs::path& file, const std::string& text = "x") {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

std::string env(const char* name) {
    const char* v = std::getenv(name);
    return v ? v : "";
}

// A case: its own folder under the root, made empty first, and no mods in the environment.
void run(const char* name, const std::function<std::string(const fs::path&)>& body) {
    std::error_code ec;
    const fs::path dir = g_root / name;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    ps3_setenv("PS3_VFS_MODS", "");
    ps3_setenv("DES_MODS_DIR", "");
    ps3_setenv("PS3_VFS_ROOT", "");
    std::string problem;
    try {
        problem = body(dir);
    } catch (const std::exception& e) {
        problem = std::string("threw: ") + e.what();
    }
    if (problem.empty()) {
        ++g_passed;
        std::printf("ok    %s\n", name);
    } else {
        ++g_failed;
        std::printf("FAIL  %s: %s\n", name, problem.c_str());
    }
}

std::string expect(bool ok, const std::string& what) {
    return ok ? std::string() : what;
}

std::string all(std::initializer_list<std::string> problems) {
    for (const std::string& p : problems)
        if (!p.empty()) return p;
    return {};
}

}  // namespace

int main() {
    std::error_code ec;
    g_root = fs::temp_directory_path(ec) / ("mods_check-" + std::to_string(getpid()));
    fs::remove_all(g_root, ec);
    fs::create_directories(g_root, ec);

    // ---- Look or gameplay, a file at a time ----
    run("kinds", [](const fs::path&) {
        struct Case {
            const char* rel;
            bool gameplay;
        };
        const Case cases[] = {
            {"menu/menu.tpf.dcx", false},
            {"chr/c2400/c2400.tpf", false},          // a texture, even among the characters
            {"other/systex_tex.tpf.dcx", false},
            {"parts/pc_a_1000.partsbnd.dcx", false},
            {"msg/naenglish/menu.msgbnd.dcx", false},
            {"font/naenglish/font.ccm", false},
            {"sfx/frpg_sfxbnd_m01.ffxbnd.dcx", false},
            {"sound/frpg_main.fsb", false},
            {"param/drawparam/m01_drawparam.parambnd.dcx", false},
            {"PARAM/DrawParam/M01.parambnd", false},   // any case
            {"map/m01_00_00_00/m0100b0a01.flver.dcx", false},
            {"map/mapstudio/m01_00_00_00.msb", true},
            {"map/m01_00_00_00/h0100b0a01.hkxbhd", true},
            {"param/gameparam/gameparamna.parambnd.dcx", true},
            {"chr/c0000.anibnd.dcx", true},
            {"script/talk/m01_00_00_00.talkesdbnd", true},
            {"obj/o0100.objbnd", true},
            {"loose.bin", true},                       // beside the game's folders: not known
            {"dds/x.dds", false},
        };
        for (const Case& c : cases)
            if (gameplay_file(c.rel) != c.gameplay)
                return std::string(c.rel) + (c.gameplay ? " should be gameplay" : " should be look only");
        return std::string();
    });

    // ---- Where the game's files are ----
    run("flat", [](const fs::path& t) {
        write(t / "A" / "menu" / "menu.tpf.dcx");
        write(t / "A" / "msg" / "naenglish" / "menu.msgbnd.dcx");
        write(t / "A" / "readme.txt");    // the mod's notes: not its files
        write(t / "A" / "preview.jpg");
        write(t / "A" / "desktop.ini");
        const Mod m = read(t / "A");
        return all({expect(m.usable(), "problem: " + m.problem), expect(m.root == t / "A", "root " + utf8(m.root)),
            expect(m.files == 2, "files " + std::to_string(m.files)), expect(m.kind == Kind::Look, "not look only"),
            expect(m.areas == std::vector<std::string>{"menu", "msg"}, "areas " + join(m.areas, ","))});
    });
    run("wrapper", [](const fs::path& t) {
        write(t / "A" / "Some Mod v1.2" / "parts" / "x.partsbnd.dcx");
        write(t / "A" / "Some Mod v1.2" / "map" / "m01_00_00_00" / "m.flver");
        write(t / "A" / "Install.txt");
        const Mod m = read(t / "A");
        return all({expect(m.usable(), "problem: " + m.problem),
            expect(m.root == t / "A" / "Some Mod v1.2", "root " + utf8(m.root)),
            expect(m.files == 2, "files " + std::to_string(m.files)), expect(m.kind == Kind::Look, "not look only")});
    });
    run("usrdir", [](const fs::path& t) {
        write(t / "A" / "PS3_GAME" / "USRDIR" / "param" / "gameparam" / "gameparamna.parambnd.dcx");
        write(t / "A" / "PS3_GAME" / "USRDIR" / "menu" / "m.tpf");
        const Mod m = read(t / "A");
        return all({expect(m.usable(), "problem: " + m.problem),
            expect(m.root == t / "A" / "PS3_GAME" / "USRDIR", "root " + utf8(m.root)),
            expect(m.kind == Kind::Gameplay, "not gameplay"),
            expect(m.gameplay == std::vector<std::string>{"param/gameparam/gameparamna.parambnd.dcx"},
                "gameplay files " + join(m.gameplay, ","))});
    });
    run("usrdir_any_case", [](const fs::path& t) {
        write(t / "A" / "BLUS30443" / "usrdir" / "sfx" / "x.ffxbnd");
        const Mod m = read(t / "A");
        return all({expect(m.usable(), "problem: " + m.problem),
            expect(m.root == t / "A" / "BLUS30443" / "usrdir", "root " + utf8(m.root))});
    });
    run("deep_with_backup", [](const fs::path& t) {   // (a version's folder, and the game's files to undo it)
        write(t / "A" / "Other Mod 1.0" / "Modded" / "PS3_GAME" / "USRDIR" / "font" / "eu" / "f.tpf.dcx");
        write(t / "A" / "Other Mod 1.0" / "Original" / "PS3_GAME" / "USRDIR" / "font" / "eu" / "f.tpf.dcx");
        write(t / "A" / "Other Mod 1.0" / "Backup files" / "menu" / "m.tpf");
        const Mod m = read(t / "A");
        return all({expect(m.usable(), "problem: " + m.problem),
            expect(m.root == t / "A" / "Other Mod 1.0" / "Modded" / "PS3_GAME" / "USRDIR", "root " + utf8(m.root)),
            expect(m.files == 1, "files " + std::to_string(m.files))});
    });
    // A look mod that keeps the game's own file in a folder of its own, inside the folder with the game's folders (as
    // a published face texture mod does): the game never opens that copy, so it is not a gameplay mod.
    run("copy_inside_root", [](const fs::path& t) {
        write(t / "A" / "Face Mod" / "facegen" / "facegen.fgbnd");
        write(t / "A" / "Face Mod" / "backup" / "facegen" / "facegen.fgbnd");
        write(t / "B" / "Face Mod" / "facegen" / "facegen.fgbnd");
        write(t / "B" / "Face Mod" / "backup" / "facegen" / "facegen.fgbnd");
        const Mod m = read(t / "A");
        Mod b = read(t / "B");
        b.enabled = true;
        Mod a2 = m;
        a2.enabled = true;
        const std::string note = unused_note(m);
        return all({expect(m.usable(), "problem: " + m.problem),
            expect(m.root == t / "A" / "Face Mod", "root " + utf8(m.root)),
            expect(m.kind == Kind::Look, "gameplay: " + join(m.gameplay, ",")),
            expect(m.files == 1 && m.unusedFiles == 1, "files " + std::to_string(m.files) + ", unused " +
                std::to_string(m.unusedFiles)),
            expect(m.unused == std::vector<std::string>{"backup/facegen/facegen.fgbnd"}, "unused " + join(m.unused, ",")),
            expect(m.areas == std::vector<std::string>{"facegen"}, "areas " + join(m.areas, ",")),
            expect(note.find("backup/facegen/facegen.fgbnd") != std::string::npos &&
                       note.find("one of its files") != std::string::npos,
                "note: " + note),
            expect(unused_note(Mod{}).empty(), "a note with nothing unused"),
            // (both have the copy: not a file they share, as the game never opens it)
            expect(conflicts({a2, b}) == std::vector<std::string>{"facegen/facegen.fgbnd: A, B"},
                "conflicts " + join(conflicts({a2, b}), " / "))});
    });
    run("unicode_name", [](const fs::path& t) {
        const fs::path dir = t / from_utf8("Texturas \xc3\xa9picas \xe6\x97\xa5\xe6\x9c\xac");
        write(dir / "menu" / "m.tpf");
        const Mod m = read(dir);
        return all({expect(m.usable(), "problem: " + m.problem),
            expect(m.name == "Texturas \xc3\xa9picas \xe6\x97\xa5\xe6\x9c\xac", "name " + m.name),
            expect(m.files == 1, "files " + std::to_string(m.files))});
    });

    // ---- Mods that can't be used ----
    run("eboot", [](const fs::path& t) {
        write(t / "A" / "EBOOT.BIN");
        write(t / "A" / "menu" / "m.tpf");
        const Mod m = read(t / "A");
        return expect(m.why == Problem::Program && m.problem.find("EBOOT.BIN") != std::string::npos,
            "no EBOOT.BIN problem: " + m.problem);
    });
    run("two_copies", [](const fs::path& t) {
        write(t / "A" / "v1" / "menu" / "m.tpf");
        write(t / "A" / "v2" / "menu" / "m.tpf");
        const Mod m = read(t / "A");
        return all({expect(m.why == Problem::TwoCopies && m.problem.find("v1") != std::string::npos &&
                            m.problem.find("v2") != std::string::npos,
                        "the copies not named: " + m.problem),
            expect(m.root.empty(), "a root: " + utf8(m.root))});
    });
    run("no_game_files", [](const fs::path& t) {
        write(t / "A" / "textures" / "x.dds");
        const Mod m = read(t / "A");
        return all({expect(m.why == Problem::NoGameFiles && m.loose, "problem: " + m.problem),
            expect(m.root.empty(), "a root: " + utf8(m.root))});
    });
    run("empty_folders", [](const fs::path& t) {
        fs::create_directories(t / "A" / "menu");
        const Mod m = read(t / "A");
        return expect(m.why == Problem::Empty, "problem: " + m.problem);
    });
    run("locked", [](const fs::path& t) {   // (an NPD container, as the game's .sdat files are; a plain one is fine)
        write(t / "A" / "script" / "m01.luabnd.dcx.sdat", std::string("NPD\0\0\0\0\3", 8));
        write(t / "B" / "script" / "m01.luabnd.dcx.sdat", std::string("DCX\0\0\1\0\0", 8));
        // C and D: a whole NPD header (the plaintext's size, 5, big-endian at 0x88) and a plain copy beside it, of
        // that size (C: the runtime gives the game the copy) or another (D: still locked).
        std::string npd(0x90, '\0');
        npd[0] = 'N', npd[1] = 'P', npd[2] = 'D', npd[0x8F] = 5;
        write(t / "C" / "script" / "m01.luabnd.dcx.sdat", npd);
        write(t / "C" / "script" / "m01.luabnd.dcx", std::string("DCX\0a", 5));
        write(t / "D" / "script" / "m01.luabnd.dcx.sdat", npd);
        write(t / "D" / "script" / "m01.luabnd.dcx", std::string("DCX\0ab", 6));
        const Mod a = read(t / "A"), b = read(t / "B"), c = read(t / "C"), d = read(t / "D");
        return all({expect(a.why == Problem::Locked && a.problem.find("locked") != std::string::npos,
                        "A: " + a.problem),
            expect(a.locked == std::vector<std::string>{"script/m01.luabnd.dcx.sdat"}, "A locked " + join(a.locked, ",")),
            expect(b.usable() && b.locked.empty(), "B: " + b.problem),
            expect(c.usable() && c.locked.empty(), "C: " + c.problem),
            expect(d.why == Problem::Locked, "D: " + d.problem)});
    });

    run("problem_words", [](const fs::path&) {
        std::string bad;
        for (Problem p : {Problem::Name, Problem::TwoCopies, Problem::NoGameFiles, Problem::NotInPlace, Problem::Program,
                 Problem::TooManyFiles, Problem::Empty, Problem::Locked})
            if (!*problem_label(p) || !*problem_advice(p)) bad += std::to_string(int(p)) + " ";
        return all({expect(bad.empty(), "no label or advice: " + bad),
            expect(!*problem_label(Problem::None) && Mod{}.usable(), "a new Mod is not usable")});
    });

    // ---- Loose files: where the game's own files say they go ----
    const auto game = [](const fs::path& t) {
        const fs::path usr = t / "game" / "PS3_GAME" / "USRDIR";
        write(usr / "chr" / "c0000" / "c0000.anibnd.dcx");
        write(usr / "map" / "mapstudio" / "m01_00_00_00.msb");
        write(usr / "param" / "drawparam" / "a01_drawparam.parambnd.dcx");
        write(usr / "font" / "dsfont24.tpf.dcx");
        write(usr / "font" / "na_english" / "dsfont24.tpf.dcx");
        ps3_setenv("PS3_VFS_ROOT", utf8(t / "game").c_str());
    };
    run("plan_loose", [&game](const fs::path& t) {
        game(t);
        write(t / "A" / "Wrap 1.0" / "c0000.anibnd.dcx");
        write(t / "A" / "Wrap 1.0" / "readme.txt");
        write(t / "B" / "mapstudio" / "m01_00_00_00.msb");
        write(t / "C" / "Fix" / "a01_drawparam.parambnd.dcx");
        Mod a = read(t / "A"), b = read(t / "B"), c = read(t / "C");
        plan(a);
        plan(b);
        plan(c);
        const auto one = [](const Mod& m, const char* from, const char* to) {
            return m.moves.size() == 1 && m.moves[0].from == from && m.moves[0].to == to;
        };
        return all({expect(a.loose && a.why == Problem::NotInPlace &&
                               one(a, "Wrap 1.0/c0000.anibnd.dcx", "chr/c0000/c0000.anibnd.dcx"),
                        "A: " + a.problem),
            expect(one(b, "mapstudio/m01_00_00_00.msb", "map/mapstudio/m01_00_00_00.msb"), "B: " + b.problem),
            expect(one(c, "Fix/a01_drawparam.parambnd.dcx", "param/drawparam/a01_drawparam.parambnd.dcx"), "C: " + c.problem)});
    });
    run("plan_unclear", [&game](const fs::path& t) {
        game(t);
        write(t / "A" / "dsfont24.tpf.dcx");                    // font/ or font/na_english/
        write(t / "B" / "na_english" / "dsfont24.tpf.dcx");     // its folder says which
        write(t / "C" / "unknown.bin");
        Mod a = read(t / "A"), b = read(t / "B"), c = read(t / "C");
        plan(a);
        plan(b);
        plan(c);
        Mod d = read(t / "C");
        ps3_setenv("PS3_VFS_ROOT", "");
        plan(d);   // (no game folder known)
        return all({expect(a.moves.empty() && a.why == Problem::NoGameFiles &&
                               a.problem.find("more than one place") != std::string::npos,
                        "A: " + a.problem),
            expect(b.moves.size() == 1 && b.why == Problem::NotInPlace &&
                       b.moves[0].to == "font/na_english/dsfont24.tpf.dcx",
                "B: " + b.problem),
            expect(c.moves.empty() && c.problem.find("not one of the game's files") != std::string::npos, "C: " + c.problem),
            expect(d.moves.empty() && d.why == Problem::NoGameFiles && d.problem.find("Nothing in it") == 0,
                "D: " + d.problem)});
    });
    run("place", [&game](const fs::path& t) {
        game(t);
        write(t / "A" / "Wrap 1.0" / "c0000.anibnd.dcx");
        write(t / "A" / "Wrap 1.0" / "readme.txt");
        write(t / "B" / "mapstudio" / "m01_00_00_00.msb");
        Mod a = read(t / "A"), b = read(t / "B");
        plan(a);
        plan(b);
        const std::string ea = place(a), eb = place(b);
        const Mod a2 = read(t / "A"), b2 = read(t / "B");
        return all({expect(ea.empty() && eb.empty(), "place: " + ea + " / " + eb),
            expect(fs::exists(t / "A" / "chr" / "c0000" / "c0000.anibnd.dcx"), "A's file not moved"),
            expect(fs::exists(t / "A" / "Wrap 1.0" / "readme.txt"), "A's notes went"),
            expect(!fs::exists(t / "B" / "mapstudio"), "B's emptied folder stayed"),
            expect(a2.usable() && a2.root == t / "A" && a2.kind == Kind::Gameplay && a2.files == 1,
                "A after: " + a2.problem + ", " + std::to_string(a2.files) + " files"),
            expect(b2.usable() && b2.files == 1, "B after: " + b2.problem)});
    });
    run("patch_with_loose_files", [&game](const fs::path& t) {   // (docs/143 section 4c: its loose files are kept)
        game(t);
        write(t / "L" / "patch.yml", "Version: 1.2\n");
        write(t / "L" / "Fix" / "c0000.anibnd.dcx");
        Mod l = read(t / "L");
        const bool loose = !l.usable() && l.loose && l.patches.size() == 1 && l.kind == Kind::Gameplay;
        plan(l);
        const bool planned = l.why == Problem::NotInPlace && l.moves.size() == 1 &&
                             l.moves[0].to == "chr/c0000/c0000.anibnd.dcx";
        const std::string e = place(l);
        const Mod l2 = read(t / "L");
        return all({expect(loose, "not loose: " + l.problem),
            expect(planned, "plan: " + l.problem + ", " + std::to_string(l.moves.size()) + " moves"),
            expect(e.empty() && fs::exists(t / "L" / "patch.yml"), "place: " + e),
            expect(l2.usable() && l2.root == t / "L" && l2.files == 1 && l2.patches.size() == 1,
                "after: " + l2.problem + ", " + std::to_string(l2.files) + " files, " +
                    std::to_string(l2.patches.size()) + " patch files")});
    });
    run("plan_two_to_one", [&game](const fs::path& t) {   // (a copy kept beside the mod's own file, any folder name)
        game(t);
        write(t / "game" / "PS3_GAME" / "USRDIR" / "facegen" / "facegen.fgbnd");
        write(t / "A" / "facegen.fgbnd");
        write(t / "A" / "Keep" / "facegen.fgbnd");
        Mod a = read(t / "A");
        plan(a);
        const auto has = [&a](const char* s) { return a.problem.find(s) != std::string::npos; };
        return expect(a.moves.empty() && a.why == Problem::NoGameFiles &&
                          has("two of its files go to facegen/facegen.fgbnd (") && has("Keep/facegen.fgbnd") &&
                          has("copy of the game's own file"),
            "A: " + a.problem);
    });

    // ---- Files the game never opens: its own files decide, not folder names ----
    run("game_decides", [&game](const fs::path& t) {
        game(t);
        const fs::path usr = t / "game" / "PS3_GAME" / "USRDIR";
        write(usr / "param" / "gameparam" / "gameparamna.parambnd.dcx");
        write(usr / "facegen" / "facegen.fgbnd");
        write(t / "A" / "facegen" / "facegen.fgbnd");
        write(t / "A" / "Untouched" / "param" / "gameparam" / "gameparamna.parambnd.dcx");   // (no such top folder)
        write(t / "A" / "param" / "gameparam" / "gameparamna.parambnd.dcx.bak");   // (no game file ends in .bak)
        write(t / "B" / "param" / "gameparam" / "gameparamna.parambnd.dcx");   // the game's own path
        write(t / "C" / "param" / "gameparam" / "gameparamna.parambnd");   // a new path, but named as the game's are
        fs::create_directories(t / "D" / "menu");
        write(t / "D" / "Old" / "param" / "x.parambnd.dcx");
        write(t / "E" / "data.json");   // (beside the game's folders: not known, as before)
        write(t / "E" / "facegen" / "facegen.fgbnd");
        const Mod a = read(t / "A"), b = read(t / "B"), c = read(t / "C"), d = read(t / "D"), e = read(t / "E");
        const bool knownNo = !game_opens("Untouched/param/x.parambnd.dcx") && !game_opens("param/x.parambnd.dcx.bak");
        const bool knownYes = game_opens("param/gameparam/gameparamna.parambnd.dcx") && game_opens("data.json") &&
                              game_opens("script/new.parambnd");
        ps3_setenv("PS3_VFS_ROOT", "");   // (no game folder known: only the folders at the top decide)
        const bool unknown = game_opens("param/x.parambnd.dcx.bak") && !game_opens("backup/facegen/facegen.fgbnd") &&
                             game_opens("testdata/x.bin");
        return all({expect(a.usable() && a.kind == Kind::Look && a.files == 1 && a.unusedFiles == 2,
                        "A: " + a.problem + ", gameplay " + join(a.gameplay, ",") + ", unused " + join(a.unused, ",")),
            expect(b.kind == Kind::Gameplay && b.unusedFiles == 0, "B not gameplay"),
            expect(c.kind == Kind::Gameplay && c.unusedFiles == 0, "C not gameplay"),
            expect(d.why == Problem::NoGameFiles && d.problem.find("never opens") != std::string::npos &&
                       d.problem.find("Old/param/x.parambnd.dcx") != std::string::npos,
                "D: " + d.problem),
            expect(e.kind == Kind::Gameplay && e.gameplay == std::vector<std::string>{"data.json"},
                "E: " + join(e.gameplay, ",")),
            expect(knownNo && knownYes, "game_opens with the game's files"),
            expect(unknown, "game_opens without them")});
    });
#ifndef _WIN32
    run("bar_in_name", [](const fs::path& t) {   // (Windows names can't have one)
        write(t / "A|B" / "menu" / "m.tpf");
        const Mod m = read(t / "A|B");
        return expect(m.why == Problem::Name && m.problem.find('|') != std::string::npos, "no problem with the '|': " + m.problem);
    });
#endif

    // ---- The mods folder ----
    run("scan_order", [](const fs::path& t) {
        write(t / "mods" / "b mod" / "menu" / "m.tpf");
        write(t / "mods" / "a mod" / "param" / "p.parambnd");
        write(t / "mods" / "notes.txt");   // (a file, not a mod)
        const std::vector<Mod> all_ = scan(t / "mods", "b mod|gone");
        return all({expect(all_.size() == 2, std::to_string(all_.size()) + " mods"),
            expect(all_.size() == 2 && all_[0].name == "a mod" && all_[1].name == "b mod", "not A to Z"),
            expect(all_.size() == 2 && !all_[0].enabled && all_[1].enabled, "enabled marks wrong")});
    });
    run("scan_missing_folder", [](const fs::path& t) {
        return all({expect(scan(t / "nothing", "x").empty(), "mods from nowhere"), expect(scan({}, "x").empty(), "mods from \"\"")});
    });
    run("folder", [](const fs::path& t) {
        const std::string a = utf8(folder(t)), b = utf8(t / "mods");
        ps3_setenv("DES_MODS_DIR", utf8(t / "elsewhere").c_str());
        const std::string c = utf8(folder(t));
        ps3_setenv("DES_MODS_DIR", "");
        return all({expect(a == b, "folder " + a), expect(c == utf8(t / "elsewhere"), "DES_MODS_DIR ignored: " + c),
            expect(folder({}).empty(), "a folder without a data folder")});
    });
    run("conflicts", [](const fs::path& t) {
        write(t / "mods" / "A" / "menu" / "same.tpf");
        write(t / "mods" / "A" / "menu" / "a_only.tpf");
        write(t / "mods" / "B" / "Menu" / "Same.tpf");   // the same file, another case
        write(t / "mods" / "B" / "readme.txt");
        write(t / "mods" / "A" / "readme.txt");          // (notes beside the folders: not a conflict)
        write(t / "mods" / "C" / "menu" / "same.tpf");
        write(t / "mods" / "C" / "menu" / "a_only.tpf");
        const std::vector<Mod> all_ = scan(t / "mods", "");
        const std::vector<std::string> c = conflicts({all_[0], all_[1]});
        const std::vector<Overlap> o = overlaps(all_);   // B and C: covered by A (C's 2 files, B's 1)
        return all({expect(c == std::vector<std::string>{"menu/same.tpf: A, B"}, "conflicts: " + join(c, " / ")),
            expect(o.size() == 2 && o[0].covered == "B" && o[0].by == "A" && o[0].files == 1 && o[1].covered == "C" &&
                       o[1].by == "A" && o[1].files == 2,
                "overlaps: " + std::to_string(o.size()))});
    });

    // ---- The order file ----
    run("order_file", [](const fs::path& t) {
        write(t / "mods" / "a" / "menu" / "m.tpf");
        write(t / "mods" / "b" / "menu" / "m.tpf");
        write(t / "mods" / "c" / "menu" / "m.tpf");
        // (a byte order mark and CRLF, as Notepad may save it; a comment, a line it does not know, a mod named twice,
        // one with no folder)
        write(t / "mods" / kOrderFile,
              "\xEF\xBB\xBFon c\r\n# a note\r\nlater a\r\noff a\r\non a\r\non gone\r\n\r\nON  name with  spaces\r\n");
        write(t / "mods" / "name with  spaces" / "menu" / "m.tpf");
        bool found = false;
        const std::vector<Entry> e = read_order(t / "mods", &found);
        const std::vector<Mod> all_ = scan(t / "mods");
        std::vector<std::string> got;
        for (const Mod& m : all_) got.push_back(m.name + (m.enabled ? "+" : "-"));
        return all({expect(found, "no file found"),
            expect(e.size() == 4 && e[0].name == "c" && e[0].on && e[1].name == "a" && !e[1].on && e[2].name == "gone" &&
                       e[3].name == "name with  spaces" && e[3].on,
                std::to_string(e.size()) + " entries"),
            // the file's order (its folders), then the rest A to Z, off
            expect(join(got, " ") == "c+ a- name with  spaces+ b-", "scan: " + join(got, " "))});
    });
    run("order_write", [](const fs::path& t) {
        bool found = true;
        const bool none = read_order(t / "mods", &found).empty() && !found;
        const bool w1 = write_order(t / "mods", {{"x", true}, {"y", false}});
        const bool w2 = write_order(t / "mods", {{"y", true}, {"x", false}});   // (over the first)
        const std::vector<Entry> e = read_order(t / "mods");
        std::error_code ec;
        const bool leftover = fs::exists(t / "mods" / (std::string(kOrderFile) + ".new"), ec);
        return all({expect(none, "an order file from nowhere"), expect(w1 && w2, "not written"),
            expect(e.size() == 2 && e[0].name == "y" && e[0].on && e[1].name == "x" && !e[1].on, "read back wrong"),
            expect(!leftover, "the temporary file stayed"),
            expect(!write_order({}, {{"x", true}}), "written without a folder")});
    });
    run("order_adopt_setting", [](const fs::path& t) {
        write(t / "mods" / "b" / "menu" / "m.tpf");
        write(t / "mods" / "a" / "menu" / "m.tpf");
        const bool first = adopt_setting(t / "mods", "b|gone");
        const std::vector<Entry> e = read_order(t / "mods");
        const bool again = adopt_setting(t / "mods", "a");   // (the file is there: left as it is)
        const std::vector<Entry> e2 = read_order(t / "mods");
        const bool nowhere = adopt_setting(t / "nothing", "a");
        return all({expect(first, "not adopted"),
            expect(e.size() == 2 && e[0].name == "a" && !e[0].on && e[1].name == "b" && e[1].on, "adopted wrong"),
            expect(!again && e2.size() == 2 && e2[1].on && !e2[0].on, "adopted twice"),
            expect(!nowhere, "adopted without a mods folder")});
    });

    // ---- At start ----
    run("apply_order_file", [](const fs::path& t) {
        write(t / "mods" / "A" / "menu" / "m.tpf");
        write(t / "mods" / "B" / "menu" / "m.tpf");
        write(t / "mods" / "C" / "menu" / "m.tpf");
        write_order(t / "mods", {{"B", true}, {"C", false}, {"A", true}});
        apply(t);   // (no DES_MODS given: the file says)
        const std::string want = utf8(t / "mods" / "B") + "|" + utf8(t / "mods" / "A");
        return all({expect(env("PS3_VFS_MODS") == want, "PS3_VFS_MODS " + env("PS3_VFS_MODS")),
            expect(summary() == "2: B (look, 1 files), A (look, 1 files)", summary())});
    });
    run("apply_on", [](const fs::path& t) {
        write(t / "mods" / "B gameplay" / "param" / "gameparam" / "g.parambnd.dcx");
        write(t / "mods" / "A look" / "x" / "PS3_GAME" / "USRDIR" / "menu" / "m.tpf");
        write(t / "mods" / "C off" / "menu" / "m.tpf");
        apply(t, "B gameplay|A look|Gone");
        const std::string want = utf8(t / "mods" / "A look" / "x" / "PS3_GAME" / "USRDIR") + "|" +
                                 utf8(t / "mods" / "B gameplay");
        return all({expect(env("PS3_VFS_MODS") == want, "PS3_VFS_MODS " + env("PS3_VFS_MODS")),
            expect(in_use().size() == 2, std::to_string(in_use().size()) + " in use"),
            expect(gameplay_in_use(), "no gameplay mod"), expect(gameplay_names() == "B gameplay", gameplay_names()),
            expect(!from_environment(), "from the environment"),
            expect(summary() == "2: A look (look, 1 files), B gameplay (gameplay, 1 files)", summary())});
    });
    run("apply_look_only", [](const fs::path& t) {
        write(t / "mods" / "A" / "menu" / "m.tpf");
        write(t / "mods" / "B" / "param" / "p.parambnd");   // a gameplay mod, but off
        apply(t, "A");
        return all({expect(!gameplay_in_use(), "gameplay"), expect(in_use().size() == 1, "in use")});
    });
    run("apply_unusable_left_out", [](const fs::path& t) {
        write(t / "mods" / "A" / "EBOOT.BIN");
        write(t / "mods" / "A" / "param" / "p.parambnd");
        apply(t, "A");
        return all({expect(env("PS3_VFS_MODS").empty(), "PS3_VFS_MODS " + env("PS3_VFS_MODS")),
            expect(in_use().empty(), "in use"), expect(!gameplay_in_use(), "gameplay"),
            expect(summary() == "none", summary())});
    });
    run("apply_none", [](const fs::path& t) {
        write(t / "mods" / "A" / "menu" / "m.tpf");
        apply(t, "");
        apply({}, "A");   // (no data folder: no mods folder)
        return all({expect(env("PS3_VFS_MODS").empty(), "PS3_VFS_MODS " + env("PS3_VFS_MODS")),
            expect(in_use().empty(), "in use")});
    });
    run("apply_from_environment", [](const fs::path& t) {
        write(t / "x" / "param" / "p.parambnd");
        write(t / "mods" / "A" / "menu" / "m.tpf");
        ps3_setenv("PS3_VFS_MODS", utf8(t / "x").c_str());
        apply(t, "A");   // (DES_MODS is not read then)
        return all({expect(from_environment(), "not from the environment"),
            expect(env("PS3_VFS_MODS") == utf8(t / "x"), "PS3_VFS_MODS changed: " + env("PS3_VFS_MODS")),
            expect(in_use().size() == 1 && in_use()[0].name == "x", "in use"),
            expect(gameplay_in_use(), "not gameplay")});
    });

    // ---- Patch files for the program (docs/143 section 4c) ----
    run("patch_names", [](const fs::path&) {
        return all({expect(patch_file("patch.yml") && patch_file("PATCH.YML") && patch_file("imported_patch.yml") &&
                               patch_file("BLUS30443_patch.yml"),
                           "a patch file's name not known"),
            expect(!patch_file("patch.yaml") && !patch_file("patch.yml.bak") && !patch_file("mypatch.yml") &&
                       !patch_file("x/patch.yml"),
                "another name taken for a patch file")});
    });
    run("patch_only", [](const fs::path& t) {
        write(t / "P" / "patch.yml", "Version: 1.2\n");
        write(t / "P" / "readme.txt");
        const Mod m = read(t / "P");
        return all({expect(m.usable(), "not usable: " + m.problem), expect(m.kind == Kind::Gameplay, "not gameplay"),
            expect(m.patches.size() == 1 && m.patches[0] == utf8(t / "P" / "patch.yml"), "patches"),
            expect(m.gameplay.size() == 1 && m.gameplay[0] == "patch.yml", "gameplay list"),
            expect(m.root.empty() && !m.loose, "root or loose")});
    });
    run("patch_beside_game_folders", [](const fs::path& t) {
        write(t / "Q" / "PS3_GAME" / "USRDIR" / "menu" / "m.tpf");
        write(t / "Q" / "PS3_GAME" / "USRDIR" / "patch.yml");
        write(t / "Q" / "BLUS30443_patch.yml");
        const Mod m = read(t / "Q");
        return all({expect(m.usable(), "not usable: " + m.problem), expect(m.kind == Kind::Gameplay, "not gameplay"),
            expect(m.patches.size() == 2, "patches: " + std::to_string(m.patches.size())),
            expect(m.files == 1 && m.unusedFiles == 0, "the patch file counted as a game file")});
    });
    run("patch_files_sorted", [](const fs::path& t) {   // (a folder's listing has no set order on Linux)
        const fs::path usr = t / "S" / "PS3_GAME" / "USRDIR";
        write(usr / "menu" / "m.tpf");
        for (const char* name : {"c_patch.yml", "a_patch.yml", "patch.yml", "b_patch.yml"}) write(usr / name);
        const Mod m = read(t / "S");
        std::vector<std::string> want;
        for (const char* name : {"a_patch.yml", "b_patch.yml", "c_patch.yml", "patch.yml"}) want.push_back(utf8(usr / name));
        return expect(m.patches == want, "patches: " + join(m.patches, ", "));
    });
    run("apply_patches", [](const fs::path& t) {
        ps3_setenv("PS3_PATCHES", "");
        write(t / "mods" / "P" / "patch.yml");
        write(t / "mods" / "Q" / "menu" / "m.tpf");
        write(t / "mods" / "Q" / "imported_patch.yml");
        apply(t, "P|Q");
        const std::string patches = env("PS3_PATCHES"), roots = env("PS3_VFS_MODS");
        const bool used = in_use().size() == 2 && gameplay_in_use();
        apply(t, "Q");   // (a second apply: the first one's files go)
        const std::string again = env("PS3_PATCHES");
        ps3_setenv("PS3_PATCHES", "");
        // (P is the higher mod: its file last, as the runtime applies them in order and a later file wins)
        return all({expect(used, "in use, or not gameplay"),
            expect(patches == utf8(t / "mods" / "Q" / "imported_patch.yml") + "|" + utf8(t / "mods" / "P" / "patch.yml"),
                "PS3_PATCHES " + patches),
            expect(roots == utf8(t / "mods" / "Q"), "PS3_VFS_MODS " + roots),
            expect(again == utf8(t / "mods" / "Q" / "imported_patch.yml"), "PS3_PATCHES again " + again)});
    });
    run("apply_patches_given", [](const fs::path& t) {
        ps3_setenv("PS3_PATCHES", "given.yml");
        write(t / "mods" / "P" / "patch.yml");
        apply(t, "P");
        const std::string patches = env("PS3_PATCHES");
        const bool gameplay = gameplay_in_use();
        apply(t / "nothing");   // (no mods at all: given by hand, still a gameplay mod's rule)
        const bool alone = gameplay_in_use() && gameplay_names() == "PS3_PATCHES";
        ps3_setenv("PS3_PATCHES", "");
        apply(t / "nothing");
        return all({expect(patches == "given.yml", "PS3_PATCHES " + patches), expect(gameplay, "not gameplay"),
            expect(alone, "given alone: " + gameplay_names()), expect(!gameplay_in_use(), "gameplay after")});
    });

    // ---- Param files two mods have: merged (mods_merge.cpp), so not "covered" ----
    run("merged_files", [](const fs::path& t) {
        const fs::path usr = t / "game" / "PS3_GAME" / "USRDIR";
        write(usr / "param" / "gameparam" / "gameparamna.parambnd.dcx");
        write(usr / "param" / "drawparam" / "m01_fogbank.param");
        ps3_setenv("PS3_VFS_ROOT", utf8(t / "game").c_str());
        write(t / "mods" / "A" / "param" / "gameparam" / "gameparamna.parambnd.dcx");
        write(t / "mods" / "B" / "Param" / "GameParam" / "GameParamNA.parambnd.dcx");
        write(t / "mods" / "B" / "menu" / "m.tpf");
        write(t / "mods" / "C" / "menu" / "m.tpf");
        const std::vector<Mod> all_ = scan(t / "mods", "");
        const std::vector<std::string> c = conflicts(all_);
        const std::vector<Overlap> o = overlaps(all_);   // C's menu file covered by B; the param file merged
        const bool known = merged_file("param/gameparam/gameparamna.parambnd.dcx") &&
                           merged_file("PARAM/DRAWPARAM/m01_fogbank.param");
        const bool notKnown = !merged_file("param/gameparam/new.parambnd.dcx") && !merged_file("menu/m.tpf") &&
                              !merged_file("param/gameparam/gameparamna.parambnd.dcx.bak");
        ps3_setenv("PS3_VFS_ROOT", "");
        const bool noGame = !merged_file("param/gameparam/gameparamna.parambnd.dcx");   // (no game folder known)
        return all({expect(known, "a game's param file not merged"), expect(notKnown, "another file merged"),
            expect(noGame, "merged with no game folder known"),
            expect(c == std::vector<std::string>{"menu/m.tpf: B, C",
                                                 "param/gameparam/gameparamna.parambnd.dcx: A, B (merged)"},
                "conflicts: " + join(c, " / ")),
            expect(o.size() == 1 && o[0].covered == "C" && o[0].by == "B" && o[0].files == 1,
                "overlaps: " + std::to_string(o.size()))});
    });

    fs::remove_all(g_root, ec);
    std::printf("mods_check: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
