/* Free For All's Victory Burst gauge: an oval with a quarter for each player instead of the arc of two teams. The upper half
 * is red and blue, the lower half green and yellow, so each quarter lies next to its player's KO bar (feat_ffa_bars.cpp). Every
 * player's own mark goes from the middle to the bolt at the oval's end with that player's own meter (feat_ffa.cpp).
 *
 * With six players there is an arc for each pair, one below the other and all the same way round: red and blue, green and yellow,
 * purple and orange. Everything is drawn smaller.
 *
 * How: the arc between the KO bars is an object (class 0x0087A1E0) with one layout and two values, left and right. It gets a
 * twin, made and run with the game's own functions like the KO bars' twins. The game's arc hangs down in the middle, which is
 * the lower half of an oval: the twin shows it as it is, with green and yellow, and the game's own arc is drawn upside down
 * above it (four players only). All corners of a layout's pictures are worked out in func_0032EC14, so mirroring, size and place are changed there,
 * only while one of our objects draws. The colours come from feat_ffa_look.cpp.
 *
 * While a player's gauge is full the game shows "press R3" in the arc's place, and while a Burst runs the bolts that count its
 * time down: the oval makes room for both. The first is for the player with the full gauge only, both have the player's colour.
 *
 *   FFA_GAUGE=0       off: one arc for two sides, as in a team battle
 *   FFA_GAUGE_LOG=1   what is made, and where the pictures of the arcs lie
 * Addresses are for the US disc. */
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#endif
#include "ppu_recomp.h"
#include "jsp_region.h"
#if JSP_US_CODE

extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" int ffa_bars_on(void);                                  /* feat_ffa_bars.cpp: the mode is chosen and has its bars */
extern "C" int ffa_bars_split(void);
extern "C" int jsp_ffa_six(void);                                  /* feat_ffa.cpp: six players */
extern "C" float ffa_bars_gauge_y(void);                           /* the arc's way when there is no oval */
extern "C" int jsp_ffa_meter(int unit);                            /* feat_ffa.cpp: a player's own meter, 0 to 7500; -1 = the sides share the game's */
extern "C" int jsp_ffa_own_unit(void);
extern "C" int jsp_ffa_player_unit(int n);
extern "C" int jsp_ffa_burst_owner(void);
extern "C" int jsp_ffa_unit_team(int unit);
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);

namespace {
constexpr uint32_t kArcVt = 0x0087A1E0u, kArcSize = 0x68u, kFull = 7500u;
bool okp(uint32_t a) { return a >= 0x10000u && a < 0x30000000u && !(a & 3u); }
int env_int(const char* n, int d) { const char* e = std::getenv(n); return e && *e ? std::atoi(e) : d; }
bool log_on() { static const bool v = env_int("FFA_GAUGE_LOG", 0) != 0; return v; }
bool on() { static const bool v = env_int("FFA_GAUGE", 1) != 0; return v && !(jsp_session_on && jsp_session_on()) && ffa_bars_on() && jsp_ffa_meter(0) >= 0; }

/* where a layout's pictures go: the point (sx, sy) of the layout comes to (tx, ty), in this size; flip = upside down.
 * 1280 x 720, y goes down; the right half of a split screen is 590 further right in both. */
struct Way { float size, sx, sy, tx, ty; bool flip; };
/* the arc's visible middle in its layout: whole screen, split screen */
constexpr Way kUpper = { 1.0f, 638.0f, 86.5f, 638.0f, 43.5f, true }, kLower = { 1.0f, 638.0f, 86.5f, 638.0f, 103.5f, false };
constexpr Way kUpper2 = { 0.75f, 342.0f, 96.5f, 342.0f, 39.0f, true }, kLower2 = { 0.75f, 342.0f, 96.5f, 342.0f, 84.0f, false };
/* six players: three rows, all smaller (the rows' middles: kRow6, in the split screen kRow62) */
constexpr float kRow6[3] = { 32.0f, 74.0f, 116.0f }, kRow62[3] = { 27.0f, 61.0f, 95.0f };
constexpr Way kArc6[3] = { { 0.85f, 638.0f, 86.5f, 638.0f, 43.0f, false }, { 0.85f, 638.0f, 86.5f, 638.0f, 85.0f, false }, { 0.85f, 638.0f, 86.5f, 638.0f, 127.0f, false } };
constexpr Way kArc62[3] = { { 0.6f, 342.0f, 96.5f, 342.0f, 28.0f, false }, { 0.6f, 342.0f, 96.5f, 342.0f, 62.0f, false }, { 0.6f, 342.0f, 96.5f, 342.0f, 96.0f, false } };
const Way& arc_way(int row)
{
    if (jsp_ffa_six()) return (ffa_bars_split() ? kArc62 : kArc6)[row];
    return ffa_bars_split() ? (row ? kLower2 : kUpper2) : (row ? kLower : kUpper);
}

thread_local const Way* t_way = nullptr; thread_local float t_half = 0.0f;
thread_local uint32_t t_lay = 0;                                   /* the layout of the arc that draws */
thread_local bool t_quiet = false;                                  /* an arc without the leading player: its big mark and lit bolt are left out */
thread_local int t_in = 0;                                         /* inside a call for a twin */

struct Pair { uint32_t arc = 0, twin[2] = {}; int twins = 0, hide = 0; };
Pair g_pair[2];
Pair* pair_of(uint32_t arc) { if (arc) for (Pair& p : g_pair) if (p.arc == arc) return &p; return nullptr; }
uint32_t call(const ppu_context* ctx, void (*fn)(ppu_context*), uint32_t a, uint32_t b = 0)
{
    ppu_context k = *ctx; k.lr = 0; k.gpr[3] = a; k.gpr[4] = b;
    t_in++; fn(&k); while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = nullptr; f(&k); } t_in--;
    return (uint32_t)k.gpr[3];
}
int meter(int unit) { const int m = jsp_ffa_meter(unit); return m < 0 ? 0 : m; }
/* whose screen (or half of it) an object is on */
int viewer(uint32_t obj) { const int two = jsp_ffa_player_unit(vm_read32(obj + 0x28) ? 1 : 0); return two >= 0 ? two : jsp_ffa_own_unit(); }
uint32_t manager() { const uint32_t m = vm_read32(0x00952198u); return okp(m) ? m : 0u; }
/* the game asks this player to press R3 */
bool asked(int unit)
{
    const uint32_t m = manager();
    return m && unit >= 0 && vm_read32(m + 4) == 1u && (int)vm_read32(m + 12) == jsp_ffa_unit_team(unit) && meter(unit) >= (int)kFull;
}
/* the 24 bytes an arc works with: left, right, their full values, which side has red, make room */
constexpr int kUnits[3][2] = { { 0, 2 }, { 3, 1 }, { 4, 5 } };        /* a row's battle units: red blue, green yellow, purple orange */
void words(uint32_t arc, int row, int hide)
{
    vm_write32(arc + 0x2C, (uint32_t)meter(kUnits[row][0])); vm_write32(arc + 0x30, (uint32_t)meter(kUnits[row][1]));
    vm_write32(arc + 0x34, kFull); vm_write32(arc + 0x38, kFull);
    vm_write32(arc + 0x3C, 0); vm_write32(arc + 0x40, (uint32_t)hide);
}
/* the player with the fullest gauge, -1 = all empty */
int leader() { int who = -1, most = 0; for (int u = 0; u < 6; u++) if (meter(u) > most) { most = meter(u); who = u; } return who; }
bool leads(int row) { const int u = leader(); return u == kUnits[row][0] || u == kUnits[row][1]; }
/* picture n of a layout's list */
uint32_t record(uint32_t lay, int n) { if (!okp(lay)) return 0; const uint32_t tab = vm_read32(lay + 0x08); return okp(tab) && (uint32_t)n < vm_read32(lay + 0x0C) ? vm_read32(tab + 4u * (uint32_t)n) : 0u; }
struct Args { uint32_t r3, r4; };
thread_local Args t_setup[4]; thread_local int t_setups = 0;
}

/* the setups of what stands between the KO bars, r3 = the object, r4 = its files: the arc (func_00131820), "press R3"
 * (func_0013697C) and a running Burst's bolts (func_0010FA2C) */
extern "C" void jsp_ffa_gauge_enter(ppu_context* ctx) { if (t_in) return; if (t_setups < 4) t_setup[t_setups] = { (uint32_t)ctx->gpr[3], (uint32_t)ctx->gpr[4] }; t_setups++; }
extern "C" void jsp_ffa_gauge_leave(ppu_context* ctx)
{
    if (t_in || t_setups <= 0) return;
    if (--t_setups >= 4) return;
    const Args a = t_setup[t_setups];
    if (Pair* old = pair_of(a.r3)) *old = {};
    if (!ffa_bars_on() || !okp(a.r3)) return;
    const uint32_t vt = vm_read32(a.r3), lay = vm_read32(a.r3 + 0x1C);
    if (!on() || vt != kArcVt) {
        const float y = on() && ffa_bars_split() ? 0.0f : ffa_bars_gauge_y(); uint32_t w; std::memcpy(&w, &y, 4); if (okp(lay)) vm_write32(lay + 0x20, w);
        if (log_on()) { std::printf("[ffagauge] part %08X (class %08X) moved\n", a.r3, vt); std::fflush(stdout); }
        return; }
    Pair* p = nullptr; for (Pair& q : g_pair) if (!q.arc || vm_read32(q.arc) != kArcVt) { p = &q; break; }
    if (!p) return;
    Pair made; made.arc = a.r3;
    for (int k = 0; k < (jsp_ffa_six() ? 2 : 1); k++) {
        const uint32_t twin = call(ctx, func_00717C2C, kArcSize);
        if (!okp(twin)) { std::printf("[ffagauge] no memory for another arc\n"); std::fflush(stdout); break; }
        call(ctx, func_00131EF8, twin, vm_read32(a.r3 + 0x28));
        call(ctx, func_00131820, twin, a.r4);
        made.twin[made.twins++] = twin; }
    if (!made.twins) return;
    *p = made;
    if (log_on()) { const uint32_t twin = made.twin[made.twins - 1]; std::printf("[ffagauge] arc %08X half %u has the twin %08X\n", a.r3, vm_read32(a.r3 + 0x28), twin); std::fflush(stdout); }
}
/* func_00131508, the first step of an arc's update (func_00131DA4 cannot be hooked itself): the twin's whole update runs before
 * it, from the same state (+0x14, +0x18 = shown) */
extern "C" void jsp_ffa_arcupd_enter(ppu_context* ctx)
{
    if (t_in || !on()) return;
    const uint32_t arc = (uint32_t)ctx->gpr[3]; Pair* p = pair_of(arc);
    if (!p) return;
    bool whole = vm_read32(arc) == kArcVt; for (int k = 0; k < p->twins; k++) whole = whole && vm_read32(p->twin[k]) == kArcVt;
    if (!whole) { *p = {}; return; }
    const uint32_t m = manager(), st = m ? vm_read32(m + 4) : 0u;
    if (st != 2u) p->hide = st == 3u || asked(viewer(arc)) ? 1 : 0;   /* 2 = the scene of a Burst: as it was */
    words(arc, 0, p->hide);
    for (int k = 0; k < p->twins; k++) {
        vm_write32(p->twin[k] + 0x14, vm_read32(arc + 0x14)); vm_write32(p->twin[k] + 0x18, vm_read32(arc + 0x18));
        words(p->twin[k], k + 1, p->hide);
        call(ctx, func_00131DA4, p->twin[k]); }
}
extern "C" void jsp_ffa_arcupd_leave(ppu_context* ctx) { (void)ctx; }
/* func_00131744, an arc's draw: the game's own one, then the twins */
static thread_local uint32_t t_arc = 0;
extern "C" void jsp_ffa_arcdraw_enter(ppu_context* ctx)
{
    if (t_in) return;
    const uint32_t arc = (uint32_t)ctx->gpr[3]; Pair* p = on() ? pair_of(arc) : nullptr;
    t_arc = p ? arc : 0u; if (!p) return;
    t_half = vm_read32(arc + 0x28) ? 590.0f : 0.0f; t_way = &arc_way(0); t_lay = vm_read32(arc + 0x1C);
    t_quiet = !leads(0);
}
extern "C" void jsp_ffa_arcdraw_leave(ppu_context* ctx)
{
    if (t_in) return;
    t_way = nullptr;
    Pair* p = pair_of(t_arc); t_arc = 0; if (!p) return;
    const Pair q = *p;
    for (int k = 0; k < q.twins; k++) {
        vm_write32(q.twin[k] + 0x14, vm_read32(q.arc + 0x14)); vm_write32(q.twin[k] + 0x18, vm_read32(q.arc + 0x18));   /* its update does not run while it is off */
        t_quiet = !leads(k + 1); t_way = &arc_way(k + 1); t_lay = vm_read32(q.twin[k] + 0x1C); call(ctx, func_00131744, q.twin[k]); }
    t_way = nullptr; t_quiet = false;
}
/* func_001317A8, back to the start; func_00131C74 / func_00131B38, the end of an arc (the second one frees the object as well) */
extern "C" void jsp_ffa_arcreset_enter(ppu_context* ctx) { if (t_in) return; if (Pair* p = pair_of((uint32_t)ctx->gpr[3])) for (int k = 0; k < p->twins; k++) call(ctx, func_001317A8, p->twin[k]); }
extern "C" void jsp_ffa_arcreset_leave(ppu_context* ctx) { (void)ctx; }
extern "C" void jsp_ffa_arcdel_enter(ppu_context* ctx) { if (t_in) return; if (Pair* p = pair_of((uint32_t)ctx->gpr[3])) { const Pair was = *p; *p = {}; for (int k = 0; k < was.twins; k++) if (vm_read32(was.twin[k]) == kArcVt) call(ctx, func_00131B38, was.twin[k]); } }
extern "C" void jsp_ffa_arcdel_leave(ppu_context* ctx) { (void)ctx; }

/* In the split screen the KO bars of a half meet in its middle: they are drawn smaller and further out, so that the oval fits
 * between them (jsp_game.cpp calls this around a bar's draw). Everything else that is drawn between them gets the oval's size. */
extern "C" void ffa_gauge_bar_begin(uint32_t bar, int row)
{
    /* where the rows' middles are without this: 40, 94, 148, in the split screen 22, 60, 98 */
    static const Way kBar6[3] = { { 0.85f, 638.0f, 40.0f, 638.0f, kRow6[0], false }, { 0.85f, 638.0f, 94.0f, 638.0f, kRow6[1], false }, { 0.85f, 638.0f, 148.0f, 638.0f, kRow6[2], false } };
    static const Way kBar62[2][3] = { { { 0.66f, 343.0f, 22.0f, 264.0f, kRow62[0], false }, { 0.66f, 343.0f, 60.0f, 264.0f, kRow62[1], false }, { 0.66f, 343.0f, 98.0f, 264.0f, kRow62[2], false } },
                                      { { 0.66f, 346.0f, 22.0f, 424.0f, kRow62[0], false }, { 0.66f, 346.0f, 60.0f, 424.0f, kRow62[1], false }, { 0.66f, 346.0f, 98.0f, 424.0f, kRow62[2], false } } };
    static const Way kBar[2][2] = { { { 0.8f, 343.0f, 22.0f, 250.0f, 38.0f, false }, { 0.8f, 343.0f, 60.0f, 250.0f, 85.0f, false } },
                                    { { 0.8f, 346.0f, 22.0f, 438.0f, 38.0f, false }, { 0.8f, 346.0f, 60.0f, 438.0f, 85.0f, false } } };
    if (!on() || (!ffa_bars_split() && !jsp_ffa_six())) return;
    const uint32_t side = vm_read32(bar + 0x38) & 1u;
    t_half = vm_read32(bar + 0x34) ? 590.0f : 0.0f; t_quiet = false;
    t_way = !jsp_ffa_six() ? &kBar[side][row ? 1 : 0] : ffa_bars_split() ? &kBar62[side][row] : &kBar6[row];
}
extern "C" void ffa_gauge_bar_end(void) { t_way = nullptr; }
/* func_001368C0 and func_0010F9C8, the draws of "press R3" and of the bolts */
extern "C" void jsp_ffa_middraw_enter(ppu_context* ctx)
{
    static const Way kMid = { 0.75f, 342.0f, 99.0f, 342.0f, 61.5f, false };   /* the split screen's; the whole screen has room */
    static const Way kMid6 = { 0.85f, 638.0f, 73.5f, 638.0f, 60.0f, false }, kMid62 = { 0.6f, 342.0f, 99.0f, 342.0f, 45.0f, false };
    if (t_in || !on() || (!ffa_bars_split() && !jsp_ffa_six())) return;
    t_half = vm_read32((uint32_t)ctx->gpr[3] + 0x28) ? 590.0f : 0.0f; t_quiet = false;
    t_way = !jsp_ffa_six() ? &kMid : ffa_bars_split() ? &kMid62 : &kMid6;
}
extern "C" void jsp_ffa_middraw_leave(ppu_context* ctx) { (void)ctx; t_way = nullptr; }

/* func_0032EC14 works out a picture's four corners (r4 = the quad: +0x04 its record, corners from +0x08 as x, y; r6 = the
 * layout's x, y). It changes neither register. */
extern "C" void jsp_ffa_quad_enter(ppu_context* ctx) { (void)ctx; }
extern "C" void jsp_ffa_quad_leave(ppu_context* ctx)
{
    const Way* w = t_way; if (!w) return;
    const uint32_t q = (uint32_t)ctx->gpr[4], lay = t_lay;
    float v[8]; for (uint32_t i = 0; i < 8; i++) { const uint32_t x = vm_read32(q + 8 + 4 * i); std::memcpy(&v[i], &x, 4); }
    if (log_on()) {
        static int lines = 0; static uint32_t seen[64]; static int ns = 0; const uint32_t key = vm_read32(q + 4) ^ (w->flip ? 1u : 0u); bool had = false;
        for (int i = 0; i < ns; i++) if (seen[i] == key) had = true;
        if (!had && ns < 64 && lines++ < 64) { seen[ns++] = key; int n = -1; for (int i = 0; i < 20; i++) if (record(lay, i) == vm_read32(q + 4)) { n = i; break; }
            std::printf("[ffagauge] layout %08X picture %d at %.1f %.1f .. %.1f %.1f, flip %d half %.0f\n", lay, n, v[0], v[1], v[6], v[7], w->flip, t_half); std::fflush(stdout); } }
    if (t_quiet) {
        static const int kLead[] = { 2, 8, 9, 10 }; const uint32_t r = vm_read32(q + 4);
        for (int i : kLead) if (r && record(lay, i) == r) { for (int k = 2; k < 8; k++) v[k] = v[k & 1]; break; } }
    const float mid = !ffa_bars_split() ? 0.0f : t_half > 0.0f ? 26.0f : -24.0f;   /* the game puts a half's row off its middle, to the inside; now it needs the width */
    for (int i = 0; i < 8; i += 2) {
        v[i] = w->tx + mid + t_half + (v[i] - w->sx - t_half) * w->size;
        v[i + 1] = w->ty + (v[i + 1] - w->sy) * (w->flip ? -w->size : w->size); }
    for (uint32_t i = 0; i < 8; i++) { uint32_t x; std::memcpy(&x, &v[i], 4); vm_write32(q + 8 + 4 * i, x); }
}

/* ---- whose colours: the game knows two sets of pictures, red and blue ---- */
/* func_00136040, "press R3" gets its 40 bytes (r4): the state (1 = ask, 2 = ran out, 3 = pressed), two times, red or blue, how
 * many have to press, who did, whether this viewer did and is asked. The game asks a whole side; here only a player whose own
 * gauge is full is asked, and needs nobody else. The game's block is put back afterwards. */
static thread_local uint32_t t_ask = 0, t_askw[10];
extern "C" void jsp_ffa_ask_enter(ppu_context* ctx)
{
    t_ask = 0; if (t_in || !on()) return;
    static bool up[2]; const uint32_t obj = (uint32_t)ctx->gpr[3], d = (uint32_t)ctx->gpr[4], half = vm_read32(obj + 0x28) ? 1u : 0u;
    if (!okp(d)) return;
    const int u = viewer(obj); uint32_t v[10]; for (uint32_t i = 0; i < 10; i++) v[i] = t_askw[i] = vm_read32(d + 4 * i);
    if (v[0] == 1u) { up[half] = asked(u); if (!up[half]) v[0] = 0; }
    else if (v[0] >= 2u) { if (!up[half]) v[0] = 0; up[half] = false; }
    if (u >= 0) v[3] = u < 2 ? 1u : 0u;
    v[4] = 1; v[5] = v[8]; v[6] = v[7] = 0; if (up[half]) v[9] = 1;
    for (uint32_t i = 0; i < 10; i++) vm_write32(d + 4 * i, v[i]);
    t_ask = d;
}
extern "C" void jsp_ffa_ask_leave(ppu_context* ctx) { (void)ctx; if (t_ask) for (uint32_t i = 0; i < 10; i++) vm_write32(t_ask + 4 * i, t_askw[i]); t_ask = 0; }
/* func_0010E5A8, the coloured rays around the screen while a Burst runs: +0x00 = 1 blue, 0 red */
static thread_local uint32_t t_ray = 0, t_rayw = 0;
extern "C" void jsp_ffa_rays_enter(ppu_context* ctx)
{
    t_ray = 0; const int o = jsp_ffa_burst_owner(); const uint32_t d = (uint32_t)ctx->gpr[4];
    if (!on() || o < 0 || !okp(d)) return;
    t_ray = d; t_rayw = vm_read32(d); vm_write32(d, o < 2 ? 0u : 1u);
}
extern "C" void jsp_ffa_rays_leave(ppu_context* ctx) { (void)ctx; if (t_ray) vm_write32(t_ray, t_rayw); t_ray = 0; }
/* func_0010F4C8, the bolts of a running Burst: +0x0C = 1 red, 0 blue (feat_ffa.cpp has the hook) */
static thread_local uint32_t t_bolt = 0, t_boltw = 0;
void ffa_gauge_bolts_begin(uint32_t d) { t_bolt = 0; const int o = jsp_ffa_burst_owner(); if (!on() || o < 0 || !okp(d)) return; t_bolt = d; t_boltw = vm_read32(d + 0x0C); vm_write32(d + 0x0C, o < 2 ? 1u : 0u); }
void ffa_gauge_bolts_end() { if (t_bolt) vm_write32(t_bolt + 0x0C, t_boltw); t_bolt = 0; }
/* feat_ffa_look.cpp: which arc a picture at this height belongs to: 0 red and blue, 1 green and yellow, 2 purple and orange */
extern "C" int ffa_gauge_row(float cy)
{
    if (!on()) return 0;
    if (!jsp_ffa_six()) return cy > (ffa_bars_split() ? 61.5f : 73.5f) ? 1 : 0;
    const Way* w = ffa_bars_split() ? kArc62 : kArc6; return cy > (w[1].ty + w[2].ty) * 0.5f ? 2 : cy > (w[0].ty + w[1].ty) * 0.5f ? 1 : 0;
}
/* the same for the KO bars' rows */
extern "C" int ffa_gauge_bar_row(float cy)
{
    if (!on() || !jsp_ffa_six()) return 0;
    const float* r = ffa_bars_split() ? kRow62 : kRow6; return cy > (r[1] + r[2]) * 0.5f ? 2 : cy > (r[0] + r[1]) * 0.5f ? 1 : 0;
}
extern "C" int ffa_gauge_on(void) { return on() ? 1 : 0; }
#else
extern "C" int ffa_gauge_row(float) { return 0; }
extern "C" int ffa_gauge_bar_row(float) { return 0; }
extern "C" int ffa_gauge_on(void) { return 0; }
extern "C" void ffa_gauge_bar_begin(uint32_t, int) {}
extern "C" void ffa_gauge_bar_end(void) {}
#endif   // JSP_US_CODE
