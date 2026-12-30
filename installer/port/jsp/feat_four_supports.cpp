/* Four Supports in one match: a second set of the tables that hold a loaded character.
 *
 * The game has room for six characters in a match, four fighters and two Supports, in five tables that all end at six:
 *   - the character manager CM (battle object +0x1C, 0x48 bytes, func_000D5564): six children, resource object at +0x2C
 *   - the resource object (0x658 bytes, func_000D7C74): six entries of 0x30 bytes at +0x3F0
 *   - the character data manager (loader +0x3C, 0x16C bytes, func_00417964): six places, groups 3 .. 8
 *   - the place manager (loader +0x48, 0x184 bytes, func_00414448): four fighter and two Support places, groups 16 .. 21
 *   - the effect packs' keys (0 .. 5)
 * This makes one more of each with the game's own set-up functions, and the memory areas (heaps) for two more Supports.
 * The new character manager's children and their model nodes carry the new resource object, so the functions that work on
 * them get it by themselves. Those functions ask the loader (func_0042D018) for the two managers; while one of them works on
 * the new resource object, the loader's answer is a copy with the new managers in it. The game runs its own character
 * manager through its virtual functions (each frame, when it is drawn and so on); the new one gets the same calls right after.
 *
 * Offline only. FOUR_SUP_TEST=<character>,<character> (test only): loads these two as extra Supports of side 1 and side 2. */
#include "jsp_region.h"
#if JSP_US_CODE   // addresses and functions of the US disc; its callers reach it through weak symbols
#include "ppu_recomp.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <windows.h>

extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern "C" void ps3_indirect_call(ppu_context* ctx);
extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" int jsp_spawn_build(ppu_context* ctx, uint32_t cm, uint32_t rec, int unit, int child_n);   // jsp_unit_build.cpp
extern "C" void jsp_spawn_post(ppu_context* ctx, uint32_t id, uint32_t target);
extern "C" uint32_t jsp_spawn_battle(void);
void jsp_sup4_intro_end(ppu_context* ctx);   // feat_four_supports_intro.cpp
__attribute__((weak)) int jsp_sup4_chosen(int side);   // feat_four_supports_select.cpp: what the players picked
__attribute__((weak)) int jsp_sup4_chosen_skill(int side);   // and with which of the character's Support skills

namespace {
constexpr uint32_t kToc = 0x008D3888u;
bool ok(uint32_t p) { return p >= 0x00010000u && p < 0x30000000u; }

struct Set2 { uint32_t cm, res, places, chars, loader, rec[2]; int32_t ent[2]; int parts[2]; bool live; uint32_t own_places = 0; };   /* ent: entity number of the extra Support of side 0 / 1, -1 = none */
Set2 g2 = { 0, 0, 0, 0, 0, { 0, 0 }, { -1, -1 }, false };

uint32_t gcall(ppu_context* base, void (*fn)(ppu_context*), uint32_t a3, uint32_t a4 = 0, uint32_t a5 = 0, uint32_t a6 = 0, uint32_t a7 = 0, uint32_t a8 = 0, uint32_t a9 = 0)
{
    ppu_context c = *base; c.lr = 0; c.gpr[1] = (base->gpr[1] - 0x800u) & ~0xFull; c.gpr[2] = kToc;
    c.gpr[3] = a3; c.gpr[4] = a4; c.gpr[5] = a5; c.gpr[6] = a6; c.gpr[7] = a7; c.gpr[8] = a8; c.gpr[9] = a9;
    fn(&c); while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = 0; f(&c); }
    return (uint32_t)c.gpr[3];
}
/* fighters 0 and 1 have the game's own Supports, 2 and 3 the extra ones (FOUR_SUP_SWAP=1, test: the other way round) */
bool hears_extra(int u) { static const bool swapped = std::getenv("FOUR_SUP_SWAP") != nullptr; return (u >= 2) != swapped; }
uint32_t galloc(ppu_context* ctx, uint32_t size) { const uint32_t p = gcall(ctx, func_00717C2C, size); if (ok(p)) std::memset(vm_base + p, 0, size); return ok(p) ? p : 0u; }
uint32_t loader() { const uint32_t p = vm_read32(kToc + 0x54CCu); return ok(p) ? vm_read32(p) : 0u; }
uint32_t heap_table() { const uint32_t p = vm_read32(kToc + 0x5864u); return ok(p) ? vm_read32(p) : 0u; }

/* the heaps made so far: given back when the game changes its memory layout (after the match) or before a new set */
uint32_t pool[12]; int pool_n = 0;
/* a heap of the same kind and size as the game's own for this group (three of them: normal memory, video memory, shared) */
uint32_t make_heap(ppu_context* ctx, uint32_t like)
{
    const uint32_t h = galloc(ctx, 0x2030); if (!h) return 0;
    gcall(ctx, func_0043DEE8, h);
    /* memory type 2 is the main memory the graphics chip reads: the skinned models' vertex buffers (func_00520FB0, no check
     * for a full pool) need all of it, so the second set's part of that kind goes to video memory (type 3) */
    const uint32_t type = vm_read32(like + 8);
    if (type == 2) gcall(ctx, func_0043D7A0, h, 3, vm_read32(like), vm_read32(like + 4));
    if (!vm_read32(h + 0x0C)) gcall(ctx, func_0043D7A0, h, type, vm_read32(like), vm_read32(like + 4));
    if (!vm_read32(h + 0x0C)) return 0;
    if (pool_n < 12) pool[pool_n++] = h;
    return h;
}
void free_heaps(ppu_context* ctx, const char* why)
{
    if (!pool_n) return;
    for (int i = 0; i < pool_n; i++) { gcall(ctx, func_0043D748, pool[i]); gcall(ctx, func_00717B9C, pool[i]); }
    std::printf("[sup4] %d heaps given back (%s)\n", pool_n, why); std::fflush(stdout); pool_n = 0;
}
/* a virtual function of a game object */
void vcall(ppu_context* ctx, uint32_t obj, uint32_t slot)
{
    const uint32_t vt = ok(obj) ? vm_read32(obj) : 0u, fd = ok(vt) ? vm_read32(vt + slot) : 0u;
    if (!ok(fd)) return;
    ppu_context c = *ctx; c.lr = 0; c.gpr[1] = (ctx->gpr[1] - 0x800u) & ~0xFull; c.gpr[3] = obj; c.ctr = vm_read32(fd); c.gpr[2] = vm_read32(fd + 4);
    ps3_indirect_call(&c); while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = nullptr; f(&c); }
}
/* one place of a manager, with heaps of its own: the group's three heaps are put into the game's table only for this call */
bool make_place(ppu_context* ctx, uint32_t mgr, uint32_t group)
{
    const uint32_t t = heap_table() + 12u * group; uint32_t old[3], mine[3];
    for (int k = 0; k < 3; k++) { old[k] = vm_read32(t + 4 * k); mine[k] = ok(old[k]) ? make_heap(ctx, old[k]) : 0u;
        std::printf("[sup4] group %u kind %d: heap %08X, %08X bytes at %08X\n", group, k, mine[k], mine[k] ? vm_read32(mine[k]) : 0u, mine[k] ? vm_read32(mine[k] + 0x0C) : 0u);
        if (!mine[k]) { std::fflush(stdout); return false; } }
    for (int k = 0; k < 3; k++) vm_write32(t + 4 * k, mine[k]);
    gcall(ctx, func_00423F14, mgr, group);
    for (int k = 0; k < 3; k++) vm_write32(t + 4 * k, old[k]);
    return true;
}
bool make_set(ppu_context* ctx, uint32_t CM)
{
    const uint32_t L = loader();
    free_heaps(ctx, "before a new set");
    if (!ok(L) || !ok(CM)) return false;
    /* the character data manager as func_00417964 makes it, but with two places instead of six */
    const uint32_t cd = galloc(ctx, 0x16C); if (!cd) return false;
    gcall(ctx, func_00424880, cd, 0x12);
    vm_write32(cd, vm_read32(kToc + 0x5164u));
    for (int i = 0; i < 6; i++) vm_write32(cd + 0x1C + 0x24 * i + 0x14, 0xFFFFFFFFu);
    const uint32_t pm = galloc(ctx, 0x184); if (!pm) return false;
    gcall(ctx, func_00414448, pm);
    if (!make_place(ctx, cd, 3) || !make_place(ctx, cd, 4) || !make_place(ctx, pm, 20) || !make_place(ctx, pm, 21)) return false;
    const uint32_t l2 = galloc(ctx, 0x100), cm2 = galloc(ctx, 0x48); if (!l2 || !cm2) return false;
    gcall(ctx, func_000D5564, cm2);
    g2.res = vm_read32(cm2 + 0x2C); g2.places = pm; g2.chars = cd; g2.loader = l2;
    for (int k = 0; k < 2; k++) { g2.rec[k] = galloc(ctx, 0x94); if (!g2.rec[k]) return false; }
    if (!ok(g2.res)) return false;
    for (uint32_t w = 4; w < 0x14; w += 4) vm_write32(cm2 + w, vm_read32(CM + w));
    g2.cm = cm2; g2.own_places = vm_read32(L + 0x48); g2.live = true;
    std::printf("[sup4] second set: characters %08X (game's %08X), resources %08X, places %08X, data %08X\n", cm2, CM, g2.res, pm, cd); std::fflush(stdout);
    return true;
}

/* ---- the loader's answer while a function works on the second resource object ---- */
thread_local int t_depth = 0; thread_local bool t_two[32];
}  // namespace

extern "C" void jsp_sup4_res_enter(ppu_context* ctx)
{
    const int d = t_depth++;
    if (d < 32) t_two[d] = g2.live && (uint32_t)ctx->gpr[3] == g2.res;
}
/* the two functions of a character's part that take its files from the loader themselves (part +0xC = the character, its +0x20 = its resource object) */
extern "C" void jsp_sup4_part_enter(ppu_context* ctx)
{
    const int d = t_depth++; const uint32_t part = (uint32_t)ctx->gpr[3], c = g2.live && ok(part) ? vm_read32(part + 0xC) : 0u;
    if (d < 32) t_two[d] = ok(c) && vm_read32(c + 0x20) == g2.res;
}
extern "C" void jsp_sup4_res_leave(ppu_context*) { if (t_depth > 0) t_depth--; }
extern "C" void jsp_sup4_loader_enter(ppu_context*) {}
extern "C" void jsp_sup4_loader_leave(ppu_context* ctx)
{
    const int d = t_depth;
    if (d <= 0 || d > 32 || !t_two[d - 1]) return;
    const uint32_t L = (uint32_t)ctx->gpr[3];
    std::memcpy(vm_base + g2.loader, vm_base + L, 0xA4);
    vm_write32(g2.loader + 0x3C, g2.chars); vm_write32(g2.loader + 0x48, g2.places);
    ctx->gpr[3] = g2.loader;
}

/* ---- the game's calls to its character manager, repeated for the second one ---- */
namespace {
thread_local ppu_context t_cm; thread_local bool t_cm_on = false;
void cm_enter(ppu_context* ctx)
{
    t_cm_on = false;
    if (!g2.live || (uint32_t)ctx->gpr[3] == g2.cm) return;
    const uint32_t B = jsp_spawn_battle();
    if (!ok(B) || (uint32_t)ctx->gpr[3] != vm_read32(B + 0x1C)) return;
    t_cm = *ctx; t_cm_on = true;
}
void cm_leave(void (*fn)(ppu_context*))
{
    if (!t_cm_on) return;
    t_cm_on = false;
    const uint32_t CM = (uint32_t)t_cm.gpr[3];
    for (uint32_t w = 4; w < 0x14; w += 4) vm_write32(g2.cm + w, vm_read32(CM + w));
    ppu_context c = t_cm; c.lr = 0; c.gpr[3] = g2.cm;
    fn(&c); while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = 0; f(&c); }
}
}  // namespace
extern "C" void jsp_sup4_cm_enter(ppu_context* ctx) { cm_enter(ctx); }
extern "C" void jsp_sup4_cm_tick_leave(ppu_context*) { cm_leave(func_000D4B60); }
extern "C" void jsp_sup4_cm_draw_leave(ppu_context*) { cm_leave(func_000D513C); }
extern "C" void jsp_sup4_cm_v48_leave(ppu_context*) { cm_leave(func_000D4D6C); }
extern "C" void jsp_sup4_cm_v50_leave(ppu_context*) { cm_leave(func_000D50E8); }

/* ---- who may call whom ----
 * A call (L2) is message 0x2E to everyone on the caller's side; each Support's own part (class 0x00875098, func_0007F460)
 * decides whether he comes, and keeps his own cooldown and his caller. With two Supports on a side each one only hears the
 * call of the fighter he belongs to: the game's own Support the side's first fighter (unit 0 / 1), the extra one the second
 * (unit 2 / 3). For the others the message is given a number the part does not know while it looks at it. */
namespace {
thread_local uint32_t t_msg = 0;
int unit_of(ppu_context* ctx, uint32_t ent)
{
    const uint32_t U = gcall(ctx, func_0006216C, 0);
    for (int u = 0; u < 4 && ok(U); u++) { const uint32_t uo = vm_read32(U + 0x18 + 4u * (uint32_t)u);
        for (int k = 0; k < 4 && ok(uo); k++) { const uint32_t e = vm_read32(uo + 4 + 4 * k); if (ok(e) && vm_read32(e + 4) == ent) return u; } }
    return -1;
}
}  // namespace
extern "C" __attribute__((weak)) int jsp_ffa_unit_down(int u);   /* feat_ffa.cpp */
extern "C" void jsp_sup4_call_enter(ppu_context* ctx)
{
    t_msg = 0;
    const uint32_t part = (uint32_t)ctx->gpr[3], msg = (uint32_t)ctx->gpr[4];
    if (!ok(part) || !ok(msg) || vm_read32(msg + 8) != 0x2Eu) return;
    if (jsp_ffa_unit_down) {   /* Free For All: who is knocked out or out of the match calls nobody (FFA_DOWN_CALLS=1, test: he does) */
        static const bool allow = std::getenv("FFA_DOWN_CALLS") != nullptr;
        const int c = unit_of(ctx, vm_read32(msg + 0xC));
        if (c >= 0 && jsp_ffa_unit_down(c)) {
            static int told = 0; if (told++ < 40) { std::printf("[sup4] call by unit %d, who is knocked out: %s\n", c, allow ? "let through" : "refused"); std::fflush(stdout); }
            if (!allow) { vm_write32(msg + 8, 0x7F); t_msg = msg; return; } } }
    if (!g2.live) return;
    const uint32_t e = vm_read32(part + 8), me = ok(e) ? vm_read32(e + 4) : 0xFFFFFFFFu;
    const bool extra = (int32_t)me == g2.ent[0] || (int32_t)me == g2.ent[1];
    const int u = unit_of(ctx, vm_read32(msg + 0xC));
    if (u < 0) return;
    const bool mine = extra == hears_extra(u);
    static int logs = 0; if (logs++ < 200) { std::printf("[sup4] call by unit %d: Support entity %u (%s) %s\n", u, me, extra ? "extra" : "own", mine ? "hears it" : "does not"); std::fflush(stdout); }
    if (mine) return;
    vm_write32(msg + 8, 0x7F); t_msg = msg;
}
/* func_00063284(message, sender, unit, a, b, c): a message to one battle unit. Units 4 and 5 are the sides' Supports; what
 * they are told, the side's extra Support is told too (the call, the start and the end of a scene, and so on). */
/* The player's own part of the HUD (class 0x00879EA0, one per viewer) shows the side's Support. For a viewer whose Support is
 * the extra one:
 *   - func_0005D080 fills the part's data each frame and asks func_00062C50 for the Support's timer (return address
 *     0x0005D818, the viewer's unit in r16), which asks func_000628F4 for the unit's entity: the answer is the extra one
 *   - the part's picture of unit 4 / 5 (+0x44 + 4 * unit, made from the character's own files by func_0011A980) is made
 *     from the extra Support's files instead; the part frees it like its own */
namespace { thread_local int t_ask = -1; }
extern "C" void jsp_sup4_timer_enter(ppu_context* ctx)
{
    t_ask = -1;
    if (!g2.live || (uint32_t)ctx->lr != 0x00062C7Cu || (uint32_t)vm_read64((uint32_t)ctx->gpr[1] + 0x90u) != 0x0005D818u) return;
    const int u = (int)(int32_t)ctx->gpr[16], s = (int)(int32_t)ctx->gpr[3] - 4;
    if (u >= 0 && u < 4 && (s == 0 || s == 1) && g2.ent[s] >= 0 && hears_extra(u)) t_ask = s;
}
extern "C" void jsp_sup4_timer_leave(ppu_context* ctx)
{
    const int s = t_ask; t_ask = -1;
    if (s < 0) return;
    ctx->gpr[3] = (uint64_t)(int64_t)g2.ent[s];
}
/* part: the HUD part, with its data already in place (feat_ffa_bars.cpp calls this) */
extern "C" void jsp_sup4_portrait(ppu_context* ctx, uint32_t part)
{
    /* the part starts with the pictures of the game's own Supports; a player who is out changes to other fighters' */
    struct Shown { uint32_t part, pic; bool extra; }; static Shown shown[4][2];   /* pic: the one made here last */
    if (!g2.live) return;
    const int u = (int)(int32_t)vm_read32(part + 0x118), s = (int)(int32_t)vm_read32(part + 0x124) - 4;
    if (u < 0 || u > 3 || (s != 0 && s != 1) || g2.ent[s] < 0) return;
    const bool want = hears_extra(u);
    const uint32_t at = part + 0x44u + 4u * (uint32_t)(4 + s), old = vm_read32(at);
    if (!ok(old)) return;
    Shown* k = nullptr;
    for (Shown (&q)[2] : shown) if (q[s].part == part) k = &q[s];
    if ((k && k->pic == old ? k->extra : false) == want) return;
    if (!k) for (Shown (&q)[2] : shown) if (!q[s].part || vm_read32(q[s].part) != vm_read32(part)) { k = &q[s]; break; }
    if (!k) k = &shown[0][s];
    const uint32_t places = want ? g2.places : g2.own_places; if (!ok(places)) return;
    const uint32_t d = gcall(ctx, func_00413118, places, (uint32_t)(4 + s), 0xA), i = gcall(ctx, func_00413098, places, (uint32_t)(4 + s), 0);
    *k = { part, old, want };
    if (!ok(d) || !i) { std::printf("[sup4] no picture for the Support of unit %d (%08X, %08X)\n", u, d, i); return; }
    const uint32_t h = galloc(ctx, 0x34); if (!h) return;
    gcall(ctx, func_0051B718, h);
    const uint32_t mem = gcall(ctx, func_0051B4F8, 0);
    gcall(ctx, func_0051CF8C, h, d + vm_read32(d + 0x10), 0, i + vm_read32(i + 0x10), mem);
    vm_write32(at, h); k->pic = h;
    const uint32_t lay = vm_read32(part + 0x1C);
    if (ok(lay)) gcall(ctx, func_0032ADB8, lay, 5, gcall(ctx, func_0051B660, h, 0));     /* on screen already: the new picture now */
    vcall(ctx, old, 4);
    std::printf("[sup4] unit %d sees the %s Support's picture (%08X)\n", u, want ? "extra" : "own", d);
}

/* A message to unit 4 / 5 (a side's Support) goes to the extra one too. While the side stands for one player only (the Victory Burst's
 * scene: 0x3C = take part, 0x3D = it is over), that player's own Support gets it, and the other one stays out of sight as
 * the other side does (0x30 with 1, then 0). */
extern "C" __attribute__((weak)) int jsp_ffa_solo_owner(void);   /* feat_ffa.cpp */
namespace { struct ToUnit { uint32_t msg, from, a, b, c; int side; }; thread_local ToUnit t_unit = { 0, 0, 0, 0, 0, -1 };
bool other_gets(uint32_t& msg, uint32_t& a) { if (msg != 0x3C && msg != 0x3D) return false; a = msg == 0x3C ? 1u : 0u; msg = 0x30; return true; } }
extern "C" void jsp_sup4_unit_enter(ppu_context* ctx)
{
    const int u = (int)(int32_t)ctx->gpr[5];
    t_unit.side = g2.live && (u == 4 || u == 5) && g2.ent[u - 4] >= 0 ? u - 4 : -1;
    if (t_unit.side < 0) return;
    t_unit.msg = (uint32_t)ctx->gpr[3]; t_unit.from = (uint32_t)ctx->gpr[4];
    t_unit.a = (uint32_t)ctx->gpr[6]; t_unit.b = (uint32_t)ctx->gpr[7]; t_unit.c = (uint32_t)ctx->gpr[8];
    const int own = jsp_ffa_solo_owner ? jsp_ffa_solo_owner() : -1;
    if (own < 0 || own > 3 || (own & 1) != t_unit.side) return;
    uint32_t msg = t_unit.msg, a = t_unit.a; const bool told = other_gets(msg, a);
    if (own < 2) { if (told) { t_unit.msg = msg; t_unit.a = a; } else t_unit.side = -1; }
    else if (told) { ctx->gpr[3] = msg; ctx->gpr[6] = a; }
    else ctx->gpr[5] = (uint64_t)(int64_t)-1;                      /* nobody: the function returns at once */
}
extern "C" void jsp_sup4_unit_leave(ppu_context* ctx)
{
    const ToUnit t = t_unit; t_unit.side = -1;
    if (t.side < 0) return;
    const uint32_t fp = vm_read32(kToc - 0x7130u), F = ok(fp) ? vm_read32(fp) : 0u;
    if (ok(F)) gcall(ctx, func_000C61A4, F, t.msg, t.from, (uint32_t)g2.ent[t.side], t.a, t.b, t.c);
}
extern "C" void jsp_sup4_call_leave(ppu_context*) { if (t_msg) { vm_write32(t_msg + 8, 0x2E); t_msg = 0; } }

/* ---- one match: ask for the two characters, wait for them on the loading screen, build them, clear up ---- */
namespace {
int t_chr[2] = { -1, -1 };       /* the extra Supports' characters: side 1's (for the third fighter), side 2's (for the fourth) */
int g_step = 0;                  /* 0 nothing, 1 loading, 2 loaded and set up, 3 built */
unsigned long long g_t0 = 0;
unsigned long long g_moved = 0, g_own = 0;   /* when the last file came, when the game's own characters were ready */
int g_files = 0;
bool wanted()
{
    static const char* const list = std::getenv("FOUR_SUP_TEST");
    if (jsp_session_on && jsp_session_on()) return false;
    if (!list) { for (int k = 0; k < 2; k++) t_chr[k] = jsp_sup4_chosen ? jsp_sup4_chosen(k) : -1; return t_chr[0] >= 0 || t_chr[1] >= 0; }
    std::sscanf(list, "%d,%d", &t_chr[0], &t_chr[1]);
    return t_chr[0] >= 0 || t_chr[1] >= 0;
}
uint32_t rules() { const uint32_t p = vm_read32(kToc - 0x7A90u), W = ok(p) ? vm_read32(p) : 0u; return ok(W) ? W : 0u; }
bool begin(ppu_context* ctx, uint32_t CM)
{
    const uint32_t W = rules(); if (!W) return false;
    g_t0 = GetTickCount64(); g_moved = g_own = 0; g_files = 0;
    if (!make_set(ctx, CM)) { std::printf("[sup4] the second set could not be made\n"); std::fflush(stdout); return false; }
    g2.ent[0] = g2.ent[1] = -1;
    for (int s = 0; s < 2; s++) { if (t_chr[s] < 0) continue;
        const uint32_t rec = g2.rec[s], own = W + 0x60 + 0x94u * (uint32_t)(4 + s), ch = vm_read32(g2.cm + 0x14 + 4 * s), en = g2.res + 0x3F0 + 0x30u * (uint32_t)(4 + s);
        std::memcpy(vm_base + rec, vm_base + own, 0x94); vm_write32(rec, (uint32_t)t_chr[s] << 16);
        /* +4 = the Support skill: it names the pack with the place's files (moves, name plate), so it has to be this character's (as func_0018B00C reads it) */
        const uint32_t info = gcall(ctx, func_00442F68, gcall(ctx, func_0044285C, 0), (uint32_t)t_chr[s]);
        const int skill = !std::getenv("FOUR_SUP_TEST") && jsp_sup4_chosen_skill ? jsp_sup4_chosen_skill(s) : 0;
        if (ok(info)) vm_write32(rec + 4, vm_read32(info + 0x1C + 4u * (uint32_t)skill));
        std::printf("[sup4] character %d: Support skill %d = %u (the other Support's: %u)\n", t_chr[s], skill, vm_read32(rec + 4), vm_read32(own + 4));
        const uint32_t inf = gcall(ctx, func_000D4A04, CM, (uint32_t)(4 + s));      /* the entry's place and unit number, as the game's Support has them */
        if (ok(inf)) gcall(ctx, func_000D4A30, g2.cm, (uint32_t)(4 + s), inf);
        gcall(ctx, func_000D2F5C, ch, (uint32_t)(4 + s), rec);
        vm_write32(en + 0x18, (uint32_t)(6 + s)); }              /* effect packs: the keys after the game's six */
    vm_write32(g2.cm + 0x30, 2); vm_write32(g2.res + 0x654, 0); vm_write32(g2.res + 0x650, 1); vm_write32(g2.res + 0x64C, 0);
    std::printf("[sup4] characters %d and %d asked for (%llu ms)\n", t_chr[0], t_chr[1], GetTickCount64() - g_t0); std::fflush(stdout);
    return true;
}
bool loaded()
{
    if (vm_read32(g2.res + 0x64C) == 0) return false;
    for (int s = 0; s < 2; s++) if (t_chr[s] >= 0 && vm_read32(g2.res + 0x3F0 + 0x30u * (uint32_t)(4 + s) + 8) == 0) return false;
    return true;
}
/* how many files of the second set are there: the character data's three and the place's seven of each entry */
int files_in(ppu_context* ctx)
{
    int n = 0;
    for (int s = 0; s < 2; s++) { const uint32_t en = g2.res + 0x3F0 + 0x30u * (uint32_t)(4 + s), id = vm_read32(en + 0x10), pl = vm_read32(en + 0x14);
        if (t_chr[s] < 0) continue;
        for (uint32_t k = 0; k < 3; k++) n += id < 6 && gcall(ctx, func_00424230, g2.chars, 3 * id + k) ? 1 : 0;
        for (uint32_t k = 0; k < 7; k++) n += pl < 6 && gcall(ctx, func_00424230, g2.places, 7 * pl + k) ? 1 : 0; }
    return n;
}
thread_local uint32_t t_mgr = 0, t_entry = 0;
}  // namespace
/* func_000D4C18(character manager, entry, record): the match's team set-up asks for a character. The game's own Supports are
 * entries 4 and 5; after the last of them the extra ones are asked for. */
extern "C" void jsp_sup4_close(ppu_context* ctx);
extern "C" void jsp_sup4_add_enter(ppu_context* ctx) { t_mgr = (uint32_t)ctx->gpr[3]; t_entry = (uint32_t)ctx->gpr[4]; }
extern "C" void jsp_sup4_add_leave(ppu_context* ctx)
{
    if (t_entry != 5) return;
    jsp_sup4_close(ctx);   /* another match without the menus in between: the last one's are still there */
    if (!wanted()) return;
    g_step = begin(ctx, t_mgr) ? 1 : 0;
}
/* func_000D4F44(character manager): are all characters loaded? The loading screen waits for the extra ones too. */
extern "C" void jsp_sup4_ready_enter(ppu_context* ctx) { t_mgr = (uint32_t)ctx->gpr[3]; }
extern "C" void jsp_sup4_ready_leave(ppu_context* ctx)
{
    if (!g2.live || t_mgr == g2.cm || (uint32_t)ctx->gpr[3] == 0 || g_step != 1) return;
    const unsigned long long ms = GetTickCount64() - g_t0;
    if (!loaded()) {
        const int n = files_in(ctx) + (int)vm_read32(g2.res + 0x650);
        if (!g_own) g_own = ms + 1;
        if (n != g_files) { g_files = n; g_moved = ms; }
        if (ms - g_moved < 40000) { ctx->gpr[3] = 0; return; }      /* a slow disc is waited for, as the game waits for its own files */
        std::printf("[sup4] nothing new for 40 s: the match starts without them (%d files and steps, state %d)\n", n, (int)vm_read32(g2.res + 0x650)); std::fflush(stdout);
        g_step = 0; return;
    }
    for (int s = 0; s < 2; s++) { const uint32_t ch = vm_read32(g2.cm + 0x14 + 4 * s);
        if (t_chr[s] >= 0 && (vm_read32(vm_read32(vm_read32(ch + 0x2C))) & 2u) == 0) gcall(ctx, func_000D3440, ch); }
    g_step = 2;
    std::printf("[sup4] both loaded after %llu ms, %llu ms after the game's own\n", ms, g_own ? ms - g_own + 1 : 0ull); std::fflush(stdout);
}
/* func_000D521C(character manager): the match is taken down; the second set goes first. Two steps: the characters go before
 * the effects' manager is taken down (they take their effect packs out of it), their files after it (its effects still
 * point into them). */
namespace { Set2 g_files_left; bool g_left = false; }
extern "C" void jsp_sup4_close_characters(ppu_context* ctx)
{
    if (!g2.live) return;
    jsp_sup4_intro_end(ctx);
    vcall(ctx, g2.cm, 4);
    g_files_left = g2; g_left = true;
    g2 = Set2{ 0, 0, 0, 0, 0, { 0, 0 }, { -1, -1 }, false }; g_step = 0;
}
extern "C" void jsp_sup4_close(ppu_context* ctx)
{
    jsp_sup4_close_characters(ctx);
    if (!g_left) return;
    g_left = false;
    vcall(ctx, g_files_left.places, 4); vcall(ctx, g_files_left.chars, 4);
    gcall(ctx, func_00717B9C, g_files_left.loader); for (int k = 0; k < 2; k++) gcall(ctx, func_00717B9C, g_files_left.rec[k]);
    std::printf("[sup4] the second set is cleared\n"); std::fflush(stdout);
}
extern "C" void jsp_sup4_end_enter(ppu_context* ctx) { if ((uint32_t)ctx->gpr[3] != g2.cm) jsp_sup4_close(ctx); }
extern "C" void jsp_sup4_end_leave(ppu_context*) {}
/* for the intros (feat_four_supports_intro.cpp) */
int jsp_sup4_entity(int s) { return g2.live && s >= 0 && s < 2 ? g2.ent[s] : -1; }
extern "C" int jsp_sup4_entity_of(int s, int part) { return jsp_sup4_entity(s) >= 0 && part >= 0 && part < g2.parts[s] ? g2.ent[s] + part : -1; }
uint32_t jsp_sup4_character(int s) { const uint32_t c = g2.live && s >= 0 && s < 2 && g2.ent[s] >= 0 ? vm_read32(g2.cm + 0x14 + 4 * s) : 0u; return ok(c) ? c : 0u; }
uint32_t jsp_sup4_skill(int s) { return g2.live && s >= 0 && s < 2 ? vm_read32(g2.rec[s] + 4) : 0u; }
int jsp_sup4_character_number(int s) { return t_chr[s]; }
bool jsp_sup4_plate_files(ppu_context* ctx, int s, uint32_t f[3])
{
    const uint32_t pl = (uint32_t)(4 + s);
    f[0] = gcall(ctx, func_00413118, g2.places, pl, 0xA); f[1] = gcall(ctx, func_00412F98, g2.places, pl, 0); f[2] = gcall(ctx, func_00412F18, g2.places, pl, 0);
    return ok(f[0]) && f[1] && f[2];
}
void jsp_sup4_delete(ppu_context* ctx, uint32_t o) { if (ok(o)) vcall(ctx, o, 4); }
/* whose extra Support has this model (a start part's +0x3C): each child's model nodes are listed at its +0x14 */
extern "C" int jsp_sup4_side_of(uint32_t model)
{
    if (!g2.live || !ok(model)) return -1;
    for (int s = 0; s < 2; s++) { const uint32_t c = vm_read32(g2.cm + 0x14 + 4 * s), l = ok(c) ? vm_read32(c + 0x14) : 0u; if (!ok(c)) continue;
        if (vm_read32(c + 4) == model) return s;
        for (uint32_t n = 0; ok(l) && n < vm_read32(c + 0x1C) && n < 8; n++) if (vm_read32(l + 4 * n) == model) return s; }
    return -1;
}
/* func_0039B3A8(groups, table file): the effects' manager of a match is made. Rows of 8 bytes from +0x10, as many as the
 * header's first word says; byte +2 = how many characters a group has room for (6). The extra Supports are number 7 and 8:
 * without room for them their packs were written past the end. The file gets its own bytes back at once. */
namespace { uint32_t g_row[512]; int g_rows = 0; }
extern "C" void jsp_sup4_packs_enter(ppu_context* ctx)
{
    g_rows = 0;
    if ((uint32_t)ctx->lr != 0x0002F828u || !wanted()) return;
    const uint32_t t = gcall(ctx, func_0052A4AC, (uint32_t)ctx->gpr[4], 0); if (!t) return;
    for (uint32_t i = 0; i < vm_read32(t) && g_rows < 512; i++) { const uint32_t r = t + 0x10 + 8 * i; if (vm_read8(r + 2) == 6) { vm_write8(r + 2, 8); g_row[g_rows++] = r; } }
    std::printf("[sup4] effect packs: room for eight characters in %d of %d rows\n", g_rows, (int)vm_read32(t)); std::fflush(stdout);
}
extern "C" void jsp_sup4_packs_leave(ppu_context* ctx)
{
    while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = 0; f(ctx); }
    for (int i = 0; i < g_rows; i++) vm_write8(g_row[i] + 2, 6);
    g_rows = 0;
}
/* func_0043E644: the game is about to change its memory layout */
extern "C" void jsp_sup4_layout(ppu_context* ctx) { jsp_sup4_close(ctx); free_heaps(ctx, "new memory layout"); }

/* every frame of a match: the game's own fighters and Supports are there, the extra Supports are built once */
extern "C" void jsp_sup4_tick(ppu_context* ctx, int match_runs)
{
    { static int before = -1; static uint32_t said = 0;
      const uint32_t sp = vm_read32(kToc - 0x71E4u), next = ok(sp) ? vm_read32(sp + 0xB0) : 0u;
      if (match_runs != before && said++ < 40) { std::printf("[sup4] match runs %d, scene %u, step %d, next entity number %u\n", match_runs, vm_read32(0x0094DEC4u), g_step, next); std::fflush(stdout); }
      before = match_runs;
      /* "Fight again": nothing is loaded, but the game has built its characters anew and counts from the start */
      if (g2.live && g_step == 3 && next && (int32_t)next <= (g2.ent[0] > g2.ent[1] ? g2.ent[0] : g2.ent[1])) { g2.ent[0] = g2.ent[1] = -1; g_step = 2; } }
    if (!match_runs || g_step != 2 || !g2.live) return;
    g_step = 3;
    const uint32_t U = gcall(ctx, func_0006216C, 0);
    for (int s = 0; s < 2; s++) { if (t_chr[s] < 0) continue;
        const uint32_t uo = ok(U) ? vm_read32(U + 0x18 + 4u * (uint32_t)(4 + s)) : 0u;
        uint32_t keep[4]; for (int k = 0; k < 4; k++) keep[k] = ok(uo) ? vm_read32(uo + 4 + 4 * k) : 0u;
        const uint32_t sp = vm_read32(kToc - 0x71E4u), id = ok(sp) ? vm_read32(sp + 0xB0) : 0u;
        const int n = jsp_spawn_build(ctx, g2.cm, g2.rec[s], 4 + s, s);
        for (int k = 0; k < 4 && ok(uo); k++) vm_write32(uo + 4 + 4 * k, keep[k]);       /* unit 4 / 5 stays the game's own Support */
        for (int k = 0; k < n; k++) { jsp_spawn_post(ctx, 1, id + (uint32_t)k); jsp_spawn_post(ctx, 0, id + (uint32_t)k); }
        if (n > 0) { g2.ent[s] = (int32_t)id; g2.parts[s] = n; }
        std::printf("[sup4] character %d built: %d part(s), entity number %u\n", t_chr[s], n, id); }
    std::printf("[sup4] t=done\n"); std::fflush(stdout);
}
#endif   // JSP_US_CODE
