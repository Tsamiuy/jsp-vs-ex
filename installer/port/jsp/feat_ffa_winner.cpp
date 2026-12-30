/* Free For All: the winner's scene shows the winner and their own Support, nobody else.
 *
 * After a match the game plays a short scene (class 0x00877940) in which the winning side poses: func_000E9530 starts it. It
 * writes the side (+0x68) and the unit (+0x6C: always the first fighter of that side), then tells every character to wait in
 * the "appear_win" action (message 0x20, 1) at a place of the winners' group (func_00097EC4, request 1 1), and when the
 * picture opens the unit of +0x6C gets message 0x21: its pose, voice and camera. In Free For All two players who fought each
 * other are one side for the game, so:
 *  - +0x6C becomes the unit that won,
 *  - every other fighter and every Support but the winner's own is hidden with message 0x30, the one the game hides the
 *    bystanders of a Victory Burst with (position part +0x64 bit 1; the next match's messages 01 and 0x20 show them again),
 *  - the front place of the group (start part +0x24 = 0) goes to the winner.
 *
 * US disc addresses. Offline only (the mode is). FFA_WINNER=0: the game's scene. FFA_WINNER_LOG=1. */
#include "jsp_region.h"
#include "ppu_recomp.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" int jsp_ffa_six(void);        /* feat_ffa.cpp: six players */
extern "C" int jsp_ffa_live(void);
extern "C" void jsp_ffa_time_up(void);                                          /* feat_ffa.cpp: nobody reached the number: the one in front wins */
extern "C" int jsp_ffa_winner(void);                                            /* feat_ffa.cpp: the unit that won, -1 = nobody yet */
extern "C" __attribute__((weak)) int jsp_sup4_entity_of(int s, int part);       /* feat_four_supports.cpp: the entities of the third / fourth player's Support, -1 = no more */

#if JSP_US_CODE
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);

namespace {
constexpr uint32_t kScene = 0x00877940u, kHide = 0x30u;
bool on() { static const bool v = [] { const char* e = std::getenv("FFA_WINNER"); return !(e && *e == '0'); }(); return v && !(jsp_session_on && jsp_session_on()) && jsp_ffa_live(); }
bool lg() { static const bool v = [] { const char* e = std::getenv("FFA_WINNER_LOG"); return e && *e == '1'; }(); return v; }
bool ok(uint32_t p) { return p >= 0x10000u && p < 0x40000000u && !(p & 3u); }
uint32_t gcall(ppu_context* ctx, void (*f)(ppu_context*), uint32_t a = 0, uint32_t b = 0, uint32_t c = 0, uint32_t d = 0, uint32_t e = 0, uint32_t g = 0)
{
    ppu_context k = *ctx; k.gpr[1] -= 0x200; k.gpr[3] = a; k.gpr[4] = b; k.gpr[5] = c; k.gpr[6] = d; k.gpr[7] = e; k.gpr[8] = g;
    f(&k); while (g_trampoline_fn) { auto t = g_trampoline_fn; g_trampoline_fn = nullptr; t(&k); }
    return (uint32_t)k.gpr[3];
}
void hide(ppu_context* ctx, int entity) { if (entity >= 0) gcall(ctx, func_0005F3BC, kHide, 0xFFFFFFFFu, (uint32_t)entity, 1); }
thread_local uint32_t t_scene = 0;
thread_local uint32_t t_part[4], t_index[4]; thread_local int t_depth = 0;
}

extern "C" void jsp_ffa_winner_enter(ppu_context* ctx) { t_scene = (uint32_t)ctx->gpr[3]; if (ok(t_scene) && vm_read32(t_scene) == kScene && on() && jsp_ffa_winner() < 0) jsp_ffa_time_up(); }
extern "C" void jsp_ffa_winner_leave(ppu_context* ctx)
{
    while (g_trampoline_fn) { auto t = g_trampoline_fn; g_trampoline_fn = nullptr; t(ctx); }
    const uint32_t scene = t_scene; t_scene = 0;
    if (lg()) { std::printf("[ffawinner] scene %08X class %08X, unit %d, live %d, winner %d\n", scene, ok(scene) ? vm_read32(scene) : 0u, ok(scene) ? (int)vm_read32(scene + 0x6C) : -1, jsp_ffa_live(), jsp_ffa_winner()); std::fflush(stdout); }
    if (!ok(scene) || vm_read32(scene) != kScene || !on()) return;
    int w = jsp_ffa_winner(); const int game = (int)vm_read32(scene + 0x6C);
    const int last = jsp_ffa_six() ? 5 : 3;
    if (w < 0 || w > last) w = game;                                              /* nobody reached the number: the game's choice */
    if (w < 0 || w > last) return;
    vm_write32(scene + 0x6C, (uint32_t)w);
    const uint32_t units = gcall(ctx, func_0006216C);
    int hidden = 0;
    for (int u = 0; ok(units) && u < 6; u++) {
        if (u == w || (last == 3 && u == 4 + w)) continue;                     /* units 4 and 5 with four players: the first and the second player's Support */
        const uint32_t o = vm_read32(units + 0x18 + 4u * (uint32_t)u);
        for (uint32_t k = 0; ok(o) && k < 4; k++) { const uint32_t e = vm_read32(o + 4 + 4 * k); if (ok(e)) { hide(ctx, (int)vm_read32(e + 4)); hidden++; } }   /* as func_00059720 reads them */
    }
    for (int s = 0; jsp_sup4_entity_of && s < 2; s++) if (s != w - 2) for (int k = 0, e; k < 4 && (e = jsp_sup4_entity_of(s, k)) >= 0; k++) { hide(ctx, e); hidden++; }
    if (lg()) { std::printf("[ffawinner] unit %d won (the game's choice: %d), %d hidden\n", w, game, hidden); std::fflush(stdout); }
}

/* around func_00097EC4 (called by feat_ffa_spots.cpp's hook): the winner takes the front place of their side's group */
extern "C" void jsp_ffa_winner_place_enter(uint32_t part, uint32_t req)
{
    const int d = t_depth++; if (d < 0 || d > 3) return;
    t_part[d] = 0;
    if (!ok(part) || req < 0x10000u || vm_read32(req) != 1u || vm_read32(req + 4) != 1u || !on()) return;
    const int w = jsp_ffa_winner(), u = (int)vm_read32(part + 0x18);
    if (w < 2 || w > (jsp_ffa_six() ? 5 : 3) || (u != w && u != (w & 1))) return;   /* the side's first and the winner change places */
    t_part[d] = part; t_index[d] = vm_read32(part + 0x24); vm_write32(part + 0x24, u == w ? 0u : (uint32_t)w / 2u);
    if (lg()) { std::printf("[ffawinner] unit %d: place %u instead of %u\n", u, vm_read32(part + 0x24), t_index[d]); std::fflush(stdout); }
}
extern "C" void jsp_ffa_winner_place_leave(void) { const int d = --t_depth; if (d >= 0 && d < 4 && t_part[d]) { vm_write32(t_part[d] + 0x24, t_index[d]); t_part[d] = 0; } }
#else
extern "C" void jsp_ffa_winner_enter(ppu_context*) {}
extern "C" void jsp_ffa_winner_leave(ppu_context*) {}
extern "C" void jsp_ffa_winner_place_enter(uint32_t, uint32_t) {}
extern "C" void jsp_ffa_winner_place_leave(void) {}
#endif   // JSP_US_CODE
