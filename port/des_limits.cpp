/* The game's fixed limits, named when a mod reaches one (docs/184 stage 1a).
 *
 * The game has a few fixed counts that big mods can fill (docs/183 section 2.3). When one is full the game goes on
 * without the thing that didn't fit, often with no sign: a character with no sound, a light that isn't drawn, an
 * enemy that doesn't appear. Each full condition below gets one log line naming the limit, and the problem report's
 * system lines list the limits reached this run, so a player's report says which one a mod hit:
 * - 64 character types loaded at once (func_002BE008 scans 64 slots; the 65th gets slot -1 and the game's error
 *   report, EneDatMan.cpp line 117);
 * - 16 character sound banks at once (func_003DF118: a 17th character has no sound effects), 46 with mods
 *   (des_sound_banks.cpp adds 30 slots when the sound engine has 60 bank sets);
 * - character sound banks only for IDs 1 to 8999 (the same function's first test);
 * - 512 point lights (func_005E3CA0 and func_005E3E88: the 513th is not made);
 * - a file bigger than the file loader's heap can be (des_vram.cpp: the loading screen may never end).
 *
 * The game's own error reports (des_game_error in des_options.cpp, the game's "stop now" call that the port lets go
 * on from) are counted here too, with the last one, for the same report line.
 *
 * Nothing here changes what the game does: it only says so (des_sound_banks.cpp, called from the sound bank hooks
 * first, does). The lines are on with or without mods. Each limit's line
 * comes the first 4 times and then every 100th, with the count. */
#include "ps3emu/ppu_lift.h"   /* ppu_context */

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

namespace {

enum Limit { kChrTypes, kSoundBanks, kSoundBankId, kLights, kLoaderHeap, kLimits };

struct LimitInfo {
    const char* name;   /* in the log line and the report */
    const char* what;   /* what the game does then */
};
const LimitInfo kInfo[kLimits] = {
    {"64 character types loaded at once", "the character is not made"},
    {"16 character sound banks at once (46 with mods)", "the character has no sound effects"},
    {"character sound banks only for IDs 1 to 8999", "the character has no sound effects"},
    {"512 point lights", "the light is not drawn"},
    {"the file loader's heap", "the loading screen may never end"},
};

std::atomic<unsigned> s_hits[kLimits];
std::mutex s_mtx;
std::string s_last[kLimits];   /* the last one's detail, for the report */
std::atomic<unsigned> s_errors{0};
std::string s_last_error;

void hit(Limit k, const char* detail)
{
    const unsigned n = ++s_hits[k];
    {
        std::lock_guard<std::mutex> lock(s_mtx);
        s_last[k] = detail;
    }
    if (n > 4 && n % 100) return;
    std::fprintf(stderr, "[limits] full: %s (%s): %s (%u time%s)\n", kInfo[k].name, detail, kInfo[k].what, n,
                 n == 1 ? "" : "s");
}

}  // namespace

/* For des_vram.cpp: a file that the file loader's heap can't hold. */
extern "C" void des_limit_loader_heap(const char* file, double mb, unsigned heap_mb)
{
    char d[640];
    std::snprintf(d, sizeof d, "%s, %.1f MB, the heap at most %u MB", file, mb, heap_mb);
    hit(kLoaderHeap, d);
}

/* For des_game_error (des_options.cpp): each of the game's error reports. */
extern "C" void des_limit_game_error(const char* file, int line, const char* msg)
{
    ++s_errors;
    std::lock_guard<std::mutex> lock(s_mtx);
    s_last_error = std::string(file) + ":" + std::to_string(line) + " " + msg;
}

/* Instruction hooks (port/insn_hooks.txt), with the US disc's addresses as keys. */
extern "C" bool des_sound_banks_entry(ppu_context* ctx);   /* des_sound_banks.cpp: the slots past the game's 16 */
extern "C" bool des_sound_banks_full(ppu_context* ctx);
extern "C" int des_sound_banks_most(void);

extern "C" void des_limit_hook(ppu_context* ctx, uint32_t addr)
{
    char d[64];
    switch (addr) {
    case 0x002BE174u:   /* func_002BE008, li r31,-1: no free slot among the 64 (r28 the character type) */
        std::snprintf(d, sizeof d, "c%04u", unsigned(uint32_t(ctx->gpr[28])));
        hit(kChrTypes, d);
        break;
    case 0x003DF134u: {   /* func_003DF118, cmplwi r0,8998 with r0 = ID - 1 (r3 the ID; 0 is "no bank") */
        const uint32_t id = uint32_t(ctx->gpr[3]);
        if (id <= 8999u) {
            des_sound_banks_entry(ctx);
            return;
        }
        std::snprintf(d, sizeof d, "ds_se_c%u", unsigned(id));
        hit(kSoundBankId, d);
        break;
    }
    case 0x003DF2DCu:   /* func_003DF118, cmpwi r27,0 after the 16 slots: r27 < 0 when none is free (r31 the ID) */
        if (int32_t(ctx->gpr[27]) >= 0 || des_sound_banks_full(ctx)) return;
        std::snprintf(d, sizeof d, "ds_se_c%04u", unsigned(uint32_t(ctx->gpr[31])));
        hit(kSoundBanks, d);
        break;
    case 0x005E3CCCu:   /* func_005E3CA0, cmpwi r0,511: r0 the lights in use */
    case 0x005E3EB4u:   /* func_005E3E88, the same */
        if (int32_t(ctx->gpr[0]) <= 511) return;
        std::snprintf(d, sizeof d, "%u in use", unsigned(uint32_t(ctx->gpr[0])));
        hit(kLights, d);
        break;
    default:
        return;
    }
}

/* The report's line (report.cpp, "Limits reached"): "none", or each limit reached with its count and last detail,
 * then the game's error reports. */
extern "C" unsigned des_limits_summary(char* out, unsigned n)
{
    std::string s;
    std::lock_guard<std::mutex> lock(s_mtx);
    for (int k = 0; k < kLimits; k++) {
        const unsigned c = s_hits[k].load();
        if (!c) continue;
        if (!s.empty()) s += "; ";
        s += std::string(kInfo[k].name) + " (" + std::to_string(c) + "x, last " + s_last[k] + ")";
    }
    if (const int m = des_sound_banks_most()) {
        if (!s.empty()) s += "; ";
        s += "character sound banks past the game's 16: up to " + std::to_string(m) + " at once";
    }
    if (const unsigned e = s_errors.load()) {
        if (!s.empty()) s += "; ";
        s += "game error reports: " + std::to_string(e) + " (last " + s_last_error + ")";
    }
    if (s.empty()) s = "none";
    if (n) std::snprintf(out, n, "%s", s.c_str());
    return unsigned(s.size());
}
