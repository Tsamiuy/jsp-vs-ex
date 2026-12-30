// feat_turbo.cpp -- Turbo Mode: a Free Battle where an attack that connects (hit or guarded) can be cancelled into any other move,
// as in Project M / Project+'s Turbo mode. Chosen with the Turbo Mode row of the Battle Modes page or the Turbo window of Stage Select (feat_menu_pages.cpp, g_mp_entry 3; feat_ko_window.cpp);
// jsp_game.cpp turns it on when that Free Battle's Character Select opens and off on the main menu (turbo_set).
//
// How the game moves a fighter from one action to the next (US 1.00 code, read from the disassembly):
//   Every fighter has an action component; each frame the message dispatcher hands it message 2 at func_0007A4D4 (r3 = component,
//   r4 = message, id at +8). The component holds two graphs, both read from OAFB files:
//     +0x610 the move graph (.ocm: which action follows which): +0x0C its file, +0x68 the current state, +0x74 its node
//     +0x68C the running action (.oam): its links with an exit number leave the action
//   Exit k of an action takes link k of that action's node in the move graph; the link names the next node and an entry number, and the
//   entry number picks the variation (Goku's Kamehameha: 0 standing, 1 ending a combo, 2 in the air). So "Circle from standing" is: the
//   exit of the stand action (0) with the condition pressed(Circle), then that link of the stand node. Fighters differ in both parts:
//   the same button is a different action number from one fighter to the next.
//   A request with a priority above 0 comes from outside the graph (being hit, ...): the move graph is cleared, and when that action ends
//   the fighter goes back to standing whatever was pressed. A request the graph makes itself has priority 0 and the graph goes on from it.
// Turbo: at message 2 for a fighter whose current action is an attack that has connected since it started, a fresh press of a move's
// button is looked up in the fighter's own stand (or, in the air, jump) action as above, and that link is given to the move graph the way
// the game's own exits are (state +0x30, then the graph's update, func_000C44E4). Nothing is remembered from earlier moves.
// Left to the game: the same button inside its own string (Square during atk_1..3, ...), and Cross / R2 when the running action has its
// own follow-up on them (the chase after a launch).
// TURBO_LOG=1 writes a log (turbo_log.txt in the working folder); TURBO=0 turns the feature off.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <cstring>
#include <mutex>
#ifdef _WIN32
#include <windows.h>
#endif
#include "ppu_recomp.h"
#include "jsp_region.h"

extern "C" void ps3_indirect_call_to(ppu_context* ctx, uint32_t target);
/* Port additions (not in the kit):
 *   - jsp_game.cpp filters indirect calls: only registered targets reach turbo_icall. The two targets are registered
 *     when Turbo is first switched on, so a game that never uses it pays nothing for them.
 *   - Nothing here runs in a rollback run or an online session (jsp_session_on), and not in an EU build (the
 *     addresses are the US 1.00 code's). */
extern "C" __attribute__((weak)) void jsp_icall_watch(uint32_t target);
extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern volatile int g_mp_entry;   /* feat_menu_pages.cpp: the Battle Modes row chosen last (3 Turbo Mode) */

namespace {

const uint32_t kToc = 0x008D3888u;
volatile bool g_on = false;
/* The wait after R1 alone, in frames: 5 at the game's own 30 a second, and as many more as the engine's frame rate
 * (the float at 0x0094B790) is higher, so the wait is the same time at 60. */
int r1_ticks() { union { uint32_t w; float f; } u; u.w = vm_read32(0x0094B790u); return (u.f > 31.0f && u.f < 241.0f) ? (int)(5.0f * u.f / 30.0f + 0.5f) : 5; }
thread_local int t_depth = 0;

FILE* tlog()
{
    static FILE* f = nullptr; static bool tried = false;
    if (!tried) { tried = true; const char* e = std::getenv("TURBO_LOG"); if (e && e[0] == '1') f = std::fopen("turbo_log.txt", "w"); }
    return f;
}
#define TLOG(...) do { if (FILE* _f = tlog()) { std::fprintf(_f, "%llu ", (unsigned long long)GetTickCount64()); std::fprintf(_f, __VA_ARGS__); std::fflush(_f); } } while (0)

bool gp(uint32_t p) { return p >= 0x00010000u && p < 0x30000000u && !(p & 3); }

/* a call into the game from the indirect-call hook: the caller's stack pointer is the one the hooked call would get, so the
 * callee's frame goes where the hooked function's will; `low` moves it further down to leave room for a buffer above it */
uint64_t gcall(const ppu_context* base, uint32_t fn, uint64_t r3, uint64_t r4 = 0, uint64_t r5 = 0, uint64_t r6 = 0, uint64_t r7 = 0,
               uint32_t toc = kToc, uint32_t low = 0x600)
{
    ppu_context t = *base;
    const uint64_t sp = (base->gpr[1] - low) & ~0xFull;
    vm_write32((uint32_t)sp, (uint32_t)(base->gpr[1] >> 32)); vm_write32((uint32_t)sp + 4, (uint32_t)base->gpr[1]);   /* back chain (64-bit) */
    t.gpr[1] = sp; t.gpr[2] = toc; t.gpr[3] = r3; t.gpr[4] = r4; t.gpr[5] = r5; t.gpr[6] = r6; t.gpr[7] = r7; t.gpr[8] = 0;
    t.fpr[1] = 0.0; t.fpr[2] = 0.0; t.lr = 0;
    t_depth++;
    ps3_indirect_call_to(&t, fn);
    while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = 0; f(&t); }
    t_depth--;
    return t.gpr[3];
}
/* a virtual call: object's vtable word `slot` is a function descriptor (code, TOC) */
uint64_t vcall(const ppu_context* base, uint32_t obj, uint32_t slot, uint64_t r4 = 0)
{
    const uint32_t vt = vm_read32(obj); if (!gp(vt)) return 0;
    const uint32_t d = vm_read32(vt + slot); if (!gp(d)) return 0;
    const uint32_t code = vm_read32(d), toc = vm_read32(d + 4); if (!code) return 0;
    return gcall(base, code, obj, r4, 0, 0, 0, toc);
}

/* command ids of the input; 4 to 6 are the "Square / Circle / Up+Circle" the jump actions ask for */
enum { C_SQ_ANY = 4, C_CIR_ANY = 5, C_UPCIR_ANY = 6, C_CROSS = 7, C_R1 = 8, C_R2 = 9, C_SQUARE = 13, C_R1SQ = 14, C_TRI = 15, C_R1TRI = 16,
       C_CIRCLE = 17, C_UPCIR = 18, C_R1CIR = 19 };
/* the component */
const uint32_t kGraph = 0x610, kGraphFile = 0x0C, kGraphState = 0x68, kCurAction = 0x4F4, kReqCount = 0x64, kReqs = 0x70, kReqSize = 0x90;
const int A_STAND = 0, A_GUARD = 1, A_JUMP = 8, A_AIRJUMP = 9, A_AIRSQUARE = 44;

struct Fighter {
    uint32_t comp = 0;
    int unit = -1;
    int action = -1;
    bool conn = false;          /* the current action connected (hit or guarded) */
    int prev_hits = 0;
    int r1_wait = 0;            /* R1 pressed alone: ticks until it becomes a guard cancel */
    int r1_seen = 0;            /* the game's count of R1 presses when it was last read (see tick) */
    bool air_jumped = false;    /* a cancel into the air jump this time in the air */
    unsigned long long t0 = 0, seen = 0;
    int cancels = 0;
};
Fighter g_f[24];
std::mutex g_mu;

/* the fighter's record; a new one takes the place of the one not seen for the longest (each fight makes new components) */
Fighter* fighter_of(uint32_t comp, bool make)
{
    Fighter* old = &g_f[0];
    for (auto& f : g_f) { if (f.comp == comp) return &f; if (f.seen < old->seen) old = &f; }
    if (!make) return nullptr;
    *old = Fighter(); old->comp = comp; old->seen = GetTickCount64();
    return old;
}

/* ---- OAFB files: 11 tables, each a count (top bit off) and its entries; 0 nodes, 1 links, 2 conditions, 3 numbers, 4 {action, mode} */
struct Oafb { uint32_t at[5] = { 0, 0, 0, 0, 0 }, n[5] = { 0, 0, 0, 0, 0 }; };
bool oafb(uint32_t p, Oafb& t)
{
    static const uint32_t size[5] = { 8, 8, 8, 4, 8 };
    if (!gp(p) || vm_read32(p) != 0x4F414642u) return false;
    p += 4;
    for (int i = 0; i < 5; i++) { t.n[i] = vm_read32(p) & 0x7FFFFFFFu; if (t.n[i] > 0x4000u) return false; t.at[i] = p + 4; p += 4 + t.n[i] * size[i]; }
    return true;
}
float num(const Oafb& t, uint32_t i) { float f = 0; if (i < t.n[3]) { const uint32_t w = vm_read32(t.at[3] + 4 * i); std::memcpy(&f, &w, 4); } return f; }
/* the move graph's node for an action (each action has one) */
uint32_t node_of(const Oafb& g, int action)
{
    for (uint32_t i = 0; i < g.n[0]; i++) {
        const uint32_t nd = g.at[0] + 8 * i, ix = vm_read16(nd + 2);
        if (vm_read16(nd) == 1 && ix < g.n[4] && (int)vm_read32(g.at[4] + 8 * ix) == action) return nd;
    }
    return 0;
}
uint32_t action_file(const ppu_context* ctx, uint32_t comp, int action) { return (uint32_t)vcall(ctx, comp, 0x28, (uint64_t)(int64_t)action); }

/* one of the game's own conditions, asked as the move graph's state would */
bool game_cond(const ppu_context* ctx, uint32_t state, uint32_t type, uint32_t args, uint32_t nargs)
{
    const uint32_t ev = gp(state) ? vm_read32(state + 0x2C) : 0;
    if (!gp(ev) || vm_read32(ev) != 0x00873CF8u) return false;
    const uint32_t ref = (uint32_t)((ctx->gpr[1] - 0x200) & ~0xFull);
    vm_write32(ref, args); vm_write32(ref + 4, nargs);
    return (gcall(ctx, 0x000434D4u, ev, type, state, 0, ref) & 0xFFFFFFFFu) != 0;
}

struct Move { uint32_t link = 0; int action = -1, entry = 0; };
/* where a button leads from action `from` for this fighter; `prefer` is taken when it is one of several */
bool find_move(const ppu_context* ctx, uint32_t comp, int from, int cmd, int cmd2, int prefer, Move& out)
{
    Oafb g, a;
    if (!oafb(vm_read32(comp + kGraph + kGraphFile), g) || !oafb(action_file(ctx, comp, from), a)) return false;
    const uint32_t nd = node_of(g, from);
    if (!nd) return false;
    const uint32_t first = vm_read16(nd + 4), count = vm_read16(nd + 6), state = vm_read32(comp + kGraph + kGraphState);
    if (first + count > g.n[1]) return false;
    bool found = false;
    for (uint32_t i = 0; i < a.n[0]; i++) {
        const uint32_t an = a.at[0] + 8 * i, lf = vm_read16(an + 4), lc = vm_read16(an + 6);
        for (uint32_t l = lf; l < lf + lc && l < a.n[1]; l++) {
            const uint32_t lk = a.at[1] + 8 * l, ex = vm_read16(lk + 2), cf = vm_read16(lk + 4), cc = vm_read16(lk + 6);
            if (ex == 0xFFFFu || ex >= count) continue;
            bool button = false, ok = true;
            for (uint32_t c = cf; c < cf + cc && c < a.n[2]; c++) {
                const uint32_t cd = a.at[2] + 8 * c, ty = vm_read32(cd), af = vm_read16(cd + 4);
                if (ty == 2 || ty == 4 || ty == 7) {      /* held, pressed, pressed (kept) */
                    const int k = (int)num(a, af);
                    if (ty == 2 && k == C_R1 && cmd != C_R1) { ok = false; break; }   /* R1 with something else: a step */
                    if (k == cmd || (cmd2 > 0 && k == cmd2)) button = true;
                    else if (ty != 2) { ok = false; break; }
                }
            }
            if (!button || !ok) continue;
            const uint32_t link = g.at[1] + 8 * (first + ex), to = vm_read8(link);
            if (to >= g.n[0]) continue;
            const uint32_t tn = g.at[0] + 8 * to, ix = vm_read16(tn + 2);
            if (vm_read16(tn) != 1 || ix >= g.n[4]) continue;
            const int act = (int)vm_read32(g.at[4] + 8 * ix);
            if (act <= 0 || (found && !(act == prefer && out.action != prefer))) continue;
            for (uint32_t c = cf; ok && c < cf + cc && c < a.n[2]; c++) {     /* 28 the fighter's form, 38 its stock (Naruto, Bobobo, ...) */
                const uint32_t cd = a.at[2] + 8 * c, ty = vm_read32(cd);
                if (ty == 28 || ty == 38) ok = game_cond(ctx, state, ty, a.at[3] + 4 * vm_read16(cd + 4), vm_read16(cd + 6));
            }
            if (!ok) continue;
            out.link = link; out.action = act; out.entry = vm_read8(link + 1); found = true;
            if (prefer < 0 || act == prefer) return true;
        }
    }
    return found;
}

bool cancellable(int a) { return (a >= 23 && a <= 46) || (a >= 88 && a <= 107) || a == 131; }
bool same_string(int cur, int target, int cmd)
{
    if (target == 23) return cur >= 23 && cur <= 28;
    if (target == 29) return cur >= 29 && cur <= 34;
    if (target == 35 || target == 36) return cur >= 35 && cur <= 40;
    if (cmd == C_SQUARE && target >= 43 && target <= 46) return cur >= 43 && cur <= 46;
    return cur == target;
}

/* out of Stamina and the move costs some: the game's own exits are refused then too (func_00046D58) */
bool cannot_pay(const ppu_context* ctx, int unit, int action)
{
    const uint32_t st = (uint32_t)gcall(ctx, 0x000608A8u, (uint64_t)unit);
    if (!gp(st) || (vcall(ctx, st, 0x18, 6) & 0xFFFFFFFFu) == 0) return false;
    const uint32_t row = (uint32_t)gcall(ctx, 0x00061854u, (uint64_t)unit, (uint64_t)(int64_t)action);
    return gp(row) && (int)vm_read32(row + 0x0C) > 0;
}

/* gives the link to the move graph, as an exit of the running action does (func_00042534, then the graph's update) */
bool go(const ppu_context* ctx, Fighter& f, const Move& m, const char* why)
{
    const uint32_t graph = f.comp + kGraph, state = vm_read32(graph + kGraphState);
    if (!gp(state) || (vm_read8(graph + 4) & 1)) { TLOG("unit %d: %s not taken, action %d is not the move graph's\n", f.unit, why, f.action); return false; }
    if (cannot_pay(ctx, f.unit, m.action)) { TLOG("unit %d: %s not taken, no Stamina for action %d\n", f.unit, why, m.action); return false; }
    const uint32_t n0 = vm_read32(f.comp + kReqCount);
    vm_write32(state + 0x30, m.link);
    vcall(ctx, graph, 0x14);
    const uint32_t n1 = vm_read32(f.comp + kReqCount);
    if (n1 <= n0 || n1 > 8) { TLOG("unit %d: %s: the graph made no request for action %d (%u -> %u)\n", f.unit, why, m.action, n0, n1); return false; }
    const uint32_t rq = f.comp + kReqs + kReqSize * (n1 - 1);
    f.cancels++;
    TLOG("unit %d: CANCEL action %d -> %d entry %d (%s, request %d/%d priority %08X, %llu ms into it, cancel %d)\n", f.unit, f.action, m.action, m.entry, why,
         (int)vm_read32(rq + 4), (int)vm_read32(rq), vm_read32(rq + 12), (unsigned long long)(GetTickCount64() - f.t0), f.cancels);
    return true;
}

void tick(const ppu_context* ctx, uint32_t comp)
{
    const uint32_t owner = vm_read32(comp + 8);
    if (!gp(owner)) return;
    const int unit = (int)vm_read32(owner + 4);
    if (unit < 0 || unit > 7) return;
    std::lock_guard<std::mutex> lk(g_mu);
    Fighter& f = *fighter_of(comp, true);
    f.seen = GetTickCount64();
    const int cur = (int)vm_read32(comp + kCurAction);
    if (f.unit != unit || f.action != cur) { f.unit = unit; f.action = cur; f.conn = false; f.r1_wait = 0; f.r1_seen = 0; f.t0 = f.seen; TLOG("unit %d comp %08X: action %d\n", unit, comp, cur); }
    const uint32_t body = (uint32_t)gcall(ctx, 0x0006023Cu, (uint64_t)unit, 1);
    if (!gp(body)) return;
    const bool air = (vcall(ctx, body, 32) & 0xFF) != 0;
    if (!air) f.air_jumped = false;
    if (!cancellable(f.action)) { f.r1_wait = 0; f.r1_seen = 0; return; }
    /* hits of the action (guarded ones too): a rise since the last tick is a connection */
    const uint32_t hb = (uint32_t)((ctx->gpr[1] - 0x200) & ~0xFull);
    vm_write32(hb, 0); vm_write32(hb + 4, 0);
    gcall(ctx, 0x000437E4u, hb, (uint64_t)unit);
    const int hits = (int)vm_read32(hb);
    if (hits > f.prev_hits && !f.conn) { f.conn = true; TLOG("unit %d: action %d connected (hits %d -> %d, %s)\n", unit, f.action, f.prev_hits, hits, air ? "air" : "ground"); }
    f.prev_hits = hits;
    if (!f.conn) return;
    auto pressed = [&](int cmd) { return cmd > 0 && (vcall(ctx, body, 48, (uint64_t)cmd) & 0xFFFFFFFFu) != 0; };
    struct B { int cmd, any; const char* name; };
    static const B buttons[] = {
        { C_R1SQ, 0, "R1+Square" }, { C_R1TRI, 0, "R1+Triangle" }, { C_R1CIR, 0, "R1+Circle" }, { C_UPCIR, C_UPCIR_ANY, "Up+Circle" },
        { C_CIRCLE, C_CIR_ANY, "Circle" }, { C_TRI, 0, "Triangle" }, { C_SQUARE, C_SQ_ANY, "Square" }, { C_CROSS, 0, "Cross" }, { C_R2, 0, "R2" },
    };
    for (const B& b : buttons) {
        if (!pressed(b.cmd)) continue;
        Move m;
        if ((b.cmd == C_CROSS || b.cmd == C_R2) && find_move(ctx, comp, f.action, b.cmd, 0, -1, m)) {
            TLOG("unit %d: %s left to the game (action %d has its own follow-up, action %d entry %d)\n", unit, b.name, f.action, m.action, m.entry); return; }
        if (!find_move(ctx, comp, air ? A_JUMP : A_STAND, b.cmd, air ? b.any : 0, air && b.cmd == C_SQUARE ? A_AIRSQUARE : -1, m)) continue;
        if (same_string(f.action, m.action, b.cmd)) continue;             /* the game's own string */
        if (m.action == A_AIRJUMP && f.air_jumped) continue;       /* one air jump per air time */
        if (!go(ctx, f, m, b.name)) return;
        if (m.action == A_AIRJUMP) f.air_jumped = true;
        f.r1_wait = 0; f.r1_seen = 0; f.conn = false;              /* the new action must connect again */
        return;
    }
    if (!air) {
        /* The query answers with the game's count of presses since its press buffer was last cleared, not with
         * "pressed this frame": after one press it stays above 0 until the action ends. So the wait starts when the
         * count rises, and runs down on the ticks after it. */
        const int r1n = (int)(vcall(ctx, body, 48, (uint64_t)C_R1) & 0xFFFFFFFFu);
        const bool r1_new = r1n > f.r1_seen;
        f.r1_seen = r1n;
        if (r1_new) { f.r1_wait = r1_ticks(); TLOG("unit %d: R1 seen in action %d, the guard follows in %d ticks if nothing else is pressed\n", unit, f.action, f.r1_wait); }
        else if (f.r1_wait > 0 && --f.r1_wait == 0) { Move m;
            if (!find_move(ctx, comp, A_STAND, C_R1, 0, A_GUARD, m) || m.action != A_GUARD) TLOG("unit %d: R1 (guard) not taken, no guard move found from standing (found action %d)\n", unit, m.action);
            else if (go(ctx, f, m, "R1 (guard)")) f.conn = false; }
    }
}

volatile int g_pick = 0;            /* the Stage Select switch (feat_ko_window.cpp's Turbo window shows and changes it) */
volatile bool g_stage_arm = false;  /* the mode is on from that switch (not from the Turbo Mode row) */
bool turbo_off() { static const bool off = [] { const char* e = std::getenv("TURBO"); return (e && e[0] == '0') || !JSP_US_CODE; }(); return off; }
void switch_to(bool want)
{
    std::lock_guard<std::mutex> lk(g_mu);
    if (want == g_on) return;
    for (auto& f : g_f) f = Fighter();
    if (!want) g_stage_arm = false;
    if (want) { static bool watched = false; if (!watched && jsp_icall_watch) { watched = true; jsp_icall_watch(0x0007A4D4u); jsp_icall_watch(0x0007A880u); } }
    g_on = want;
    std::printf("[turbo] %s\n", want ? "on: attacks that connect cancel into other moves" : "off"); std::fflush(stdout);
    TLOG("turbo %s\n", want ? "on" : "off");
}

} // namespace

/* on: at once. off: at once when another row was chosen; the main menu itself asks for it on every poll while it is up, and that counts
 * after a full second, so a moment of the main menu between a fight and Character Select does not end the mode. */
extern "C" void turbo_set(int on)
{
    const bool off = turbo_off();
    static unsigned long long since = 0, last = 0;
    const unsigned long long now = GetTickCount64();
    if (jsp_session_on && jsp_session_on()) { since = 0; if (g_on) switch_to(false); return; }
    if (on && !off) { since = 0; switch_to(true); return; }
    if (!g_on) return;
    if (off || (g_mp_entry != 3 && !g_stage_arm)) { since = 0; switch_to(false); return; }
    if (!since || now - last > 500) since = now;
    last = now;
    if (now - since >= 1000) { since = 0; switch_to(false); }
}
extern "C" int turbo_active(void) { return g_on ? 1 : 0; }
extern "C" int turbo_there(void) { return turbo_off() ? 0 : 1; }      /* this build and disc have it, and TURBO=0 is not set */
/* The Stage Select switch (Free Battle): kept until it is changed or the game is closed. TURBO_PICK=1: on from the start. */
extern "C" int turbo_pick_get(void)
{
    static const bool first = [] { const char* e = std::getenv("TURBO_PICK"); if (e && e[0] == '1') g_pick = 1; return true; }();
    (void)first; return g_pick;
}
extern "C" void turbo_pick_set(int on)
{
    (void)turbo_pick_get(); on = on ? 1 : 0; if (on == g_pick) return;
    g_pick = on; std::printf("[turbo] Stage Select switch: %s\n", on ? "on" : "off"); std::fflush(stdout);
}
/* From the Stage Select window, every frame it is up: what the fight that follows gets (1 on, 0 off); and with 0 when any
 * other Stage Select opens. The mode then ends like the row's: on the main menu after a full second (turbo_set).
 * Experiments builds only: TURBO_TEST=1 makes every Stage Select ask for the mode (a Training fight with a target that
 * stands still, to compare the same presses at two frame rates). */
extern "C" void turbo_stage(int on)
{
#if JSP_EXPERIMENTS
    { static const bool test = [] { const char* e = std::getenv("TURBO_TEST"); return e && e[0] == '1'; }(); if (test) on = 1; }
#endif
    if (turbo_off() || (jsp_session_on && jsp_session_on())) on = 0;
    switch_to(on != 0);
    g_stage_arm = on != 0;
}

/* from training_icall (jsp_game.cpp), every indirect call */
void turbo_icall(uint32_t target, uint64_t* gpr)
{
    if (!g_on || t_depth) return;
    if (jsp_session_on && jsp_session_on()) return;
    const ppu_context* ctx = reinterpret_cast<const ppu_context*>(reinterpret_cast<const char*>(gpr) - offsetof(ppu_context, gpr));
    if (target == 0x0007A880u) {          /* an action starts (from func_00079AD4): also the same action again */
        if ((uint32_t)ctx->lr != 0x00079B50u) return;
        std::lock_guard<std::mutex> lk(g_mu);
        if (Fighter* f = fighter_of((uint32_t)gpr[3], false)) { f->action = -1; f->conn = false; f->r1_wait = 0; f->r1_seen = 0; }
        return;
    }
    if (target == 0x0007A4D4u) {          /* a component's message: 2 = its frame */
        const uint32_t msg = (uint32_t)gpr[4];
        if (!gp(msg) || vm_read32(msg + 8) != 2u) return;
        tick(ctx, (uint32_t)gpr[3]);
    }
}
