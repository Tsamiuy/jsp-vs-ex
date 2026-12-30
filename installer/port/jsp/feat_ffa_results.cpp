/* Free For All: the table of the match (who won, KOs, falls, damage, Bursts) comes first; Cross then opens the game's own Results window.
 *
 * The Results scene (class 0x008781D0, made by func_000F4570 / func_000F47AC) switches its window on as it is made: func_00104780(HUD, part),
 * part 0x28, or 0x49 for the other layout. Its update func_000F2944 counts frames at +0x3C, waits for the window and then for Cross.
 * After a Free For All match the window is switched off again at once (func_001047C8) and the count is kept at 0, so the scene waits, while
 * feat_ffa.cpp draws the table (feat_ffa_table.cpp). The scene's own hint bar "Next" (+0xE8, virtual +0x34: 1 = show) is shown meanwhile.
 * Cross (either player) switches the window on, and the scene goes on as it always does.
 *
 * "You won!" or "You lost!" (+0x70, func_000F1CF4) follows the game's two sides; here it says whether the player won.
 *
 * Offline only. FFA_TABLE=0: no table. */
#include "jsp_region.h"
#if JSP_US_CODE   // addresses and functions of the US disc; its callers reach it through weak symbols
#include "ppu_recomp.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <windows.h>

extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern "C" void ps3_indirect_call(ppu_context* ctx);
extern "C" int jsp_ffa_table(void);    // feat_ffa.cpp: a finished match of this mode has a table to show
extern "C" int jsp_ffa_table_won(void);   // 1 = the (first) player won it
void func_001047C8(ppu_context* ctx);
void func_00104780(ppu_context* ctx);

namespace {
bool ok(uint32_t a) { return a >= 0x10000u && a < 0xE0000000u; }
void drain(ppu_context* c) { while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = 0; f(c); } }
void part_call(ppu_context* base, void (*fn)(ppu_context*), uint32_t hud, uint32_t part)
{
    ppu_context c = *base; c.lr = 0; c.gpr[1] -= 0x400; c.gpr[3] = hud; c.gpr[4] = part; fn(&c); drain(&c);
}
void hint(ppu_context* base, uint32_t scene, uint32_t on)
{
    const uint32_t obj = vm_read32(scene + 0xE8), vt = ok(obj) ? vm_read32(obj) : 0u, d = ok(vt) ? vm_read32(vt + 0x34) : 0u;
    if (!ok(d)) return;
    ppu_context c = *base; c.lr = 0; c.gpr[1] -= 0x400; c.gpr[3] = obj; c.gpr[4] = on; c.ctr = vm_read32(d); c.gpr[2] = vm_read32(d + 4);
    ps3_indirect_call(&c); drain(&c);
}
bool wanted()
{
    static const bool off = [] { const char* e = std::getenv("FFA_TABLE"); return e && *e == '0'; }();
    return !off && !(jsp_session_on && jsp_session_on()) && jsp_ffa_table();
}
uint32_t g_hud = 0, g_part = 0;                         // the window that waits, 0 = none
bool g_hint = false;
std::atomic<unsigned long long> g_since{ 0 };           // when it began to wait
std::atomic<unsigned long long> g_seen{ 0 };            // the last update of the scene while it waits
std::atomic<int> g_press{ 0 };
constexpr uint32_t kMade[4] = { 0x000F46F0u, 0x000F47A4u, 0x000F492Cu, 0x000F49E0u };
thread_local uint32_t t_hud = 0, t_part = 0;
}  // namespace

extern "C" void jsp_ffa_part_enter(ppu_context* ctx)
{
    t_hud = 0;
    const uint32_t lr = (uint32_t)ctx->lr;
    for (uint32_t a : kMade) if (lr == a) {
        g_hud = 0;
        if (wanted()) { t_hud = (uint32_t)ctx->gpr[3]; t_part = (uint32_t)ctx->gpr[4]; }
    }
}
extern "C" void jsp_ffa_part_leave(ppu_context* ctx)
{
    if (!t_hud) return;
    const uint32_t hud = t_hud, part = t_part; t_hud = 0;
    part_call(ctx, func_001047C8, hud, part);
    g_press = 0; g_hint = false; g_since = GetTickCount64(); g_hud = hud; g_part = part;
    std::printf("[ffa] the match's table first, the Results window (part %02X) waits\n", part); std::fflush(stdout);
}
static thread_local uint32_t t_scene = 0;
extern "C" void jsp_ffa_won_enter(ppu_context* ctx) { t_scene = (uint32_t)ctx->gpr[3]; }
extern "C" void jsp_ffa_won_leave(ppu_context*)
{
    if (!ok(t_scene) || !wanted() || vm_read32(t_scene + 0x44) == 0xFFFFFFFFu) return;
    const uint32_t was = vm_read32(t_scene + 0x70), now = jsp_ffa_table_won() ? 1u : 0u;
    vm_write32(t_scene + 0x70, now);
    std::printf("[ffa] Results: the player %s (by the game's sides: %s)\n", now ? "won" : "lost", was ? "won" : "lost"); std::fflush(stdout);
}
/* the game's Results scene, in every mode: its window and its "Next" bar are up (jsp_game.cpp ui_scale: not a part of the fight HUD) */
static std::atomic<unsigned long long> g_scene_ms{ 0 };
extern "C" int jsp_results_up(void) { const unsigned long long t = g_scene_ms; return t && GetTickCount64() - t < 200u ? 1 : 0; }

extern "C" void jsp_ffa_results_enter(ppu_context* ctx)
{
    g_scene_ms = GetTickCount64();
    if (!g_hud) return;
    const uint32_t scene = (uint32_t)ctx->gpr[3];
    g_seen = GetTickCount64();
    vm_write32(scene + 0x3C, 0u);
    if (!g_press) { if (!g_hint) { g_hint = true; hint(ctx, scene, 1u); } return; }
    hint(ctx, scene, 0u);
    part_call(ctx, func_00104780, g_hud, g_part);
    g_hud = 0; g_seen = 0;
    std::printf("[ffa] table closed, the Results window opens\n"); std::fflush(stdout);
}
extern "C" void jsp_ffa_results_leave(ppu_context*) {}

/* feat_ffa.cpp: the table is on the screen / a button closes it */
bool ffa_results_table(void) { const unsigned long long t = g_seen; return t && GetTickCount64() - t < 400u; }
bool ffa_results_next(void)   // false = too early: the button was still meant for the scene before
{
    if (GetTickCount64() - g_since < 700u) return false;
    g_press = 1; return true;
}
#endif   // JSP_US_CODE
