// feat_ffa.cpp -- Free For All: a Free Battle where every fighter can hit every other fighter, CPUs go after anyone,
// and the first fighter to reach the KO target wins. No teams.
//
// How it is chosen: its own row on the Battle Modes page (g_mp_entry 6, jsp_game.cpp). Every fight started from there is a
// Free For All; on its Stage Select the KOs window also has lives (last one standing), L1 / R1 change between them. No other mode has
// it: not Free Battle, Training, the Impossible fight, Arcade / Story, nor an online rollback match (g_ko_track).
//
// What it changes in a fight (the fighters are still built as two teams underneath; the port overrides the team tests):
//   - Hits: func_00060AA4 (same_team(unit a, unit b): both units' team objects compared) is wrapped by an entry / leave hook
//     from port/lift_game_hooks.json (the lifter's --fn-hooks). For two different units that are both fighters (battle world
//     role 1 or 2) it answers "not the same team", so attacks, projectiles and the hit reaction treat a partner like an
//     opponent. func_00060B24 (is_hostile) asks it too. A Support (role 3) belongs to the fighter who called it: it gets
//     his team number, so it goes for the three others and never for him, and its hits count as his.
//   - CPUs: the AI unit (func_0001F758's r3: +0x14 bit 1 a CPU, +0x18 battle unit, +0x1C team) gets team 2 + unit, so
//     the AI's own team tests see everybody as an opponent. FFA_AI=0 leaves the AI alone.
//   - KOs: who hit whom comes from the hit message a fighter's hit receiver (vtable 0x00875108, +0x18 its unit) gets in
//     func_00084AF0 (r5 = the message; +0x04 = the attacking unit, logged with FFA_LOG=1); the KO itself from the
//     damage call func_00085B84 (health object, damage), made while that receiver's message is handled (func_00084FF0).
//     The last fighter to hit the KO'd fighter (within 10 s) scores. First to the KO target (Stage Select's KOs to win,
//     1-5, 3 by default) wins.
//   - The game's own KO counters (vtable 0x00876558: +0x24 scored, +0x28 limit) are held at 0 with a limit of 3, so the
//     game never ends the match on its own team count. On the winning KO both counters are set one short of the limit,
//     and the game's own count for that KO ends the match (its win screen shows a team; the port's banner names the winner).
//   - On screen (the port's overlay): a scoreboard while the fight runs, and the winner's banner.
// FFA_LOG=1 logs to ffa_log.txt next to the exe, FFA_DIAG=1 adds who asks about teams, sides and targets. FFA=0 turns the feature off completely.
// Online: off (a rollback match runs the game's normal teams).
#include <cmath>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#ifdef _WIN32
#include <windows.h>
#endif
#include "ppu_recomp.h"
#include "jsp_region.h"
#include "jsp_overlay_api.h"
#include "feat_ffa_label.h"
#include "feat_ffa_table.h"
bool ffa_results_table(void);   // feat_ffa_results.cpp
bool ffa_results_next(void);
extern "C" __attribute__((weak)) int jsp_port_menu_overlay_held(void);   // jsp_port_menu.cpp: 1 while the in-game settings page has the layer
extern "C" __attribute__((weak)) int jsp_net_overlay_held(void);         // the online notes: 1 while they have it
#include "jsp_unit_names.h"

// from jsp_game.cpp (its C API; jsp_ffa_* are added there by the Free For All kit)
extern "C" int jsp_on_stagesel(void);
extern "C" int jsp_training_active(void);
extern "C" int jsp_main_list_open(void);
extern "C" int jsp_ffa_ko_win(void);
extern "C" int jsp_ffa_imp_mode(void);
extern "C" volatile int g_ko_track;          // an online rollback match is running
extern volatile int g_mp_entry;              // feat_menu_pages.cpp: which row of the Battle Modes page was chosen; 6 = Free For All
// Port additions (not in the kit): jsp_game.cpp filters indirect calls, so the targets of on_icall are registered when the
// box is first switched on (a game that never uses it pays nothing); and the Stage Select box does nothing in a rollback
// run or an online session (jsp_session_on), where SELECT stays the game's.
extern "C" __attribute__((weak)) void jsp_icall_watch(uint32_t target);
extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" __attribute__((weak)) int jsp_kow_enabled(void);   // feat_ko_window.cpp
void ffa_watch_tick();              // feat_ffa_watch.cpp
bool ffa_watch_pad(uint32_t port, uint16_t pressed, uint16_t* b, uint16_t* lx, uint16_t* ly);
int ffa_watch_shown(int n);
extern "C" int jsp_ffa_player_unit(int n);
extern "C" int jsp_ffa_seen_unit(int u);   // feat_ffa_watch.cpp: the fighter whose numbers a player sees
extern "C" int ffa_bars_on(void);   // feat_ffa_bars.cpp: the four KO bars stand where the strip was

namespace {

// ---------------------------------------------------------------- switches and log
bool env_off(const char* n) { const char* e = std::getenv(n); return e && e[0] == '0'; }
bool env_on(const char* n) { const char* e = std::getenv(n); return e && e[0] == '1'; }
const bool kFeature = !env_off("FFA") && JSP_US_CODE;
const bool kAI = !env_off("FFA_AI");
const bool kTeams = !env_off("FFA_TEAMS");   // FFA_TEAMS=0: keep the game's team values

FILE* flog()
{
    static FILE* f = nullptr; static bool tried = false;
    if (!tried) { tried = true; if (env_on("FFA_LOG") || env_on("FFA_DIAG")) f = std::fopen("ffa_log.txt", "w"); }
    return f;
}
#define FLOG(...) do { if (FILE* _f = flog()) { std::fprintf(_f, "%llu ", (unsigned long long)GetTickCount64()); std::fprintf(_f, __VA_ARGS__); std::fflush(_f); } } while (0)

bool heap(uint32_t a) { return a >= 0x10000000u && a < 0x20000000u && !(a & 3u); }

// ---------------------------------------------------------------- the choice
// the box's second setting, Last One Standing (lives instead of KOs); AUTO_FFA=lives (test only, the auto-pilot) starts with it
volatile bool g_lives_pick = [] { const char* e = std::getenv("AUTO_FFA"); return e && e[0] == 'l'; }();
bool g_stock = false;             // this fight is Last One Standing (taken from g_lives_pick when the fight starts)
volatile bool g_armed = false;    // the fight being set up comes from this mode's Stage Select

constexpr int kEntry = 6;         // the Battle Modes page's Free For All row (g_mp_entry)
bool ffa_mode()                   // chosen on the menu: from the row's press until the main list is back
{
    return kFeature && g_mp_entry == kEntry && !jsp_training_active() && jsp_ffa_imp_mode() == 0
        && !(jsp_session_on && jsp_session_on());
}
bool fb_stagesel() { return ffa_mode() && jsp_on_stagesel(); }
bool live() { return g_armed && !g_ko_track && ffa_mode(); }

// ---------------------------------------------------------------- the battle world
uint32_t world()
{
    const uint32_t w0 = vm_read32(0x008D3888u - 0x7A90u);
    if (w0 < 0x00010000u || w0 >= 0x30000000u || (w0 & 3u)) return 0;
    const uint32_t w = vm_read32(w0);
    return (w >= 0x10000000u && w < 0x60000000u && !(w & 3u)) ? w : 0u;
}
uint32_t unit_rec(uint32_t w, int u) { return w + 0x60u + 0x94u * (uint32_t)u; }
bool is_fighter(int u)
{
    if (u < 0 || u > 5) return false;
    const uint32_t w = world();
    if (!w) return false;
    const uint32_t role = vm_read32(unit_rec(w, u) + 0x08);
    return role == 1u || role == 2u;
}


// ---------------------------------------------------------------- diagnostics (FFA_DIAG=1)
// Who asks about teams while the fight runs: each hooked team function counts its callers (the return address the
// lifted code puts in ctx->lr), and the hit pipeline's steps count fighter pairs. A summary goes to the log every
// 5 seconds of a fight, so the log shows which step stops a hit on a partner.
const bool kDiag = env_on("FFA_DIAG");
struct LrCount { uint32_t lr; uint32_t n; };
struct LrTable { const char* name; LrCount e[96]; int used = 0; };
LrTable g_lr_same{ "same_team 0x60AA4", {}, 0 }, g_lr_tidx{ "team_of_unit 0x60B8C", {}, 0 }, g_lr_other{ "other_team 0x5F074", {}, 0 },
        g_lr_t2{ "team of a unit 0x63070", {}, 0 };
std::mutex g_diag_mu;
uint32_t g_pairs[4][6][6];   // 0 contact 0xB6700, 1 contact 0xB5CF4, 2 hit message 0x84AF0 (by msg+4), 3 same_team asked
const char* kPairName[4] = { "attack contact B6700 (attacker -> other)", "contact B5CF4 (owner -> other)",
                             "hit message 84AF0 (msg+4 -> receiver)", "same_team asked (a, b)" };
int g_diag_lines = 0;
unsigned long long g_diag_t = 0;

void lr_note(LrTable& t, uint32_t lr)
{
    std::lock_guard<std::mutex> lk(g_diag_mu);
    for (int i = 0; i < t.used; i++) if (t.e[i].lr == lr) { t.e[i].n++; return; }
    if (t.used < 96) t.e[t.used++] = { lr, 1u };
}
void pair_note(int k, int a, int b)
{
    if (a < 0 || a > 5 || b < 0 || b > 5) return;
    std::lock_guard<std::mutex> lk(g_diag_mu);
    g_pairs[k][a][b]++;
}
void diag_reset()
{
    std::lock_guard<std::mutex> lk(g_diag_mu);
    g_lr_same.used = g_lr_tidx.used = g_lr_other.used = g_lr_t2.used = 0;
    std::memset(g_pairs, 0, sizeof g_pairs);
    g_diag_lines = 0;
}
void diag_dump(const char* why)
{
    if (!kDiag) return;
    std::lock_guard<std::mutex> lk(g_diag_mu);
    FLOG("==== diagnostics (%s) ====\n", why);
    for (LrTable* t : { &g_lr_same, &g_lr_tidx, &g_lr_other, &g_lr_t2 }) {
        FLOG("  %s, callers (return address: calls):", t->name);
        if (FILE* f = flog()) { for (int i = 0; i < t->used; i++) std::fprintf(f, " %06X:%u", t->e[i].lr, t->e[i].n); std::fprintf(f, "\n"); std::fflush(f); }
    }
    for (int k = 0; k < 4; k++) {
        FLOG("  %s:", kPairName[k]);
        if (FILE* f = flog()) {
            for (int a = 0; a < 6; a++) for (int b = 0; b < 6; b++) if (g_pairs[k][a][b]) std::fprintf(f, " %d>%d:%u", a, b, g_pairs[k][a][b]);
            std::fprintf(f, "\n"); std::fflush(f);
        }
    }
}


// ---------------------------------------------------------------- the fight
struct Fighter { bool on = false; int chr = -1; int team = -1; bool cpu = false; int pad = -1; int score = 0; int downs = 0;
                 int lives = 0; bool out = false; int out_by = -1; long long dmg = 0; int bursts = 0; };   // lives, out, damage dealt, Bursts
// the KO feed (newest last)
struct Feed { int by = -1, victim = -1; bool out = false; unsigned long long t = 0; unsigned id = 0; };
extern int g_winner;
Feed g_feed[6]; unsigned g_feed_id = 0;
/* the match as it ended, for the table before the Results window: kept apart, since leaving the victory scene with a button already
 * starts the count anew. n = 0: no table (again once somebody is knocked out in the next match, or on Stage Select). */
struct TableRow { int unit = -1, kos = 0, falls = 0, damage = 0, bursts = 0; std::string name; };
struct Table { int n = 0; unsigned id = 0; TableRow r[6]; } g_table;
/* who is in front: most KOs (or most lives left, then KOs), then fewer falls, then more damage */
bool ahead(int a, int b);
int leader();                       // -1 while nobody did anything
void feed_add(int by, int victim, bool out)
{
    if (g_winner < 0) g_table.n = 0;
    for (int i = 0; i < 5; i++) g_feed[i] = g_feed[i + 1];
    g_feed[5] = { by, victim, out, GetTickCount64(), ++g_feed_id };
}
Fighter g_f[6];
int g_target = 3;                       // KOs to win this fight
int g_winner = -1;                      // unit that won, -1 none yet
bool g_ending = false;                  // the winning KO was given to the game
int g_solo_logs = 0;
int g_solo_team_logs = 0;
int g_hide_logs = 0;
volatile int g_force_side = -1;          // the winner's real side while the winning KO is processed (see win())
unsigned long long g_force_t = 0;
volatile bool g_need_new = true;        // a menu screen was seen: the next HUD read starts a new fight
unsigned long long g_last_hud = 0, g_fight_t0 = 0, g_last_scan = 0;
int g_scans = 0;                        // searches for the KO counters this fight (given up after 10)
uint32_t g_ctr[2] = { 0, 0 };           // the game's two KO counter objects
struct Hit { int by = -1; unsigned long long t = 0; };
Hit g_hit[6];
int g_cur_recv = -1; unsigned long long g_cur_recv_t = 0;   // the hit receiver whose message is being handled
uint32_t g_hp_unit_obj[6];              // health object seen for each unit
int g_overrides = 0, g_ai_writes = 0, g_hit_logs = 0;
// The game's team test takes ENTITY ids, not battle units (the fighters' attacks asked about entity 8 and up).
// A fighter's hit receiver (vtable 0x00875108) knows both: +0x18 its battle unit, +0x08 -> +0x04 its entity.
constexpr int kEnt = 1024;
volatile int8_t g_ent_unit[kEnt];       // entity -> battle unit + 1 (0 = not known)
int g_unmapped_logs = 0;
void ent_dump(int32_t e, const char* why);
void teams_reset();
void mw_new_fight();
void tgt_reset();
void ent_reset() { for (int i = 0; i < kEnt; i++) g_ent_unit[i] = 0; }
void ent_learn(uint32_t recv)
{
    const uint32_t u = vm_read32(recv + 0x18), p = vm_read32(recv + 0x08);
    if (u > 5 || !heap(p)) return;
    const uint32_t e = vm_read32(p + 0x04);
    if (e >= (uint32_t)kEnt || g_ent_unit[e] == (int8_t)(u + 1)) return;
    g_ent_unit[e] = (int8_t)(u + 1);
    FLOG("entity %u is battle unit %u\n", e, u);
    if (kDiag) ent_dump((int32_t)e, "a fighter's hit receiver");
}
// the game's component table (func_000C65C0): manager *(*(0x008CC758)), +76 entity table, entry +20 component array
uint32_t ent_comp(uint32_t e, uint32_t kind)
{
    const uint32_t g = vm_read32(0x008CC758u);
    if (g < 0x10000u || g >= 0x30000000u || (g & 3u)) return 0;
    const uint32_t mgr = vm_read32(g);
    if (!heap(mgr)) return 0;
    const uint32_t tbl = vm_read32(mgr + 76);
    if (!heap(tbl) || e >= (uint32_t)kEnt) return 0;
    const uint32_t rec = vm_read32(tbl + 4u * e);
    if (!heap(rec)) return 0;
    const uint32_t arr = vm_read32(rec + 20);
    if (!heap(arr)) return 0;
    const uint32_t c = vm_read32(arr + 4u * kind);
    return heap(c) ? c : 0u;
}
bool g_ent_dumped[kEnt];
void ent_dump(int32_t e, const char* why)
{
    if (e < 0 || e >= kEnt || g_ent_dumped[e]) return;
    g_ent_dumped[e] = true;
    if (FILE* f = flog()) {
        std::fprintf(f, "%llu entity %d (%s): components", (unsigned long long)GetTickCount64(), e, why);
        for (uint32_t k = 0; k < 32; k++) { const uint32_t c = ent_comp((uint32_t)e, k); if (c) std::fprintf(f, " %u:%08X/vt %08X", k, c, vm_read32(c)); }
        const uint32_t c6 = ent_comp((uint32_t)e, 6);
        if (c6) { std::fprintf(f, "\n    kind 6 words:"); for (int i = 0; i < 24; i++) std::fprintf(f, " %08X", vm_read32(c6 + 4u * i)); }
        std::fprintf(f, "\n"); std::fflush(f);
    }
}
int ent_fighter(int32_t e)
{
    if (e < 0 || e >= kEnt) return -1;
    const int u = g_ent_unit[e] - 1;
    return (u >= 0 && is_fighter(u)) ? u : -1;
}
// A Support's entity: component 14 names the entity that called it (+0x18; the game's own func_000603DC and its slot +0x14).
// The fighter behind an entity, his Support included (-1: nobody known).
int ent_owner(int32_t e)
{
    const int u = ent_fighter(e);
    if (u >= 0 || e < 0 || e >= kEnt || g_ent_unit[e] == 0) return u;
    const uint32_t c = ent_comp((uint32_t)e, 14);
    return c ? ent_fighter((int32_t)vm_read32(c + 0x18)) : -1;
}
std::recursive_mutex g_mu;

void read_fighters()
{
    const uint32_t w = world();
    if (!w) return;
    for (int u = 0; u < 6; u++) {
        const uint32_t r = unit_rec(w, u), role = vm_read32(r + 0x08);
        Fighter& f = g_f[u];
        const bool on = role == 1u || role == 2u;
        if (on && !f.on) {
            f.on = true; f.chr = (int)(vm_read32(r) >> 16); f.team = (int)vm_read32(r + 0x0C); f.cpu = vm_read32(r + 0x20) == 3u; f.pad = (int)vm_read32(r + 0x20);
            const char* n = jnames::fighter_name(f.chr);
            FLOG("fighter: unit %d %s (character %d) team %d%s\n", u, n ? n : "?", f.chr, f.team, f.cpu ? " CPU" : "");
        }
        if (!on) f.on = false;
    }
}

void bar_reset();
void burst_reset();
void burst_tick();
extern bool g_ai_seen[6];
extern bool g_tgt_seen;
extern int32_t g_hp_full[6];
extern bool g_hurt;
extern bool g_left_results;
extern int g_rec_n;
void recs_restore();
void new_fight(unsigned long long now)
{
    recs_restore();   // the pick table's sides back first (read_fighters reads them)
    g_tgt_seen = false; g_hurt = false; g_left_results = false; for (auto& h : g_hp_full) h = 0;
    for (auto& a : g_ai_seen) a = false;
    for (auto& f : g_f) f = Fighter();
    for (auto& h : g_hit) h = Hit();
    for (auto& o : g_hp_unit_obj) o = 0;
    g_winner = -1; g_ending = false; g_solo_logs = 0; g_hide_logs = 0; g_solo_team_logs = 0; g_force_side = -1; g_ctr[0] = g_ctr[1] = 0; g_last_scan = 0; g_scans = 0; g_fight_t0 = now;
    g_overrides = 0; g_ai_writes = 0; g_hit_logs = 0; g_cur_recv = -1; g_unmapped_logs = 0;
    ent_reset();
    teams_reset();
    mw_new_fight();
    tgt_reset();
    bar_reset();
    burst_reset();
    for (auto& d : g_ent_dumped) d = false;
    const int k = jsp_ffa_ko_win();
    g_target = k >= 1 && k <= 5 ? k : 3;
    g_stock = g_lives_pick;
    for (auto& fe : g_feed) fe = Feed();
    if (g_diag_t) diag_dump("end of the last fight (after the winning KO, if there was one)");
    diag_reset(); g_diag_t = now;
    if (g_stock) FLOG("---- new Free For All fight: Last One Standing, %d %s each ----\n", g_target, g_target == 1 ? "life" : "lives");
    else FLOG("---- new Free For All fight: first to %d KOs ----\n", g_target);
    read_fighters();
}

const char* name_of(int u)
{
    static char buf[6][40];
    const char* n = (u >= 0 && u < 6) ? jnames::fighter_name(g_f[u].chr) : nullptr;
    std::snprintf(buf[u < 0 || u > 5 ? 0 : u], 40, "%s", n ? n : "Fighter");
    return buf[u < 0 || u > 5 ? 0 : u];
}

// the game's KO counters: found in the fight's heap like jsp_game.cpp's KOs to win does (red's is the lower address)
bool ctr_ok(uint32_t a) { return heap(a) && vm_read32(a) == 0x00876558u; }

void scan_counters()
{
    int found = 0;
    for (uint32_t page = 0x19000000u; page < 0x20000000u && found < 2; ) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(vm_base + page, &mi, sizeof mi)) break;
        const uint64_t end64 = (uint64_t)((uint8_t*)mi.BaseAddress - vm_base) + mi.RegionSize;
        const uint32_t region_end = end64 > 0x20000000ull ? 0x20000000u : (uint32_t)end64;
        const bool readable = mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD));
        const uint32_t from = page;
        page = region_end > page ? region_end : page + 0x1000u;
        if (!readable) continue;
        for (uint32_t a = (from + 3u) & ~3u; a + 0x30u < region_end && found < 2; a += 4) {
            if (vm_read32(a) != 0x00876558u) continue;
            const int32_t cnt = (int32_t)vm_read32(a + 0x24), lim = (int32_t)vm_read32(a + 0x28);
            if (cnt < 0 || cnt > 20 || lim < 1 || lim > 20 || cnt > lim) continue;
            g_ctr[found++] = a;
            FLOG("KO counter %d at %08X: count %d limit %d\n", found - 1, a, cnt, lim);
        }
    }
    if (found < 2) g_ctr[0] = g_ctr[1] = 0;
}

// ---------------------------------------------------------------- no teams in the fight
// Every fighter entity has a kind-6 component (vtable 0x00875198, the health object). Its +0x14 is the team, +0x18 the
// battle unit. The game's team tests read that +0x14 through func_00060A48 / the component's slot +0x14 (this + 20),
// some of them inline (the hit receiver func_0008436C at 0x84530, func_000839F8 at 0x83BA4), so answering only
// same_team was not enough. In a Free For All fight each fighter's entities get team 2 + battle unit, so no
// two fighters share a team anywhere. The two functions whose callers use a team as an array index (func_00060B8C
// team of an entity, func_00063070) are wrapped and give back the fighter's real team (0 or 1).
int g_rec_logs = 0, g_c17_logs = 0;
int8_t g_orig_team[6] = { -1, -1, -1, -1, -1, -1 };
int g_team_writes = 0, g_sup_logs = 0;
const bool kSupOwner = !env_off("FFA_SUPOWNER");   // a Support is on its caller's side, and its hits are his
void teams_reset() { for (auto& t : g_orig_team) t = -1; g_team_writes = 0; g_sup_logs = 0; g_rec_logs = 0; g_c17_logs = 0; }
void teams_apply()
{
    for (uint32_t e = 0; e < 64; e++) {
        const uint32_t c = ent_comp(e, 6);
        if (!c || vm_read32(c) != 0x00875198u) continue;
        const uint32_t u = vm_read32(c + 0x18), t = vm_read32(c + 0x14);
        if (u > 5) continue;
        if (!is_fighter((int)u)) {   // a Support: the team of the fighter who called it
            if (g_ent_unit[e] == 0) { g_ent_unit[e] = (int8_t)(u + 1); FLOG("entity %u is battle unit %u (a Support)\n", e, u); }
            const int o = kSupOwner ? ent_owner((int32_t)e) : -1;
            if (o >= 0 && t != 2u + (uint32_t)o && t < 8u) {
                vm_write32(c + 0x14, 2u + (uint32_t)o);
                if (g_sup_logs++ < 24) FLOG("entity %u (Support, unit %u): team %u -> %u, called by %s\n", e, u, t, 2u + (uint32_t)o, name_of(o));
            }
            continue;
        }
        if (g_ent_unit[e] != (int8_t)(u + 1)) { g_ent_unit[e] = (int8_t)(u + 1); FLOG("entity %u is battle unit %u (health component)\n", e, u); }
        if (t < 2) {
            if (g_orig_team[u] < 0) g_orig_team[u] = (int8_t)t;
            vm_write32(c + 0x14, 2u + u);
            if (g_team_writes++ < 24) FLOG("entity %u (fighter %u): team %u -> %u\n", e, u, t, 2u + u);
        } else if (t == 2u + u && g_orig_team[u] < 0 && (g_f[u].team == 0 || g_f[u].team == 1)) {
            /* a match after "Fight again" or Restart: the fighters keep our numbers, so the real team comes from the set-up table */
            g_orig_team[u] = (int8_t)g_f[u].team;
            FLOG("fighter %u: still team %u from the last match, really %d\n", u, t, g_f[u].team);
        }
    }
}
// the lock-on manager (pointer at 0x00951BAC). Every fighter registers a 240-byte record there (from +16, count
// at +15088, at most 24): +0 its team (copied from its health component when the fight starts), +4 its entity. Each
// frame the manager builds every fighter's list of lock-on candidates from the records of the other team only, and
// L1 cycles that list. In a Free For All fight every fighter's record gets its own team number (2 + battle unit).
// the record's team is copied every frame from the fighter's lock-target component (kind 17, vtable
// 0x008759D8, +20 = team; func_0009EBEC), so the change is made there, on every entity of every fighter.
void lockcomp_apply()
{
    for (uint32_t e = 0; e < 64; e++) {
        const int u = kSupOwner ? ent_owner((int32_t)e) : g_ent_unit[e] - 1;
        if (u < 0 || u > 5 || !g_f[u].on) continue;
        const uint32_t c = ent_comp(e, 17);
        if (!c || vm_read32(c) != 0x008759D8u) continue;
        const int32_t t = (int32_t)vm_read32(c + 20);
        if (t == 2 + u) continue;
        if (t < 0 || t > (g_ent_unit[e] - 1 == u ? 1 : 7)) { if (g_c17_logs < 12) { g_c17_logs++; FLOG("lock-target component of entity %u: +20 is %d, not a team; left alone\n", e, t); } continue; }
        if (g_c17_logs < 12) { g_c17_logs++; FLOG("lock-target component of entity %u (%s): team %d -> %d\n", e, name_of(u), t, 2 + u); }
        vm_write32(c + 20, (uint32_t)(2 + u));
    }
}
void recs_apply()
{
    lockcomp_apply();
    const uint32_t g = vm_read32(0x00951BACu);
    if (!heap(g)) return;
    const uint32_t n = vm_read32(g + 15088);
    if (n > 24) return;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t r = g + 16 + 240 * i;
        const int32_t t = (int32_t)vm_read32(r), e = (int32_t)vm_read32(r + 4);
        const int u = (e >= 0 && e < 64) ? (kSupOwner ? ent_owner(e) : g_ent_unit[e] - 1) : -1;
        if (u < 0 || u > 5 || !g_f[u].on) {
            if (g_rec_logs < 30 && t >= 0 && t < 2) { g_rec_logs++; FLOG("lock-on record %u: team %d entity %d (not a fighter, left alone)\n", i, t, e); }
            continue;
        }
        if (t == 2 + u) continue;
        if (g_rec_logs < 8) { g_rec_logs++; FLOG("lock-on record %u: entity %d (%s) team %d -> %d\n", i, e, name_of(u), t, 2 + u); }
        vm_write32(r, (uint32_t)(2 + u));
    }
}
// a team value of ours (2..7) back to the fighter's real team, for callers that index arrays by team
bool solo_on();
int32_t real_team(int32_t t)
{
    if (t >= 2 && t <= 7) {
        const int o = g_orig_team[t - 2], real = o >= 0 ? o : g_f[t - 2].team == 1 ? 1 : 0;
        // after the winning KO (the victory scene), only the winner is on the winning side; every other fighter
        // is on the losing side
        if (solo_on() && g_winner >= 0 && g_winner < 6) {
            const int side = g_f[g_winner].team == 1 ? 1 : 0, want = (t - 2 == g_winner) ? side : 1 - side;
            if (want != real && g_solo_team_logs < 6) { g_solo_team_logs++; FLOG("victory scene: %s's side asked: %d (was %d)\n", name_of(t - 2), want, real); }
            return want;
        }
        return real;
    }
    return t;
}



// ---------------------------------------------------------------- research (FFA_DIAG=1)
// Lock-on: when a shoulder button or stick click is pressed in a fight, the human fighter's components are compared with
// the last press of the same button, and words that changed between two small numbers (possible target ids) are logged.
// Meters: every 5 s the two team objects and each fighter's health component are compared with 5 s earlier.
struct Snap { uint32_t addr = 0; uint32_t w[256]; bool ok = false; };
Snap g_btn_snap[6][32];                 // per watched button, per component kind
Snap g_meter_snap[9];                   // 2 team objects + 6 fighters' health components + the battle world
[[maybe_unused]] const uint16_t kWatchBtn[6] = { 0x0400, 0x0800, 0x0100, 0x0200, 0x0002, 0x0004 };
[[maybe_unused]] const char* kWatchName[6] = { "L1", "R1", "L2", "R2", "L3", "R3" };
int g_research_lines = 0;

void snap_take(Snap& sn, uint32_t a, int words)
{
    sn.addr = a; sn.ok = heap(a);
    if (sn.ok) for (int i = 0; i < words; i++) sn.w[i] = vm_read32(a + 4u * i);
}
int snap_diff(const char* what, const Snap& before, const Snap& now, int words, bool small_only, int budget)
{
    int n = 0;
    if (!before.ok || !now.ok || before.addr != now.addr) return 0;
    for (int i = 0; i < words && n < budget; i++) {
        const uint32_t a = before.w[i], b = now.w[i];
        if (a == b) continue;
        if (small_only && (a > 64 || b > 64)) continue;
        FLOG("  %s +0x%03X: %08X -> %08X\n", what, 4 * i, a, b);
        n++;
    }
    return n;
}
int human_unit()
{
    for (int u = 0; u < 6; u++) if (g_f[u].on && !g_f[u].cpu) return u;
    return -1;
}
int first_entity(int u)
{
    for (int e = 0; e < 64; e++) if (g_ent_unit[e] == (int8_t)(u + 1)) return e;
    return -1;
}
// lock-on and CPU targets are probably pointers, not small numbers. Each L1 press (and every 3 s for each
// CPU's AI unit) lists the words that point at another fighter's component (or its entity record), with which fighter.
struct PtrHit { uint32_t base; int unit, ent, kind; };
PtrHit g_ptrs[2048]; int g_nptrs = 0;
void ptr_table()
{
    g_nptrs = 0;
    for (uint32_t e = 0; e < 64; e++) {
        const int u = g_ent_unit[e] - 1;
        if (u < 0) continue;
        for (uint32_t k = 0; k < 32 && g_nptrs < 2048; k++) {
            const uint32_t c = ent_comp(e, k);
            if (c) g_ptrs[g_nptrs++] = { c, u, (int)e, (int)k };
        }
    }
}
const PtrHit* ptr_who(uint32_t v)
{
    if (!heap(v)) return nullptr;
    for (int i = 0; i < g_nptrs; i++) if (v >= g_ptrs[i].base && v < g_ptrs[i].base + 0x40u) return &g_ptrs[i];
    return nullptr;
}
int scan_ptrs(const char* what, uint32_t obj, int words, int self_unit, int budget)
{
    int n = 0;
    if (!heap(obj)) return 0;
    for (int i = 0; i < words && n < budget; i++) {
        const uint32_t v = vm_read32(obj + 4u * i);
        const PtrHit* h = ptr_who(v);
        if (!h || h->unit == self_unit) continue;
        FLOG("  %s +0x%03X = %08X -> fighter %d (entity %d kind %d +0x%X)\n", what, 4 * i, v, h->unit, h->ent, h->kind, v - h->base);
        n++;
    }
    return n;
}
uint32_t g_ai_obj[6];
bool g_ai_seen[6];   // the kit set this CPU's brain's side in this fight
void research_button(uint16_t pressed)
{
    if (!kDiag || g_research_lines > 1500 || !(pressed & 0x0400)) return;   // L1
    if (pressed & 0x0400) { FLOG("research: L1 pressed\n"); return; }
    const int u = human_unit();
    if (u < 0) return;
    ptr_table();
    FLOG("research: L1 pressed (fighter %d): pointers to other fighters\n", u);
    for (int e = 0; e < 64; e++) {
        if (g_ent_unit[e] != (int8_t)(u + 1)) continue;
        for (uint32_t kind = 0; kind < 32; kind++) {
            char what[48]; std::snprintf(what, sizeof what, "entity %d comp %u", e, kind);
            g_research_lines += scan_ptrs(what, ent_comp((uint32_t)e, kind), 256, u, 12);
        }
    }
}
[[maybe_unused]] void research_ai()
{
    if (!kDiag || g_research_lines > 1500) return;
    ptr_table();
    for (int u = 0; u < 6; u++) {
        if (!g_ai_obj[u]) continue;
        FLOG("research: CPU fighter %d AI unit %08X: pointers to other fighters\n", u, g_ai_obj[u]);
        char what[48]; std::snprintf(what, sizeof what, "AI %d", u);
        g_research_lines += scan_ptrs(what, g_ai_obj[u], 512, u, 16);
    }
}
[[maybe_unused]] void research_meters()
{
    if (!kDiag || g_research_lines > 900) return;
    FLOG("research: meters (changes in the last 5 s)\n");
    for (int s = 0; s < 2; s++) {
        Snap now; snap_take(now, g_ctr[s] - 0x40u, 256);
        char what[48]; std::snprintf(what, sizeof what, "team object %d (from -0x40)", s);
        g_research_lines += snap_diff(what, g_meter_snap[s], now, 256, false, 24);
        g_meter_snap[s] = now;
    }
    { Snap now; snap_take(now, world(), 256); g_research_lines += snap_diff("battle world", g_meter_snap[8], now, 256, false, 24); g_meter_snap[8] = now; }
    for (int u = 0; u < 6; u++) {
        if (!g_f[u].on) continue;
        const int e = first_entity(u);
        if (e < 0) continue;
        Snap now; snap_take(now, ent_comp((uint32_t)e, 6), 64);
        char what[48]; std::snprintf(what, sizeof what, "fighter %d health comp", u);
        g_research_lines += snap_diff(what, g_meter_snap[2 + u], now, 64, false, 16);
        g_meter_snap[2 + u] = now;
    }
}


// ---------------------------------------------------------------- lock-on
// Each frame the player-side update (func_0005D000, reached from 0x5B7F8, which goes on to func_0005B404) takes, for
// every human fighter, its own side's and the other side's member lists from the two team objects (vtable 0x00876558:
// +0x04 team, +0x08..+0x14 four members, +0x1C count; the same objects as the KO counters, 56 bytes apart) and builds
// that fighter's allies and opponents from them. In a Free For All fight, while one fighter is handled (func_00063070
// called from 0x5D1A0 says which), its own side holds only itself and the other side holds every other fighter. The
// lists are put back when that update ends (func_0005B404) and on every HUD read.
const bool kLock = env_on("FFA_LOCKLIST");   // list swap: no effect in game, off unless asked for
struct TeamSave { uint32_t obj = 0; uint32_t w[5]; };
TeamSave g_save[2];
bool g_swapped = false;
int g_swap_logs = 0;
void swap_end()
{
    if (!g_swapped) return;
    for (auto& t : g_save) {
        if (!ctr_ok(t.obj)) continue;
        for (int i = 0; i < 4; i++) vm_write32(t.obj + 0x08 + 4u * i, t.w[i]);
        vm_write32(t.obj + 0x1C, t.w[4]);
    }
    g_swapped = false;
}
bool solo_on();
void swap_begin(int32_t x)
{
    swap_end();
    if (solo_on()) return;   // after the winning KO the winner's side list is the winner alone
    if (!kLock || !live() || !ctr_ok(g_ctr[0]) || !ctr_ok(g_ctr[1])) return;
    // the member lists hold battle units (own side [0 2], other side [1 3]); x is the battle unit handled
    const int ux = (x >= 0 && x < 6 && g_f[x].on) ? x : -1;
    const bool ents = false;
    if (ux < 0) { if (g_swap_logs < 4) { g_swap_logs++; FLOG("lock-on: fighter id %d not known, lists left alone\n", x); } return; }
    const int side = g_f[ux].team == 1 ? 1 : 0;
    uint32_t own = 0, oth = 0;
    for (int s = 0; s < 2; s++) { if ((int)vm_read32(g_ctr[s] + 4) == side) own = g_ctr[s]; else oth = g_ctr[s]; }
    if (!own || !oth) return;
    TeamSave* sv[2] = { &g_save[0], &g_save[1] };
    uint32_t objs[2] = { own, oth };
    for (int k = 0; k < 2; k++) {
        sv[k]->obj = objs[k];
        for (int i = 0; i < 4; i++) sv[k]->w[i] = vm_read32(objs[k] + 0x08 + 4u * i);
        sv[k]->w[4] = vm_read32(objs[k] + 0x1C);
    }
    int32_t others[4] = { -1, -1, -1, -1 }; int n = 0;
    for (int u = 0; u < 6 && n < 4; u++) {
        if (!g_f[u].on || u == ux) continue;
        const int id = u;
        if (id >= 0) others[n++] = id;
    }
    if (g_swap_logs < 12) {
        g_swap_logs++;
        FLOG("lock-on: fighter %d (id %d, %s): own side [%d %d %d %d] count %d, other side [%d %d %d %d] count %d -> own [%d], other",
             ux, x, ents ? "entity ids" : "battle units", (int32_t)sv[0]->w[0], (int32_t)sv[0]->w[1], (int32_t)sv[0]->w[2], (int32_t)sv[0]->w[3], sv[0]->w[4],
             (int32_t)sv[1]->w[0], (int32_t)sv[1]->w[1], (int32_t)sv[1]->w[2], (int32_t)sv[1]->w[3], sv[1]->w[4], x);
        if (FILE* f = flog()) { for (int i = 0; i < n; i++) std::fprintf(f, " %d", others[i]); std::fprintf(f, "\n"); std::fflush(f); }
    }
    vm_write32(own + 0x08, (uint32_t)x);
    for (int i = 1; i < 4; i++) vm_write32(own + 0x08 + 4u * i, 0xFFFFFFFFu);
    vm_write32(own + 0x1C, 1u);
    for (int i = 0; i < 4; i++) vm_write32(oth + 0x08 + 4u * i, (uint32_t)others[i]);
    vm_write32(oth + 0x1C, (uint32_t)n);
    g_swapped = true;
}


// which memory words change right after L1 and almost never otherwise. Watched: every component of the
// human's entities (0x200 bytes each), the battle world (0x1000 bytes), the two team objects, the human's control object
// (if func_0001F758 sees one), and 0x100 bytes behind each heap pointer found in those (one level). Each pad frame every
// word is compared with the frame before; a change counts once per L1 press window (6 frames from the press) or once per
// normal frame. Every 20 s the words that changed after most presses and rarely otherwise go to the log, with values.
uint32_t g_ctl_obj[6];
constexpr int kMW = 196608;
struct MWord { uint32_t addr, prev, pw, pc, bc; uint32_t v[4]; uint8_t nv; uint16_t reg; };
MWord g_mw[kMW]; int g_nmw = 0;
struct MReg { uint32_t base, size; char what[40]; };
MReg g_mreg[2048]; int g_nmreg = 0;
uint32_t g_mw_fight = 0, g_mw_built_fight = ~0u;
unsigned long long g_mw_t = 0;
bool mw_has(uint32_t a)
{
    for (int i = 0; i < g_nmreg; i++) if (a >= g_mreg[i].base && a < g_mreg[i].base + g_mreg[i].size) return true;
    return false;
}
void mw_add(uint32_t base, uint32_t size, const char* what, bool any = false)
{
    if ((!any && !heap(base)) || (base & 3u) || g_nmreg >= 2048) return;
    for (int i = 0; i < g_nmreg; i++)   // skip overlaps with what is already watched
        if (base < g_mreg[i].base + g_mreg[i].size && g_mreg[i].base < base + size) return;
    if (g_nmw + (int)(size / 4) > kMW) return;
    MReg& r = g_mreg[g_nmreg]; r.base = base; r.size = size; std::snprintf(r.what, sizeof r.what, "%s", what);
    for (uint32_t o = 0; o < size; o += 4) {
        MWord& w = g_mw[g_nmw++];
        w.addr = base + o; w.prev = vm_read32(base + o); w.pw = 0; w.pc = 0; w.bc = 0; w.nv = 0; w.reg = (uint16_t)g_nmreg;
    }
    g_nmreg++;
}
// the shared Burst / Ultimate meter. Watched: the game's global data (0x00951204..0x00978F38) and 0x200 bytes
// behind every heap pointer found there, plus the battle world and the two team objects. Checked every pad frame:
// a word that had not changed for 5 s and changes within 0.6 s after an R3 press is logged ("after R3"), and every
// 15 s the words that climb in small steps are listed.
struct MH { uint32_t addr, prev, ninc, ndec, last; uint16_t reg; uint8_t logged; };
MH* g_mh = nullptr; int g_nmh = 0;
uint32_t g_mh_samples = 0; unsigned long long g_mh_t = 0, g_mh_dump = 0, g_r3_t = 0, g_mh_t0 = 0; int g_mh_logs = 0, g_mh_dumps = 0;
void mw_build()
{
    g_nmw = 0; g_nmreg = 0; g_nmh = 0;
    if (!g_mh) g_mh = new MH[kMW];
    char what[40];
    mw_add(0x00951204u, 0x00978F38u - 0x00951204u, "globals", true);
    mw_add(world(), 0x2000, "battle world");
    for (int s = 0; s < 2; s++) if (ctr_ok(g_ctr[s])) { std::snprintf(what, sizeof what, "team object %d (-0x100)", s); mw_add(g_ctr[s] - 0x100u, 0x200, what); }
    const int first = g_nmw;
    for (int i = 0; i < first && g_nmreg < 2000; i++) {
        const uint32_t v = g_mw[i].prev;
        if (!heap(v) || mw_has(v)) continue;
        std::snprintf(what, sizeof what, "ptr at %08X", g_mw[i].addr);
        mw_add(v, 0x200, what);
    }
    const unsigned long long now = GetTickCount64();
    for (int i = 0; i < g_nmw; i++) g_mh[i] = { g_mw[i].addr, g_mw[i].prev, 0, 0, 0, g_mw[i].reg, 0 };
    g_nmh = g_nmw; g_mh_samples = 0; g_mh_logs = 0; g_mh_dumps = 0; g_mh_dump = 0; g_mh_t0 = now;
    FLOG("meter watch: %d regions, %d words\n", g_nmreg, g_nmh);
}
void probe_reset();
void mw_new_fight() { probe_reset(); g_mw_fight++; g_mw_t = 0; g_nmw = 0; g_nmh = 0; g_r3_t = 0; for (auto& c : g_ctl_obj) c = 0; for (auto& c : g_ai_obj) c = 0; }
[[maybe_unused]] void mw_frame(uint16_t pressed)
{
    if (!kDiag) return;
    const unsigned long long now = GetTickCount64();
    if (g_mw_built_fight != g_mw_fight) {
        if (!g_mw_t) g_mw_t = now;
        if (now - g_mw_t < 3000) return;
        g_mw_built_fight = g_mw_fight; mw_build();
    }
    if (pressed & 0x0004) { g_r3_t = now; FLOG("R3 pressed (meter watch)\n"); }
    if (!g_nmh || now - g_mh_t < 30) return;
    g_mh_t = now; g_mh_samples++;
    const uint32_t ms = (uint32_t)(now - g_mh_t0);
    const bool r3 = g_r3_t && now - g_r3_t < 600;
    for (int i = 0; i < g_nmh; i++) {
        MH& w = g_mh[i];
        const uint32_t v = vm_read32(w.addr);
        if (v == w.prev) continue;
        if (r3 && ms - w.last >= 5000 && w.logged < 2 && g_mh_logs < 300) {
            w.logged++; g_mh_logs++;
            const MReg& r = g_mreg[w.reg];
            FLOG("after R3: %s +0x%03X (%08X): %08X -> %08X (steady %.1f s)\n", r.what, w.addr - r.base, w.addr, w.prev, v, (ms - w.last) / 1000.0);
        }
        const int32_t a = (int32_t)w.prev, b = (int32_t)v;
        if (b > a && b - a < 0x100) w.ninc++; else w.ndec++;
        w.prev = v; w.last = ms;
    }
    if (!g_mh_dump) g_mh_dump = now;
    if (now - g_mh_dump < 15000 || g_mh_dumps >= 12) return;
    g_mh_dump = now; g_mh_dumps++;
    FLOG("small-step climbing words (integers) after %u samples:\n", g_mh_samples);
    int shown = 0;
    for (int i = 0; i < g_nmh && shown < 40; i++) {
        const MH& w = g_mh[i];
        if (w.ninc < 5 || w.ndec > 3 || w.ninc * 4 > g_mh_samples) continue;
        const MReg& r = g_mreg[w.reg];
        FLOG("  %s +0x%03X (%08X): up %u, other %u, now %08X\n", r.what, w.addr - r.base, w.addr, w.ninc, w.ndec, w.prev);
        shown++;
    }
}

// ---------------------------------------------------------------- lock-on target
// each fighter entity's component 4 (vtable 0x00874F38) holds the entity id of its lock-on target at +0x48;
// L1 flips it between the two opponents' main entities. In a Free For All fight the kit runs L1 itself: right after a
// press it writes the next fighter in a cycle of everybody else (partner included) to all the human's entities, and
// keeps that target while that fighter is up (the game puts it back to an opponent otherwise). FFA_TARGET=0 turns it off.
const bool kTarget = env_on("FFA_TARGET");   // L1 override: off now that the game's own L1 list holds everyone
constexpr uint32_t kTgtOff = 0x48;
int main_entity(int u)
{
    int fb = -1;
    for (int e = 0; e < 64; e++) {
        if (g_ent_unit[e] != (int8_t)(u + 1)) continue;
        if (fb < 0) fb = e;
        const uint32_t c5 = ent_comp((uint32_t)e, 5);
        if (c5 && vm_read32(c5) == 0x00875DE8u) return e;
    }
    return fb;
}
uint32_t tgt_comp(int e)
{
    if (e < 0) return 0;
    const uint32_t c = ent_comp((uint32_t)e, 4);
    return (c && vm_read32(c) == 0x00874F38u) ? c : 0;
}
bool g_tgt_seen = false;   // some fighter had a target in this fight
int32_t g_hp_full[6];      // highest health seen per fighter this fight
bool g_hurt = false;       // someone was below full health this fight
bool g_left_results = false;
[[maybe_unused]] bool all_targets_cleared()
{
    int n = 0;
    for (int u = 0; u < 6; u++) {
        if (!g_f[u].on) continue;
        const uint32_t c = tgt_comp(main_entity(u));
        if (!c) return false;
        if ((int32_t)vm_read32(c + 0x48) != -1) return false;
        n++;
    }
    return n >= 3;
}
int unit_of_entity(int32_t e) { return (e >= 0 && e < 64) ? g_ent_unit[e] - 1 : -1; }
bool unit_up(int u)
{
    if (u < 0 || u >= 6 || !g_f[u].on || g_f[u].out) return false;   // an eliminated fighter is nobody's target
    const uint32_t o = g_hp_unit_obj[u];
    return !o || (int32_t)vm_read32(o + 0x90) > 0;
}
int32_t g_want = -1;            // entity the kit keeps the human locked on to (-1: leave the game's choice)
int32_t g_last_cur = -1;
uint32_t g_press_wait = 0;      // frames left to see the game react to an L1 press
int g_tgt_logs = 0, g_put_back = 0;
unsigned long long g_tgt_report = 0;
void tgt_clear();
void cpu_reset();
void tgt_reset() { g_want = -1; g_last_cur = -1; g_press_wait = 0; g_tgt_logs = 0; g_put_back = 0; g_tgt_report = 0; tgt_clear(); cpu_reset(); }
int32_t tgt_next(int hu, int32_t from)
{
    const int fu = unit_of_entity(from);
    for (int k = 1; k <= 6; k++) {
        const int u = ((fu < 0 ? hu : fu) + k) % 6;
        if (u == hu || !g_f[u].on || !unit_up(u)) continue;
        const int e = main_entity(u);
        if (e >= 0) return e;
    }
    return from;
}
void tgt_report()
{
    FLOG("targets:");
    for (int u = 0; u < 6; u++) {
        if (!g_f[u].on) continue;
        const uint32_t c = tgt_comp(main_entity(u));
        const int32_t t = c ? (int32_t)vm_read32(c + kTgtOff) : -9;
        const uint32_t ai = g_f[u].cpu ? g_ai_obj[u] : 0u, pick = heap(ai) ? vm_read32(ai + 0x48) : 0u, who = heap(pick) ? vm_read32(pick + 0x0C) : 0u;
        const int brain = heap(who) ? (int)vm_read32(who + 0x18) : -1;
        if (FILE* f = flog()) std::fprintf(f, " %s(%d)->%s(ent %d, brain %d)", name_of(u), u, unit_of_entity(t) >= 0 ? name_of(unit_of_entity(t)) : "?", t, brain);
    }
    if (FILE* f = flog()) { std::fprintf(f, "\n"); std::fflush(f); }
}
// the game's choice is made in func_0004B87C(owner): it asks the fighter's lock-on component (kind 12) for the
// first fighter in its candidate list (built from the other side only) and stores it at owner+8 (owner = component 4
// +0x40, so owner+8 is the slot seen at component 4 +0x48). The kit's hook on that function's leave writes its own
// choice there for each fighter: the human's from a full L1 cycle, each CPU's from everybody else. FFA_TARGET=0 /
// FFA_CPUTGT=0 turn the two parts off.
const bool kCpuTgt = !env_off("FFA_CPUTGT");
const bool kAiFollow = kCpuTgt && !env_off("FFA_AITGT");   // the CPU's brain goes after the same fighter (see ai_follow)
volatile int32_t g_force[6] = { -1, -1, -1, -1, -1, -1 };   // entity each battle unit is made to target (-1: the game's)
struct CpuPick { int32_t ent = -1; unsigned long long until = 0, since = 0; };
CpuPick g_cpu[6];
uint32_t g_rng = 0x9E3779B9u;
uint32_t rnd() { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }
uint32_t g_hits[6][6];
unsigned long long g_hits_t = 0;
volatile uint32_t g_forced_n = 0, g_owner_bad = 0;
void tgt_clear() { for (int u = 0; u < 6; u++) g_force[u] = -1; }
// how near fighter v is to fighter u, as a weight for the pick: the AI units know their fighters' places (+0x90)
int near_weight(int u, int v)
{
    const uint32_t a = g_ctl_obj[u], b = g_ctl_obj[v];
    if (!heap(a) || !heap(b)) return 1;
    float d[3];
    for (int i = 0; i < 3; i++) {
        const uint32_t pa = vm_read32(a + 0x90 + 4u * i), pb = vm_read32(b + 0x90 + 4u * i);
        float x, y; std::memcpy(&x, &pa, 4); std::memcpy(&y, &pb, 4); d[i] = x - y;
    }
    const float r = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
    return r < 25.f * 25.f ? 4 : r < 50.f * 50.f ? 2 : 1;
}
void cpu_pick(int u, int32_t avoid, unsigned long long now)
{
    int32_t c[6]; int wt[6], n = 0;
    for (int v = 0; v < 6; v++) {
        if (v == u || !g_f[v].on || !unit_up(v)) continue;
        const int e = main_entity(v);
        if (e < 0) continue;
        c[n] = e; wt[n++] = near_weight(u, v);
    }
    if (!n) {   // everybody else is down for the moment: stay with the one who comes back
        const int k = unit_of_entity(g_cpu[u].ent);
        if (k >= 0 && k < 6 && k != u && g_f[k].on && !g_f[k].out) return;
        g_cpu[u].ent = -1;
        for (int v = 0; v < 6; v++) if (v != u && g_f[v].on && !g_f[v].out) { const int e = main_entity(v); if (e >= 0) g_cpu[u].ent = e; }
        return;
    }
    int sum = 0;
    for (int i = 0; i < n; i++) { if (n > 1 && c[i] == avoid) wt[i] = 0; sum += wt[i]; }
    int r = (int)(rnd() % (uint32_t)sum), i = 0;
    while (i < n - 1 && r >= wt[i]) r -= wt[i++];
    g_cpu[u].ent = c[i];
    g_cpu[u].since = now;
    g_cpu[u].until = now + 5000 + rnd() % 5000;
}
// a hit from fighter 'by' on CPU fighter 'victim': half the time the CPU turns on whoever hit it
void cpu_hit(int victim, int by)
{
    if (victim < 0 || by < 0 || victim >= 6 || by >= 6 || victim == by) return;
    g_hits[by][victim]++;
    if (!kCpuTgt || !g_f[victim].on || !g_f[victim].cpu || !g_f[by].on) return;
    const int e = main_entity(by);
    if (e < 0 || g_cpu[victim].ent == e || (rnd() & 1)) return;
    g_cpu[victim].ent = e;
    g_cpu[victim].since = GetTickCount64();
    g_cpu[victim].until = g_cpu[victim].since + 4000 + rnd() % 3000;
}
void cpu_reset() { for (auto& c : g_cpu) c = CpuPick(); for (auto& r : g_hits) for (auto& x : r) x = 0; g_hits_t = 0; g_forced_n = 0; g_owner_bad = 0; }
void tgt_frame(bool l1)
{
    const unsigned long long now = GetTickCount64();
    if (kDiag && now - g_tgt_report >= 3000) { g_tgt_report = now; tgt_report(); }
    if (kDiag && now - g_hits_t >= 20000) {
        g_hits_t = now;
        FLOG("hits so far (attacker -> victim), targets set by the kit: %u, unknown owners: %u\n", g_forced_n, g_owner_bad);
        for (int a = 0; a < 6; a++) for (int v = 0; v < 6; v++)
            if (g_hits[a][v]) FLOG("  %s -> %s: %u%s\n", name_of(a), name_of(v), g_hits[a][v], g_f[a].team == g_f[v].team ? " (same side)" : "");
    }
    // CPUs
    for (int u = 0; u < 6; u++) {
        if (!kCpuTgt || !g_f[u].on || !g_f[u].cpu) { g_force[u] = (u == human_unit()) ? g_force[u] : -1; continue; }
        const int pu = unit_of_entity(g_cpu[u].ent);
        // no change in the middle of a fight: while its hits land it stays with the same one, up to 20 s
        if (pu >= 0 && pu < 6 && now >= g_cpu[u].until && g_hit[pu].by == u && now - g_hit[pu].t < 2000 && now - g_cpu[u].since < 20000) g_cpu[u].until = now + 1000;
        if (g_cpu[u].ent < 0 || !unit_up(pu) || now >= g_cpu[u].until) {
            const int32_t old = g_cpu[u].ent;
            cpu_pick(u, old, now);
            const int nu = unit_of_entity(g_cpu[u].ent);
            if (g_cpu[u].ent != old && g_tgt_logs++ < 60) FLOG("CPU %s now goes after %s%s\n", name_of(u), nu >= 0 ? name_of(nu) : "nobody",
                                         (nu >= 0 && g_f[nu].team == g_f[u].team) ? " (its old partner)" : "");
        }
        g_force[u] = g_cpu[u].ent;
    }
    // the human: what the game's own L1 picked (logged 300 ms after each press)
    static unsigned long long l1_at = 0;
    const int hu = human_unit();
    if (l1) l1_at = now;
    if (l1_at && now - l1_at >= 300 && hu >= 0) {
        l1_at = 0;
        const uint32_t hc = tgt_comp(main_entity(hu));
        const int tu = hc ? unit_of_entity((int32_t)vm_read32(hc + kTgtOff)) : -1;
        if (g_tgt_logs++ < 80) FLOG("lock-on after L1: %s%s\n", tu >= 0 ? name_of(tu) : "nobody", (tu >= 0 && g_f[tu].team == g_f[hu].team) ? " (partner)" : "");
    }
    if (hu < 0 || !kTarget) return;
    const uint32_t c = tgt_comp(main_entity(hu));
    const int32_t cur = c ? (int32_t)vm_read32(c + kTgtOff) : -1;
    if (g_want >= 0 && !unit_up(unit_of_entity(g_want))) { g_want = -1; g_force[hu] = -1; }
    if (l1) {
        const int32_t from = g_want >= 0 ? g_want : cur;
        const int32_t nx = tgt_next(hu, from);
        g_want = (nx >= 0 && unit_of_entity(nx) >= 0) ? nx : -1;
        g_force[hu] = g_want;
        if (g_tgt_logs++ < 60) {
            const int fu = unit_of_entity(from), nu = unit_of_entity(g_want);
            FLOG("lock-on: L1: from %s to %s%s\n", fu >= 0 ? name_of(fu) : "?", nu >= 0 ? name_of(nu) : "?",
                 (nu >= 0 && g_f[nu].team == g_f[hu].team) ? " (partner)" : "");
        }
    }
}

// the Burst gauge. On R3 (Burst) each team object's +0x30 went 1.0 -> 0, and an object at
// *(0x009521AC) filled in. SELECT during a fight sets both teams' +0x30 to 1.0 (does the HUD gauge fill?). The team
// object block, that object and a few globals are logged when they change (checked 10 times a second).
struct ProbeBlk { uint32_t base = 0, size = 0; uint32_t w[160]; const char* what = ""; };
ProbeBlk g_pb[4];
int g_pb_logs = 0;
void probe_reset() { g_pb_logs = 0; for (auto& b : g_pb) b.base = 0; }
void probe_take(ProbeBlk& b, uint32_t base, uint32_t size, const char* what, bool log)
{
    if (!base || size > 640) { b.base = 0; return; }
    const bool same = b.base == base;
    for (uint32_t i = 0; i < size / 4; i++) {
        const uint32_t v = vm_read32(base + 4 * i);
        const bool noise = b.what && std::strcmp(what, "team objects block") == 0 && (4 * i == 0x78 || 4 * i < 0x20);
        if (log && same && !noise && v != b.w[i] && g_pb_logs < 4000) { g_pb_logs++; FLOG("  %s +0x%03X (%08X): %08X -> %08X\n", what, 4 * i, base + 4 * i, b.w[i], v); }
        b.w[i] = v;
    }
    b.base = base; b.size = size; b.what = what;
}
[[maybe_unused]] void burst_probe(uint16_t pressed)
{
    static unsigned long long t = 0;
    const unsigned long long now = GetTickCount64();
    if (pressed & 0x0004) FLOG("R3 pressed\n");
    if (pressed & 0x0001) {   // SELECT: only +0x148 (your side's gauge), to 9000, not full
        const uint32_t ho = vm_read32(0x00951B84u);
        if (heap(ho)) {
            FLOG("SELECT: +0x148 was %d, +0x14C was %d; +0x148 set to 9000\n", (int32_t)vm_read32(ho + 0x148), (int32_t)vm_read32(ho + 0x14C));
            vm_write32(ho + 0x148, 9000u);
        }
    }
    {   // the two gauges, every 2 s
        static unsigned long long gt = 0;
        const uint32_t ho = vm_read32(0x00951B84u);
        if (heap(ho) && now - gt >= 2000) { gt = now; FLOG("gauges: +0x148 %d, +0x14C %d\n", (int32_t)vm_read32(ho + 0x148), (int32_t)vm_read32(ho + 0x14C)); }
    }
    if (now - t < 100 && !(pressed & 0x0005)) return;
    t = now;
    if (!ctr_ok(g_ctr[0])) return;
    const uint32_t blk = (g_ctr[0] < g_ctr[1] ? g_ctr[0] : g_ctr[1]) - 0xA0u;
    const uint32_t bo = vm_read32(0x009521ACu);
    const uint32_t mo = vm_read32(0x00951B84u);
    const bool log = true;
    probe_take(g_pb[0], blk, 0x180, "team objects block", log);
    probe_take(g_pb[1], heap(bo) ? bo : 0, 0x100, "burst object *(009521AC)", log);
    probe_take(g_pb[2], heap(mo) ? mo : 0, 0x200, "object *(00951B84)", log);
    probe_take(g_pb[3], 0x00951A00u, 0x60, "globals 00951A00", log);
}

void hide_others();
// every HUD health read (func_00085CEC): the fight is up
void hud_tick()
{
    const unsigned long long now = GetTickCount64();
    /* a new fight: a menu was seen since the last one (g_need_new), or the HUD was gone for 3 s after a result. A pause
     * keeps the fight (no winner yet, the same KO counters). */
    if (g_need_new || (now - g_last_hud > 3000 && (g_winner >= 0 || !ctr_ok(g_ctr[0]) || !ctr_ok(g_ctr[1])))) { g_need_new = false; new_fight(now); }
    const unsigned long long gap = now - g_last_hud;
    g_last_hud = now;
    // Restart. The first sign tried (every target cleared) never comes, because the kit keeps setting the CPUs'
    // targets. A Restart reloads the fight: the HUD stops for a few seconds and every fighter is back at full health
    // (health component +148 now, func_00085CEC). Restart = full health for everyone after someone was hurt in this
    // fight, and either a HUD gap of 1.5 s (mid-fight Restart; a single KO'd fighter coming back is never a gap) or the
    // Results already left (Restart / Rematch after a win).
    {
        static unsigned long long rt = 0;
        if (now - g_fight_t0 > 3000 && (now - rt >= 250 || gap > 1500)) {
            rt = now;
            bool all_full = true; int n = 0;
            for (int u = 0; u < 6; u++) {
                if (!g_f[u].on) continue;
                const uint32_t c = ent_comp((uint32_t)std::max(0, main_entity(u)), 6);
                if (main_entity(u) < 0 || !c || vm_read32(c) != 0x00875198u) { all_full = false; continue; }
                const int32_t hp = (int32_t)vm_read32(c + 148);
                if (hp > g_hp_full[u]) g_hp_full[u] = hp;
                if (hp < g_hp_full[u]) { all_full = false; g_hurt = true; }
                n++;
            }
            const bool after_win_ok = g_winner >= 0 && g_left_results;   // X / O / START pressed after the victory scene (the scene refills everyone's health)
            if (n >= 3 && all_full && g_hurt && (gap > 1500 || after_win_ok)) {
                FLOG("---- the fight was restarted (everyone back at full health%s, HUD gap %llu ms) ----\n", g_winner >= 0 ? " after the result" : "", gap);
                new_fight(now);
                return;
            }
        }
    }
    if (now - g_fight_t0 < 5000) read_fighters();
    if (g_stock) for (auto& f : g_f) if (f.on && !f.out && f.downs == 0 && f.lives == 0) f.lives = g_target;
    if (g_stock && live() && g_winner < 0) {   // an eliminated fighter whose health came back (the respawn writes it without going through the hold): put it back to 0 every tick while the fight runs
        static int logged = 0; static unsigned long long logged_for = 0;
        if (logged_for != g_fight_t0) { logged_for = g_fight_t0; logged = 0; }
        for (int u = 0; u < 6; u++) {
            if (!g_f[u].on || !g_f[u].out || !g_hp_unit_obj[u]) continue;
            const uint32_t o = g_hp_unit_obj[u];
            const int32_t hp = (int32_t)vm_read32(o + 0x90);
            if (hp <= 0) continue;
            vm_write32(o + 0x90, 0u);
            if (logged < 12) { logged++; FLOG("OUT fighter %s: health %d put back to 0 by the tick guard\n", name_of(u), hp / 100); }
        }
    }
    ffa_watch_tick();   // feat_ffa_watch.cpp: a fighter without lives stays off the map
    if (kTeams) { teams_apply(); recs_apply(); }
    if (kDiag && now - g_diag_t >= 5000) { g_diag_t = now; }
    if ((!ctr_ok(g_ctr[0]) || !ctr_ok(g_ctr[1])) && g_scans < 10 && now - g_last_scan > 1000) {
        g_last_scan = now; scan_counters();
        if (++g_scans == 10 && !ctr_ok(g_ctr[0])) FLOG("KO counters not found after 10 searches: given up for this fight\n");
    }
    hide_others();
    burst_tick();
    if (g_ending) return;
    swap_end();
    /* Time-up: the game picks the side with more KOs on its own counters. They show the scoreboard leader's side
     * one KO ahead (1 against 0; 0 and 0 while nobody did anything), never near the limit of 3. */
    const int lead = leader(), lead_side = lead >= 0 ? (g_f[lead].team == 1 ? 1 : 0) : -1;
    for (int s = 0; s < 2; s++) {
        const uint32_t a = g_ctr[s];
        if (!ctr_ok(a)) continue;
        if (vm_read32(a + 0x28) != 3u) vm_write32(a + 0x28, 3u);   // never 1 or 2: one team KO must not end the match
        const int32_t cnt = (int32_t)vm_read32(a + 0x24);
        const int32_t want = (lead_side >= 0 && (int)vm_read32(a + 0x04) == lead_side) ? 1 : 0;
        if (cnt != want) { vm_write32(a + 0x24, (uint32_t)want); if (cnt > want) FLOG("game's KO count (side %d) %d -> %d\n", s, cnt, want); }
    }
}

bool ahead(int a, int b)
{
    const Fighter &p = g_f[a], &q = g_f[b];
    if (g_stock && p.lives != q.lives) return p.lives > q.lives;
    if (p.score != q.score) return p.score > q.score;
    if (p.downs != q.downs) return p.downs < q.downs;
    return p.dmg > q.dmg;
}
int leader()
{
    int u = -1; bool any = false;
    for (int k = 0; k < 6; k++) if (g_f[k].on) { any = any || g_f[k].score > 0 || g_f[k].downs > 0 || g_f[k].dmg > 0; if (!g_f[k].out && (u < 0 || ahead(k, u))) u = k; }
    return any ? u : -1;
}

// The game gives a KO's point to the team object func_00062140(victim's team) = the victim's other side
// (0x8B9AC -> func_000C728C). With our team numbers that would always be side 0, so func_0005F074 (the other team)
// is wrapped: it works on the real teams, and on the winning KO it answers the winner's side, so the game's own
// count ends the match with the winner's side.
void win(int u);
/* the time is up (feat_ffa_winner.cpp, when the winner's scene starts and nobody reached the number): the leader wins */
void time_up()
{
    const int u = live() && g_winner < 0 ? leader() : -1; if (u < 0) return;
    g_winner = u;
    FLOG("WINNER: unit %d %s, the time is up, %d KOs, %d lives, %d falls, %lld damage\n", u, name_of(u), g_f[u].score, g_f[u].lives, g_f[u].downs, g_f[u].dmg / 100);
    std::printf("[ffa] match over: unit %d wins on time\n", u); std::fflush(stdout);
}
void win(int u)
{
    g_winner = u;
    const char* n = name_of(u);
    const int side = g_f[u].team == 1 ? 1 : 0;
    FLOG("WINNER: unit %d %s with %d KOs (side %d)\n", u, n, g_f[u].score, side);
    std::printf("[ffa] match over: unit %d wins\n", u); std::fflush(stdout);   // scripted matches wait for it
    if (!ctr_ok(g_ctr[0]) || !ctr_ok(g_ctr[1])) { FLOG("  the KO counters are not found: the match goes on to the time limit\n"); return; }
    for (int s = 0; s < 2; s++) {
        int32_t lim = (int32_t)vm_read32(g_ctr[s] + 0x28);
        if (lim < 2) { lim = 3; vm_write32(g_ctr[s] + 0x28, 3u); }
        const int ts = (int)vm_read32(g_ctr[s] + 0x04);   // the team object's own team number
        vm_write32(g_ctr[s] + 0x24, ts == side ? (uint32_t)(lim - 1) : 0u);
        FLOG("  KO counter %d (team %d): %d\n", s, ts, ts == side ? lim - 1 : 0);
    }
    g_force_side = side; g_force_t = GetTickCount64();
    g_ending = true;
    if (kDiag) { diag_dump("the fight up to the winning KO"); diag_reset(); }   // the next dump shows the victory scene's callers
    FLOG("  the winner's side is one KO short of its limit, and this KO's point goes to it: the match ends\n");
}

// the victory scene shows only the winner. The game poses the winning side's fighters, read from that side's
// team object (+0x08.. its battle units, +0x1C how many). From 0.8 s after the winning KO until the next fight, that
// list holds only the winner (checked every pad frame; how it looked before goes to the log). FFA_SOLOWIN=0: off.
const bool kSoloWin = env_on("FFA_SOLOWIN");   // off (the scene ignores it, and moving fighters froze it)
unsigned long long g_solo_t = 0;
bool solo_on() { return kSoloWin && g_ending && g_winner >= 0 && GetTickCount64() - g_force_t >= 800; }
// the victory scene doesn't use the member list or the hooked side answers. It may read the
// pick table (world +0x60, one record per battle unit every 0x94 bytes, +0x0C the side). From 0.8 s after the winning
// KO every other fighter's record says the losing side; put back on the first X / O / START press 2 s later (the Results
// "Next"), on any menu and at the next fight. The records (fighters and whatever follows) go to the log once.
struct RecSave { uint32_t a = 0, v = 0; };
RecSave g_rec_save[8]; int g_rec_n = 0; unsigned long long g_rec_t = 0;
void recs_restore()
{
    if (!g_rec_n) return;
    for (int i = 0; i < g_rec_n; i++) vm_write32(g_rec_save[i].a, g_rec_save[i].v);
    FLOG("victory scene: the pick table's sides put back (%d)\n", g_rec_n);
    g_rec_n = 0;
}
void recs_flip()
{
    static unsigned long long done_for = 0;
    if (done_for == g_force_t) return;
    const uint32_t w = world();
    if (!w) return;
    done_for = g_force_t;
    const int side = g_f[g_winner].team == 1 ? 1 : 0;
    if (FILE* f = flog()) {
        std::fprintf(f, "%llu victory scene: pick table records:\n", (unsigned long long)GetTickCount64());
        for (int u = 0; u < 8; u++) { std::fprintf(f, "    %d:", u); for (int k = 0; k < 12; k++) std::fprintf(f, " %08X", vm_read32(unit_rec(w, u) + 4u * k)); std::fprintf(f, "\n"); }
        std::fflush(f);
    }
    g_rec_n = 0;
    for (int u = 0; u < 6; u++) {
        if (!g_f[u].on || u == g_winner) continue;
        // Changing the side (+0x0C) broke the scene (the camera stayed on the partner). Now the
        // record says "not in the fight" (+0x08 role 0) instead; the side stays.
        if (!env_on("FFA_RECFLIP") || vm_read32(unit_rec(w, u) + 0x0C) != (uint32_t)side) continue;   // off (no effect)
        const uint32_t a = unit_rec(w, u) + 0x08, v = vm_read32(a);
        g_rec_save[g_rec_n++] = { a, v };
        vm_write32(a, 0u);
        FLOG("victory scene: %s's pick record role %u -> 0\n", name_of(u), v);
    }
    g_rec_t = GetTickCount64();
}

void solo_lists()
{
    static unsigned long long dumped_for = 0;   // who asked about teams during the victory scene, 12 s after the KO
    if (kDiag && g_ending && g_force_t && dumped_for != g_force_t && GetTickCount64() - g_force_t > 12000) { dumped_for = g_force_t; diag_dump("12 s after the winning KO"); }
    if (solo_on()) recs_flip();
    if (!solo_on() || !ctr_ok(g_ctr[0]) || !ctr_ok(g_ctr[1])) return;
    if (g_swapped) swap_end();
    const int side = g_f[g_winner].team == 1 ? 1 : 0;
    uint32_t own = 0;
    for (int s = 0; s < 2; s++) if ((int)vm_read32(g_ctr[s] + 4) == side) own = g_ctr[s];
    if (!own) return;
    uint32_t w[4]; for (int i = 0; i < 4; i++) w[i] = vm_read32(own + 0x08 + 4u * i);
    const uint32_t cnt = vm_read32(own + 0x1C);
    const unsigned long long now = GetTickCount64();
    const bool ok = w[0] == (uint32_t)g_winner && w[1] == 0xFFFFFFFFu && w[2] == 0xFFFFFFFFu && w[3] == 0xFFFFFFFFu && cnt == 1u;
    if (!ok || now - g_solo_t >= 2000) {
        if (g_solo_logs < 30) { g_solo_logs++; FLOG("victory scene: %s's side list [%d %d %d %d] count %d%s\n", name_of(g_winner),
            (int32_t)w[0], (int32_t)w[1], (int32_t)w[2], (int32_t)w[3], (int32_t)cnt, ok ? " (winner only)" : " -> winner only"); }
        g_solo_t = now;
    }
    if (ok) return;
    vm_write32(own + 0x08, (uint32_t)g_winner);
    for (int i = 1; i < 4; i++) vm_write32(own + 0x08 + 4u * i, 0xFFFFFFFFu);
    vm_write32(own + 0x1C, 1u);
}

void on_ko(int victim, const char* how)
{
    const unsigned long long now = GetTickCount64();
    Fighter& v = g_f[victim];
    if (v.out) { FLOG("KO: %s again (already out, not counted)\n", name_of(victim)); return; }
    v.downs++;
    const Hit h = g_hit[victim];
    g_hit[victim] = Hit();
    int by = -1;
    if (h.by >= 0 && h.by != victim && now - h.t < 10000 && g_f[h.by].on) {
        by = h.by;
        g_f[h.by].score++;
        FLOG("KO: %s (unit %d) by %s (unit %d) [%s]: %s now has %d\n", name_of(victim), victim, name_of(h.by), h.by, how, name_of(h.by), g_f[h.by].score);
        if (!g_stock && g_winner < 0 && g_f[h.by].score >= g_target) win(h.by);
    } else {
        FLOG("KO: %s (unit %d), no attacker known (last hit by %d, %llu ms ago) [%s]\n", name_of(victim), victim, h.by, h.t ? now - h.t : 0ull, how);
    }
    if (g_stock) {   // Last One Standing
        if (v.lives > 0) v.lives--;
        if (v.lives <= 0) { v.out = true; v.out_by = by; FLOG("OUT: %s has no lives left\n", name_of(victim)); }
        else FLOG("lives: %s has %d left\n", name_of(victim), v.lives);
        feed_add(by, victim, v.out);
        int left = 0, last = -1;
        for (int u = 0; u < 6; u++) if (g_f[u].on && !g_f[u].out) { left++; last = u; }
        if (g_winner < 0 && left == 1) win(last);
    } else {
        feed_add(by, victim, false);
    }
}

// the unit of a health object (vtable 0x00875198): the receiver handled right now, checked by character (+0x08 -> +0xE8),
// else the one fighter with that character
int unit_of_health(uint32_t o)
{
    const uint32_t rec = vm_read32(o + 0x08);
    const int chr = heap(rec) ? (int)vm_read32(rec + 0xE8) : -1;
    const unsigned long long now = GetTickCount64();
    if (g_cur_recv >= 0 && now - g_cur_recv_t < 100 && g_f[g_cur_recv].on && (chr < 0 || g_f[g_cur_recv].chr == chr)) return g_cur_recv;
    for (int u = 0; u < 6; u++) if (g_hp_unit_obj[u] == o) return u;
    int found = -1, n = 0;
    for (int u = 0; u < 6; u++) if (g_f[u].on && g_f[u].chr == chr) { found = u; n++; }
    return n == 1 ? found : -1;
}

// A CPU's brain (the AI unit) picks its own target from a list of the other fighters, by points. A fighter that started
// on the same side has 0 basic points there (entry +0x20) and every other one 150, also after it left the match, so a CPU
// went on thinking about a fighter who is gone and stood still next to its old partner. The fighter this CPU is locked on
// to gets enough points to win, so the brain walks to and fights the one the lock-on shows.
// List: AI unit +0x3C the first node, node +8 the entry, entry +0x0C the other AI unit (+0x18 its battle unit), +4 the next.
constexpr uint32_t kAiPoints = 5000u;   // more than every other term together (about 1700)
void ai_follow(uint32_t unit, int u)
{
    const int want = unit_of_entity(g_force[u]);
    uint32_t node = vm_read32(unit + 0x3C);
    for (int k = 0; k < 8 && heap(node); k++) {
        const uint32_t e = vm_read32(node + 8);
        if (!heap(e)) return;
        const uint32_t other = vm_read32(e + 0x0C);
        if (!heap(other)) return;
        const uint32_t v = vm_read32(e + 0x20);
        const bool on = v >= kAiPoints && v < 2u * kAiPoints, is = want >= 0 && want != u && (int)vm_read32(other + 0x18) == want;
        if (is != on && v < 2u * kAiPoints) vm_write32(e + 0x20, is ? v + kAiPoints : v - kAiPoints);
        node = vm_read32(e + 4);
    }
}

int g_suphit_logs = 0;
void on_icall(uint32_t target, uint64_t* gpr)
{
    const uint32_t o = (uint32_t)gpr[3];
    switch (target) {
    case 0x00085CECu:   // HUD health read: the fight is up
        hud_tick();
        return;
    case 0x0001F758u:   // AI think: a CPU sees everybody as an opponent
        if (heap(o) && vm_read32(o + 0x18) < 6u) g_ctl_obj[vm_read32(o + 0x18)] = o;
        if (kAI && heap(o) && (vm_read32(o + 0x14) & 2u)) {
            const uint32_t u = vm_read32(o + 0x18), t = vm_read32(o + 0x1C);
            if (u < 6) g_ai_obj[u] = o;
            if (u < 6 && t < 2) {
                // a CPU's brain with its side back at 0 / 1 after the kit set it: the fight was restarted
                // (Restart from the pause menu or after the result keeps the menus away, so nothing else says so)
                if (g_ai_seen[u] && GetTickCount64() - g_fight_t0 > 5000) {
                    FLOG("---- the fight was restarted (CPU %d's brain is new) ----\n", (int)u);
                    new_fight(GetTickCount64());
                }
                g_ai_seen[u] = true;
                vm_write32(o + 0x1C, 2u + u);
                if (g_ai_writes++ < 8) FLOG("AI unit %08X (battle unit %u): team %u -> %u\n", o, u, t, 2u + u);
            }
            if (u < 6 && kAiFollow) ai_follow(o, (int)u);
        }
        return;
    case 0x00084FF0u:   // a fighter's hit receiver handles a message
        if (heap(o) && vm_read32(o) == 0x00875108u) {
            ent_learn(o);
            const uint32_t u = vm_read32(o + 0x18);
            if (u < 6) { g_cur_recv = (int)u; g_cur_recv_t = GetTickCount64(); }
        }
        return;
    case 0x00084AF0u: {   // a hit reaches a receiver: who hit whom
        if (!heap(o) || vm_read32(o) != 0x00875108u) return;
        ent_learn(o);
        const int victim = (int)vm_read32(o + 0x18);
        const uint32_t msg = (uint32_t)gpr[5];
        if (victim < 0 || victim > 5 || msg < 0x10000u || msg >= 0xF0000000u || (msg & 3u)) return;
        const int by_ent = (int32_t)vm_read32(msg + 0x04);
        const int by_map = ent_fighter(by_ent);
        const int by = by_map >= 0 ? by_map : kSupOwner ? ent_owner(by_ent) : by_ent;   // msg+4 is an entity: a fighter's, or his Support's
        if (by != by_map && by >= 0 && g_suphit_logs < 40) { g_suphit_logs++; FLOG("a hit by the Support of %s on %s (health %d)\n", name_of(by), name_of(victim), g_hp_unit_obj[victim] ? (int32_t)vm_read32(g_hp_unit_obj[victim] + 0x90) : -1); }
        if (g_hit_logs < 40) {
            g_hit_logs++;
            FLOG("hit message to unit %d: r4 %08X msg %08X [%08X %08X %08X %08X %08X %08X %08X %08X]\n", victim, (uint32_t)gpr[4], msg,
                 vm_read32(msg), vm_read32(msg + 4), vm_read32(msg + 8), vm_read32(msg + 12), vm_read32(msg + 16), vm_read32(msg + 20), vm_read32(msg + 24), vm_read32(msg + 28));
        }
        if (kDiag) pair_note(2, by, victim);
        cpu_hit(victim, by);
        if (by >= 0 && by < 6 && by != victim && g_f[by].on) g_hit[victim] = { by, GetTickCount64() };
        return;
    }
    case 0x000B645Cu: {   // an attack starts its physics query (diagnostics: which query sets it uses)
        if (kDiag && heap(o) && g_diag_lines < 40) {
            g_diag_lines++;
            const uint32_t q4 = (uint32_t)gpr[4], q5 = (uint32_t)gpr[5];
            FLOG("attack query: unit %d comp %08X r4 %08X [%08X] r5 %08X [%08X]\n", (int32_t)vm_read32(o + 4), o,
                 q4, heap(q4) ? vm_read32(q4) : 0u, q5, heap(q5) ? vm_read32(q5) : 0u);
        }
        return;
    }
    case 0x000B6700u: {   // attack contact callback: r4 the contact (+24 the attack), r5 the body touched
        if (!kDiag) return;
        const uint32_t c = (uint32_t)gpr[4], other = (uint32_t)gpr[5];
        if (!heap(c) || !heap(other)) return;
        const uint32_t atk = vm_read32(c + 24);
        if (!heap(atk)) return;
        pair_note(0, (int32_t)vm_read32(atk + 4), (int32_t)vm_read32(other + 4));
        return;
    }
    case 0x000B5CF4u: {   // the other contact callback: is_hostile(r4, r5)
        if (!kDiag) return;
        const uint32_t c = (uint32_t)gpr[4], other = (uint32_t)gpr[5];
        if (!heap(c) || !heap(other)) return;
        pair_note(1, (int32_t)vm_read32(c + 4), (int32_t)vm_read32(other + 4));
        return;
    }
    case 0x00085B84u: {   // damage to a health object
        if (!heap(o) || vm_read32(o) != 0x00875198u) return;
        const int u = unit_of_health(o);
        if (u < 0 || !g_f[u].on) return;
        g_hp_unit_obj[u] = o;
        const int32_t d = (int32_t)gpr[4], cur = (int32_t)vm_read32(o + 0x90);
        {   // damage dealt, for the end-of-match stats (the last hitter within 1 s)
            const Hit& h = g_hit[u];
            if (d > 0 && cur > 0 && d < 100000000 && h.by >= 0 && h.by < 6 && h.by != u && g_f[h.by].on && GetTickCount64() - h.t < 1000) g_f[h.by].dmg += std::min(d, cur);
        }
        if (cur > 0 && d >= cur && d < 100000000) on_ko(u, "damage");
        return;
    }
    default: return;
    }
}

// ---------------------------------------------------------------- the floating health bars' colours
// The bar over each other fighter is an object of vtable 0x00879DA0. Its per-frame update func_00114F7C (through
// func_001154B0) keeps the bar in r31 and sets its pictures with func_0033474C(pane, picture number): the name plate
// p_enemy_gauge_pl gets the bar's slot (this+996: side * 3 + place on the side, 0-5); p_hp, p_st and p_hit get 28, 30,
// 28 (red: slots 0-2) or 20, 22, 20 (blue: slots 3-5). The picture list is the layout's (pane+224, its +8).
// In a Free For All fight each bar gets its fighter's scoreboard colour where the layout has that picture: red and
// blue are known; the others are found with the SELECT test (FFA_TEX2..FFA_TEX5 set them once known).
const bool kBarCol = !env_off("FFA_BARCOL");
// fighters 3-6: the health fill gets picture 24 (lockon_gauge_mask_000, white) and the pane's
// colour (pane+48/+52/+56 red green blue, +60 alpha; func_00333F3C) is set to the fighter's colour, so the game draws it
const bool kTint = !env_off("FFA_TINT");
const int kWhite = [] { const char* e = std::getenv("FFA_WHITE"); return (e && *e) ? std::atoi(e) : 24; }();
const float kTintCol[6][3] = { { 1.0f, 0.25f, 0.2f }, { 1.0f, 0.85f, 0.1f }, { 0.25f, 0.55f, 1.0f },
                               { 0.2f, 0.95f, 0.25f }, { 0.72f, 0.3f, 1.0f }, { 1.0f, 0.5f, 0.08f } };
int env_int(const char* n, int d) { const char* e = std::getenv(n); return (e && *e) ? std::atoi(e) : d; }
int g_bar_base[6] = { 28, env_int("FFA_TEX1", -1), 20, env_int("FFA_TEX3", -1), env_int("FFA_TEX4", -1), env_int("FFA_TEX5", -1) };
int g_bar_logs = 0, g_bar_seen_n = 0, g_tex_dumps = 0, g_bar_bad = 0;
bool g_pane_dumped = false;
float f32(uint32_t a);
uint32_t g_bar_seen[12];
void bar_reset();

bool vm_ok(uint32_t a, uint32_t n = 4)
{
    if (a < 0x00010000u || a > 0xFFFFFFFFu - n) return false;
    MEMORY_BASIC_INFORMATION mi;
    if (!VirtualQuery(vm_base + a, &mi, sizeof mi)) return false;
    if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    const uint64_t end = (uint64_t)((uint8_t*)mi.BaseAddress - vm_base) + mi.RegionSize;
    return (uint64_t)a + n <= end;
}
uint32_t rd_ok(uint32_t a) { return vm_ok(a) ? vm_read32(a) : 0u; }

// the slot (side * 3 + place) -> the fighter: the place-th fighter of that side in battle unit order
int slot_unit(int slot)
{
    if (slot < 0 || slot > 5) return -1;
    const int side = slot / 3, place = slot % 3;
    int k = 0;
    for (int u = 0; u < 6; u++) {
        if (!g_f[u].on || g_f[u].team != side) continue;
        if (k++ == place) return u;
    }
    return -1;
}

// a picture of the layout: nonzero and of the same kind (first word) as picture 20, which the game itself uses
uint32_t tex_at(uint32_t pane, int idx)
{
    if (idx < 0 || idx > 255) return 0;
    const uint32_t res = rd_ok(pane + 224), arr = res ? rd_ok(res + 8) : 0;
    if (!arr) return 0;
    const uint32_t t = rd_ok(arr + 4u * (uint32_t)idx), ref = rd_ok(arr + 80u);
    if (!t || !ref || !vm_ok(t) || rd_ok(t) != rd_ok(ref)) return 0;
    return t;
}

void print_str_near(FILE* f, uint32_t p)
{
    if (!vm_ok(p, 32)) return;
    char b[33]; int n = 0;
    for (; n < 32; n++) { const uint32_t w = vm_read32(p + (uint32_t)(n & ~3)); const char c = (char)(w >> (24 - 8 * (n & 3))); if (!c) break; if (c < 32 || c > 126) return; b[n] = c; }
    if (n < 3) return;
    b[n] = 0;
    std::fprintf(f, " \"%s\"", b);
}

// once per fight: the layout's picture list (what pictures there are, for the colours)
void tex_dump(uint32_t pane)
{
    if (g_tex_dumps++ > 0) return;
    const uint32_t res = rd_ok(pane + 224), arr = res ? rd_ok(res + 8) : 0;
    FILE* f = flog();
    if (!f) return;
    std::fprintf(f, "%llu floating bar pictures: pane %08X layout %08X list %08X; layout words:", (unsigned long long)GetTickCount64(), pane, res, arr);
    for (int i = 0; i < 8; i++) std::fprintf(f, " %08X", rd_ok(res + 4u * i));
    std::fprintf(f, "\n");
    if (!arr) { std::fflush(f); return; }
    const uint32_t ref = rd_ok(arr + 80u);
    for (int i = 0; i < 64; i++) {
        const uint32_t t = rd_ok(arr + 4u * i);
        std::fprintf(f, "    picture %2d: %08X %s", i, t, (t && ref && rd_ok(t) == rd_ok(ref)) ? "ok " : "-- ");
        if (t && vm_ok(t, 32)) {
            for (int k = 0; k < 8; k++) std::fprintf(f, " %08X", vm_read32(t + 4u * k));
            for (int k = 0; k < 8; k++) print_str_near(f, vm_read32(t + 4u * k));
        }
        std::fprintf(f, "\n");
    }
    std::fflush(f);
}

// func_0033474C(pane, picture) called from the floating bar update: which pane (by return address), or -1
int bar_pane(uint32_t lr)
{
    switch (lr) {
    case 0x0011527Cu: case 0x00115448u: return 0;   // p_enemy_gauge_pl (name plate)
    case 0x0011528Cu: case 0x00115458u: return 1;   // p_hp
    case 0x0011529Cu: case 0x00115468u: return 2;   // p_st
    case 0x001152ACu: case 0x00115478u: return 3;   // p_hit
    default: return -1;
    }
}

void bar_pic(uint32_t lr, uint32_t bar, uint32_t pane, uint64_t* r4)
{
    const int which = bar_pane(lr);
    if (which < 0 || !heap(bar)) return;
    const int slot = (int32_t)vm_read32(bar + 996);
    const int u = slot_unit(slot);
    bool seen = false;
    for (int i = 0; i < g_bar_seen_n; i++) seen |= g_bar_seen[i] == bar;
    if (!seen && g_bar_seen_n < 12) {
        g_bar_seen[g_bar_seen_n++] = bar;
        FLOG("floating bar %08X: slot %d (+40 = %d) -> %s (fighter %d)\n", bar, slot, (int32_t)vm_read32(bar + 40), u >= 0 ? name_of(u) : "?", u + 1);
    }
    if (which == 1 && env_on("FFA_TEXDUMP")) tex_dump(pane);   // the picture list (known now)
    if (which == 1 && kDiag && !g_pane_dumped && u >= 0) {   // the p_hp pane, for the bar's exact geometry
        g_pane_dumped = true;
        if (FILE* f = flog()) {
            std::fprintf(f, "%llu p_hp pane %08X of %s's bar (layout %08X, point %.1f, %.1f):", (unsigned long long)GetTickCount64(), pane, name_of(u),
                         vm_read32(bar + 28), f32(vm_read32(bar + 28) + 28), f32(vm_read32(bar + 28) + 32));
            for (int k = 0; k < 80; k++) std::fprintf(f, "%s%08X", k % 8 ? " " : "\n    ", rd_ok(pane + 4u * k));
            std::fprintf(f, "\n"); std::fflush(f);
        }
    }
    if (which == 0 || u < 0 || !kBarCol) return;
    if (which == 1 && kTint && u >= 1 && g_bar_base[u] < 0) {   // white picture, tinted by the pane's colour
        const int was = (int)(uint32_t)*r4;
        if (tex_at(pane, kWhite)) {
            *r4 = (uint64_t)(uint32_t)kWhite;
            const float* c = kTintCol[u];
            for (int k = 0; k < 3; k++) { uint32_t w; std::memcpy(&w, &c[k], 4); vm_write32(pane + 48u + 4u * k, w); }
            vm_write32(pane + 16u, vm_read32(pane + 16u) | 16u);   // the colour changed (func_00333F3C sets this flag)
            if (g_bar_logs < 16) { g_bar_logs++; FLOG("floating bar of %s: health picture %d -> %d (white), tinted %.2f %.2f %.2f; pane colour now %08X %08X %08X %08X\n",
                name_of(u), was, kWhite, c[0], c[1], c[2], vm_read32(pane + 48), vm_read32(pane + 52), vm_read32(pane + 56), vm_read32(pane + 60)); }
        } else if (g_bar_bad < 12) { g_bar_bad++; FLOG("floating bar of %s: picture %d is not a picture\n", name_of(u), kWhite); }
        return;
    }
    const int base = g_bar_base[u];
    if (base < 0) return;
    const int want = which == 2 ? base + 2 : base;
    const int was = (int)(uint32_t)*r4;
    if (want == was) return;
    if (!tex_at(pane, want)) {
        if (g_bar_bad < 12) { g_bar_bad++; FLOG("floating bar of %s: picture %d is not a picture, kept %d\n", name_of(u), want, was); }
        return;
    }
    *r4 = (uint64_t)(uint32_t)want;
    if (g_bar_logs < 16) { g_bar_logs++; FLOG("floating bar of %s: pane %d picture %d -> %d\n", name_of(u), which, was, want); }
}

// the layout has only a red and a blue bar (lockon_gauge_rd_* / lockon_gauge_bl_*), so fighters 3-6
// get their colour drawn by the kit over the game's bar. func_00115768 (vtable slot 5) places each bar every frame:
// the fighter's point (this+960, +976 up) through func_00114628 (screen, 1280 x 720, top left 0,0; this+1088 = on
// screen), + this+980 across, stored as floats at *(this+28)+28 / +32. Health: this+928 now, +932 most.
struct BarPos { float x = 0, y = 0, frac = 0; unsigned long long t = 0; };
BarPos g_bp[6];
// where the health fill sits from the bar's point (the pointed end of the bar, by the fighter): the game slides the fill
// over 122 px (func_00114F7C), the rest measured from a screenshot (1280 x 720 space)
int g_fill[4] = { env_int("FFA_BAR_DX", 28), env_int("FFA_BAR_DY", -47), env_int("FFA_BAR_W", 122), env_int("FFA_BAR_H", 8) };
const bool kBarDraw = env_on("FFA_BARDRAW");   // off (the drawn colour lags behind the bar)
int g_pos_logs = 0;
float f32(uint32_t a) { const uint32_t w = vm_read32(a); float f; std::memcpy(&f, &w, 4); return f; }

// where a fighter's position is kept. The floating bar is placed from the fighter's point (bar+960 x, +964 y,
// +968 z, world units); the same three numbers are looked for in the first 0x200 bytes of each of the fighter's main
// entity's components. Every match goes to the log; the first one (kind 3 preferred) is used to move fighters.
int g_pos_kind = -1, g_pos_off = -1, g_pos_tries = 0;
struct PosCand { uint8_t kind; uint16_t off; };
PosCand g_pcand[40]; int g_npcand = 0;
void pos_find(int u, uint32_t bar)
{
    if (g_pos_kind >= 0 || g_pos_tries > 40) return;
    const float px = f32(bar + 960), py = f32(bar + 964), pz = f32(bar + 968);
    if (std::fabs(px) + std::fabs(pz) < 1.0f || !(std::fabs(px) < 1e6f) || !(std::fabs(pz) < 1e6f)) return;
    const int e = main_entity(u);
    if (e < 0) return;
    g_pos_tries++;
    int nk = -1, no = -1, hits = 0;
    for (uint32_t k = 0; k < 32; k++) {
        const uint32_t c = ent_comp((uint32_t)e, k);
        if (!c || !vm_ok(c, 0x200)) continue;
        for (uint32_t o = 4; o + 12 <= 0x200; o += 4) {
            if (std::fabs(f32(c + o) - px) > 0.05f || std::fabs(f32(c + o + 4) - py) > 0.05f || std::fabs(f32(c + o + 8) - pz) > 0.05f) continue;
            hits++;
            if (g_npcand < 40) g_pcand[g_npcand++] = { (uint8_t)k, (uint16_t)o };
            FLOG("position: %s (entity %d) at %.2f %.2f %.2f found in component %u (vt %08X) +0x%X\n", name_of(u), e, px, py, pz, k, vm_read32(c), o);
            if (nk < 0 || (k == 3 && nk != 3)) { nk = (int)k; no = (int)o; }
        }
    }
    if (nk >= 0) { g_pos_kind = nk; g_pos_off = no; FLOG("position: using component %d +0x%X (%d matches)\n", nk, no, hits); }
    else if (g_pos_tries <= 3) FLOG("position: %s at %.2f %.2f %.2f not found in its components\n", name_of(u), px, py, pz);
}

// the victory scene ignores every team setting tried, so from 2.5 s after the winning KO every
// entity that isn't the winner's (old partner, Supports, the others) is moved 10000 units down, each HUD read, until
// the next fight. FFA_HIDE=0: off.
const bool kHide = env_on("FFA_HIDE");   // off (froze the victory scene)
void hide_others()
{
    // One copy (component 3 +0xD0) held nothing valid in the scene. Every copy found is
    // now moved (y = -10000) for every entity that isn't the winner's, where it holds a real number.
    if (!kHide || !solo_on() || g_npcand <= 0 || GetTickCount64() - g_force_t < 2500) return;
    const float ny = -10000.0f; uint32_t nw; std::memcpy(&nw, &ny, 4);
    for (uint32_t e = 0; e < 64; e++) {
        const uint32_t h = ent_comp(e, 6);
        if (!h || vm_read32(h) != 0x00875198u) continue;
        const int u = (int)vm_read32(h + 0x18);
        if (u == g_winner) continue;
        int moved = 0;
        for (int i = 0; i < g_npcand; i++) {
            const uint32_t c = ent_comp(e, g_pcand[i].kind);
            if (!c) continue;
            const uint32_t a = c + g_pcand[i].off + 4u;
            const float y = f32(a);
            if (!(std::fabs(y) < 1e5f) || y < -5000.0f) continue;
            vm_write32(a, nw);
            moved++;
            if (g_hide_logs < 40) { g_hide_logs++; FLOG("victory scene: entity %u (battle unit %d) component %u +0x%X y %.2f -> -10000\n", e, u, g_pcand[i].kind, g_pcand[i].off, y); }
        }
        (void)moved;
    }
}

void bar_placed(uint32_t bar)
{
    if (!heap(bar)) return;
    const int state = (int32_t)vm_read32(bar + 20);
    if (state < 2 || !vm_read32(bar + 984) || vm_read32(bar + 1088)) return;   // +1088: 1 = behind the camera
    const int u = slot_unit((int32_t)vm_read32(bar + 996));
    const uint32_t lay = vm_read32(bar + 28);
    if (u < 0 || !heap(lay)) return;
    pos_find(u, bar);
    BarPos& b = g_bp[u];
    b.x = f32(lay + 28); b.y = f32(lay + 32);
    const float now = f32(bar + 928), most = f32(bar + 932);
    b.frac = most > 0.0f ? std::min(1.0f, std::max(0.0f, now / most)) : 0.0f;
    const unsigned long long t = GetTickCount64();
    if (kDiag && g_pos_logs < 60 && t - b.t > 2000) { g_pos_logs++; FLOG("bar of %s at %.1f, %.1f, health %.0f / %.0f\n", name_of(u), b.x, b.y, now, most); }
    b.t = t;
}
bool bar_drawn(int u) { return kBarDraw && u >= 2 && u < 6 && g_f[u].on && g_bar_base[u] < 0 && GetTickCount64() - g_bp[u].t < 150; }


void bar_reset() { g_pane_dumped = false; g_bar_logs = 0; g_bar_seen_n = 0; g_tex_dumps = 0; g_bar_bad = 0; g_pos_logs = 0; for (auto& b : g_bp) b = BarPos(); }

// ---------------------------------------------------------------- per-fighter Burst
// The game's Burst manager *(0x00952198): +4 state (0 filling, 1 ready: waits for R3 from every member of side +12,
// 2 bursting, 3 ending), +12 the side, +20 who pressed (one bit per battle unit), +296/+300 the two sides' gauges (full
// at 7500, func_000C96CC), +304/+308 presses needed (the side's member count), +312 filling on.
//  - func_000CADB8(mgr, side, amount) adds to a side's gauge. From 0xB08DC: a fighter's own gain (r30 its component,
//    +24 battle unit); from 0xB09F4: the KO bonus (1000) for the victim's other side (r28 the victim's component).
//    In a Free For All fight the amount goes to the fighter's own meter instead (KO bonus: to the KO'er).
//  - Every HUD frame while the manager is filling, each side's gauge is set to its best fighter's meter, so the game
//    gets ready when one fighter's meter is full.
//  - func_000C9620 (has this unit pressed already?) at 0xCA8E8 is asked only after a unit pressed R3: a fighter whose
//    own meter is not full is answered "already pressed", so the press does nothing.
//  - func_000C95E4 (presses needed) answers 1: the owner alone starts it, no partner needed.
//  - func_000CCDB8 (the Burst starts for a side): the owner's meter goes back to 0. It also picks who is in the scene,
//    from the side's team object (func_000620B0: +4 side, +8 to +0x14 its fighters, +0x18 its Support, +0x1C how many
//    with the Support, +0x20 how many fighters). For the owner it holds only the owner and the Support meanwhile: the
//    scene is then the one of a 1 vs 1 battle. The same for func_000CA9A8 (the Burst's time, with the fighters' cards)
//    and func_000CAF80 (the rows of the banner). FFA_BURSTSOLO=0: the whole side, as in a team battle.
//  - func_000C9894 (is this side bursting?) for a known unit that is not the owner answers no (the partner gets
//    nothing): at 0xC993C the unit is r29, at 0xCAF28 r30.
const bool kBurst = !env_off("FFA_BURST");
constexpr int32_t kBurstFull = 7500;
const bool kBurstSolo = !env_off("FFA_BURSTSOLO");
const int kBurstBegin = [] { const char* e = std::getenv("FFA_METER"); return e ? std::clamp(std::atoi(e), 0, 100) : 0; }();   // a test: every meter starts this full, in percent
volatile int32_t g_meter[6];
volatile int g_burst_shown = -1;       // the last Burst's owner; stays when it is over, its display goes out in the same colour
volatile int g_burst_owner = -1, g_burst_presser = -1, g_burst_skip = -1;
unsigned long long g_burst_skip_t = 0;
int g_bmsg_logs = 0, g_bfx_logs = 0, g_bgain_logs = 0;
int32_t g_bstate_last = -1, g_bready_team = -1;
uint32_t burst_mgr()
{
    const uint32_t m = vm_read32(0x00952198u);
    return heap(m) ? m : 0u;
}
bool burst_live() { return kBurst && live(); }
void burst_reset()
{
    for (auto& m : g_meter) m = kBurstFull * kBurstBegin / 100;
    g_burst_owner = -1; g_burst_presser = -1; g_burst_skip = -1; g_bstate_last = -1; g_bready_team = -1;
    g_bmsg_logs = g_bfx_logs = g_bgain_logs = 0;
}
uint32_t g_side_obj[2];      // the sides' team objects, as func_000620B0 gave them
struct SoloSide { uint32_t obj = 0; uint32_t was[7]; int depth = 0, owner = -1; } g_solo;
void solo_begin(int side, int u)
{
    if (g_solo.depth++ || !kBurstSolo || u < 0 || u > 5 || side < 0 || side > 1) return;
    const uint32_t o = g_side_obj[side];
    if (!heap(o) || vm_read32(o) != 0x00876558u || (int)vm_read32(o + 4) != side) return;
    for (int i = 0; i < 7; i++) g_solo.was[i] = vm_read32(o + 8 + 4 * i);
    const uint32_t now[7] = { (uint32_t)u, ~0u, ~0u, ~0u, g_solo.was[4], g_solo.was[4] == ~0u ? 1u : 2u, 1u };
    for (int i = 0; i < 7; i++) vm_write32(o + 8 + 4 * i, now[i]);
    g_solo.obj = o; g_solo.owner = u;
}
void solo_end()
{
    if (g_solo.depth <= 0 || --g_solo.depth || !g_solo.obj) return;
    for (int i = 0; i < 7; i++) vm_write32(g_solo.obj + 8 + 4 * i, g_solo.was[i]);
    g_solo.obj = 0; g_solo.owner = -1;
}
} extern "C" int jsp_ffa_solo_owner(void) { return g_solo.owner; } namespace {   // the unit a side's object stands for right now, -1 = the whole side (feat_four_supports.cpp)
bool burst_full(int u) { return u >= 0 && u < 6 && g_meter[u] >= kBurstFull; }
void burst_gain(int u, int32_t amt, const char* why)
{
    if (u < 0 || u > 5 || !g_f[u].on || amt <= 0 || u == g_burst_owner) return;
    const bool was = burst_full(u);
    g_meter[u] = std::min(kBurstFull, g_meter[u] + amt);
    if (g_bgain_logs < 40) { g_bgain_logs++; FLOG("burst meter: %s +%d (%s) = %d / %d\n", name_of(u), amt, why, g_meter[u], kBurstFull); }
    if (!was && burst_full(u)) FLOG("burst meter: %s is FULL (R3 to Burst)\n", name_of(u));
}
void burst_tick()
{
    if (!burst_live()) return;
    const uint32_t m = burst_mgr();
    if (!m) return;
    const int32_t st = (int32_t)vm_read32(m + 4), side = (int32_t)vm_read32(m + 12);
    const unsigned long long now = GetTickCount64();
    if (st != g_bstate_last) {
        FLOG("burst state %d -> %d (side %d, owner %s)\n", g_bstate_last, st, side, g_burst_owner >= 0 ? name_of(g_burst_owner) : "-");
        if (st == 1) g_bready_team = side;
        if (g_bstate_last == 1 && st == 0) {   // ready ran out without a Burst: give the other side the next turn
            g_burst_skip = g_bready_team; g_burst_skip_t = now;
            FLOG("burst: side %d's ready time ran out (nobody with a full meter pressed R3)\n", g_bready_team);
            for (int u = 0; u < 6; u++) if (g_f[u].on && g_f[u].team == g_bready_team && burst_full(u)) g_meter[u] = kBurstFull * 4 / 5;   // as the game does with the side's gauge
        }
        if (st == 0) { if (g_burst_owner >= 0) FLOG("burst over: %s\n", name_of(g_burst_owner)); g_burst_owner = -1; g_burst_presser = -1; }
        g_bstate_last = st;
    }
    if (st != 0 || vm_read32(m + 312) == 0) return;
    if (g_burst_skip >= 0 && now - g_burst_skip_t > 1500) g_burst_skip = -1;
    for (int t = 0; t < 2; t++) {
        int32_t best = 0;
        for (int u = 0; u < 6; u++) if (g_f[u].on && g_f[u].team == t && is_fighter(u)) best = std::max(best, (int32_t)g_meter[u]);
        if (best >= kBurstFull && g_burst_skip == t) {
            bool other = false;
            for (int u = 0; u < 6; u++) if (g_f[u].on && g_f[u].team == 1 - t && burst_full(u)) other = true;
            if (other) best = kBurstFull - 1;
        }
        const uint32_t a = m + 296u + 4u * (uint32_t)t;
        if ((int32_t)vm_read32(a) != best) vm_write32(a, (uint32_t)best);
    }
}

// ---------------------------------------------------------------- the overlay
bool g_drawn = false;
std::string g_drawn_key;
// by battle unit, as on Character Select: unit 0 is the top left box (red), 1 the bottom left (yellow), 2 the top right (blue), 3 the bottom right (green)
const uint32_t kCol[6] = { JSP_RGBA(255, 120, 110, 255), JSP_RGBA(255, 210, 90, 255), JSP_RGBA(120, 170, 255, 255),
                           JSP_RGBA(130, 230, 140, 255), JSP_RGBA(205, 130, 255, 255), JSP_RGBA(255, 150, 60, 255) };

bool layer_free() { return !(jsp_port_menu_overlay_held && jsp_port_menu_overlay_held()) && !(jsp_net_overlay_held && jsp_net_overlay_held()); }
// somebody else has the layer: ours is gone, it is drawn anew afterwards
bool give_way() { if (layer_free()) return false; g_drawn = false; g_drawn_key.clear(); return true; }
void close_overlay() { if (g_drawn && !give_way()) { jsp_overlay_close(); g_drawn = false; g_drawn_key.clear(); } }

void text_c(float cx, float y, const char* s, float sc, uint32_t col)
{
    const float w = jsp_overlay_text_width(s, sc);
    jsp_overlay_text_style(cx - w * 0.5f, y, s, sc, col, 0);
}

void draw_stage_box()
{
    if (give_way()) return;
    const std::string key = std::string("stage") + (g_lives_pick ? "2" : "1");
    if (g_drawn && key == g_drawn_key) return;
    if (!jsp_overlay_begin(1280, 720)) return;
    const int X = 725, Y = 440, W = 300, H = 24;
    jsp_overlay_fill_rect(X, Y, W, H, JSP_RGBA(42, 42, 38, 235));
    jsp_overlay_fill_rect(X, Y, W, 1, JSP_RGBA(96, 96, 96, 255));
    jsp_overlay_fill_rect(X, Y + H - 1, W, 1, JSP_RGBA(96, 96, 96, 255));
    const float sc = 0.6f, ty = Y + (H - jsp_overlay_cap_height(sc)) * 0.5f;
    jsp_overlay_text_style(X + 10.0f, ty, "Free For All", sc, JSP_RGBA(255, 255, 255, 255), 0);
    jsp_overlay_text_style(X + 130.0f, ty, g_lives_pick ? "LIVES" : "KOs", sc, JSP_RGBA(255, 190, 60, 255), 0);
    const char* hint = "SELECT";
    jsp_overlay_text_style(X + W - 10.0f - jsp_overlay_text_width(hint, sc), ty, hint, sc, JSP_RGBA(150, 150, 150, 255), 0);
    jsp_overlay_end();
    g_drawn = true; g_drawn_key = key;
}

constexpr unsigned long long kFeedMs = 6000;   // how long a line "who knocked out whom" stays
float hud_size() { static const float s = [] { const char* e = std::getenv("UI_SCALE"); return e && *e ? std::clamp((float)std::atof(e), 0.5f, 1.0f) : 1.0f; }(); return s; }
/* the table of a finished match, before the game's Results window (feat_ffa_results.cpp): the winner first, then by KOs */
void table_take()
{
    if (g_winner < 0) return;
    g_table.n = 0; g_table.id++;
    for (int u = 0; u < 6; u++) if (g_f[u].on) g_table.r[g_table.n++] = { u, g_f[u].score, g_f[u].downs, (int)(g_f[u].dmg / 100), g_f[u].bursts, name_of(u) };
    std::stable_sort(g_table.r, g_table.r + g_table.n, [](const TableRow& a, const TableRow& b) {
        if ((a.unit == g_winner) != (b.unit == g_winner)) return a.unit == g_winner;
        return ahead(a.unit, b.unit); });
}
void draw_table()
{
    if (g_table.n < 1 || give_way()) return;
    const std::string key = "table" + std::to_string(g_table.id);
    if (g_drawn && key == g_drawn_key) return;
    const int n = g_table.n; FfaRow rows[6];
    for (int i = 0; i < n; i++) { const TableRow& q = g_table.r[i]; rows[i] = { q.name.c_str(), kCol[q.unit], q.kos, q.falls, q.damage, q.bursts, i == 0 }; }
    const FfaPicture* t = ffa_table(rows, n, rows[0].name, rows[0].rgba);
    if (!t || !jsp_overlay_begin(1280, 720)) return;
    jsp_overlay_blit_rgba(640 - t->w / 2, 336 - t->h / 2, t->w, t->h, t->px.data(), t->w * 4);
    jsp_overlay_end();
    g_drawn = true; g_drawn_key = key;
}
void draw_board()
{
    table_take();
    if (give_way()) return;
    std::string key = "fight" + std::to_string(g_target) + "/" + std::to_string(g_winner);
    for (int u = 0; u < 6; u++) if (bar_drawn(u)) {
        char k[64]; std::snprintf(k, sizeof k, "|b%d:%d,%d,%d", u, (int)g_bp[u].x, (int)g_bp[u].y, (int)(g_bp[u].frac * 1000)); key += k;
    }
    for (int u = 0; u < 6; u++) if (g_f[u].on) key += "|" + std::to_string(u) + ":" + std::to_string(g_f[u].score) + "/" + std::to_string(g_f[u].lives) + (g_f[u].out ? "x" : "");
    const unsigned long long fnow = GetTickCount64();
    for (const Feed& fe : g_feed) if (fe.id && fnow - fe.t < kFeedMs) key += "|f" + std::to_string(fe.id);
    if (kBurst) for (int u = 0; u < 6; u++) if (g_f[u].on) key += "|m" + std::to_string(u) + ":" + std::to_string(g_meter[u] * 50 / kBurstFull) + (u == g_burst_owner ? "B" : "");
    const int watch[2] = { ffa_watch_shown(0), ffa_watch_shown(1) };
    if (watch[0] >= 0 || watch[1] >= 0) key += "|w" + std::to_string(watch[0]) + "," + std::to_string(watch[1]);
    if (g_drawn && key == g_drawn_key) return;
    if (!jsp_overlay_begin(1280, 720)) return;
    // at the top edge, above the game's team bars (at the bottom it covered your health bar); cells as wide as the
    // longest entry so long names no longer run into each other
    static const int by = [] { const char* e = std::getenv("FFA_BOARD_Y"); return e ? std::atoi(e) : 2; }();
    const bool strip = !ffa_bars_on();
    char line[64];
    if (g_stock) std::snprintf(line, sizeof line, "LAST ONE STANDING - %d %s each", g_target, g_target == 1 ? "life" : "lives");
    else std::snprintf(line, sizeof line, "FREE FOR ALL - first to %d KO%s", g_target, g_target == 1 ? "" : "s");
    const float sc = 0.5f;
    char ent[6][64]; int n = 0; float cw = 0.0f;
    // the leader (most KOs, or most lives left; nobody on a tie)
    int lead = -1, lbest = 0; bool ltie = false;
    for (int u = 0; u < 6; u++) {
        if (!g_f[u].on || g_f[u].out) continue;
        const int v = g_stock ? g_f[u].lives : g_f[u].score;
        if (v > lbest) { lbest = v; lead = u; ltie = false; } else if (v == lbest && v > 0) ltie = true;
    }
    if (ltie) lead = -1;
    for (int u = 0; u < 6; u++) {
        if (!g_f[u].on) continue;
        if (g_stock && g_f[u].out) std::snprintf(ent[u], sizeof ent[u], "%s%s  OUT", name_of(u), g_f[u].cpu ? " (CPU)" : "");
        else if (g_stock) std::snprintf(ent[u], sizeof ent[u], "%s%s  %d %s", name_of(u), g_f[u].cpu ? " (CPU)" : "", g_f[u].lives, g_f[u].lives == 1 ? "life" : "lives");
        else std::snprintf(ent[u], sizeof ent[u], "%s%s  %d", name_of(u), g_f[u].cpu ? " (CPU)" : "", g_f[u].score);
        cw = std::max(cw, jsp_overlay_text_width(ent[u], sc));
        n++;
    }
    const int cell = (int)(cw > 0 ? cw + 28.0f : 220.0f), W = std::min(1270, std::max(420, n * cell + 20));
    const int BH = kBurst ? 50 : 40;
    if (strip) jsp_overlay_fill_rect(640 - W / 2, by, W, BH, JSP_RGBA(0, 0, 0, 140));
    if (strip) text_c(640.0f, by + 3.0f, line, 0.38f, JSP_RGBA(255, 255, 255, 255));
    int k = 0;
    for (int u = 0; strip && u < 6; u++) {
        if (!g_f[u].on) continue;
        const float cx = 640.0f - (n * cell) * 0.5f + cell * (k + 0.5f);
        if (u == lead) {   // the leader's cell gets a gold frame and a small crown
            const uint32_t gold = JSP_RGBA(255, 200, 40, 255);
            const int fx = (int)(cx - cell * 0.5f) + 3, fw = cell - 6, fy = by + 15, fh = BH - 17;
            jsp_overlay_fill_rect(fx, fy, fw, 2, gold); jsp_overlay_fill_rect(fx, fy + fh - 2, fw, 2, gold);
            jsp_overlay_fill_rect(fx, fy, 2, fh, gold); jsp_overlay_fill_rect(fx + fw - 2, fy, 2, fh, gold);
            const int crx = (int)cx - 9, cry = fy - 7;   // crown: a band and three points
            jsp_overlay_fill_rect(crx, cry + 4, 18, 4, gold);
            jsp_overlay_fill_rect(crx, cry, 3, 4, gold); jsp_overlay_fill_rect(crx + 7, cry - 1, 4, 5, gold); jsp_overlay_fill_rect(crx + 15, cry, 3, 4, gold);
        }
        text_c(cx, by + 18.0f, ent[u], sc, (g_stock && g_f[u].out) ? JSP_RGBA(130, 130, 130, 255) : kCol[u]);
        if (kBurst) {   // the fighter's own Burst meter
            const int bw = cell - 30, bx = (int)(cx - bw * 0.5f), byy = by + 39;
            const bool full = burst_full(u), on = (u == g_burst_owner);
            jsp_overlay_fill_rect(bx, byy, bw, 6, JSP_RGBA(60, 60, 60, 220));
            const int fw = on ? bw : (int)((int64_t)bw * g_meter[u] / kBurstFull);
            if (fw > 0) jsp_overlay_fill_rect(bx, byy, fw, 6, on ? JSP_RGBA(255, 255, 255, 255) : full ? JSP_RGBA(255, 200, 40, 255) : kCol[u]);
        }
        k++;
    }
    for (int u = 0; u < 6; u++) {   // the floating bars of fighters 3-6 in their scoreboard colour
        if (!bar_drawn(u)) continue;
        const int x = (int)std::lround(g_bp[u].x) + g_fill[0], y = (int)std::lround(g_bp[u].y) + g_fill[1];
        const int w = (int)std::lround(g_fill[2] * g_bp[u].frac);
        if (w > 0) jsp_overlay_fill_rect(x, y, w, g_fill[3], kCol[u]);
    }
    {   // the KO feed, top right under the scoreboard, newest at the bottom; each line stays kFeedMs
        const bool two = jsp_ffa_player_unit(0) >= 0;
        const float size = two ? 0.8f : hud_size();
        int y = strip ? by + BH + 6 : two ? 132 : (int)(136.0f * hud_size()) + 6;
        for (const Feed& fe : g_feed) {
            if (!fe.id || fnow - fe.t >= kFeedMs || fe.victim < 0) continue;
            const std::string a = fe.by >= 0 ? name_of(fe.by) : "", b = name_of(fe.victim);
            const FfaPicture* l = ffa_ko_line(fe.by >= 0 ? a.c_str() : nullptr, fe.by >= 0 ? kCol[fe.by] : 0u, b.c_str(), kCol[fe.victim], fe.out, size);
            if (!l) break;
            jsp_overlay_blit_rgba(1280 - l->w, y, l->w, l->h, l->px.data(), l->w * 4);
            y += l->h + 4;
        }
    }
    for (int h = 0; h < 2; h++) {   // out of lives: whom this player watches
        if (watch[h] < 0) continue;
        const bool two = jsp_ffa_player_unit(0) >= 0;
        const float hud = hud_size();
        /* it takes the fight HUD's size and stays between the health block and the map (the split screen has the full HUD) */
        const FfaLabel* l = ffa_label(name_of(watch[h]), kCol[watch[h]], two ? 0.8f : hud);
        if (l) jsp_overlay_blit_rgba((two ? (h ? 960 : 320) : 640 + (int)(140.0f * hud)) - l->w / 2, two ? 418 : 720 - (int)(158.0f * hud), l->w, l->h, l->px.data(), l->w * 4);
    }
    jsp_overlay_end();
    g_drawn = true; g_drawn_key = key;
}

}  // namespace

// ---------------------------------------------------------------- hooks called by jsp_game.cpp
void ffa_icall(uint32_t target, uint64_t* gpr)
{
    if (!live()) return;
    std::lock_guard<std::recursive_mutex> lk(g_mu);
    on_icall(target, gpr);
}

extern "C" int jsp_ffa_enabled(void) { return kFeature ? 1 : 0; }              // jsp_game.cpp: the menu row
extern "C" int jsp_ffa_on(void) { return ffa_mode() ? 1 : 0; }                 // the mode is chosen (menus)
extern "C" int jsp_cs_is_3v3(void);                                              // jsp_game.cpp: the game's third places of both sides are in use
extern "C" int jsp_ffa_six(void) { return ffa_mode() && jsp_cs_is_3v3() ? 1 : 0; }   // with six players instead of four
/* the battle unit of player n (0, 1) when two people play, by the pad number in the setup record (3 = CPU); -1 = not two people */
extern "C" int jsp_ffa_player_unit(int n)
{
    int a = -1, b = -1;
    for (int u = 0; u < 6; u++) if (g_f[u].on && !g_f[u].cpu) { if (a < 0) a = u; else if (b < 0) b = u; }
    if (b < 0) return -1;
    if (g_f[a].pad > g_f[b].pad) { const int t = a; a = b; b = t; }
    return n ? b : a;
}
extern "C" int jsp_ffa_own_unit(void) { return human_unit(); }                 // the (first) player's battle unit, -1 = none
/* a player's own Burst meter, 0 to 7500; 0 for a player who is out; -1 = the sides share the game's (FFA_BURST=0) */
extern "C" int jsp_ffa_meter(int u) { return !kBurst ? -1 : u < 0 || u > 5 || !g_f[u].on || g_f[u].out ? 0 : (int)g_meter[u]; }
extern "C" int jsp_ffa_burst_owner(void) { return g_burst_shown; }             // whose Burst runs, or ran last; -1 = none yet
extern "C" int jsp_ffa_unit_team(int u) { return u < 0 || u > 5 || !g_f[u].on ? -1 : (int)g_f[u].team; }   // the game's side of a unit
extern "C" int jsp_ffa_live(void) { return live() ? 1 : 0; }                   // its fight is set up or running
/* what a player's KO bar shows: the KOs so far and how many win, or the lives left and how many there were; 0 = no such player */
extern "C" int jsp_ffa_count(int u, int* have, int* of)
{
    if (u < 0 || u > 5 || !g_f[u].on) return 0;
    *have = g_stock ? g_f[u].lives : g_f[u].score; *of = g_target;
    return 1;
}
extern "C" int jsp_ffa_stock(void) { return live() && g_stock ? 1 : 0; }         // the match at hand is played with lives
/* for feat_ffa_watch.cpp */
extern "C" int jsp_ffa_unit_state(int u) { return u < 0 || u > 5 || !g_f[u].on ? 0 : g_f[u].out ? 2 : 1; }
extern "C" int jsp_ffa_unit_entity(int u) { return u < 0 || u > 5 || !g_f[u].on ? -1 : main_entity(u); }
/* knocked out (lying there, gone or without lives): 1 = the fighter cannot do anything now */
extern "C" int jsp_ffa_unit_down(int u)
{
    if (!live() || u < 0 || u > 5 || !g_f[u].on) return 0;
    if (g_f[u].out) return 1;
    const int e = main_entity(u); const uint32_t c = e < 0 ? 0u : ent_comp((uint32_t)e, 6), st = c && vm_read32(c) == 0x00875198u ? vm_read32(c + 0xA8) : 0u;
    return st == 2u || st == 3u ? 1 : 0;
}
extern "C" uint32_t jsp_ffa_unit_health(int u) { const int e = jsp_ffa_unit_entity(u); const uint32_t c = e < 0 ? 0u : ent_comp((uint32_t)e, 6); return c && vm_read32(c) == 0x00875198u ? c : 0u; }
extern "C" int jsp_ffa_unit_ko_by(int u) { return u < 0 || u > 5 ? -1 : g_f[u].out_by; }
extern "C" void jsp_ffa_time_up(void) { time_up(); }                            // feat_ffa_winner.cpp
extern "C" int jsp_ffa_winner(void) { return live() ? g_winner : -1; }          // feat_ffa_winner.cpp
extern "C" int jsp_ffa_table(void) { return live() && g_table.n > 0 ? 1 : 0; }   // feat_ffa_results.cpp: a finished match has a table to show
extern "C" int jsp_ffa_table_won(void) { const int two = jsp_ffa_player_unit(0); return g_table.n > 0 && g_table.r[0].unit == (two >= 0 ? two : human_unit()) ? 1 : 0; }
extern "C" int jsp_ffa_decided(void) { return g_winner >= 0 ? 1 : 0; }
extern "C" void jsp_ffa_set_lives(int on)                                       // feat_ko_window.cpp: L1 / R1 in the KOs window
{
    if (g_lives_pick != (on != 0)) { g_lives_pick = on != 0; std::printf("[ffa] %s\n", on ? "lives" : "KOs"); std::fflush(stdout); }
}
extern "C" int jsp_ffa_lives(void) { return ffa_mode() && g_lives_pick ? 1 : 0; }

void ffa_look_reserve();   // feat_ffa_look.cpp
void ffa_bars_reserve();   // feat_ffa_bars.cpp
void ffa_pad(uint32_t port, uint16_t* b, uint16_t* lx, uint16_t* ly)
{
    if (!kFeature || port > 1) return;
    { static bool taken = false; if (!taken && vm_base) { taken = true; ffa_look_reserve(); ffa_bars_reserve(); } }
    if (jsp_session_on && jsp_session_on()) { g_armed = false; return; }
    std::lock_guard<std::recursive_mutex> lk(g_mu);
    const uint16_t SELECT = 0x0001;
    static uint16_t prev[2] = { 0, 0 };
    const uint16_t pressed = (uint16_t)(*b & ~prev[port]);
    prev[port] = *b;
    const bool table = live() && ffa_results_table();
    if (table && (pressed & 0x4000)) { if (ffa_results_next()) g_table.n = 0; }
    if (live() && ffa_watch_pad(port, pressed, b, lx, ly) && port != 0) return;
    const bool fb = fb_stagesel();
    if (jsp_on_stagesel() || jsp_main_list_open()) { g_need_new = true; g_table.n = 0; }
    const bool window = jsp_kow_enabled && jsp_kow_enabled();   // KOs or lives are chosen in the KOs window; without it by SELECT
    if (fb) {
        if ((pressed & SELECT) && !window) { g_lives_pick = !g_lives_pick; FLOG("Stage Select: %s (player %u)\n", g_lives_pick ? "LIVES, last one standing" : "KOs, first to N", port + 1); }
        *b = (uint16_t)(*b & ~SELECT);
        if (!g_armed) { g_armed = true; FLOG("armed: yes\n");
            static bool watched = false;
            if (!watched && jsp_icall_watch) { watched = true;
                for (uint32_t t : { 0x00085CECu, 0x0001F758u, 0x00084FF0u, 0x00084AF0u, 0x000B645Cu, 0x000B6700u, 0x000B5CF4u, 0x00085B84u }) jsp_icall_watch(t); } }
    } else if (jsp_on_stagesel() || jsp_main_list_open()) {
        if (g_armed) { g_armed = false; FLOG("armed: no (left the mode)\n"); }
    }
    if (port == 0 && !(live() && g_last_hud && GetTickCount64() - g_last_hud < 400)) tgt_clear();
    if (port == 0 && live() && g_last_hud && GetTickCount64() - g_last_hud < 400) {
        research_button(pressed);
        (void)0;   // the Burst probe is off (writing those values crashed the game)
        static int btn_logs = 0;
        const uint16_t keys = (uint16_t)(pressed & 0x0F0E);   // L3 R3 L2 R2 L1 R1 triangle circle cross square
        if (keys && btn_logs < 400) {
            btn_logs++;
            static const char* nm[16] = { "SELECT", "L3", "R3", "START", "UP", "RIGHT", "DOWN", "LEFT", "L2", "R2", "L1", "R1", "TRIANGLE", "CIRCLE", "CROSS", "SQUARE" };
            if (FILE* f = flog()) { std::fprintf(f, "%llu buttons:", (unsigned long long)GetTickCount64()); for (int k = 0; k < 16; k++) if (keys & (1u << k)) std::fprintf(f, " %s", nm[k]); std::fprintf(f, "\n"); std::fflush(f); }
        }
        tgt_frame((pressed & 0x0400) != 0);
    }
    if (port != 0) return;
    if (!table && g_ending && (pressed & 0x6008) && GetTickCount64() - g_force_t > 4000 && !g_left_results) { g_left_results = true; FLOG("results left (button)\n"); }
    if (!table && g_rec_n && (((pressed & 0x6008) && GetTickCount64() - g_rec_t > 2000) || jsp_on_stagesel() || jsp_main_list_open())) recs_restore();
    if (live()) solo_lists();
    const unsigned long long now = GetTickCount64();
    if (fb && !window) draw_stage_box();
    else if (table) draw_table();
    else if (live() && g_last_hud && now - g_last_hud < 400) draw_board();
    else close_overlay();
}

// func_00060AA4 (same_team(unit a, unit b)) through the lifter's entry / leave hooks (port/lift_game_hooks.json)
static thread_local int32_t t_ffa_a = -1, t_ffa_b = -1;
extern "C" void jsp_ffa_team_enter(ppu_context* ctx)
{
    t_ffa_a = (int32_t)ctx->gpr[3]; t_ffa_b = (int32_t)ctx->gpr[4];
    if (kDiag && live()) { lr_note(g_lr_same, (uint32_t)ctx->lr); pair_note(3, ent_fighter(t_ffa_a), ent_fighter(t_ffa_b)); }
}
extern "C" void jsp_ffa_team_leave(ppu_context* ctx)
{
    if (ctx->gpr[3] == 0 || t_ffa_a == t_ffa_b || !live()) return;
    const int ua = kSupOwner ? ent_owner(t_ffa_a) : ent_fighter(t_ffa_a), ub = kSupOwner ? ent_owner(t_ffa_b) : ent_fighter(t_ffa_b);
    if (ua < 0 || ub < 0) {
        if (kDiag && g_unmapped_logs < 40) { ent_dump(ua < 0 ? t_ffa_a : t_ffa_b, "asked about in a team test"); }
        if (g_unmapped_logs < 40) { g_unmapped_logs++; FLOG("same team? entities %d and %d (from %06X): not both known fighters (%d, %d), game's answer kept\n", t_ffa_a, t_ffa_b, (uint32_t)ctx->lr, ua, ub); }
        return;
    }
    if (ua == ub) return;   // two parts of the same fighter, or he and his Support
    ctx->gpr[3] = 0;
    if (g_overrides < 20) { g_overrides++; FLOG("same team? entities %d and %d = fighters %d and %d (from %06X): answered no\n", t_ffa_a, t_ffa_b, ua, ub, (uint32_t)ctx->lr); }
}

// diagnostics: func_00060B8C (team of a unit) and func_0005F074 (the other team), counted by caller
extern "C" void jsp_ffa_tidx_enter(ppu_context* ctx) { if (kDiag && live()) lr_note(g_lr_tidx, (uint32_t)ctx->lr); }
extern "C" void jsp_ffa_tidx_leave(ppu_context* ctx) { ctx->gpr[3] = (uint64_t)(int64_t)real_team((int32_t)ctx->gpr[3]); }
// func_0005F074 (the other team): our team numbers (2..7) go in as the fighter's real team; while the winning KO is
// handed out it answers the winner's side
static thread_local bool t_other_ours = false;
extern "C" void jsp_ffa_other_enter(ppu_context* ctx)
{
    if (kDiag && live()) lr_note(g_lr_other, (uint32_t)ctx->lr);
    const int32_t t = (int32_t)ctx->gpr[3];
    t_other_ours = t >= 2 && t <= 7;
    if (t_other_ours) ctx->gpr[3] = (uint64_t)(int64_t)real_team(t);
}
extern "C" void jsp_ffa_other_leave(ppu_context* ctx)
{
    if (!t_other_ours || g_force_side < 0) return;
    if (GetTickCount64() - g_force_t > 4000) { g_force_side = -1; return; }
    ctx->gpr[3] = (uint64_t)(int64_t)g_force_side;
}
// func_00063070 (an entity's team through another component): the real team too
// the player-side update (func_0005D000) asks each fighter's side from 0x5D1A0 and colours its health bar by it
// (red: your side, blue: the other). In a Free For All fight it hears: you on your side, every other fighter on the
// other side, so every bar but yours is an opponent's. FFA_HUDTEAM=0 turns it off.
const bool kHudTeam = env_on("FFA_HUDTEAM");   // off (no effect; that path only asks about you)
static thread_local int t_t2_unit = -1;
extern "C" void jsp_ffa_team2_enter(ppu_context* ctx)
{
    t_t2_unit = -1;
    if (kDiag && live()) lr_note(g_lr_t2, (uint32_t)ctx->lr);
    if ((uint32_t)ctx->lr == 0x0005D1A4u && live()) {
        std::lock_guard<std::recursive_mutex> lk(g_mu);
        /* the half's data are filled for the fighter in r16, from the list entry at r9: a player who is out sees those of the one he watches */
        const int me = (int)(int32_t)ctx->gpr[3], seen = jsp_ffa_seen_unit(me);
        if (seen != me && (uint32_t)ctx->gpr[16] == (uint32_t)me && vm_read32((uint32_t)ctx->gpr[9]) == (uint32_t)me) {
            ctx->gpr[3] = ctx->gpr[7] = ctx->gpr[16] = (uint64_t)seen; vm_write32((uint32_t)ctx->gpr[9], (uint32_t)seen);
            const uint32_t kept = (uint32_t)ctx->gpr[1] + 0x688u;   /* the function's own copy of the unit: health, stamina and the rest are asked with it */
            if (vm_read64(kept) == (uint64_t)(int64_t)me) vm_write64(kept, (uint64_t)seen); }
        swap_begin((int32_t)ctx->gpr[3]);
        if (kHudTeam) t_t2_unit = (int32_t)ctx->gpr[3];
    }
}
// func_0005B404, where the player-side update goes when func_0005D000 is done: the team lists go back
extern "C" void jsp_ffa_lockend_enter(ppu_context* ctx) { (void)ctx; if (g_swapped) { std::lock_guard<std::recursive_mutex> lk(g_mu); swap_end(); } }
extern "C" void jsp_ffa_lockend_leave(ppu_context* ctx) { (void)ctx; }
// func_000620B0 (a side's team object). Called from 0xE05C0 by a CPU's brain (func_000E0450: r30 the brain, +40 its
// battle unit, +44 its side), right before the brain looks at its own side (partner checks) and then the other side
// (who to fight): for that CPU, its own side is only itself and every other fighter is an opponent. The lists go back
// when the next fighter is handled, after the player-side update and on every HUD read.
static thread_local bool t_no_mates = false;
static thread_local int t_side_asked = -1;
extern "C" void jsp_ffa_teamobj_enter(ppu_context* ctx)
{
    t_no_mates = false; t_side_asked = -1;
    if (!live()) return;
    const int32_t t = (int32_t)ctx->gpr[3];
    t_side_asked = t >= 2 && t <= 7 ? real_team(t) : t;
    if (t >= 2 && t <= 7) ctx->gpr[3] = (uint64_t)(int64_t)real_team(t);   // our numbers: the side's object
    // the update of a fighter's card effects asks for his side to look at a team mate's health: nobody has one here
    t_no_mates = (uint32_t)ctx->lr == 0x000E05C4u;
    if ((uint32_t)ctx->lr != 0x000E05C4u || !kAI || !live()) return;
    const uint32_t brain = (uint32_t)ctx->gpr[30];
    if (!heap(brain)) return;
    const int32_t u = (int32_t)vm_read32(brain + 40);
    std::lock_guard<std::recursive_mutex> lk(g_mu);
    swap_begin(u);
}
extern "C" void jsp_ffa_teamobj_leave(ppu_context* ctx)
{
    if (t_side_asked == 0 || t_side_asked == 1) g_side_obj[t_side_asked] = (uint32_t)ctx->gpr[3];   // for the Victory Burst scene
    if (t_no_mates) { t_no_mates = false; ctx->gpr[3] = 0; }
}
int g_hud_logs = 0;
extern "C" void jsp_ffa_team2_leave(ppu_context* ctx)
{
    int32_t r = real_team((int32_t)ctx->gpr[3]);
    const int u = t_t2_unit;
    t_t2_unit = -1;
    if (u >= 0 && u < 6 && g_f[u].on && (r == 0 || r == 1)) {
        const int hu = human_unit();
        if (hu >= 0 && (g_f[hu].team == 0 || g_f[hu].team == 1)) {
            const int32_t want = (u == hu) ? g_f[hu].team : 1 - g_f[hu].team;
            if (want != r && g_hud_logs < 8) { g_hud_logs++; FLOG("HUD: %s shown on side %d (was %d)\n", name_of(u), want, r); }
            r = want;
        }
    }
    ctx->gpr[3] = (uint64_t)(int64_t)r;
}

// func_0010F4C8 = vtable 0x00879CA0 slot 7, the top-centre Burst ("voltage") HUD's data setter. It
// copies 20 bytes from r4 to this+56: +56 state, +60 now, +64 most (the bar is drawn as now / most; a side can Burst at
// 2/3 and 1/3), +68, +72. Logs who calls it (return address) and the 5 words whenever they change.
static uint32_t g_vset_last[5];
static int g_vset_logs = 0;
void ffa_gauge_bolts_begin(uint32_t data); void ffa_gauge_bolts_end();   // feat_ffa_gauge.cpp: the bolts in the owner's colour
extern "C" void jsp_ffa_vset_enter(ppu_context* ctx)
{
    ffa_gauge_bolts_begin((uint32_t)ctx->gpr[4]);
    if (!live() || g_vset_logs >= 150) return;
    const uint32_t r4 = (uint32_t)ctx->gpr[4];
    if (!heap(r4) && !(r4 > 0x00010000u && r4 < 0x40000000u)) return;
    uint32_t v[5];
    for (int i = 0; i < 5; i++) v[i] = vm_read32(r4 + 4u * i);
    if (std::memcmp(v, g_vset_last, sizeof v) == 0) return;
    std::memcpy(g_vset_last, v, sizeof v);
    g_vset_logs++;
    FLOG("burst HUD data (from %06X, HUD %08X, data at %08X): state %d now %d most %d +68 %d +72 %d\n", (uint32_t)ctx->lr, (uint32_t)ctx->gpr[3], r4,
         (int32_t)v[0], (int32_t)v[1], (int32_t)v[2], (int32_t)v[3], (int32_t)v[4]);
}
extern "C" void jsp_ffa_vset_leave(ppu_context* ctx) { (void)ctx; ffa_gauge_bolts_end(); }

// func_0033474C(pane, picture): the floating bars' pictures (see bar_pic)
extern "C" void jsp_ffa_pic_enter(ppu_context* ctx)
{
    const uint32_t lr = (uint32_t)ctx->lr;
    if (lr < 0x0011527Cu || lr > 0x00115478u || !live()) return;
    std::lock_guard<std::recursive_mutex> lk(g_mu);
    bar_pic(lr, (uint32_t)ctx->gpr[31], (uint32_t)ctx->gpr[3], &ctx->gpr[4]);
}
extern "C" void jsp_ffa_pic_leave(ppu_context* ctx) { (void)ctx; }

// func_00115768 (a floating bar is placed for this frame): where it went (see bar_placed)
static thread_local uint32_t t_bar = 0;
extern "C" void jsp_ffa_barpos_enter(ppu_context* ctx) { t_bar = (uint32_t)ctx->gpr[3]; }
extern "C" void jsp_ffa_barpos_leave(ppu_context* ctx)
{
    (void)ctx;
    const uint32_t bar = t_bar;
    t_bar = 0;
    if (!bar || !live()) return;
    std::lock_guard<std::recursive_mutex> lk(g_mu);
    bar_placed(bar);
}

// func_0004B87C(owner): a fighter's target is chosen and stored at owner+8 (see tgt_frame)
static thread_local uint32_t t_tgt_owner[16];
static thread_local int t_tgt_d = 0;
extern "C" void jsp_ffa_tgt_enter(ppu_context* ctx)
{
    const int d = t_tgt_d++;
    if (d >= 0 && d < 16) t_tgt_owner[d] = (uint32_t)ctx->gpr[3];
}
extern "C" void jsp_ffa_tgt_leave(ppu_context* ctx)
{
    (void)ctx;
    const int d = --t_tgt_d;
    if (d < 0) { t_tgt_d = 0; return; }
    if (d >= 16 || !live()) return;
    const uint32_t o = t_tgt_owner[d];
    if (!heap(o)) return;
    const int32_t e = (int32_t)vm_read32(o + 4);
    const int u = unit_of_entity(e);
    if (u < 0) return;
    const int32_t want = g_force[u];
    if (want < 0 || unit_of_entity(want) == u) return;
    if (tgt_comp(e) + 0x40u != o) { g_owner_bad = g_owner_bad + 1; return; }   // not the layout known
    vm_write32(o + 8, (uint32_t)want);
    g_forced_n = g_forced_n + 1;
}

// per-fighter Burst (see "per-fighter Burst" above)
// func_00060BC0(entity): is the entity's side bursting (manager +12 the side, +52 on)? Called from 0x1A994.
static thread_local int32_t t_bent_e = -1;
extern "C" void jsp_ffa_bent_enter(ppu_context* ctx) { t_bent_e = (int32_t)ctx->gpr[3]; }
extern "C" void jsp_ffa_bent_leave(ppu_context* ctx)
{
    const int own = g_burst_owner;
    const int32_t e = t_bent_e;
    t_bent_e = -1;
    if (own < 0 || ctx->gpr[3] == 0 || !burst_live()) return;
    const int u = ent_fighter(e);
    if (u >= 0 && u != own && g_f[u].on && g_f[u].team == g_f[own].team) {
        ctx->gpr[3] = 0;
        if (g_bfx_logs < 40) { g_bfx_logs++; FLOG("burst check (entity %d = %s): partner of %s, answered not bursting\n", e, name_of(u), name_of(own)); }
    }
}
extern "C" void jsp_ffa_bgain_enter(ppu_context* ctx)
{
    if (!burst_live()) return;
    std::lock_guard<std::recursive_mutex> lk(g_mu);
    const uint32_t lr = (uint32_t)ctx->lr, m = (uint32_t)ctx->gpr[3];
    const int32_t amt = (int32_t)ctx->gpr[5];
    if (heap(m) && vm_read32(m + 312) != 0) {
        if (lr == 0x000B08E0u && heap((uint32_t)ctx->gpr[30])) {
            burst_gain((int)vm_read32((uint32_t)ctx->gpr[30] + 24), amt, "hit");
        } else if (lr == 0x000B09F8u && heap((uint32_t)ctx->gpr[28])) {
            const int v = (int)vm_read32((uint32_t)ctx->gpr[28] + 24);
            const int by = (v >= 0 && v < 6) ? g_hit[v].by : -1;
            if (by >= 0 && by != v && GetTickCount64() - g_hit[v].t < 8000) burst_gain(by, amt, "KO");
        } else if (g_bgain_logs < 40) { g_bgain_logs++; FLOG("burst gauge add from %06X (side %d, %d): not given to anyone\n", lr, (int)ctx->gpr[4], amt); }
    }
    ctx->gpr[5] = 0;   // the sides' gauges are set from the fighters' meters (burst_tick)
}
extern "C" void jsp_ffa_bgain_leave(ppu_context* ctx) { (void)ctx; }
static thread_local int t_bpress_u = -1;
extern "C" void jsp_ffa_bpress_enter(ppu_context* ctx) { t_bpress_u = ((uint32_t)ctx->lr == 0x000CA8ECu) ? (int)ctx->gpr[4] : -1; }
extern "C" void jsp_ffa_bpress_leave(ppu_context* ctx)
{
    const int u = t_bpress_u;
    t_bpress_u = -1;
    if (u < 0 || u > 5 || ctx->gpr[3] != 0 || !burst_live()) return;
    std::lock_guard<std::recursive_mutex> lk(g_mu);
    if (!burst_full(u)) {
        ctx->gpr[3] = 1;   // "already pressed": the press does nothing
        if (g_bmsg_logs < 30) { g_bmsg_logs++; FLOG("burst: R3 by %s ignored (own meter %d / %d)\n", name_of(u), (int)g_meter[u], kBurstFull); }
    } else {
        g_burst_presser = u;
        FLOG("burst: R3 by %s accepted (meter full)\n", name_of(u));
    }
}
extern "C" void jsp_ffa_bneed_enter(ppu_context* ctx) { (void)ctx; }
extern "C" void jsp_ffa_bneed_leave(ppu_context* ctx)
{
    const uint32_t lr = (uint32_t)ctx->lr;
    if ((lr == 0x000CA940u || lr == 0x000CAB90u) && burst_live() && (int32_t)ctx->gpr[3] > 1) ctx->gpr[3] = 1;
}
static int burst_starter(int side)
{
    const int u = g_burst_presser;
    if (u >= 0 && g_f[u].on && g_f[u].team == side) return u;
    for (int k = 0; k < 6; k++) if (g_f[k].on && g_f[k].team == side && burst_full(k)) return k;   // nobody seen pressing: the side's fighter with a full meter
    return -1;
}
static thread_local int t_solo = 0;
extern "C" void jsp_ffa_btime_enter(ppu_context* ctx)
{
    if (!burst_live()) return;
    std::lock_guard<std::recursive_mutex> lk(g_mu);
    solo_begin((int)ctx->gpr[4], burst_starter((int)ctx->gpr[4])); t_solo++;
}
extern "C" void jsp_ffa_btime_leave(ppu_context* ctx) { (void)ctx; if (t_solo > 0) { std::lock_guard<std::recursive_mutex> lk(g_mu); t_solo--; solo_end(); } }
extern "C" void jsp_ffa_bstart_enter(ppu_context* ctx)
{
    if (!burst_live()) return;
    std::lock_guard<std::recursive_mutex> lk(g_mu);
    const int side = (int)ctx->gpr[4];
    const int u = burst_starter(side);
    g_burst_owner = u; if (u >= 0) g_burst_shown = u;
    if (u >= 0) { g_meter[u] = 0; g_f[u].bursts++; }
    solo_begin(side, u); t_solo++;
    if (env_on("FFA_BURST_LOG")) { std::printf("[ffa] BURST of unit %d\n", u); std::fflush(stdout); }
    FLOG("BURST: %s (side %d)%s\n", u >= 0 ? name_of(u) : "unknown fighter", side, g_solo.obj ? ", alone with the Support in the scene" : "");
}
extern "C" void jsp_ffa_bstart_leave(ppu_context* ctx) { jsp_ffa_btime_leave(ctx); }
/* The scene's start (func_0005BE24) and end (func_0005C1D4) tell the owner's side to take part (messages 0x3C, 0x3D and, at its very end, 0x3E;
 * 0x3F when the Burst is over) and the other side to stay out of sight and still (0x30 with 1, and with 0 afterwards), both through
 * func_000633D8(message, the scene's fighter, side, 1 / 0); func_000599C8(-, the scene's fighter, 1 / 0) does the same with what the other side
 * has in the air. For the owner's old partner: what the other side gets, not what the owner's gets.
 * func_0007A4D4 (0x7A6E4) tells a fighter's side something about that fighter: only the fighter itself here. */
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern "C" void ps3_indirect_call(ppu_context* ctx);
static uint32_t game_call(const ppu_context* ctx, void (*fn)(ppu_context*), std::initializer_list<int64_t> args)
{
    ppu_context k = *ctx; k.lr = 0; int r = 3;
    for (int64_t a : args) k.gpr[r++] = (uint64_t)a;
    fn(&k); while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = nullptr; f(&k); }
    return (uint32_t)k.gpr[3];
}
struct ToSide { uint32_t lr; int32_t msg, who, flag; bool solo; };
static thread_local ToSide t_side[4]; static thread_local int t_sides = 0;
extern "C" void jsp_ffa_toside_enter(ppu_context* ctx)
{
    ToSide t = { (uint32_t)ctx->lr, (int32_t)ctx->gpr[3], (int32_t)ctx->gpr[4], (int32_t)ctx->gpr[6], false };
    if (kBurstSolo && burst_live()) {
        const int32_t side = (int32_t)ctx->gpr[5]; const int own = g_burst_owner;
        std::lock_guard<std::recursive_mutex> lk(g_mu);
        if (t.lr == 0x0007A6E4u && side >= 2 && side <= 7) { solo_begin(real_team(side), side - 2); t.solo = true; }
        else if (own >= 0 && side == g_f[own].team && (t.lr == 0x0005BF90u || t.lr == 0x0005C270u || t.lr == 0x000CC614u || t.lr == 0x000CA674u)) { solo_begin(side, own); t.solo = true; }
    }
    if (t_sides < 4) t_side[t_sides] = t;
    t_sides++;
}
extern "C" void jsp_ffa_toside_leave(ppu_context* ctx)
{
    if (t_sides <= 0 || --t_sides >= 4) return;
    const ToSide t = t_side[t_sides];
    if (t.solo) { std::lock_guard<std::recursive_mutex> lk(g_mu); solo_end(); }
    const int own = g_burst_owner;
    if ((t.lr != 0x0005BFBCu && t.lr != 0x0005C29Cu) || !kBurstSolo || !burst_live() || own < 0 || own > 5) return;
    for (int k = 0; k < 6; k++) if (k != own && g_f[k].on && is_fighter(k) && g_f[k].team == g_f[own].team) {
#if JSP_US_CODE
        game_call(ctx, func_000633D0, { t.msg, t.who, k, t.flag, 0, 0 });
#endif
        if (g_bmsg_logs < 60) { g_bmsg_logs++; FLOG("burst scene: %s %s\n", name_of(k), t.flag ? "stays out of it" : "is back"); }
    }
}
struct AirArgs { uint32_t lr; int32_t flag; };
static thread_local AirArgs t_air = {};
extern "C" void jsp_ffa_air_enter(ppu_context* ctx) { t_air = { (uint32_t)ctx->lr, (int32_t)ctx->gpr[5] }; }
extern "C" void jsp_ffa_air_leave(ppu_context* ctx)
{
    const AirArgs t = t_air; t_air = {};
    const int own = g_burst_owner;
    if ((t.lr != 0x0005BFD0u && t.lr != 0x0005C2B0u) || !kBurstSolo || !burst_live() || own < 0 || own > 5) return;
    for (int k = 0; k < 6; k++) if (k != own && g_f[k].on && is_fighter(k) && g_f[k].team == g_f[own].team) {
#if JSP_US_CODE
        const uint32_t held = game_call(ctx, func_00063230, { k });          // the fighter's up to four objects
        for (uint32_t i = 0; heap(held) && i < 4; i++) {
            const uint32_t e = vm_read32(held + 4 + 4 * i), o = heap(e) ? game_call(ctx, func_0006041C, { (int32_t)vm_read32(e + 4) }) : 0;
            if (!heap(o)) continue;
            const uint32_t opd = vm_read32(vm_read32(o) + 0x14);
            ppu_context c = *ctx; c.lr = 0; c.gpr[3] = o; c.gpr[4] = (uint64_t)(int64_t)t.flag; c.gpr[2] = vm_read32(opd + 4); c.ctr = vm_read32(opd);
            ps3_indirect_call(&c); while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = nullptr; f(&c); }
        }
        const uint32_t shots = game_call(ctx, func_000629BC, { k });
        if (heap(shots)) game_call(ctx, func_000D33CC, { (int64_t)shots, t.flag });
#endif
    }
}
extern "C" void jsp_ffa_bname_enter(ppu_context* ctx)
{
    const uint32_t m = (uint32_t)ctx->gpr[3];
    if (g_burst_owner < 0 || !burst_live() || !heap(m)) return;
    std::lock_guard<std::recursive_mutex> lk(g_mu);
    solo_begin((int)vm_read32(m + 12), g_burst_owner); t_solo++;
}
extern "C" void jsp_ffa_bname_leave(ppu_context* ctx) { jsp_ffa_btime_leave(ctx); }
extern "C" void jsp_ffa_bfx_enter(ppu_context* ctx)
{
    const int own = g_burst_owner;
    if (own < 0 || !burst_live()) return;
    const uint32_t lr = (uint32_t)ctx->lr;
    int u = -1;   // these callers hold an entity id (func_00060B8C's argument)
    if (lr == 0x000C9940u) u = ent_fighter((int32_t)ctx->gpr[29]);
    else if (lr == 0x000CAF2Cu) u = ent_fighter((int32_t)ctx->gpr[30]);
    else if (lr == 0x00048184u) { const uint32_t o = (uint32_t)ctx->gpr[31]; u = heap(o) ? ent_fighter((int32_t)vm_read32(o + 4)) : -1; }   // the form that ends with the Burst
    else if (lr == 0x0001D418u || lr == 0x000E070Cu || lr == 0x000E0A0Cu) {   // these hold a battle unit
        const uint32_t o = (uint32_t)ctx->gpr[lr == 0x0001D418u ? 28 : 30];
        const int b = heap(o) ? (int)vm_read32(o + (lr == 0x0001D418u ? 0x18u : 0x28u)) : -1;
        if (b < 0 || b > 5 || !g_f[b].on) return;
        // a CPU's moves for its own Burst / a card's "an opponent is bursting" / the stronger body while bursting
        const bool yes = lr == 0x000E070Cu ? b != own : b == own;
        ctx->gpr[4] = (uint64_t)(int64_t)(yes ? g_f[own].team : -1);
        return;
    }
    if (g_bfx_logs < 40) {
        g_bfx_logs++;
        FLOG("burst check from %06X: side %d, unit %d (r28 %08X r29 %08X r30 %08X r31 %08X)\n", lr, (int)ctx->gpr[4], u,
             (uint32_t)ctx->gpr[28], (uint32_t)ctx->gpr[29], (uint32_t)ctx->gpr[30], (uint32_t)ctx->gpr[31]);
    }
    if (u < 0 || u > 5 || u == own || !g_f[u].on) return;
    if ((int)ctx->gpr[4] == g_f[own].team) ctx->gpr[4] = (uint64_t)(int64_t)-1;   // the owner's partner: not bursting
}
extern "C" void jsp_ffa_bfx_leave(ppu_context* ctx) { (void)ctx; }

// Last One Standing. func_00085AE4(health, v) sets a fighter's current health (+0x90, kept between 0 and +0x94). A fighter who is out
// is held at 0 when something tries to give health back from 0 (the respawn), so it stays down. Logged with the caller (research).
int g_hold_logs = 0;
extern "C" void jsp_ffa_hpset_enter(ppu_context* ctx)
{
    if (!g_stock || !live() || g_winner >= 0) return;
    // only while the fight's HUD runs: a Restart (the HUD stops for a moment) and the victory scene refill everyone as usual
    if (!g_last_hud || GetTickCount64() - g_last_hud > 300) return;
    const uint32_t o = (uint32_t)ctx->gpr[3];
    const int32_t v = (int32_t)ctx->gpr[4];
    if (v <= 0 || !heap(o) || vm_read32(o) != 0x00875198u || (int32_t)vm_read32(o + 0x90) > 0) return;
    std::lock_guard<std::recursive_mutex> lk(g_mu);
    int u = -1;
    for (int k = 0; k < 6; k++) if (g_hp_unit_obj[k] == o) u = k;
    if (u < 0 || !g_f[u].out) return;
    ctx->gpr[4] = 0;
    if (g_hold_logs < 20) { g_hold_logs++; FLOG("OUT fighter %s: health %d from %06X held at 0\n", name_of(u), v / 100, (uint32_t)ctx->lr); }
}
extern "C" void jsp_ffa_hpset_leave(ppu_context* ctx) { (void)ctx; }

