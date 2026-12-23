/* Arcade for 2 players: both on the same team, in split screen. On by default (ARC_COOP=0 off). Does nothing in a
 * rollback run (jsp_session_on).
 *
 * Choosing Arcade on the Battle Modes page opens the game's own 1 Player / 2 Players list, the one Free Battle uses,
 * with the title "Arcade" (ARC_COOP_LIST=0, or the one-page menu: the port's two-button window "1 Player" /
 * "2 Players" instead). With 2 Players the game opens its 2 Players Character Select: a grid for each player, and the
 * partner's box of Player 1's team is Player 2's (ARC_COOP_CS2P=0: the 1 Player screen, where Player 2's pad counts
 * while Player 1's cursor is on the partner's box; ARC_COOP_P2PICK=0 there: Player 1 picks both). Player 2 then plays
 * that fighter in every fight of the Arcade run; back on the main menu the answer is forgotten.
 * The 2 Players Character Select comes with the game's list only: with the window or ARC_COOP_ANSWER it is the 1 Player
 * screen unless ARC_COOP_CS2P=2 is set. The list's "Arcade" title needs the English, Spanish or French pictures of the
 * US disc (feat_menu_pages.cpp); the list is used only when the lift carries the hooks file (jsp_mp_enabled).
 * ARC_COOP_ANSWER=1|2 (scripted runs): no list and no window, that answer is taken.
 * Test switches that also work in a normal build: ARC_COOP_PADSLOT=<n> (the pad slot written to the partner's unit,
 * default 1), ARC_COOP_W18=1 (the world's 2-player word in every scene).
 *
 * How the fights get Player 2: the setup table's slot (+0x14 "who drives") does NOT reach Arcade's fights. In the battle
 * world (*(TOC - 0x7A90)) the partner, unit 2 (+0x60 + 2 * 0x94), gets +0x20 = 1 (player; 3 CPU) and +0x1C = 1 (pad slot =
 * Player 2's port, as Player 2's unit in Impossible 2 Players): written while Arcade's battle list is up (the units are
 * filled there, unit state 0x11) and kept. The world word +0x18 = 1 (the 2-player word: 1 in Impossible 2 Players, 0 in
 * Arcade) is written from the moment the partner's unit is filled for the next fight (state 0x11, on the battle list) to
 * the end of the fight's scenes (scene word 0xB and up), and set back to what the game had when they are left, so what
 * comes after a fight sees the game's own value. Result: split screen, both on Red Team, Player 2's partner idle without
 * Player 2's input.
 * ASSUMPTION: these unit and world words were found by comparing a Free Battle / Impossible 2 Players fight with
 * Arcade's on the US disc, not read from the game's code.
 * Only with JSP_EXPERIMENTS: ARC_COOP_DUMP=1 (units and world head every 12 s), ARC_COOP_CSLOG=1 (Character Select's
 * cursors and states), ARC_COOP_ASKLOG=1 (what a Cross on the main menu sees), ARC_TEST_DMG=<n> (see below). */
#ifndef JSP_EXPERIMENTS
#define JSP_EXPERIMENTS 0
#endif
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#endif
#include "ppu_recomp.h"
#include "jsp_region.h"
// US only for now (jsp_region.h): Arcade for 2 Players sits on hooks, guest addresses and lifted functions of the US 1.00 code, so an EU build
// compiles none of this file. Its callers (jsp_game.cpp, the other feat_*.cpp) reach it through weak symbols, which an EU build
// leaves null: the feature is simply absent; its lift hooks are in the US lift only (firstrun.py, lift_game_hooks.json).
#if JSP_US_CODE

extern "C" int jsp_ac_main_menu_open(void);   // jsp_game.cpp
extern "C" int jsp_ac_on_charsel(void);       // jsp_game.cpp: Character Select is up
extern "C" int jsp_ac_on_stagesel(void);      // jsp_game.cpp: Stage Select is up
extern "C" int jsp_ac_charsel_slot(void);     // jsp_game.cpp: Character Select's slot cursor, -1 when the screen is not up
extern "C" void jsp_set_two_players(int on);  // jsp_game.cpp: Player 2's pad counts (as after Free Battle > 2 Players)
extern "C" int jsp_ac_main_list_open(void);   // jsp_game.cpp: the main list is up (no submenu)
extern "C" __attribute__((weak)) uint32_t jsp_ac_charsel_obj(void); // jsp_game.cpp: the Character Select screen object, 0 when it is not up
extern "C" __attribute__((weak)) uint32_t jsp_cs_state_obj(void);   // Character Select's player state object (state word at +0x60 + 0x14 * player), 0 when unknown
extern "C" __attribute__((weak)) int jsp_mp_entry(void);   // the two-page menu: 16 (its kMpEntryArcList) = Arcade's row opened the 1 Player / 2 Players list
extern "C" __attribute__((weak)) int jsp_mp_enabled(void); // the two-page menu is on and its hooks are in the lift
extern "C" int jsp_ac_menu_page(void);        // jsp_game.cpp: 1 = the game's rows (Battle Modes page or the old menu)
extern "C" int jsp_session_on(void);          // jsp_game.cpp: a rollback run, an online session or a re-run tick: nothing here runs
extern "C" int cellOskDialog_overlay_active(void);
extern "C" int cellOskDialog_overlay_key(unsigned vk);
extern "C" int cellOskDialog_confirm_poll(void);
extern "C" int cellOskDialog_choice_open(const wchar_t* prompt, const wchar_t* left, const wchar_t* right);

namespace {
bool enabled() { static const bool on = [] { const char* e = std::getenv("ARC_COOP"); return !(e && e[0] == '0'); }(); return on; }
bool g_coop = false;   /* 2 Players chosen for this Arcade run */
bool g_said = false;   /* Player 2's pad was switched on for this answer */
bool list_entry() { return jsp_mp_entry && jsp_mp_entry() == 16; }
bool arcade_row() { return vm_read32(0x00956550u) == 2u || list_entry(); }   /* the main menu's row word is Arcade's, or Free Battle's while Arcade came through the list */
}

/* The game's own list instead of the port's window: the 1 Player / 2 Players choice that Free Battle uses, shown
 * before Arcade's Character Select. ARC_COOP_LIST=0: the window. The two-page menu sends Cross on Arcade's row to Free
 * Battle's row (feat_menu_pages.cpp mp_real_row, entry 16), so the game opens Free Battle's list with its two rows. When a row
 * is chosen the game calls its row action func_001DD5DC(menu, row 3, ...): the hook below makes it row 2, Arcade's
 * action, and keeps the answer (the list widget at menu +0x90, its cursor at +4, counted from the bottom: 0 = 2
 * Players, as two_player_watch in jsp_game.cpp reads it). The main menu's row word and cursor are set to Arcade's row
 * there too, so the rest of the run reads as an Arcade run started from its own row.
 * ASSUMPTION: r3 = the main menu object and r4 = the row are read from the US disc's code (the callers of
 * func_001DD5DC); the list widget's place and its cursor's meaning were found by runs on the US disc.
 * Not with ARC_COOP_ANSWER (scripted runs) and not without the two-page menu: there the window above stays. */
int arc_coop_list()
{
    static const bool on = [] { const char* e = std::getenv("ARC_COOP_LIST"); const char* a = std::getenv("ARC_COOP_ANSWER");
                                return !(e && e[0] == '0') && !(a && (a[0] == '1' || a[0] == '2')); }();
    return on && enabled() && !jsp_session_on() && jsp_mp_entry && jsp_mp_enabled && jsp_mp_enabled() ? 1 : 0;
}
extern "C" void arc_noop_leave(ppu_context*) {}
extern "C" void arc_rowact_enter(ppu_context* ctx)
{
    if (jsp_session_on()) return;   /* a rollback run or an online session: nothing here runs */
    if (!arc_coop_list() || !list_entry() || (uint32_t)ctx->gpr[4] != 3u) return;
    const uint32_t menu = (uint32_t)ctx->gpr[3];
    if (menu < 0x10000u || menu >= 0x30000000u || (menu & 3u) || vm_read32(menu) != 0x0087D600u) return;   /* not the main menu object */
    g_coop = vm_read32(menu + 0x90u + 4u) == 0u;
    g_said = false;                                                     /* a new answer: with 2 Players, Player 2's pad is switched on again */
    ctx->gpr[4] = 2;
    vm_write32(menu + 0x44u, 2u);                                       /* the main list's cursor */
    vm_write32(0x00956550u, 2u);                                        /* and the row word the other features read */
    std::printf("[arccoop] list: %s chosen, the row action is Arcade's (menu %08X)\n", g_coop ? "2 Players" : "1 Player", menu); std::fflush(stdout);
}

#if JSP_EXPERIMENTS
/* ARC_COOP_DUMP=1 (any mode): the four fighter units of the battle world, 0x94 bytes each, once a fight's units are
 * built (unit +0x14 == 8 fighting) and again 20 s later; to compare a Player 2 unit (Free Battle 2 Players) with
 * Arcade's CPU partner. World: *(TOC - 0x7A90), units at +0x60 + i * 0x94. */
static void unit_dump()
{
    static const bool on = std::getenv("ARC_COOP_DUMP") != nullptr; if (!on) return;
    static uint32_t last_world = 0; static unsigned long long t_first = 0; static int dumps = 0;
    const uint32_t w0 = vm_read32(0x008D3888u - 0x7A90u);
    const uint32_t world = (w0 >= 0x00010000u && w0 < 0x30000000u) ? vm_read32(w0) : 0u;
    { static unsigned long long tt = 0; static int nt = 0; const unsigned long long n2 = GetTickCount64();
      if (n2 - tt >= 3000 && nt < 120) { tt = n2; nt++; std::printf("[arcdump] tick w0 %08X world %08X u0 state %u scene %08X\n", w0, world,
          (world >= 0x10000000u && world < 0x20000000u) ? vm_read32(world + 0x60u + 0x14u) : 0xFFFFFFFFu, vm_read32(0x0094DEC4u)); std::fflush(stdout); } }
    if (world < 0x10000000u || world >= 0x20000000u) { last_world = 0; return; }
    /* every 12 s, at most 25 times (the scene word is not one number for every fight: 0x12 / 0x14 / 0x0E seen) */
    const unsigned long long now = GetTickCount64();
    (void)last_world;
    if (dumps >= 25 || (t_first && now - t_first < 12000)) return; t_first = now;
    dumps++;
    std::printf("[arcdump] world %08X scene %X head:", world, vm_read32(0x0094DEC4u));   /* the 0x60 bytes before the units (team lists at +0x34) */
    for (uint32_t o = 0; o < 0x60u; o += 4) std::printf(" %08X", vm_read32(world + o));
    std::printf("\n");
    for (uint32_t k = 0; k < 4; k++) {
        const uint32_t u = world + 0x60u + 0x94u * k;
        std::printf("[arcdump] world %08X unit %u:", world, k);
        for (uint32_t o = 0; o < 0x94u; o += 4) std::printf("%s%08X", (o % 0x20u) ? " " : (o ? " | " : " "), vm_read32(u + o));
        std::printf("\n");
    }
    std::fflush(stdout);
}
#endif

/* 2 Players: unit 2 (the partner) as Player 2's unit and the world's 2-player word (see the top). ARC_COOP_PADSLOT=<n>
 * (test, default 1). */
static void unit_takeover()
{
    static const uint32_t slot = [] { const char* e = std::getenv("ARC_COOP_PADSLOT"); return e ? (uint32_t)std::atoi(e) : 1u; }();   /* 1 = port 1: Player 2 (Impossible 2 Players: P2's unit +0x1C is 1) */
    /* any scene while Arcade runs (written in the fight scene only, the first write came at unit state 0x11, after the
     * fighters were made, and nothing changed); off on Character Select / Stage Select */
    if (jsp_ac_on_charsel() || jsp_ac_on_stagesel()) return;
    const uint32_t w0 = vm_read32(0x008D3888u - 0x7A90u);
    const uint32_t world = (w0 >= 0x00010000u && w0 < 0x30000000u) ? vm_read32(w0) : 0u;
    if (world < 0x10000000u || world >= 0x20000000u) return;
    const uint32_t u = world + 0x60u + 0x94u * 2u;
    if (vm_read32(u + 0x0C) != 0u) return;   /* not on Player 1's team */
    if (vm_read32(u + 0x08) != 2u) return;   /* not the partner (role 2) */
    {   /* the world's 2-player word: 1 only while a fight's scenes run, the game's own value again after (ARC_COOP_W18=1: in every scene) */
        static const bool always = [] { const char* e = std::getenv("ARC_COOP_W18"); return e && e[0] == '1'; }();
        static uint32_t w18_world = 0, w18_was = 0; static unsigned n18 = 0;
        /* from the moment the partner's unit is filled for the next fight (unit state 0x11, on Arcade's battle list) to
         * the end of the fight's scenes (scene word 0xB and up). Written only once the loading had begun (scene 0xB),
         * the loading never ended (seen in a scripted run): the game reads the word when it
         * sets the fight up. */
        const bool fight = always || vm_read32(0x0094DEC4u) >= 0xBu || vm_read32(u + 0x14) == 0x11u;
        if (fight && vm_read32(world + 0x18) != 1u) {
            w18_world = world; w18_was = vm_read32(world + 0x18);
            if (n18++ < 20) { std::printf("[arccoop] world +0x18 %u -> 1 (scene %X)\n", w18_was, vm_read32(0x0094DEC4u)); std::fflush(stdout); }
            vm_write32(world + 0x18, 1u);
        } else if (!fight && w18_world == world && vm_read32(world + 0x18) == 1u) {
            if (n18++ < 20) { std::printf("[arccoop] world +0x18 1 -> %u (the fight's scenes are left, scene %X)\n", w18_was, vm_read32(0x0094DEC4u)); std::fflush(stdout); }
            vm_write32(world + 0x18, w18_was); w18_world = 0;
        }
    }
    const uint32_t c20 = vm_read32(u + 0x20), c1c = vm_read32(u + 0x1C);
    if (c20 != 1u || c1c != slot) {
        vm_write32(u + 0x20, 1u); vm_write32(u + 0x1C, slot);
        static unsigned n = 0;
        if (n++ < 30) { std::printf("[arccoop] fight unit 2 (char %u, state %u, scene %X): +20 %u -> 1, +1C %u -> %u\n", vm_read32(u) >> 16, vm_read32(u + 0x14), vm_read32(0x0094DEC4u), c20, c1c, slot); std::fflush(stdout); }
    }
}

/* 2 Players on the game's own 2 Players Character Select, so that the game knows Player 2 there and lays the screen
 * out for two players. ARC_COOP_CS2P=0: off (the 1 Player screen), =1 the players word only (test,
 * only with JSP_EXPERIMENTS), =2 also Player 2 on the partner's box. Not set: 2 when the answer came from the game's list,
 * 0 with the port's window or ARC_COOP_ANSWER (there the answer comes later, and the 1 Player screen with Player 2's
 * pad on the partner's box is the tested way).
 * The game keeps a mode block G = *(0x00953604) (func_00155274): +0x14 the mode (0 Free Battle, 3 Arcade; written by
 * the main menu's row action func_001DD5DC), +0x0C the players word (1 = 2 Players: func_001852D8). Character Select's
 * start func_001890A0 picks its parts by them: modes 0, 2, 3 take the 1 Player parts (func_001904D4) or, with the
 * players word 1, the 2 Players parts (func_00190804). Arcade's row writes the players word 0, so Arcade always got the
 * 1 Player screen; with the word at 1 before the screen starts it is the 2 Players screen.
 * ASSUMPTION: read from the US disc's code; what the rest of Arcade does with the word at 1 is found by runs.
 * ASSUMPTION: the controller word of a slot record (+0x14: 0 Player 1, 1 Player 2, 2 CPU), the three record tables and
 * Player 2's first box were found by runs on the US disc, not read from the code. */
static int cs2p_mode()
{
    static const int set = [] { const char* e = std::getenv("ARC_COOP_CS2P"); const int v = e ? std::atoi(e) : -1; return (!JSP_EXPERIMENTS && v > 0) ? 2 : v; }();
    return set >= 0 ? set : (arc_coop_list() ? 2 : 0);
}
static void cs2p_tick()
{
    if (cs2p_mode() <= 0) return;
    const uint32_t g = vm_read32(0x00953604u);
    if (g < 0x10000u || g >= 0x30000000u || (g & 3u)) return;
    if (vm_read32(g + 0x14) != 3u) return;   /* not Arcade */
    static unsigned n = 0;
    if (vm_read32(g + 0x0C) != 1u) {
        if (n++ < 20) { std::printf("[arccoop] players word %u -> 1 (mode block %08X, scene %X, menu row word %u)\n", vm_read32(g + 0x0C), g, vm_read32(0x0094DEC4u), vm_read32(0x00956550u)); std::fflush(stdout); }
        vm_write32(g + 0x0C, 1u);
    }
    const uint32_t scr = jsp_ac_charsel_obj ? jsp_ac_charsel_obj() : 0u;
    if (!scr) return;
#if JSP_EXPERIMENTS
    {   /* the controller words of the four fighter slots, when they change (0 Player 1, 1 Player 2, 2 CPU) */
        static uint32_t last = 0xFFFFFFFFu; static unsigned nl = 0; uint32_t now = 0;
        for (uint32_t k = 0; k < 4; k++) now = (now << 8) | (vm_read32(0x009540E4u + 0x2Cu * k + 0x14) & 0xFFu);
        if (now != last && nl++ < 30) { last = now; std::printf("[arccoop] cs controllers %u %u %u %u (screen %08X)\n", now >> 24, (now >> 16) & 0xFF, (now >> 8) & 0xFF, now & 0xFF, scr); std::fflush(stdout); }
    }
    /* each player's slot cursor (screen +0x3C8 + 0x1C * player: +4 the cell table, +8 the cell; a cell is 5 bytes, the
     * last one its slot) and state word */
    const uint32_t st_obj = jsp_cs_state_obj ? jsp_cs_state_obj() : 0u;
    auto cell_slot = [&](uint32_t tab, uint32_t ci) -> int { return (tab >= 0x10000u && tab < 0x30000000u && ci < 64u) ? (int)(int8_t)vm_read8(tab + ci * 5u + 4u) : -1; };
    {   /* ARC_COOP_CSLOG=1 (test): both cursors and states when they change */
        static const bool lg = std::getenv("ARC_COOP_CSLOG") != nullptr; static uint32_t last[2][4]; static unsigned nc = 0;
        if (lg) for (uint32_t pl = 0; pl < 2; pl++) {
            const uint32_t cr = scr + 0x3C8u + 0x1Cu * pl, tab = vm_read32(cr + 4), ci = vm_read32(cr + 8);
            const uint32_t now[4] = { tab, ci, vm_read32(cr + 0xC), st_obj ? vm_read32(st_obj + 0x60u + 0x14u * pl) : 0xFFFFFFFFu };
            if (std::memcmp(now, last[pl], sizeof now) && nc < 300) { nc++; std::memcpy(last[pl], now, sizeof now);
                std::printf("[arccoop] cs player %u: table %08X cell %u (slot %d) prev %d state %d\n", pl + 1, tab, ci, cell_slot(tab, ci), (int)now[2], (int)now[3]); std::fflush(stdout); } }
    }
#endif
    if (cs2p_mode() < 2) return;
    /* Player 2 on the partner's box (slot 1) of Player 1's team; slot 2 (the first opponent, where Free Battle puts
     * Player 2) is the CPU's. The three record tables as feat Impossible 2 Players writes them (jsp_game.cpp). */
    const uint32_t bases[3] = { 0x009540E4u, scr + 0x38u, scr + 0x168u };
    for (uint32_t base : bases) {
        if (vm_read32(base + 0x2Cu + 0x14) != 1u) vm_write32(base + 0x2Cu + 0x14, 1u);
        if (vm_read32(base + 0x2Cu * 2u + 0x14) == 1u) vm_write32(base + 0x2Cu * 2u + 0x14, 2u);
    }
    /* Player 2's slot cursor needs nothing: the game starts it on that box (cell 1) and moves it as on its own 2
     * Players screen. */
}

/* The window, on Cross / Start with Arcade's row on the main list. Input of both pads is kept from the game while it is
 * up; the answer passes one fresh Cross on (as the team size window, feat 3v3). Backing out is not an answer. */
static bool ask_pad(uint32_t port, uint16_t* b, uint16_t* lx, uint16_t* ly)
{
    auto hold = [&] { *b = 0; *lx = 128; *ly = 128; };   /* nothing of this pad reaches the game: buttons and the left stick (it moves the menu too) */
    const uint16_t CROSS = 0x4000, CIRCLE = 0x2000, LEFT = 0x0080, RIGHT = 0x0020, START = 0x0008;
    static uint16_t prev_b[2] = { 0, 0 }, prev_dir = 0; static int state = 0, pulse = 0; static uint32_t owner = 0;
    if (port > 1) return false;
    const uint16_t cur = *b, pressed = (uint16_t)(cur & ~prev_b[port]); prev_b[port] = cur;
#if JSP_EXPERIMENTS
    { static const bool lg = std::getenv("ARC_COOP_ASKLOG") != nullptr; static unsigned na = 0;   /* test: what a Cross on the main menu sees */
      if (lg && port == 0 && (pressed & CROSS) && na++ < 12) { const char* a = std::getenv("ARC_COOP_ANSWER");
          std::printf("[arccoop] Cross: list open %d page %d row word %u state %d list %d answer '%s'\n", jsp_ac_main_list_open(), jsp_ac_menu_page(), vm_read32(0x00956550u), state, arc_coop_list(), a ? a : "(none)"); std::fflush(stdout); } }
#endif
    if (state == 1) {
        if (port == owner) {
            if (!cellOskDialog_overlay_active()) {
                const int r = cellOskDialog_confirm_poll();   /* 1 the left button, 0 the right, else backed out */
                if (r == 1 || r == 0) { g_coop = r == 0; state = 2; pulse = 0;
                    std::printf("[arccoop] Arcade: %s\n", g_coop ? "2 Players (Player 2 plays the partner)" : "1 Player"); std::fflush(stdout); }
                else if (!cellOskDialog_choice_open(L"Arcade", L"1 Player", L"2 Players")) {   /* backed out: asked again; a window that cannot be opened ends the asking */
                    state = 0; std::printf("[arccoop] the window could not be opened again: Arcade is left as it was\n"); std::fflush(stdout); hold(); return true; }
            } else {
                const uint16_t dir = (uint16_t)(((cur & LEFT) || *lx < 64) ? LEFT : ((cur & RIGHT) || *lx > 192) ? RIGHT : 0);   /* the stick answers the window too */
                if (dir && dir != prev_dir) cellOskDialog_overlay_key(dir == LEFT ? 0x25u : 0x27u);
                prev_dir = dir;
                if (pressed & CROSS) cellOskDialog_overlay_key(0x0Du);
            }
        }
        hold(); return true;
    }
    if (state == 2) {
        if (port != owner) { hold(); return true; }
        if (pulse == 0 && cur != 0) { hold(); return true; }   /* wait for the answer's button to be let go */
        pulse++; hold(); *b = (uint16_t)((pulse >= 2 && pulse <= 5) ? CROSS : 0);
        if (pulse > 6) state = 3;
        return true;
    }
    if (state == 3) { if (!jsp_ac_main_list_open()) state = 0; else if (cur == 0 && port == owner) state = 0; }   /* the game took it */
    if (!jsp_ac_main_list_open() || jsp_ac_menu_page() != 1 || vm_read32(0x00956550u) != 2u) return false;
    if (arc_coop_list()) return false;   /* the game's own list asks */
    if (state != 0 || !(pressed & (CROSS | START)) || (pressed & CIRCLE)) return false;
    /* Only Player 1's pad opens the window: the main menu is Player 1's, and the answer is passed on as a Cross on the
     * asking pad, which the game does not read from Player 2's on this screen (Arcade never started). */
    if (port != 0) return false;
    static const int answer = [] { const char* e = std::getenv("ARC_COOP_ANSWER"); return e ? std::atoi(e) : 0; }();
    if (answer == 1 || answer == 2) { g_coop = answer == 2;   /* scripted: the Cross goes on to the game */
        std::printf("[arccoop] Arcade: %s (ARC_COOP_ANSWER)\n", g_coop ? "2 Players (Player 2 plays the partner)" : "1 Player"); std::fflush(stdout); return false; }
    if (!cellOskDialog_choice_open(L"Arcade", L"1 Player", L"2 Players")) return false;
    state = 1; owner = port; prev_dir = 0;
    std::printf("[arccoop] window: 1 Player / 2 Players\n"); std::fflush(stdout);
    hold(); return true;
}

#if JSP_EXPERIMENTS
/* ARC_TEST_DMG=<n> (test only, any mode, experiments builds only): a scripted run wins its battles quickly, to reach the screens after them.
 *   - every hit on a fighter of the other team (battle world unit +0x0C not 0) does n times its damage;
 *   - a hit on Player 1's team lands on a fighter of the other team instead, n times as strong (the scripted players
 *     hardly ever reach the CPUs, but the CPUs come and hit them: a scripted run was lost that way).
 * The damage call is func_00085B84(health object, damage, recoverable); a health object's character is its record's
 * +0xE8, looked up among the world's units for its team. Health objects are noted at
 * func_00085CEC, which the game calls on each of them all the time. */
static int arc_team_of(uint32_t obj)
{
    if (obj < 0x10000u || obj >= 0xF0000000u || (obj & 3u) || vm_read32(obj) != 0x00875198u) return -1;
    const uint32_t rec = vm_read32(obj + 0x08);
    if (rec < 0x10000u || rec >= 0xF0000000u || (rec & 3u)) return -1;
    const uint32_t chr = vm_read32(rec + 0xE8);
    const uint32_t w0 = vm_read32(0x008D3888u - 0x7A90u);
    const uint32_t world = (w0 >= 0x00010000u && w0 < 0x30000000u) ? vm_read32(w0) : 0u;
    if (world < 0x10000000u || world >= 0x20000000u) return -1;
    for (uint32_t k = 0; k < 4; k++) {
        const uint32_t u = world + 0x60u + 0x94u * k;
        if ((vm_read32(u) >> 16) == chr) return (int)vm_read32(u + 0x0C);
    }
    return -1;
}

/* jsp_game.cpp's indirect-call filter: only calls to these targets reach the hook below, unless a mode or a test switch
 * asks for every call. A new "target == ..." in this file needs its address in this list. */
extern "C" __attribute__((weak)) void jsp_icall_watch(uint32_t target);
namespace { const uint32_t k_icall_watch[] = { 0x00085B84u, 0x00085CECu };
            const struct IcallReg { IcallReg() { if (jsp_icall_watch) for (uint32_t t : k_icall_watch) jsp_icall_watch(t); } } k_icall_reg; }
void arc_coop_icall(uint32_t target, uint64_t* gpr)
{
    static const int mult = [] { const char* e = std::getenv("ARC_TEST_DMG"); return e ? std::atoi(e) : 0; }();
    if (jsp_session_on()) return;
    if (mult <= 1 || (target != 0x00085B84u && target != 0x00085CECu)) return;
    static uint32_t seen[8]; static int ns = 0;
    const uint32_t obj = (uint32_t)gpr[3];
    if (obj < 0x10000u || obj >= 0xF0000000u || (obj & 3u) || vm_read32(obj) != 0x00875198u) return;
    if (target == 0x00085CECu) {
        for (int i = 0; i < ns; i++) if (seen[i] == obj) return;
        seen[ns < 8 ? ns++ : (ns = 1, 0)] = obj;   /* a full list starts over (a new fight's objects) */
        return;
    }
    if ((int32_t)gpr[4] <= 0) return;
    int team = arc_team_of(obj);
    uint32_t to = obj;
    if (team == 0) {   /* onto a fighter of the other team that still has health (+0x90) */
        for (int i = 0; i < ns && to == obj; i++) if (arc_team_of(seen[i]) > 0 && (int32_t)vm_read32(seen[i] + 0x90) > 0) to = seen[i];
        if (to == obj) return;
    } else if (team < 0) return;
    const int64_t d = (int64_t)(int32_t)gpr[4] * mult;
    static unsigned n = 0;
    if (n++ < 16) { std::printf("[arccoop] ARC_TEST_DMG: hit on %08X (team %d)%s: %d -> %lld\n", obj, team, to != obj ? " moved to the other team" : "", (int32_t)gpr[4] / 100, (long long)(d / 100)); std::fflush(stdout); }
    gpr[3] = to;
    gpr[4] = (uint64_t)(d > 0x7FFFFFFF ? 0x7FFFFFFF : d);
}
#endif

void arc_coop_pad(uint32_t port, uint16_t* b, uint16_t* lx, uint16_t* ly)
{
#if JSP_EXPERIMENTS
    if (port == 0) unit_dump();
#endif
    if (!enabled() || jsp_session_on()) return;
    if (ask_pad(port, b, lx, ly)) return;
    /* Player 2 picks the partner: Arcade's Character Select is a
     * 1 Player screen, so while its slot cursor is on the partner's box (setup slot 1) Player 1's port carries Player 2's
     * pad as well as Player 1's (the grid and the Tools / Character Type panel that follow keep the cursor there). On
     * every other box Player 1 alone has it as before. ARC_COOP_P2PICK=0: Player 1 picks both.
     * Seen in a scripted run: Player 2's Cross opened the grid, Right moved in it, Cross picked a fighter. */
    {
        static const bool p2pick = [] { const char* e = std::getenv("ARC_COOP_P2PICK"); return !(e && e[0] == '0'); }();
        static uint16_t p2b = 0, p2lx = 128, p2ly = 128; static bool was = false;
        if (port == 1) { p2b = *b; p2lx = *lx; p2ly = *ly; }
        if (port == 0 && p2pick && cs2p_mode() <= 0 && g_coop && arcade_row()) {   /* not on the 2 Players screen: there the game reads Player 2's pad itself */
#if JSP_EXPERIMENTS
            { static const bool cslog = std::getenv("ARC_COOP_CSLOG") != nullptr; static int last = -9; static uint16_t lb = 0xFFFF; static unsigned n = 0;   /* ARC_COOP_CSLOG=1 (test): the slot cursor and Player 1's buttons when either changes */
              const int sl = jsp_ac_charsel_slot();
              if (cslog && sl >= 0 && (sl != last || *b != lb) && n < 200) { n++; std::printf("[arccoop] cs slot %d, P1 buttons %04X, P2 buttons %04X at %llu\n", sl, *b, p2b, GetTickCount64()); std::fflush(stdout); }
              last = sl; lb = *b; }
#endif
            const bool on = jsp_ac_charsel_slot() == 1;
            if (on != was) { was = on; std::printf("[arccoop] Character Select: the partner's box is %s\n", on ? "open to Player 2's pad too" : "left; Player 1 alone again"); std::fflush(stdout); }
            if (on) { *b |= p2b; if (p2lx < 96 || p2lx > 160 || p2ly < 96 || p2ly > 160) { *lx = p2lx; *ly = p2ly; } }   /* both pads: Player 2 picks, Player 1 can still move on or press Start */
        }
    }
    if (port != 0) return;
    static bool left_menu = false;
    if (jsp_ac_main_menu_open()) {   /* back on the main list after an Arcade run: the answer is forgotten */
        if (left_menu && jsp_ac_main_list_open()) { left_menu = false; g_said = false;
            if (g_coop) { g_coop = false; std::printf("[arccoop] main menu: 2 Players off\n"); std::fflush(stdout);
                const uint32_t g = vm_read32(0x00953604u);   /* the players word of the run that ended: the game's value for Arcade again */
                if (cs2p_mode() > 0 && g >= 0x10000u && g < 0x30000000u && !(g & 3u) && vm_read32(g + 0x14) == 3u && vm_read32(g + 0x0C) == 1u) vm_write32(g + 0x0C, 0u); } }
        return;
    }
    left_menu = true;
    if (!g_coop || !arcade_row()) return;   /* not a 2 Players Arcade run */
    if (!g_said) { g_said = true; jsp_set_two_players(1); }
    cs2p_tick();
    unit_takeover();
}
#endif  // JSP_US_CODE
