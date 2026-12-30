/* A battle unit built into a running match, for the extra Supports of Free For All (feat_four_supports.cpp).
 *
 * jsp_spawn_build does for one unit what the battle builder func_000ED344 does for each team member (0x000ED4DC ..
 * 0x000ED768): for each part of the unit's character-manager child (child +0x1C parts, list at child +0x14: nodes
 * {+0 first, +4 next, +8 part object}) it fills the builder's 0x50-byte unit description and calls
 * func_0005B208(units object = func_00140D74(M), description). Description words (builder frame r1+0x70):
 * +00 team, +04 unit, +08 part, +0C role (record +8), +10 member, +14 character, +18 character (-158 above 0xC7),
 * +1C child, +20 record +1C, +24 record +20, +28 part object, +2C record +50, +30 fighter number (or -1), +34 health,
 * +38 100, +3C record +6C, +40 record +5C, +44 record +24, +48 record +68, +4C record +74 & 1.
 * Health (world +4 not 4 / 5): (int)(char info +0x14 * (record +0x60 * float at TOC-0x51E8)); char info =
 * func_00442F68(func_0044285C, character). The part object's virtual +0x50 is called first (as the builder does).
 *
 * Also here: the once-a-frame call the extra Supports get (jsp_unit_seq) and the moment before the effects are taken down.
 * Offline only: nothing here runs in a rollback run or an online session (jsp_session_on). US disc addresses. */
#include "ppu_recomp.h"
#include "jsp_region.h"
#if JSP_US_CODE
#include <cstdint>
#include <cstdio>
#include <cstring>

extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern "C" void ps3_indirect_call_to(ppu_context* ctx, uint32_t target);
extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" __attribute__((weak)) void jsp_sup4_tick(ppu_context* ctx, int match_runs);      /* feat_four_supports.cpp */
extern "C" __attribute__((weak)) void jsp_sup4_close_characters(ppu_context* ctx);

namespace {
constexpr uint32_t kToc = 0x008D3888u;
bool ok(uint32_t p) { return p >= 0x10000u && p < 0x30000000u; }
bool offline() { return !(jsp_session_on && jsp_session_on()); }
void drain(ppu_context* c) { while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = 0; f(c); } }

/* the game functions run on a copy of the caller's registers; build_unit gives it a frame of its own below the caller's */
ppu_context g_c;
uint32_t call(void (*fn)(ppu_context*), uint32_t a3, uint32_t a4 = 0, uint32_t a5 = 0)
{
    g_c.lr = 0; g_c.gpr[2] = kToc; g_c.gpr[3] = a3; g_c.gpr[4] = a4; g_c.gpr[5] = a5;
    fn(&g_c); drain(&g_c); g_c.gpr[2] = kToc;
    return (uint32_t)g_c.gpr[3];
}
void vcall(uint32_t obj, uint32_t slot)
{
    const uint32_t vt = ok(obj) ? vm_read32(obj) : 0u, d = ok(vt) ? vm_read32(vt + slot) : 0u;
    if (!ok(d)) return;
    g_c.lr = 0; g_c.gpr[3] = obj; g_c.ctr = vm_read32(d); g_c.gpr[2] = vm_read32(d + 4u);
    ps3_indirect_call_to(&g_c, vm_read32(d)); drain(&g_c); g_c.gpr[2] = kToc;
}
/* A unit's health object: unit object = *(func_0006216C + 0x18 + unit*4), its first entity pointer at +4, the health
 * part in entity slot 6 (class 0x00875198). 0 when the unit has no fighter. */
uint32_t unit_health(ppu_context* ctx, int u)
{
    ppu_context c = *ctx; c.lr = 0; c.gpr[3] = 0; c.gpr[4] = 0; c.gpr[5] = 0; func_0006216C(&c); drain(&c);
    const uint32_t U = (uint32_t)c.gpr[3], uo = ok(U) ? vm_read32(U + 0x18 + 4u * (uint32_t)u) : 0u, ent = ok(uo) ? vm_read32(uo + 4) : 0u;
    if (!ok(ent) || vm_read32(ent) != 0x00876538u) return 0;
    const uint32_t tab = vm_read32(ent + 0x14), h = ok(tab) ? vm_read32(tab + 4 * 6) : 0u;
    return ok(h) && vm_read32(h) == 0x00875198u ? h : 0u;
}
}

/* the character loaded as child child_n of character manager cm becomes battle unit `unit` (rec: its unit record); answers the number of parts built */
extern "C" int jsp_spawn_build(ppu_context* ctx, uint32_t cm, uint32_t rec, int unit, int child_n)
{
    if (!offline()) return 0;
    g_c = *ctx;
    g_c.gpr[1] = (ctx->gpr[1] - 0x800u) & ~0xFull;
    const uint32_t D = (uint32_t)g_c.gpr[1] + 0x70u;     /* the description, inside our frame (callees write below r1) */
    const uint32_t M = call(func_0014047C, 0), W = call(func_00030A14, 0), units = call(func_00140D74, M);
    const uint32_t child = vm_read32(cm + 0x14 + 4u * (uint32_t)child_n);
    if (!ok(child) || !ok(units) || !ok(W)) { std::printf("[unitbuild] no child / units (%08X %08X)\n", child, units); std::fflush(stdout); return 0; }
    const uint32_t wmode = vm_read32(W + 4);
    if (wmode == 2) return 0;                            /* the builder does this mode in another way */
    const int parts = (int)vm_read32(child + 0x1C);
    int built = 0;
    for (int part = 0; part < parts; part++) {
        uint32_t node = vm_read32(child + 0x14);
        for (int k = 0; k < part && ok(node); k++) node = vm_read32(node + 4);
        if (!ok(node)) break;
        const uint32_t pobj = vm_read32(node + 8);
        if (!pobj) continue;
        const int chr = (int16_t)(vm_read32(rec) >> 16);
        const uint32_t ci = call(func_00442F68, call(func_0044285C, 0), (uint32_t)chr);
        for (uint32_t k = 0; k < 0x50; k += 4) vm_write32(D + k, 0);
        vm_write32(D + 0x00, (uint32_t)(unit & 1)); vm_write32(D + 0x04, (uint32_t)unit); vm_write32(D + 0x08, (uint32_t)part);
        vm_write32(D + 0x0C, vm_read32(rec + 8)); vm_write32(D + 0x10, 2u); vm_write32(D + 0x14, (uint32_t)chr);
        vm_write32(D + 0x18, (uint32_t)(chr > 0xC7 ? chr - 158 : chr)); vm_write32(D + 0x1C, (uint32_t)child_n);
        vm_write32(D + 0x28, pobj); vm_write32(D + 0x2C, vm_read32(rec + 0x50)); vm_write32(D + 0x30, 0xFFFFFFFFu);
        if (wmode != 0 && (wmode == 5 || wmode == 4 || (vm_read32(W + 0x2C) & 8))) {
            vm_write32(D + 0x34, vm_read32(ci + 0x14)); vm_write32(D + 0x38, vm_read32(rec + 0x60));
        } else {
            const uint32_t cb = vm_read32(kToc - 0x51E8u); float c; std::memcpy(&c, &cb, 4);
            const float hp = (float)(int32_t)vm_read32(ci + 0x14) * ((float)(int32_t)vm_read32(rec + 0x60) * c);
            vm_write32(D + 0x34, (uint32_t)(int32_t)hp); vm_write32(D + 0x38, 0x64);
        }
        vm_write32(D + 0x3C, vm_read32(rec + 0x6C)); vm_write32(D + 0x40, vm_read32(rec + 0x5C));
        vm_write32(D + 0x44, vm_read32(rec + 0x24)); vm_write32(D + 0x48, vm_read32(rec + 0x68));
        vm_write32(D + 0x4C, vm_read32(rec + 0x74) & 1u);
        vcall(pobj, 0x50);
        vm_write32(D + 0x20, vm_read32(rec + 0x1C)); vm_write32(D + 0x24, vm_read32(rec + 0x20));
        call(func_0005B208, units, D);
        built++;
    }
    std::printf("[unitbuild] unit %d (child %d): %d of %d parts built\n", unit, child_n, built, parts); std::fflush(stdout);
    return built;
}
/* func_000C61A4(factory, id, target, r6, r7, r8, delay): sends message id to entity target; factory = *(*(TOC - 0x71AC)) */
extern "C" void jsp_spawn_post(ppu_context* ctx, uint32_t id, uint32_t target)
{
    const uint32_t fp = vm_read32(kToc - 0x71ACu), F = ok(fp) ? vm_read32(fp) : 0u;
    if (!ok(F)) return;
    ppu_context c = *ctx; c.lr = 0; c.gpr[3] = F; c.gpr[4] = id; c.gpr[5] = target; c.gpr[6] = target;   /* the game's own sends to one entity carry its id in both */
    c.gpr[7] = 0; c.gpr[8] = 0; c.gpr[9] = 0;
    func_000C61A4(&c); drain(&c);
}
/* the battle object of the match at hand, 0 = none */
extern "C" uint32_t jsp_spawn_battle(void)
{
    const uint32_t mp = vm_read32(kToc - 0x3F9Cu), M = ok(mp) ? vm_read32(mp) : 0u;
    uint32_t B = ok(M) ? vm_read32(M + 4) : 0u;
    if (!B && ok(M)) { const uint32_t m0 = vm_read32(M); B = ok(m0) ? vm_read32(m0 + 0x54) : 0u; }
    return B;
}
/* func_0044522C (the game's main thread, every frame) is entered; called by feat_3v3.cpp, which has the hook there */
extern "C" void jsp_unit_seq(ppu_context* ctx)
{
    if (!jsp_sup4_tick || !offline()) return;
    const uint32_t h0 = unit_health(ctx, 0), h1 = unit_health(ctx, 1);
    jsp_sup4_tick(ctx, ok(h0) && ok(h1) && ((vm_read32(h0 + 0xA8) == 0 && vm_read32(h1 + 0xA8) == 0) || vm_read32(0x0094DEC4u) == 11u));   /* from the intros on */
}
/* func_00399AA0 (the effect manager is taken down): when the game is closed during a match, the extra Supports' effect packs go first */
extern "C" void jsp_unit_fx_down_enter(ppu_context* ctx) { if (jsp_sup4_close_characters && offline()) jsp_sup4_close_characters(ctx); }
extern "C" void jsp_unit_noop_leave(ppu_context*) {}
#endif   // JSP_US_CODE
