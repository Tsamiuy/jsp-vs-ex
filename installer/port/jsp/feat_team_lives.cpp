/* Lives in Free Battle: instead of KOs to win, a team has a number of lives that its fighters share. Every knock-out takes one, whoever it
 * was, and the team whose lives are gone loses. Chosen in the KOs window of Free Battle's Stage Select (L1 / R1, feat_ko_window.cpp).
 *
 * The match itself is the game's own: so many lives are so many KOs for the other team to win, and when the time runs out the game compares
 * the KOs, which is the lives lost. What changes is the KO bar: a side's bar starts full and shows the lives its team has left
 * (jsp_ko_bar in jsp_game.cpp, feat_ffa_bars.cpp).
 *
 * Offline only (jsp_session_on), and not in Training, the Impossible fights or Free For All, which has lives of its own.
 *   TEAM_LIVES=0      off (the window has KOs only)
 *   TEAM_LIVES=1      (test) Lives is chosen from the start */
#include "jsp_region.h"

#include <cstdio>
#include <cstdlib>

extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" int jsp_training_active(void);
extern "C" int jsp_ffa_imp_mode(void);
extern "C" int jsp_ffa_on(void);

namespace {
const int kSwitch = [] { const char* e = std::getenv("TEAM_LIVES"); return e && *e ? std::atoi(e) : -1; }();
volatile bool g_pick = kSwitch == 1;    // what the window shows
volatile bool g_armed = false;          // the fight after the last Stage Select is played with lives

bool allowed()
{
    return kSwitch != 0 && JSP_US_CODE && !(jsp_session_on && jsp_session_on()) && !jsp_training_active() && !jsp_ffa_on()
        && jsp_ffa_imp_mode() == 0;
}
}

/* ---- Stage Select's KOs window ---- */
extern "C" int tl_can(void) { return allowed() ? 1 : 0; }
extern "C" int tl_pick(void) { return g_pick && allowed() ? 1 : 0; }
extern "C" void tl_set(int on) { if (g_pick != (on != 0)) { g_pick = on != 0; std::printf("[teamlives] %s\n", on ? "lives" : "KOs"); std::fflush(stdout); } }
/* every frame the window is up: what the fight that follows is played with; 0 when any Stage Select opens */
extern "C" void tl_stage(int on) { g_armed = on && allowed(); }
/* the match at hand is a Free Battle with lives */
extern "C" int tl_on(void) { return g_armed && allowed() ? 1 : 0; }
