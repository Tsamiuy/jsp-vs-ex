/* Free For All's KO bars: four or six instead of two, one per player, in the player's colour (feat_ffa_look.cpp has the colours of
 * everything else). Top left red, top right blue, below them left green, right yellow, and with six players a third row, left purple,
 * right orange; a filled part is a KO of that player. The scoreboard strip at the top gives its place to them.
 *
 * How: a KO bar is an object of its own (class 0x0087A2E0, one per side) with two layouts (the bar, the flame). It is not
 * in any list: whoever made it calls its setup, update, draw and delete. So each of the game's bars gets a twin, made with
 * the game's own functions and run right after the bar it belongs to, with everything a bar has (the flame, the flash of a
 * new KO). Where a layout is drawn is moved by its +0x1C / +0x20 (x, y; the game moves its split screen's right half that
 * way). A twin's list of pictures is its own, so it is pointed at coloured copies of the game's pictures; those are made at
 * run time from the game's own bytes, no art is shipped.
 *
 * Four and five KOs (or lives): the game knows bars of one, two and three parts. Such a bar runs as one of three parts whose pictures
 * are ones with four or five (feat_ffa_parts.cpp): the logic's "one" stands for every count up to two before the end, "two" for one
 * before the end and "three" for the end, and the pictures of "one" are changed with the count.
 *
 * Free Battle keeps its one bar per side at the game's place. It is run from here with four or five KOs to win, for that many parts, and
 * with lives (feat_team_lives.cpp), when it shows the lives a team has left.
 *
 * The third row's bars keep pointing at the game's red and blue pictures: the renderer swaps them for coloured copies by the row they are
 * drawn in (feat_ffa_look.cpp), so they take no video memory.
 *
 *   FFA_BARS=0       off: the game's two bars and the strip
 *   FFA_BARS_LOG=1   what is made and moved
 *   FFA_BARS_SHOW=n  every bar shows n KOs (to look at the filled parts)
 *   FFA_MATE=1       the team mate's portrait above the Support stays
 *   FFA_BARS_DUMP=1  the game's pictures of a bar as raw files in the working folder
 * Addresses are for the US disc.
 * ASSUMPTION: video memory from CFA10000 to CFC90000 is free (looked at before use: pages in use there = no copies). */
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#ifdef _WIN32
#include <windows.h>
#endif
#include "ppu_recomp.h"
#include "jsp_region.h"
#include "feat_ffa_parts.h"
#if JSP_US_CODE

extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" int jsp_ffa_on(void);                                   /* feat_ffa.cpp: the mode is chosen */
extern "C" int jsp_ffa_count(int unit, int* have, int* of);        /* feat_ffa.cpp: a player's KOs (or lives) and how many there are; 0 = no such player */
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern "C" int jsp_ffa_stock(void);                                /* feat_ffa.cpp: this match is played with lives */
extern "C" __attribute__((weak)) int tl_on(void);                  /* feat_team_lives.cpp: the match is a Free Battle with lives */
extern "C" __attribute__((weak)) int jsp_ko_bar(int side, int* have); /* jsp_game.cpp: how many parts Free Battle's bars have when they are run from here (0 = not), have = how many a side has */
extern "C" int ffa_bars_owns(uint32_t bar);
extern "C" void ffa_gauge_bar_begin(uint32_t bar, int row);        /* feat_ffa_gauge.cpp: the smaller bars of the split screen and of six players */
extern "C" int jsp_ffa_six(void);                                  /* feat_ffa.cpp: six players */
extern "C" void ffa_gauge_bar_end(void);
bool ffa_look_shade(int colour, uint8_t* p, uint32_t w, uint32_t h, uint32_t size);   /* feat_ffa_look.cpp */
bool ffa_look_take(uint32_t ea, uint32_t size);                    /* feat_ffa_look.cpp: takes a free piece of the game's memory */

namespace {
constexpr uint32_t kBarVt = 0x0087A2E0u, kBarSize = 0x128u;
/* y goes down: the top row's way, the way from there to the second row, the gauge's way. In the split screen the strip above
 * each half is low, so the rows stand closer together and the gauge comes below them. */
struct Places { float top, row, gauge; };
constexpr Places kFull = { -28.0f, 54.0f, -28.0f }, kSplit = { -32.0f, 38.0f, 12.0f };
bool g_split = false;                                              /* the match at hand has two halves */
constexpr Places kOne = { 0.0f, 0.0f, 0.0f };                      /* one row: where the game has it */
bool kos();
const Places& places() { return kos() ? kOne : g_split ? kSplit : kFull; }
constexpr uint32_t kOurs = 0xCFA10000u, kSlot = 0x140000u;         /* the copies: one place per colour */
bool okp(uint32_t a) { return a >= 0x10000u && a < 0x30000000u && !(a & 3u); }
int env_int(const char* n, int d) { const char* e = std::getenv(n); return e && *e ? std::atoi(e) : d; }
bool log_on() { static const bool v = env_int("FFA_BARS_LOG", 0) != 0; return v; }
bool kos() { return jsp_ko_bar && !jsp_ffa_on() && jsp_ko_bar(0, nullptr) > 0; }   /* Free Battle: one bar per side */
bool allowed() { static const bool v = env_int("FFA_BARS", 1) != 0; return v && !(jsp_session_on && jsp_session_on()); }
bool rows_on() { return allowed() && jsp_ffa_on(); }   /* a bar per player */
bool on() { return allowed() && (jsp_ffa_on() || kos()); }

constexpr int kMost = 5;                                           /* the most parts a bar has */
struct Parts { int n = 0; uint32_t fill[kMost + 1] = {}, glow[kMost + 1] = {}, rec[6] = {}; int at = -1, had = 0; };   /* n = 0: the game's pictures. rec: the records of its three fills and three flashes */
constexpr int kRows = 3;
struct Pair { uint32_t bar = 0, twin[kRows - 1] = {}; int twins = 0; bool coloured = false; bool lit[kRows] = {}; Parts parts[kRows]; };   /* lit, parts: the bar, its twins; lit: see lives_logic */
Pair g_pair[4];                                                    /* two sides, twice in the split screen */
thread_local int t_in = 0;                                         /* inside a call for a twin: the hooks leave it alone */
Pair* pair_of(uint32_t bar) { if (!bar) return nullptr; for (Pair& p : g_pair) if (p.bar == bar) return &p; return nullptr; }
int row_in(const Pair& p, uint32_t bar) { if (!p.bar) return -1; if (p.bar == bar) return 0; for (int k = 0; k < p.twins; k++) if (p.twin[k] == bar) return k + 1; return -1; }

uint32_t call(const ppu_context* ctx, void (*fn)(ppu_context*), uint32_t a, uint32_t b = 0, uint32_t c = 0)
{
    ppu_context k = *ctx; k.lr = 0; k.gpr[3] = a; k.gpr[4] = b; k.gpr[5] = c;
    t_in++; fn(&k); while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = nullptr; f(&k); } t_in--;
    return (uint32_t)k.gpr[3];
}
void move_layout(uint32_t lay, float y) { if (!okp(lay)) return; uint32_t w; std::memcpy(&w, &y, 4); vm_write32(lay + 0x20, w); }
void move_bar(uint32_t bar, float y) { move_layout(vm_read32(bar + 0x1C), y); move_layout(vm_read32(bar + 0x20), y); }

/* battle units: 0 red, 1 yellow, 2 blue, 3 green, 4 purple, 5 orange */
int count_of(int unit, int* have, int* of) { if (kos()) { *of = jsp_ko_bar(unit, have); return 1; } return jsp_ffa_count(unit, have, of); }
bool lives_match() { return kos() ? tl_on && tl_on() : jsp_ffa_stock() != 0; }
int unit_of(uint32_t bar, int row) { static const int k[kRows][2] = { { 0, 2 }, { 3, 1 }, { 4, 5 } }; if (kos()) return (int)(vm_read32(bar + 0x38) & 1u); return k[row][vm_read32(bar + 0x38) & 1u]; }
void show_picture(uint32_t rec, uint32_t ea) { if (okp(rec) && ea) { vm_write32(rec + 0x34, ea); vm_write32(rec + 0x44, ea - 0xC0000000u); } }
/* the pictures of the logic's "one" for a count */
void parts_at(Parts& p, int have)
{
    if (!p.n) return;
    const int k = have < 1 ? 1 : have > p.n - 2 ? p.n - 2 : have;
    if (k == p.at) return;
    p.at = k; show_picture(p.rec[0], p.fill[k]); show_picture(p.rec[3], p.glow[k]);
}
/* what a bar shows: the KOs so far, how many to win, the layout for that many (+0x48: 1, 2, or 0 for three and more) */
void words(uint32_t bar, int row, Parts& parts, bool logic = false)
{
    int have = 0, of = 3;
    count_of(unit_of(bar, row), &have, &of);
    if (of < 1) of = 1;
    const bool lives = lives_match();
    const int most = parts.n ? parts.n : 3;
    if (of > most) { if (!lives) have -= of - most; of = most; }   /* more than a bar has: the last KOs; lives: full until that many are left */
    static const int show = env_int("FFA_BARS_SHOW", -1);
    if (show >= 0) have = show;
    have = have < 0 ? 0 : have > of ? of : have;
    if (of > 3) {
        parts_at(parts, have);
        const int as = !have ? 0 : have == of ? 3 : have == of - 1 ? 2 : 1;
        if (logic) { if (!lives && as == 1 && parts.had > 0 && have > parts.had) vm_write32(bar + 0x4C, 0); parts.had = have; }   /* one more KO, though it is "one" again */
        have = as; of = 3; }
    if (log_on()) {   /* every change of a count, and a count somebody else wrote */
        static int was[6] = { -1, -1, -1, -1, -1, -1 }, lines = 0; const int at = unit_of(bar, row), u = at < 0 || at > 5 ? 0 : at, now = have * 16 + of + (lives ? 256 : 0);
        const int there = (int32_t)vm_read32(bar + 0x3C);
        if (lines < 200 && (was[u] != now || (there != have && there != (was[u] & 255) / 16))) { lines++; was[u] = now;
            std::printf("[ffabars] t=%llu unit %d: %d of %d%s, bar %08X state %u held %d\n", (unsigned long long)GetTickCount64(), u, have, of, lives ? " lives" : "", bar, vm_read32(bar + 0x14), there); std::fflush(stdout); }
    }
    vm_write32(bar + 0x3C, (uint32_t)have); vm_write32(bar + 0x40, (uint32_t)of);
    vm_write32(bar + 0x44, vm_read32(bar + 0x38) & 1u); vm_write32(bar + 0x48, of == 3 ? 0u : (uint32_t)of);
}
void dump(int layout, uint32_t i, uint32_t w, uint32_t h, uint32_t ea, uint32_t size)
{
    static const bool d = env_int("FFA_BARS_DUMP", 0) != 0; if (!d) return;
    char n[96]; std::snprintf(n, sizeof n, "kobar_%d_%02u_%ux%u_%u.bin", layout, i, w, h, size);
    if (FILE* f = std::fopen(n, "wb")) { std::fwrite(vm_base + ea, 1, size, f); std::fclose(f); }
}
bool our_memory()
{
    static int st = 0;                                             /* 1 there, -1 not to be had */
    if (st) return st > 0;
    st = ffa_look_take(kOurs, 2u * kSlot) ? 1 : -1;
    if (st < 0) { std::printf("[ffabars] no place for the coloured pictures: the second row keeps red and blue\n"); std::fflush(stdout); }
    return st > 0;
}
/* a side's list of the bar's pictures, from its first: filled 1 of 1, empty, flash; 1 and 2 of 2, empty, two flashes; 1, 2 and 3 of
 * 3, empty, three flashes; the flash of the bar with the flame */
enum { kFill1 = 0, kEmpty1 = 1, kEmpty2 = 5, kFill3 = 8, kEmpty3 = 11, kFlash3 = 12, kSet = 16 };
uint32_t record_of(uint32_t bar, uint32_t i)
{
    const uint32_t lay = vm_read32(bar + 0x1C); if (!okp(lay) || vm_read32(lay + 0x0C) != 2u * kSet) return 0;
    const uint32_t tab = vm_read32(lay + 0x08); if (!okp(tab)) return 0;
    const uint32_t r = vm_read32(tab + 4u * (i + (vm_read32(bar + 0x38) & 1u) * kSet)); return okp(r) ? r : 0u;
}
/* the pictures of a bar with `n` parts, in the colour of the bar (colour 0: the game's red or blue); off = the next free place */
bool make_parts(uint32_t bar, int n, int colour, uint32_t base, uint32_t& off, uint32_t& empty, Parts& out)
{
    uint32_t rec[kSet], ea[kSet];
    for (uint32_t i = 0; i < kSet; i++) {
        rec[i] = record_of(bar, i); if (!rec[i]) return false;
        ea[i] = vm_read32(rec[i] + 0x34);
    }
    const PartsSize size = vm_read32(rec[0] + 0x1C) == kPartsSplit.w ? kPartsSplit : kPartsWhole;
    for (uint32_t i = 0; i < kSet - 1; i++) if (vm_read32(rec[i] + 0x1C) != size.w) return false;
    for (int i : { (int)kFill1, (int)kEmpty1, (int)kEmpty2, (int)kFill3, kFill3 + 1, kFill3 + 2 }) if ((ea[i] >> 28) != 0xCu || ea[i] >= kOurs || vm_read32(rec[i] + 0x38) != size.colour) return false;
    for (int i = kFlash3; i < kFlash3 + 3; i++) if ((ea[i] >> 28) != 0xCu || ea[i] >= kOurs || vm_read32(rec[i] + 0x38) != size.glow) return false;
    if (off + (uint32_t)(n + 1) * size.colour + (uint32_t)n * (size.glow + 0x80u) > kSlot - 0x100u) return false;
    auto take = [&](uint32_t size) { const uint32_t a = base + off; off += (size + 0x7Fu) & ~0x7Fu; return a; };
    if (!empty) { empty = take(size.colour); ffa_parts_empty(vm_base + ea[kEmpty1], vm_base + ea[kEmpty2], n, vm_base + empty, size); }
    for (int k = 1; k <= n; k++) {
        out.fill[k] = take(size.colour); ffa_parts_fill(vm_base + ea[kFill1], n, k, vm_base + out.fill[k], size);
        out.glow[k] = take(size.glow); ffa_parts_glow(vm_base + ea[kFlash3 + 1], n, k <= n - 2 ? 1 : k, k, vm_base + out.glow[k], size);
        if (colour) { ffa_look_shade(colour, vm_base + out.fill[k], size.w, size.h, size.colour); ffa_look_shade(colour, vm_base + out.glow[k], size.w, size.h, size.glow); } }
    if (log_on()) for (int i : { (int)kEmpty2, (int)kEmpty3 }) { std::printf("[ffabars] record %d:", i); for (uint32_t w = 0; w < 0x60; w += 4) std::printf(" %X", vm_read32(rec[i] + w)); std::printf("\n"); }
    /* the empty bar of three parts is not compressed, the new one is, as the one of two parts: its record says the same but for the place */
    for (uint32_t w = 0x1C; w <= 0x48; w += 4) vm_write32(rec[kEmpty3] + w, vm_read32(rec[kEmpty2] + w));
    show_picture(rec[kEmpty3], empty);
    show_picture(rec[kFill3 + 1], out.fill[n - 1]); show_picture(rec[kFill3 + 2], out.fill[n]);
    show_picture(rec[kFlash3 + 1], out.glow[n - 1]); show_picture(rec[kFlash3 + 2], out.glow[n]);
    out.rec[0] = rec[kFill3]; out.rec[3] = rec[kFlash3]; out.at = -1; out.n = n;
    parts_at(out, 1);
    return true;
}
/* the third row: a bar with more than three parts shows the ones made for the first row's bar */
void share_parts(uint32_t bar, const Parts& from, uint32_t empty, Parts& out)
{
    uint32_t rec[kSet]; for (uint32_t i = 0; i < kSet; i++) if (!(rec[i] = record_of(bar, i))) return;
    out = from; for (uint32_t w = 0x1C; w <= 0x48; w += 4) vm_write32(rec[kEmpty3] + w, vm_read32(rec[kEmpty2] + w));
    show_picture(rec[kEmpty3], empty);
    show_picture(rec[kFill3 + 1], out.fill[out.n - 1]); show_picture(rec[kFill3 + 2], out.fill[out.n]);
    show_picture(rec[kFlash3 + 1], out.glow[out.n - 1]); show_picture(rec[kFlash3 + 2], out.glow[out.n]);
    out.rec[0] = rec[kFill3]; out.rec[3] = rec[kFlash3]; out.at = -1; parts_at(out, 1);
}
/* the pictures the third row's bars show, for ffa_bars_third */
struct Third { uint32_t ea; int side; };
Third g_third[256]; int g_thirds = 0;
void third_note(uint32_t ea, int side) { if ((ea >> 28) != 0xCu) return; for (int i = 0; i < g_thirds; i++) if (g_third[i].ea == ea) { g_third[i].side = side; return; } if (g_thirds < 256) g_third[g_thirds++] = { ea, side }; }
/* in Free Battle a side's bar keeps the game's colour: only more than three parts need new pictures */
void parts_plain(Pair& pair)
{
    const uint32_t side = vm_read32(pair.bar + 0x38) & 1u; int have = 0, of = 0; count_of(unit_of(pair.bar, 0), &have, &of);
    if (of <= 3 || !our_memory()) return;
    uint32_t off = 0, empty = 0; const int n = of > kMost ? kMost : of;
    if (!make_parts(pair.bar, n, 0, kOurs + side * kSlot, off, empty, pair.parts[0])) { std::printf("[ffabars] side %u: no pictures for bars of %d parts\n", side, n); std::fflush(stdout); }
}
/* the twin's records of its side's set (the first or the second half of each list) show copies in its player's colour; more than
 * three parts: new pictures for both bars, the twin's copies for up to three are not needed then */
void colour_twin(Pair& pair)
{
    const uint32_t twin = pair.twin[0], side = vm_read32(twin + 0x38) & 1u, base = kOurs + side * kSlot; const int colour = side ? 2 : 3;   /* yellow, green */
    if (!our_memory()) return;
    int have = 0, n_of = 0; jsp_ffa_count(unit_of(pair.bar, 0), &have, &n_of);
    uint32_t off = 0, empty = 0; int done = 0, left = 0;
    if (n_of > 3) {
        const int n_parts = n_of > kMost ? kMost : n_of;
        const bool ok = make_parts(pair.bar, n_parts, 0, base, off, empty, pair.parts[0]) && make_parts(twin, n_parts, colour, base, off, empty, pair.parts[1]);
        if (ok && pair.twins > 1) share_parts(pair.twin[1], pair.parts[0], empty, pair.parts[2]);
        std::printf("[ffabars] side %u: %s of %d parts (%u bytes)\n", side, ok ? "bars" : "no pictures for bars", n_parts, off); std::fflush(stdout); }
    if (pair.twins > 1) {
        for (int l = 0; l < 2; l++) {
            const uint32_t lay = vm_read32(pair.twin[1] + 0x1C + 4u * (uint32_t)l), tab = okp(lay) ? vm_read32(lay + 0x08) : 0u, n = okp(tab) ? vm_read32(lay + 0x0C) : 0u;
            if (n < 2 || n > 128 || (n & 1u)) continue;
            for (uint32_t i = side ? n / 2 : 0; i < (side ? n : n / 2); i++) if (const uint32_t r = vm_read32(tab + 4u * i); okp(r)) third_note(vm_read32(r + 0x34), (int)side); }
        const Parts& q = pair.parts[2]; for (int k = 1; k <= q.n; k++) { third_note(q.fill[k], (int)side); third_note(q.glow[k], (int)side); } }
    for (int l = 0; l < 2; l++) {
        const uint32_t lay = vm_read32(twin + 0x1C + 4u * (uint32_t)l); if (!okp(lay)) continue;
        const uint32_t tab = vm_read32(lay + 0x08), n = vm_read32(lay + 0x0C), half = n / 2;
        if (!okp(tab) || n < 2 || n > 128 || (n & 1u)) continue;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t r = vm_read32(tab + 4u * i); if (!okp(r)) continue;
            const uint32_t w = vm_read32(r + 0x1C), h = vm_read32(r + 0x20), ea = vm_read32(r + 0x34), size = vm_read32(r + 0x38);
            if ((ea >> 28) != 0xCu || vm_read32(r + 0x44) != ea - 0xC0000000u || !size || size > 0x40000u) { left++; continue; }
            dump(l, i, w, h, ea, size);
            if ((i >= half) != (side != 0) || ea >= kOurs) continue;
            if (l == 0 && pair.parts[1].n && i % half < kEmpty3 + 4u) continue;
            if (off + size > kSlot - 0x100u) { left++; continue; }
            std::memcpy(vm_base + base + off, vm_base + ea, size);
            if (!ffa_look_shade(colour, vm_base + base + off, w, h, size)) { left++; continue; }
            vm_write32(r + 0x34, base + off); vm_write32(r + 0x44, base + off - 0xC0000000u); off += (size + 0x7Fu) & ~0x7Fu; done++; } }
    if (log_on()) { std::printf("[ffabars] twin %08X side %u: %d pictures in colour %d (%u bytes at %08X), %d left as they are\n", twin, side, done, colour, off, base, left); std::fflush(stdout); }
}
struct Args { uint32_t r3, r4; };
thread_local Args t_setup[4]; thread_local int t_setups = 0;
}

/* func_0013A0F8, a bar's constructor (r5 = the half of the screen, 0 or 1): all bars of a match are constructed before the
 * first setup, those of half 0 first, and only the split screen has a half 1 */
extern "C" void jsp_ffa_barnew_enter(ppu_context* ctx) { if (!t_in) { g_split = (uint32_t)ctx->gpr[5] != 0; g_thirds = 0; } }
extern "C" void jsp_ffa_barnew_leave(ppu_context* ctx) { (void)ctx; }
/* func_001395B8, a bar's setup (r4 = its files): the twin is made with the same ones */
extern "C" void jsp_ffa_barset_enter(ppu_context* ctx) { if (t_in) return; if (t_setups < 4) t_setup[t_setups] = { (uint32_t)ctx->gpr[3], (uint32_t)ctx->gpr[4] }; t_setups++; }
extern "C" void jsp_ffa_barset_leave(ppu_context* ctx)
{
    if (t_in || t_setups <= 0) return;
    if (--t_setups >= 4) return;
    const Args a = t_setup[t_setups];
    if (Pair* old = pair_of(a.r3)) *old = {};                      /* a new bar at the place of one that went with its fight's memory */
    if (!on() || !okp(a.r3) || vm_read32(a.r3) != kBarVt) return;
    Pair* p = nullptr; for (Pair& q : g_pair) if (!q.bar) { p = &q; break; }
    if (!p) return;
    const Places& at = places(); Pair made; made.bar = a.r3; move_bar(a.r3, at.top);
    for (int k = 0, n = kos() ? 0 : jsp_ffa_six() ? 2 : 1; k < n; k++) {
        const uint32_t twin = call(ctx, func_00717C2C, kBarSize);
        if (!okp(twin)) { std::printf("[ffabars] no memory for a twin\n"); std::fflush(stdout); break; }
        call(ctx, func_0013A0F8, twin, vm_read32(a.r3 + 0x38), vm_read32(a.r3 + 0x34));
        call(ctx, func_001395B8, twin, a.r4);
        move_bar(twin, at.top + at.row * (float)(k + 1)); made.twin[made.twins++] = twin;
        if (log_on()) { std::printf("[ffabars] bar %08X side %u half %u has the twin %08X\n", a.r3, vm_read32(a.r3 + 0x38), vm_read32(a.r3 + 0x34), twin); std::fflush(stdout); } }
    if (made.twins || kos()) *p = made;
}
/* func_00139958, back to the start */
extern "C" void jsp_ffa_barreset_enter(ppu_context* ctx) { if (t_in) return; if (Pair* p = pair_of((uint32_t)ctx->gpr[3])) for (int k = 0; k < p->twins; k++) call(ctx, func_00139958, p->twin[k]); }
extern "C" void jsp_ffa_barreset_leave(ppu_context* ctx) { (void)ctx; }
/* func_00139194: a bar's update (func_00139E04, which cannot be hooked itself) starts with it. The twin's whole update runs
 * first, from the same state (+0x14; +0x18 = shown), so both go through the same steps. */
extern "C" void jsp_ffa_barupd_enter(ppu_context* ctx)
{
    if (t_in || !on()) return;
    const uint32_t bar = (uint32_t)ctx->gpr[3]; Pair* p = pair_of(bar);
    if (!p) return;
    bool whole = vm_read32(bar) == kBarVt; for (int k = 0; k < p->twins; k++) whole = whole && vm_read32(p->twin[k]) == kBarVt;
    if (!whole) { *p = {}; return; }
    words(bar, 0, p->parts[0]);
    for (int k = 0; k < p->twins; k++) {
        const uint32_t twin = p->twin[k];
        vm_write32(twin + 0x14, vm_read32(bar + 0x14)); vm_write32(twin + 0x18, vm_read32(bar + 0x18));
        words(twin, k + 1, p->parts[k + 1]);
        call(ctx, func_00139E04, twin); }
}
extern "C" void jsp_ffa_barupd_leave(ppu_context* ctx) { (void)ctx; }
/* func_001399C8 / func_00139B3C, the end of a bar */
extern "C" void jsp_ffa_bardel_enter(ppu_context* ctx) { if (t_in) return; if (Pair* p = pair_of((uint32_t)ctx->gpr[3])) { const Pair was = *p; *p = {}; for (int k = 0; k < was.twins; k++) if (vm_read32(was.twin[k]) == kBarVt) call(ctx, func_001399C8, was.twin[k]); } }
extern "C" void jsp_ffa_bardel_leave(ppu_context* ctx) { (void)ctx; }
/* the same draw's start (jsp_game.cpp jsp_kobar_draw_enter), for a twin's too */
extern "C" void ffa_bars_draw_begin(uint32_t bar) { for (const Pair& p : g_pair) if (const int row = row_in(p, bar); row >= 0) { ffa_gauge_bar_begin(bar, row); return; } }
/* func_00139F84, the draw (jsp_game.cpp jsp_kobar_draw_leave): 1 = the bar is one of ours, nothing else to do */
extern "C" int ffa_bars_draw(ppu_context* ctx, uint32_t bar)
{
    ffa_gauge_bar_end();
    if (t_in) return 1;
    Pair* p = pair_of(bar); if (!p) return 0;
    if (!p->coloured) { p->coloured = true; if (kos()) parts_plain(*p); else colour_twin(*p); }
    for (int k = 0; k < p->twins; k++) if (unit_of(p->twin[k], k + 1) >= 0) call(ctx, func_00139F84, p->twin[k]);
    return 1;
}
/* Lives go down, so the logic's "new KO" (+0x3C is not +0x4C) and "one more to win" (+0x50 = 2) are wrong for them, each with the
 * KO sound. It plays nothing while +0x4C is the count and +0x54 the state it is about to work out for +0x50. The fill and the
 * flame only come in with the "new KO" animation, though, so that one is started here without the sound, once, when the bar's
 * way in (played on the whole layouts) is over: before that the way in sets the fill back to empty. The last life
 * lost (0) is left to the game: the bar goes out, with the sound. */
static void lives_logic(const ppu_context* ctx, uint32_t bar, bool& lit)
{
    const int32_t have = (int32_t)vm_read32(bar + 0x3C), of = (int32_t)vm_read32(bar + 0x40);
    if (!vm_read32(bar + 0x54)) lit = false;                       /* a new way in, or the bar went out */
    if (have <= 0) return;
    if (!lit && call(ctx, func_0032AE58, vm_read32(bar + 0x1C), 2) && call(ctx, func_0032AE58, vm_read32(bar + 0x20), 2)) {
        lit = true;
        const uint32_t names = vm_read32((uint32_t)ctx->gpr[2] - 0x40D4u), side = vm_read32(bar + 0x38) ? 0x24u : 0u;   /* the panes' names, per side */
        const uint32_t fill = call(ctx, func_0032B230, vm_read32(bar + 0x1C), vm_read32(names + 0x14 + side));
        const uint32_t flame = call(ctx, func_0032B230, vm_read32(bar + 0x20), vm_read32(names + 0x24 + side));
        if (okp(fill)) call(ctx, func_00335F00, fill, vm_read32(names + 0x68));
        if (okp(flame)) call(ctx, func_00335F00, flame, vm_read32(names + 0x7C));
        if (log_on()) { std::printf("[ffabars] bar %08X: %d lives come in (panes %08X %08X)\n", bar, have, fill, flame); std::fflush(stdout); }
    }
    uint32_t st = vm_read32(bar + 0x50);
    if (!st) { st = 1; vm_write32(bar + 0x50, st); }
    if (of - have <= 1 && of != 1) st = 2;
    vm_write32(bar + 0x4C, (uint32_t)have); vm_write32(bar + 0x54, st);
}
/* func_00138C3C, a bar's logic (jsp_game.cpp jsp_kobar_logic_enter) */
extern "C" int ffa_bars_logic(ppu_context* ctx, uint32_t bar)
{
    for (Pair& p : g_pair) if (const int row = row_in(p, bar); row >= 0) {
        words(bar, row, p.parts[row], true);
        if (lives_match()) lives_logic(ctx, bar, p.lit[row]);
        return 1; }
    return 0;
}
/* func_00139530, the game writes a side's count, limit, side and layout into a bar (r3 = the bar, r4 = 16 bytes), at any time
 * between: for our bars it writes them to an unused place instead */
extern "C" void jsp_ffa_barval_enter(ppu_context* ctx)
{
    const uint32_t bar = (uint32_t)ctx->gpr[3];
    if (!on() || !ffa_bars_owns(bar)) return;
    if (our_memory()) ctx->gpr[3] = kOurs + 2u * kSlot - 0x100u; else ctx->gpr[4] = bar + 0x3Cu;
}
extern "C" void jsp_ffa_barval_leave(ppu_context* ctx) { (void)ctx; }
/* func_00119AE8 hands a player's own part at the bottom left (class 0x00879EA0) its 0x90 bytes of the frame, at +0xA4: +0xA4 =
 * how many team mates (0 = the game's own picture without the portrait above the Support), +0x118 the player's unit, +0x11C /
 * +0x120 the team mates' (-1 = none), +0x124 the Support's. Nobody has a team mate here. */
static thread_local uint32_t t_own = 0;
extern "C" __attribute__((weak)) void jsp_sup4_portrait(ppu_context* ctx, uint32_t part);      // feat_four_supports.cpp
extern "C" void jsp_ffa_own_enter(ppu_context* ctx) { t_own = (uint32_t)ctx->gpr[3]; }
extern "C" void jsp_ffa_own_leave(ppu_context* ctx)
{
    if ((jsp_session_on && jsp_session_on()) || !okp(t_own) || vm_read32(t_own) != 0x00879EA0u) return;
    if (jsp_sup4_portrait) jsp_sup4_portrait(ctx, t_own);
    if (!jsp_ffa_on()) return;
    static int told = 0;
    if (log_on() && told < 4) { told++; std::printf("[ffabars] own part %08X:", t_own); for (uint32_t i = 0xA4; i < 0x134; i += 4) std::printf(" %X", vm_read32(t_own + i)); std::printf("\n"); std::fflush(stdout); }
    static const bool show = env_int("FFA_MATE", 0) != 0;          /* FFA_MATE=1: the portrait stays */
    if (!show) { vm_write32(t_own + 0xA4, 0); vm_write32(t_own + 0x11C, 0xFFFFFFFFu); vm_write32(t_own + 0x120, 0xFFFFFFFFu); }
}
extern "C" int ffa_bars_on(void) { return rows_on() ? 1 : 0; }
extern "C" int ffa_bars_split(void) { return g_split ? 1 : 0; }
extern "C" float ffa_bars_gauge_y(void) { return places().gauge; }
/* the first frame: the copies take their place before a fight can run (see ffa_look_take) */
void ffa_bars_reserve() { our_memory(); }
/* a bar of this mode: its count is the player's, not the team's (jsp_game.cpp ko_sound_gate) */
extern "C" int ffa_bars_owns(uint32_t bar) { for (const Pair& p : g_pair) if (row_in(p, bar) >= 0) return 1; return 0; }
/* feat_ffa_look.cpp: the side (0 left, 1 right) of the third row's bar that shows this picture, -1 = none */
extern "C" int ffa_bars_third(uint32_t ea) { for (int i = 0; i < g_thirds; i++) if (g_third[i].ea == ea) return g_third[i].side; return -1; }
#else
extern "C" int ffa_bars_third(uint32_t) { return -1; }
extern "C" int ffa_bars_owns(uint32_t) { return 0; }
void ffa_bars_reserve() {}
extern "C" int ffa_bars_draw(ppu_context*, uint32_t) { return 0; }
extern "C" int ffa_bars_logic(ppu_context*, uint32_t) { return 0; }
extern "C" int ffa_bars_on(void) { return 0; }
extern "C" void ffa_bars_draw_begin(uint32_t) {}
#endif   // JSP_US_CODE
