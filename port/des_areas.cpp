/* New areas from mods (docs/184 stage 6d, docs/185 8.8).
 *
 * An area's number is mWW_BB: WW its world (the map files' number, not the world's number in the game's menus: m02
 * is Boletarian Palace) and BB the block. A mod can add both:
 * - A new block of a world: worlds 1 to 7 load all their blocks together, from one load list (func_00179018 builds
 *   map:/mWW_00_00_00/mWW_00_00_00.arealoadlist from the world alone, block 1 for world 3), and that list names each
 *   block's MSB and navmesh. So a mod adds a block by adding its lines to that load list; the port needs nothing.
 *   A warp to a block the list doesn't name loads the list's blocks instead.
 * - A new world, numbered 9 to 99: the game loads its map, textures, drawparam, music and scripts by its number with
 *   no change. Three per-world files it loads only for the disc's worlds, by fixed tests:
 *   - its effects bank sfx/ds_sfxbnd_mWW.ffxbnd (func_00515728: world <= 8 and the bit mask 0x17E, worlds 1-6 and 8);
 *   - its collision archive map/mWW_BB_CC_DD/mWW_BB_CC_DD.hkxfilebnd (func_00145DF0: the same tests);
 *   - its NPC talk scripts script/talk/mWW.talkesdbnd (func_0034E338: worlds 1 to 6).
 *   des_area_hook lets each test pass when the file is there for the game to open: the path through the game's
 *   own file layers, with the mods in use (ps3_vfs_ps3game_fallback). A file only the disc has is not changed: the
 *   disc has none of these for the worlds the tests leave out (world 7 has no effects bank or talk scripts).
 *
 * A world past 99 doesn't fit the file names' two digits. The area name in the game's menus and the HUD comes from
 * the message files, which a mod edits as for any area. */
#include "ps3emu/ppu_lift.h"   /* ppu_context */

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>

extern "C" const char* ppu_vfs_root;                                /* ps3recomp ppu_fs.cpp: the game folder */
extern "C" void ps3_vfs_ps3game_fallback(char* path, size_t cap);   /* ps3recomp sys_fs.c: the disc layout, mods */

namespace {

/* Whether the game would find this disc file (a path under USRDIR, as the game's own opens spell it): the disc's,
 * or a mod's in its place. Each answer is kept (the game asks again at each area load). */
bool game_has(const char* rel)
{
    static std::mutex mtx;
    static std::unordered_map<std::string, bool> known;
    std::lock_guard<std::mutex> lock(mtx);
    if (auto it = known.find(rel); it != known.end()) return it->second;
    char path[1200];
    std::snprintf(path, sizeof path, "%s/PS3_GAME/USRDIR/%s", ppu_vfs_root, rel);
    for (char* p = path; *p; p++)
        if (*p == '\\') *p = '/';
    ps3_vfs_ps3game_fallback(path, sizeof path);
    std::error_code ec;
    const bool has = std::filesystem::is_regular_file(std::filesystem::u8path(path), ec);
    known.emplace(rel, has);
    if (has) std::fprintf(stderr, "[des] new area: %s is there, so the game loads it\n", rel);
    return has;
}

bool has_effects(unsigned world)
{
    char rel[96];
    std::snprintf(rel, sizeof rel, "sfx/ds_sfxbnd_m%02u.ffxbnd.dcx", world);
    if (game_has(rel)) return true;
    std::snprintf(rel, sizeof rel, "sfx/ds_sfxbnd_m%02u.ffxbnd", world);
    return game_has(rel);
}

bool has_collision(uint32_t area)
{
    char rel[128];
    const unsigned w = area >> 24, b = (area >> 16) & 0xFF, c = (area >> 8) & 0xFF, d = area & 0xFF;
    std::snprintf(rel, sizeof rel, "map/m%02u_%02u_%02u_%02u/m%02u_%02u_%02u_%02u.hkxfilebnd.dcx", w, b, c, d, w, b, c,
                  d);
    if (game_has(rel)) return true;
    std::snprintf(rel, sizeof rel, "map/m%02u_%02u_%02u_%02u/m%02u_%02u_%02u_%02u.hkxfilebnd", w, b, c, d, w, b, c, d);
    return game_has(rel);
}

bool has_talk(unsigned world)
{
    char rel[96];
    std::snprintf(rel, sizeof rel, "script/talk/m%02u.talkesdbnd.dcx.sdat", world);
    if (game_has(rel)) return true;
    std::snprintf(rel, sizeof rel, "script/talk/m%02u.talkesdbnd.dcx", world);
    return game_has(rel);
}

constexpr uint8_t kLess = 8;      /* a compare's "less than" in a condition field (crf) */
constexpr uint8_t kGreater = 4;   /* its "greater than" */

}  // namespace

/* Instruction hooks (port/insn_hooks.txt), with the US disc's addresses as keys. Each runs after the instruction
 * and only when the game's test fails, so the disc's worlds are untouched. */
extern "C" void des_area_hook(ppu_context* ctx, uint32_t addr)
{
    switch (addr) {
    case 0x005157F8u:   /* func_00515728, cmplwi r31,8 (bgt: no effects bank): r31 the world */
        if ((ctx->crf[7] & kGreater) && uint32_t(ctx->gpr[31]) <= 99u && has_effects(unsigned(ctx->gpr[31])))
            ctx->crf[7] = kLess;
        break;
    case 0x00515810u:   /* func_00515728, and r9,r0,r9 (r9 0: none): the world's bit of 0x17E */
        if (!ctx->gpr[9] && uint32_t(ctx->gpr[31]) <= 99u && has_effects(unsigned(ctx->gpr[31]))) ctx->gpr[9] = 1;
        break;
    case 0x00145E78u:   /* func_00145DF0, cmplwi r0,8 (bgt: no collision archive): r27 the area */
        if ((ctx->crf[7] & kGreater) && (uint32_t(ctx->gpr[27]) >> 24) <= 99u &&
            has_collision(uint32_t(ctx->gpr[27])))
            ctx->crf[7] = kLess;
        break;
    case 0x00145E8Cu:   /* func_00145DF0, and r9,r0,r9: the world's bit of 0x17E */
        if (!ctx->gpr[9] && (uint32_t(ctx->gpr[27]) >> 24) <= 99u && has_collision(uint32_t(ctx->gpr[27])))
            ctx->gpr[9] = 1;
        break;
    case 0x0034E588u: {   /* func_0034E338, cmplwi r11,5 with r11 = world - 1 (bgt: no talk scripts) */
        const uint32_t world = uint32_t(ctx->gpr[11]) + 1u;
        if ((ctx->crf[7] & kGreater) && world >= 1u && world <= 99u && has_talk(world)) ctx->crf[7] = kLess;
        break;
    }
    default:
        break;
    }
}
