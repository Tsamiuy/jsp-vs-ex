/* Quick Select in Training (the maintainer 2026-11-29: "an option at the new Training settings menu ... would let the player
 * change the fighter and/or support that they are using, or what the CPU is using right here at the menu ... when they
 * are finished choosing the characters, they can then click a button that would change the characters right there ...
 * if we could add stage select to it, that would be nice too"; later: no way back through Character Select, the screen
 * after Stage Select and then the new fight). Training Mode only, never online. TRAIN_SWAP=0: the category is not shown.
 *
 * The picks are made in the Training menu (feat_training_menu.cpp, category "Quick Select"). "Apply Changes" takes the
 * game's own way out of the fight, the pause menu's Re-select character(s) row, and answers its Yes / No box by itself
 * (Yes sits above No, No is selected: Up, then Cross). Re-select ends the fight and the menu flow builds its scene list
 * (func_001531F4):
 *   7/2 8/2 9/2 10/2 15/2 6/2 14/2 1/2 2/1      (id/kind; kind 2 = only a way back, kind 1 = run on the way forward)
 * 14 is Character Select, which pushes 14/2 16/1 17/1 on Start (17 = Stage Select); Stage Select's confirm pushes 18/1
 * (the VS loader, func_002F00EC) and 19/1 (the VS screen, func_002EEBF0); at its end the VS screen starts the fight.
 * tswap_seq (called at every run of a scene list, func_0044522C) rewrites that list once, right after the Yes, to end
 *   ... 6/2 14/2 17/2 18/1 19/1
 * so the game goes from the fight straight to the VS loader and the VS screen, and loads the new fight from there.
 * The picks are written where those screens read them: the game's setup object *(0x0095430C) (func_0018A44C;
 * func_0018AACC(it, slot) = it + 0xC + 0x108 * k + 0x2C * slot, k = *(*(0x008D3888 - 0x3CB4)) + 0xC: +4 state (0 picked,
 * 1 Random), +8 character), its copy at 0x009540E4 + 0x2C * slot (+8 state, +0xC character; slot 0 Player 1, 2 the CPU,
 * 4 Player 1's Support, 5 the CPU's), and Stage Select's record *(0x00957988) + 4 + 0x20 * k: +0xC the stage list value.
 * Character Select turns a Random Support into a character before the fight; here it is drawn once.
 * If the list is not the one above (another game flow), nothing is rewritten and Character Select comes up as always.
 * Every address is the US disc's (US 1.00), read from the game's code unless marked ASSUMPTION.
 * The new fight starts as every Training fight does (feat_training_opts.cpp: no intros). TRAIN_SWAP_LOG=0: no log lines. */
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#endif
#include "ppu_recomp.h"
#include "jsp_unit_names.h"

extern "C" int jsp_tr_active(void);
extern "C" int jsp_tr_session(void);                 // an online session or a re-run tick: nothing of this file runs
extern "C" int jsp_tr_pause_info(int* depth, int* row);
extern "C" int jsp_on_charsel(void);
extern "C" __attribute__((weak)) void train_opt_fight_over(void);   // feat_training_opts.cpp
extern "C" __attribute__((weak)) int train_opt_p1_moved(void);
extern "C" __attribute__((weak)) int train_opt_battle_up(void);   // 1: a Training battle is loaded and up
extern "C" __attribute__((weak)) void train_menu_quiet_yes(void);   // feat_training_menu.cpp: its windows fade with the game after the Yes

namespace {
int envi(const char* k, int d) { const char* e = std::getenv(k); return e && *e ? std::atoi(e) : d; }
bool logon() { static const bool v = envi("TRAIN_SWAP_LOG", 1) == 1; return v; }
uint32_t setup(int slot, uint32_t off) { return 0x009540E4u + 0x2Cu * (uint32_t)slot + off; }

/* the lists: fighters 0..41 without the unfinished 19 / 20 / 21; Supports 200..213 without 208 (not on the grid); the names are
 * jsp_unit_names.h's */
/* Stage Select's list values. ASSUMPTION: the order is the one seen on the US disc's Stage Select (value 0 = the first stage), not
 * read from the game's code */
const char* const kStage[12] = { "Planet Namek", "Hidden Leaf Village", "Alabasta", "Vegetable Sky", "Penguin Village",
    "Kameari Police Station", "Temple of Athena", "Soul Society", "Inferno Crags", "Dark Tournament Stadium",
    "Tenraikyousintojo", "Yoshiwara Paradise" };
bool fighter_ok(int id) { return id >= 0 && id < 42 && id != 19 && id != 20 && id != 21; }
bool support_only_ok(int id) { return id >= 200 && id <= 213 && id != 208; }
/* every fighter can also be picked as a Support: Random, the Supports 200..213, then the fighters */
bool support_ok(int id) { return id == -1 || support_only_ok(id) || fighter_ok(id); }

/* The rows' fields and the setup slot of each (battle_setup: 0 Player 1, 1 its partner, 2 the opponent, 3 its partner, 4 / 5 the
 * teams' Supports). A slot takes part when its state is not 2; the opponent is Player 2 when slot 2's driver word is 1. */
enum { F_P1, F_P1P, F_P1S, F_OP, F_OPP, F_OPS, F_STAGE, F_N };
const int kSlot[6] = { 0, 1, 4, 2, 3, 5 };
bool sup_field(int f) { return f == F_P1S || f == F_OPS; }
int g_pick[F_N] = { 28, 0, -1, 39, 4, -1, 11 };   /* a fighter, or for a Support -1 = Random; the stage */
unsigned g_mask = 0x2D;                /* bit f: field f's slot takes part (1 Player Training: no partners) */
bool g_p2 = false;                     /* the opponent is Player 2 */
int g_gen = 0;                         /* counts the changes of g_mask / g_p2 (the Training menu builds its rows again) */
bool g_synced = false;
/* 0 idle; 1 the Yes / No box; 2 the fight is being left (the list is rewritten there); 4 the VS screen and the loading;
 * 5 the new fight's scenes are up */
int g_state = 0; unsigned long long g_t = 0, g_t0 = 0, g_press_until = 0, g_next_press = 0; uint16_t g_press = 0;
int g_step = 0;
bool g_low = false;                    /* state 4: the scene word has been below the fight's (0xB) since the old fight */
unsigned long long g_handed = 0;       /* state 5: since when */
uint32_t scene() { return vm_read32(0x0094DEC4u); }
/* the battle is up: feat_training_opts.cpp knows it also for a fight with the same character twice (the scene word stays lower there) */
bool up() { return train_opt_battle_up ? train_opt_battle_up() != 0 : scene() >= 0xBu; }
bool g_armed = false;                  /* the Yes was given: the next menu list the game builds is rewritten (tswap_seq) */
bool g_done = false;                   /* it was rewritten: the game goes from the fight straight to the VS screen */
int g_rand_sup[2] = { -1, -1 };
/* TRAIN_SWAP_SAME (default 1; the maintainer 2026-12-12: "make all fighters and supports able to choose the same fighters"): the same
 * character may stand in several places, which Character Select does not allow (its duplicate check func_00185318). The game
 * loads such a fight (the two share one character pack). 0: a character already in the fight is skipped in the lists. */
bool same_ok() { static const bool v = envi("TRAIN_SWAP_SAME", 1) != 0; return v; }
bool clash(int f, int v)
{
    if (same_ok() || v < 0) return false;
    for (int o = 0; o < 6; o++) if (o != f && (g_mask >> o & 1u) && g_pick[o] == v) return true;
    return false;
}
int support_drawn(int f)
{
    const int k = f == F_P1S ? 0 : 1;
    if (g_pick[f] >= 0) return g_pick[f];
    if (g_rand_sup[k] < 0) { int v; do { v = 200 + (int)((GetTickCount64() * 7u + (unsigned)k * 5u + (unsigned)std::rand()) % 14u); } while (!support_only_ok(v) || clash(f, v) || (k == 1 && v == g_rand_sup[0])); g_rand_sup[k] = v; }
    return g_rand_sup[k];
}
bool ok_ptr(uint32_t p) { return p >= 0x10000u && p < 0x30000000u; }
uint32_t mode_k()
{
    const uint32_t pp = vm_read32(0x008D3888u - 0x3CB4u), fo = ok_ptr(pp) ? vm_read32(pp) : 0u;
    return ok_ptr(fo) ? vm_read32(fo + 0xC) : 0u;
}
/* the game's setup object's record of a slot (0: none) */
uint32_t rec(int slot)
{
    const uint32_t k = mode_k(), sp = vm_read32(0x0095430Cu);
    return k <= 3u && ok_ptr(sp) ? sp + 0xCu + 0x108u * k + 0x2Cu * (uint32_t)slot : 0u;
}
void dump(const char* why)
{
    if (!logon()) return;
    std::printf("[tswap] %s: k %u, scene %X; slot: table state/char/team/driver | setup object state/char/team/driver\n", why, mode_k(), scene());
    for (int s = 0; s < 6; s++) {
        const uint32_t r = rec(s);
        std::printf("[tswap]   slot %d: %d/%d/%d/%d | %d/%d/%d/%d\n", s, (int)vm_read32(setup(s, 0x08)), (int)vm_read32(setup(s, 0x0C)), (int)vm_read32(setup(s, 0x10)), (int)vm_read32(setup(s, 0x14)),
                    r ? (int)vm_read32(r + 4) : -9, r ? (int)vm_read32(r + 8) : -9, r ? (int)vm_read32(r + 0xC) : -9, r ? (int)vm_read32(r + 0x10) : -9);
    }
    std::fflush(stdout);
}
void write_picks()
{
    const uint32_t k = mode_k();
    if (k > 3u) return;
    for (int f = 0; f < 6; f++) {
        if (!(g_mask >> f & 1u)) continue;
        const int slot = kSlot[f], val = sup_field(f) ? support_drawn(f) : g_pick[f];
        vm_write32(setup(slot, 0x08), 0); vm_write32(setup(slot, 0x0C), (uint32_t)val);
        if (const uint32_t r = rec(slot)) { vm_write32(r + 4, 0); vm_write32(r + 8, (uint32_t)val); }
    }
    const uint32_t stp = vm_read32(0x00957988u);
    if (ok_ptr(stp) && g_pick[F_STAGE] >= 0 && g_pick[F_STAGE] < 12) vm_write32(stp + 4u + 0x20u * k + 0xCu, (uint32_t)g_pick[F_STAGE]);
}

int step_list(int f, int v, int dir)
{
    for (int k = 0; k < 64; k++) {
        if (f == F_STAGE) return (v + (dir < 0 ? 11 : 1)) % 12;
        if (!sup_field(f)) { v = (v + (dir < 0 ? 41 : 1)) % 42; if (fighter_ok(v) && !clash(f, v)) return v; }
        else {   /* one ring: Random, 200 .. 213, then the fighters 0 .. 41 (index 0, 1..14, 15..56) */
            int i = v < 0 ? 0 : v >= 200 ? v - 199 : 15 + v; i = (i + (dir < 0 ? 56 : 1)) % 57;
            v = i == 0 ? -1 : i <= 14 ? 199 + i : i - 15;
            if (support_ok(v) && !clash(f, v)) return v; }
    }
    return v;
}
/* TRAIN_SWAP_DIAG=1 (test): while the new fight loads, every 5 s the loader's state is logged: the character manager's
 * resource steps and its six entries, and the load places. For finding why a loading with the same character in two
 * places never ends. Reads only. ASSUMPTION: the layout is the US disc's, read in the port's own runs. */
int g_diag = 0;
void diag(unsigned long long since)
{
    static const bool on = envi("TRAIN_SWAP_DIAG", 0) != 0;
    if (!on || g_diag >= 8 || since < 5000ull * (unsigned)(g_diag + 1)) return;
    g_diag++;
    const uint32_t T = 0x008D3888u;
    const uint32_t mp = vm_read32(T - 0x3F9Cu), M = ok_ptr(mp) ? vm_read32(mp) : 0u;
    uint32_t B = ok_ptr(M) ? vm_read32(M + 4) : 0u;
    if (!B && ok_ptr(M)) { const uint32_t m0 = vm_read32(M); B = ok_ptr(m0) ? vm_read32(m0 + 0x54) : 0u; }
    const uint32_t CM = ok_ptr(B) ? vm_read32(B + 0x1C) : 0u, res = ok_ptr(CM) ? vm_read32(CM + 0x2C) : 0u;
    std::printf("[tswapd] %d at %llu ms: scene %X, B %08X CM %08X res %08X", g_diag, since, scene(), B, CM, res);
    if (ok_ptr(res)) std::printf(" done %u state %u walk %u", vm_read32(res + 0x64C), vm_read32(res + 0x650), vm_read32(res + 0x654));
    std::printf("\n");
    if (ok_ptr(res)) for (int n = 0; n < 6; n++) { const uint32_t e = res + 0x3F0 + 0x30 * (uint32_t)n;
        std::printf("[tswapd]  entry %d:", n); for (int k = 0; k < 12; k++) std::printf(" %08X", vm_read32(e + 4 * k)); std::printf("\n"); }
    const uint32_t lp = vm_read32(T + 0x54CCu), L = ok_ptr(lp) ? vm_read32(lp) : 0u, PM = ok_ptr(L) ? vm_read32(L + 0x48) : 0u;
    if (ok_ptr(PM)) for (int q = 0; q < 6; q++) { const uint32_t r = PM + 0x1C + 0x24 * (uint32_t)q;
        std::printf("[tswapd]  place %d:", q); for (int k = 0; k < 9; k++) std::printf(" %08X", vm_read32(r + 4 * k)); std::printf("\n"); }
    /* the loading list's scene 5 (update func_000F0248) waits for *(L + 0x94) + 0x18 (func_0042D11C) */
    const uint32_t O = ok_ptr(L) ? vm_read32(L + 0x94) : 0u;
    if (ok_ptr(O)) { const uint32_t vt = vm_read32(O);
        std::printf("[tswapd]  task %08X:", O); for (int k = 0; k < 24; k++) std::printf(" %08X", vm_read32(O + 4 * k));
        static const uint32_t offs[4] = { 0x10u, 0x1Cu, 0x24u, 0x34u };
        if (ok_ptr(vt)) for (uint32_t o : offs) { const uint32_t d = vm_read32(vt + o); std::printf(" vt+%X %08X", o, ok_ptr(d) ? vm_read32(d) : 0u); }
        std::printf("\n"); }
    const uint32_t pw = vm_read32(T - 0x7A90u), W = ok_ptr(pw) ? vm_read32(pw) : 0u;
    if (ok_ptr(W)) for (int u = 0; u < 6; u++) { std::printf("[tswapd]  unit %d:", u); for (int k = 0; k < 10; k++) std::printf(" %08X", vm_read32(W + 0x60 + 0x94 * (uint32_t)u + 4 * k)); std::printf("\n"); }
    std::fflush(stdout);
}
void say(const char* what) { if (logon()) { std::printf("[tswap] %s (%llu ms)\n", what, g_t0 ? (unsigned long long)(GetTickCount64() - g_t0) : 0ull); std::fflush(stdout); } }
void finish(const char* why)
{
    say(why);
    g_state = 0; g_t0 = 0; g_press_until = 0; g_press = 0; g_low = false; g_handed = 0; g_armed = false; g_done = false;
}
}   // namespace

extern "C" int tswap_on(void) { static const bool v = envi("TRAIN_SWAP", 1) != 0; return v ? 1 : 0; }
/* the current fight's picks, taken when the category is shown the first time in a Training fight (and again after a way through
 * Character Select): which slots take part, who drives the opponent, the characters and the stage */
extern "C" void tswap_sync(void)
{
    if (g_synced || jsp_tr_session() || !jsp_tr_active() || !up()) return;
    unsigned mask = 0;
    for (int f = 0; f < 6; f++) {
        const int slot = kSlot[f];
        const int st = (int)vm_read32(setup(slot, 0x08)), ch = (int)vm_read32(setup(slot, 0x0C));
        if (st == 2 || st < 0 || st > 2) continue;
        mask |= 1u << f;
        if (sup_field(f)) g_pick[f] = st == 0 && support_ok(ch) ? ch : -1;
        else if (fighter_ok(ch)) g_pick[f] = ch;
    }
    if (!(mask & 1u)) mask |= 1u;   /* Player 1 always */
    for (int f = 0; f < 6; f++) if ((mask >> f & 1u) && sup_field(f) && g_pick[f] >= 0)   /* a Support that is also in the fight: Random */
        for (int o = 0; o < 6; o++) if (o != f && (mask >> o & 1u) && g_pick[o] == g_pick[f] && !same_ok()) { g_pick[f] = -1; break; }
    { const bool p2 = vm_read32(setup(2, 0x14)) == 1u;
      if (mask != g_mask || p2 != g_p2) { g_mask = mask; g_p2 = p2; g_gen++; } }
    { const uint32_t k = mode_k(), stp = vm_read32(0x00957988u), st = ok_ptr(stp) && k <= 3u ? vm_read32(stp + 4u + 0x20u * k + 0xCu) : 0xFFu;
      if (st < 12u) g_pick[F_STAGE] = (int)st; }   /* the stage of this fight */
    g_synced = true;
    if (logon()) { std::printf("[tswap] picks from the fight: Player 1 %d partner %d support %d, %s %d partner %d support %d, stage %d (taking part %02X)\n", g_pick[F_P1], g_pick[F_P1P], g_pick[F_P1S],
                               g_p2 ? "Player 2" : "CPU", g_pick[F_OP], g_pick[F_OPP], g_pick[F_OPS], g_pick[F_STAGE], g_mask); std::fflush(stdout); }
    dump("at the first look");
}
/* bits 0..5: the fields whose slot takes part (0 Player 1, 1 its partner, 2 its Support, 3 the opponent, 4 its partner, 5 its
 * Support); bit 8: the opponent is Player 2; bits 16..: a count of the changes (the menu builds its rows again when it moves) */
extern "C" int tswap_rows(void) { return (int)(g_mask & 0x3Fu) | (g_p2 ? 0x100 : 0) | (g_gen << 16); }
/* f: 0 Player 1, 1 its partner, 2 its Support, 3 the opponent, 4 its partner, 5 its Support, 6 the stage; dir 0 reads, -1 / +1 moves */
extern "C" int tswap_value(int f, int dir)
{
    if (f < 0 || f >= F_N) return 0;
    if (dir) g_pick[f] = step_list(f, g_pick[f], dir);
    return g_pick[f];
}
extern "C" const char* tswap_text(int f)
{
    if (f >= 0 && f < 6) {
        const int id = g_pick[f];
        if (sup_field(f) && id < 0) return "Random";
        const char* n = id >= 200 ? jnames::support_name(id) : jnames::fighter_name(id);
        return n ? n : "?";
    }
    if (f == F_STAGE) return kStage[g_pick[F_STAGE] % 12];
    return "";
}
extern "C" int tswap_busy(void) { return g_state != 0 ? 1 : 0; }
/* "Apply Changes": the Training menu has asked the game for its Re-select character(s) row; this file does the rest */
extern "C" void tswap_start(void)
{
    if (jsp_tr_session() || !jsp_tr_active()) return;
    g_state = 1; g_t0 = g_t = GetTickCount64(); g_step = 0; g_next_press = g_t + 350; g_low = false; g_handed = 0; g_armed = false; g_done = false;
    if (const char* e = std::getenv("TRAIN_SWAP_FORCE")) {   /* test only: "p1 partner support opponent partner support stage" (x = as it is) */
        int f = 0; const char* p = e;
        while (*p && f < F_N) { while (*p == ' ') p++; if (!*p) break; if (*p != 'x') g_pick[f] = std::atoi(p); while (*p && *p != ' ') p++; f++; }
    }
    dump("at Apply");
    say("apply: Re-select character(s) asked, the Yes / No box next");
}
/* jsp_game.cpp game_pad_filter, after the Training menu's own pad read: 1 = the pad read is ours (the player's presses
 * are held from the Yes until the fight is left) */
extern "C" int tswap_pad(uint32_t port, uint16_t* b, uint16_t* lx, uint16_t* ly)
{
    if (!g_state) {   /* a way through Character Select: the picks are taken from the next fight again */
        if (port == 0 && g_synced && !jsp_tr_session() && jsp_on_charsel()) g_synced = false;
        return 0;
    }
    if (jsp_tr_session() || !jsp_tr_active()) { if (port == 0) finish("Training is over, or an online session"); return 0; }
    const unsigned long long now = GetTickCount64();
    if (g_state == 5) {   /* the new fight's start is feat_training_opts.cpp's (no intros); the pads are the game's again */
        if (port != 0) return 0;
        /* the picks stay as they were made (a Random Support stays Random) */
        if (train_opt_p1_moved && train_opt_p1_moved()) finish("the new fight is up: Player 1 can move");
        else if (now - g_handed > 20000) finish("the new fight: Player 1 did not move in 20 s");
        return 0;
    }
    if (g_state == 4) {   /* the VS screen and the loading are the game's own screens: nothing is pressed, the pads stay free
                           * (the tips screen's PRESS is answered as on every Training start) */
        if (port != 0) return 0;
        if (g_done && !up()) write_picks();   /* written once at the list, the fight came back with the old picks: something puts the setup back */
        if (!up()) g_low = true;
        else if (g_low) { g_handed = now; g_state = 5; say("the new fight's scenes are up"); dump("in the new fight"); }
        diag(now - g_t);
        if (now - g_t0 > 90000) finish("given up after 90 s");
        return 0;
    }
    int depth = 0, row = 0;
    const bool pause = jsp_tr_pause_info(&depth, &row) != 0;
    if (g_state == 1 && now >= g_press_until && !(pause && depth >= 1)) {   /* until the box is up the Training menu is still pressing the game's row */
        if (port == 0 && now - g_t > 6000) finish("no Yes / No box came");
        return 0;
    }
    /* the box answers only the pad that opened the pause: the presses go out on Player 2's pad too */
    /* FIX (a test run): the Cross sets state 2 in Player 1's read, so with "state 1 only" it never
     * went out on Player 2's pad and the box of a pause that Player 2 opened stayed up */
    if (port != 0) { *b = (port == 1 && now < g_press_until) ? g_press : (uint16_t)0; *lx = 128; *ly = 128; return 1; }
    *lx = 128; *ly = 128;
    if (now - g_t0 > 45000) { finish("given up after 45 s"); *b = 0; return 1; }
    if (now < g_press_until) { *b = g_press; return 1; }
    *b = 0;
    auto press = [&](uint16_t btn, unsigned ms, unsigned gap) { g_press = btn; g_press_until = now + ms; g_next_press = now + ms + gap; *b = btn; };
    switch (g_state) {
    case 1:   /* the Yes / No box: Up (to Yes), Cross */
        if (pause && depth >= 1 && now >= g_next_press) {
            if (g_step == 0) { press(0x0010, 80, 250); g_step = 1; say("Yes / No box: Up"); }
            else { press(0x4000, 80, 400); g_step = 0; g_state = 2; g_t = now; say("Yes / No box: Cross (Yes)");
                   if (train_menu_quiet_yes) train_menu_quiet_yes();
                   g_armed = true; g_done = false; g_rand_sup[0] = g_rand_sup[1] = -1; }
        }
        break;
    case 2:   /* the fight is being left: the list is rewritten in tswap_seq */
        if (g_done) {
            write_picks();
            if (!up()) {   /* (not at the Yes: that file's part closes the overlay layer, and the menu's windows are still fading on it) */
                if (train_opt_fight_over) train_opt_fight_over();
                g_state = 4; g_t = now; g_step = 0; g_diag = 0; say("the fight is left, the VS screen and the loading next"); return 0; }
        }
        else if (jsp_on_charsel()) { g_synced = false; finish("the menu list was not the expected one: Character Select as always"); return 0; }
        if (now - g_t > 15000) { finish("the fight was not left in 15 s"); return 0; }
        break;
    }
    return 1;
}
/* at every run of a scene list (func_0044522C, the lift's hook jsp_six_seq_enter in feat_3v3.cpp): r3 = the mode object,
 * +0x128 the list's length, +0x12C the index, +0x28 + 8 * i the id, +0x2C + 8 * i the kind */
extern "C" void tswap_seq(uint32_t m)
{
    if (!g_armed || jsp_tr_session() || m < 0x00800000u || m >= 0x20000000u) return;
    const uint32_t cnt = vm_read32(m + 0x128), idx = vm_read32(m + 0x12C);
    if (cnt != 9u || idx != 0u) return;
    auto id = [&](uint32_t i) { return (int32_t)vm_read32(m + 0x28 + 8 * i); };
    auto kind = [&](uint32_t i) { return (int32_t)vm_read32(m + 0x2C + 8 * i); };
    if (id(6) != 14 || id(7) != 1 || id(8) != 2 || kind(8) != 1) return;
    g_armed = false;
    uint32_t n = 6;
    const int32_t tail[][2] = { { 14, 2 }, { 17, 2 }, { 18, 1 }, { 19, 1 } };
    for (uint32_t i = 0; i < 4u; i++, n++) { vm_write32(m + 0x28 + 8 * n, (uint32_t)tail[i][0]); vm_write32(m + 0x2C + 8 * n, (uint32_t)tail[i][1]); }
    vm_write32(m + 0x128, n);
    write_picks();
    g_done = true;
    dump("at the list");
    if (logon()) { std::printf("[tswap] menu list %08X rewritten:", m);
        for (uint32_t i = 0; i < n; i++) std::printf(" %d/%d", id(i), kind(i));
        std::printf("\n"); std::fflush(stdout); }
}
