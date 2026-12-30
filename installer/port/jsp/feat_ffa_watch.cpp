/* Free For All with lives: a fighter who has lost them all leaves the map, and a player who is out watches the others.
 *
 * Leaving the map. After a KO the game itself takes a fighter away for a moment before he comes back. The health object
 * (class 0x00875198) counts that at +0xA8 (func_0008A9CC): 2 = lying there, 3 = gone (event 0x35: no body, no hits, nobody's
 * target), 4 = coming back, 0 = in the fight. The step from 3 to 4 waits for the timer at +0xAC (+0xB4 / +0xB8 its value). For
 * a fighter who is out that timer is kept at 0, so he stays gone until the match is over.
 *
 * Watching. Every fighter has a camera object (class 0x00874DF8, +0xF4 = the fighter's entity number, steered by
 * func_0006FF10), a CPU fighter too. When a player's fighter is gone, his camera is no longer steered but takes over the
 * picture of the camera of the fighter he watches: view +0x10, inverse +0x50, eye +0x90, look point +0xA0, lens +0xC8. The
 * first one watched is the one who knocked him out; L1 and R1 change it, and it goes on by itself when that one is out too.
 * While a player watches, only START reaches the game (the pause menu).
 * His HUD is the one of the fighter he watches: the game fills a half's data for one battle unit (func_0005D080), which is
 * changed there (feat_ffa.cpp jsp_ffa_team2_enter). FFA_WATCH_HUD=0: it stays his own.
 *
 * Offline only. FFA_WATCH=0: off (a fighter without lives stays where he fell). FFA_WATCH_LOG=1.
 * FFA_WEAK=<units, e.g. 01> (test only): these fighters never have more than 1 health, so that a scripted match gets to this quickly. */
#include "jsp_region.h"
#if JSP_US_CODE   // addresses and functions of the US disc; its callers reach it through weak symbols
#include "ppu_recomp.h"
#include "jsp_overlay_api.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <windows.h>

extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" int jsp_ffa_stock(void);                 // feat_ffa.cpp: the match at hand is played with lives
extern "C" int jsp_ffa_player_unit(int n);
extern "C" int jsp_ffa_own_unit(void);
extern "C" int jsp_ffa_unit_state(int u);           // 0 = no such fighter, 1 = in the match, 2 = out
extern "C" int jsp_ffa_unit_entity(int u);
extern "C" uint32_t jsp_ffa_unit_health(int u);
extern "C" int jsp_ffa_unit_ko_by(int u);           // who took his last life, -1 = nobody known
extern "C" int jsp_ffa_decided(void);               // there is a winner
extern "C" int jsp_cam_objs(uint32_t* out, int max);

namespace {
constexpr uint32_t kCam = 0x00874DF8u, kHealth = 0x00875198u;
bool on() { static const bool v = [] { const char* e = std::getenv("FFA_WATCH"); return !(e && *e == '0'); }(); return v && !(jsp_session_on && jsp_session_on()); }
bool logon() { static const bool v = [] { const char* e = std::getenv("FFA_WATCH_LOG"); return e && *e == '1'; }(); return v; }

std::atomic<unsigned long long> g_seen{0};          // the last time the fight's HUD ran
std::atomic<int> g_who[6];                          // by battle unit: 0 = not watching, else the watched unit + 1
int g_state[6] = { -1, -1, -1, -1, -1, -1 };

bool fight_runs(unsigned long long ms) { const unsigned long long t = g_seen.load(); return t && GetTickCount64() - t < ms; }

/* the battle unit whose fight half n of the screen shows; -1 = there is no such half */
int viewer(int n)
{
    const int a = jsp_ffa_player_unit(0);
    if (a >= 0) return n ? jsp_ffa_player_unit(1) : a;
    if (n) return -1;
    const int o = jsp_ffa_own_unit();
    return o >= 0 ? o : 0;                          // CPUs only: player 1's place
}
int next_alive(int from, int step)
{
    for (int i = 1; i <= 6; i++) { const int u = ((from + step * i) % 6 + 6) % 6; if (jsp_ffa_unit_state(u) == 1) return u; }
    return -1;
}
}

/* every HUD update of a fight */
void ffa_watch_tick()
{
    static const char* weak = std::getenv("FFA_WEAK");
    if (weak || logon()) for (int u = 0; u < 6; u++) {
        const uint32_t h = jsp_ffa_unit_health(u);
        if (!h) continue;
        if (weak && std::strchr(weak, '0' + u) && (int32_t)vm_read32(h + 0x90) > 100) vm_write32(h + 0x90, 100u);
        static int was[6] = {}; const int st = (int)vm_read32(h + 0xA8) * 2 + ((int32_t)vm_read32(h + 0x90) > 0);
        if (logon() && st != was[u]) { was[u] = st; std::printf("[ffawatch] t=%llu unit %d: life state %d, health %s\n", (unsigned long long)GetTickCount64(), u, st / 2, st & 1 ? "left" : "none"); std::fflush(stdout); }
    }
    if (!on() || !jsp_ffa_stock()) { for (auto& w : g_who) w = 0; g_seen = 0; return; }
    g_seen = GetTickCount64();
    for (int u = 0; u < 6; u++) {
        const uint32_t h = jsp_ffa_unit_health(u);
        const bool out = jsp_ffa_unit_state(u) == 2 && h && vm_read32(h) == kHealth;
        const int st = out ? (int)vm_read32(h + 0xA8) : -1;
        if (logon() && st != g_state[u]) { std::printf("[ffawatch] t=%llu unit %d: %s, state %d\n", (unsigned long long)GetTickCount64(), u, out ? "out" : "in the match", st); std::fflush(stdout); }
        g_state[u] = st;
        if (st != 3) { g_who[u] = 0; continue; }
        vm_write32(h + 0xB4, 0); vm_write32(h + 0xB8, 0);
        int w = g_who[u].load() - 1;
        if (w < 0) { w = jsp_ffa_unit_ko_by(u); if (w < 0 || jsp_ffa_unit_state(w) != 1) w = next_alive(u, 1); }
        else if (jsp_ffa_unit_state(w) != 1) w = next_alive(w, 1);
        if (w >= 0 && w + 1 != g_who[u].load()) {
            g_who[u] = w + 1;
            if (logon()) { std::printf("[ffawatch] unit %d watches unit %d\n", u, w); std::fflush(stdout); }
        }
    }
}

/* a pad read of player port + 1; true = the player is watching and the buttons were taken */
bool ffa_watch_pad(uint32_t port, uint16_t pressed, uint16_t* b, uint16_t* lx, uint16_t* ly)
{
    if (port > 1 || !on() || !fight_runs(150) || jsp_ffa_decided()) return false;   // the pause menu: the HUD stands still
    const int u = viewer((int)port);
    if (u < 0 || u > 5) return false;
    const int w = g_who[u].load() - 1;
    if (w < 0) return false;
    const int step = (pressed & 0x0800) ? 1 : (pressed & 0x0400) ? -1 : 0;   // R1, L1
    if (step) { const int n = next_alive(w, step); if (n >= 0) { g_who[u] = n + 1; if (logon()) { std::printf("[ffawatch] unit %d changes to unit %d\n", u, n); std::fflush(stdout); } } }
    *b &= 0x0008;                                    // START
    *lx = 128; *ly = 128;
    return true;
}

/* the unit half n of the screen watches, -1 = none (feat_ffa.cpp draws the line that says so) */
int ffa_watch_shown(int n)
{
    if (!on() || !fight_runs(400) || jsp_ffa_decided()) return -1;
    const int u = viewer(n);
    return u >= 0 && u < 6 ? g_who[u].load() - 1 : -1;
}

/* the steering of a fighter's camera is due: 1 = it shows what the watched fighter's camera shows. No clock here: the first frame after the
 * pause menu must not fall back to the place of the fighter who is gone, so a camera seen before counts whatever its age. */
extern "C" int jsp_ffa_watch_cam(uint32_t cam)
{
    if (!on() || !jsp_ffa_stock()) return 0;
    const int e = (int)vm_read32(cam + 0xF4);
    for (int n = 0; n < 2; n++) {
        const int u = viewer(n);
        if (u < 0 || u > 5 || jsp_ffa_unit_entity(u) != e) continue;
        const int w = g_who[u].load() - 1;
        const uint32_t h = jsp_ffa_unit_health(u);
        if (w < 0 || !h || vm_read32(h) != kHealth || vm_read32(h + 0xA8) != 3u) return 0;
        const int we = jsp_ffa_unit_entity(w);
        static uint32_t last[2];
        auto shows = [&](uint32_t c) { return c && c != cam && vm_read32(c) == kCam && (int)vm_read32(c + 0xF4) == we; };
        uint32_t cams[8]; const int nc = jsp_cam_objs(cams, 8);
        for (int i = 0; i < nc; i++) if (shows(cams[i])) last[n] = cams[i];
        if (shows(last[n])) for (uint32_t k = 0x10; k < 0xD0; k += 4) vm_write32(cam + k, vm_read32(last[n] + k));
        return 1;                                    // not found: the last picture stays
    }
    return 0;
}

/* What a knock-out leaves on the player's half of the screen until the fighter comes back, which one without lives never does. Both are made to
 * leave by their own way out as soon as the player watches:
 *   - func_00112A24: a message part (class 0x00879D60, +0x74 the kind; 2 = "Down!") gets its data. +0x28 the half of the screen,
 *     +0x78 what to do: 1 = come in, 2 = leave, 0 = nothing new;
 *   - func_00110934: the red frame around the picture (class 0x00879CE0) gets its data. +0x34 the half, +0x40 not 0 = the frame is there. */
static thread_local uint32_t t_down = 0, t_frame = 0;
/* also after the last knock-out, until the victory scene brings the fighter back */
static bool watching(uint32_t half)
{
    if (half > 1 || !on()) return false;
    const int u = viewer((int)half);
    return u >= 0 && u < 6 && g_who[u].load() > 0;
}
/* the fighter whose HUD the player of unit u sees: his own, or the one he watches */
extern "C" int jsp_ffa_seen_unit(int u)
{
    static const bool own = [] { const char* e = std::getenv("FFA_WATCH_HUD"); return e && *e == '0'; }();
    const int w = own || !on() || u < 0 || u > 5 ? -1 : g_who[u].load() - 1;
    return w >= 0 && fight_runs(400) ? w : u;
}
/* Kinds 0 and 1, "K.O.!!" for a fighter who fell (three parts each, one per place in the viewer's lists): the game takes it away when he
 * comes back, which one without lives never does, so it leaves after three seconds. And when a player goes on to watch somebody else, the
 * game takes everybody who is down for newly fallen: those are not shown. */
static void ko_message(uint32_t part)
{
    const uint32_t half = vm_read32(part + 0x28), cmd = vm_read32(part + 0x78); const unsigned long long now = GetTickCount64();
    if (half > 1 || !jsp_ffa_stock()) return;
    static int sees[2] = { -1, -1 }; static unsigned long long changed[2] = { 0, 0 };
    const int u = jsp_ffa_seen_unit(viewer((int)half));
    if (u != sees[half]) { sees[half] = u; changed[half] = now; }
    static struct { uint32_t part; unsigned long long in; } up[12]; auto* e = &up[0];
    for (auto& q : up) if (!q.part || q.part == part) { e = &q; break; }
    if (e->part != part) { e->part = part; e->in = 0; }
    if (cmd == 1u) { if (watching(half) && now - changed[half] < 500u) vm_write32(part + 0x78, 0u); else e->in = now; }
    else if (cmd == 2u) { if (!e->in) vm_write32(part + 0x78, 0u); e->in = 0; }
    else if (e->in && now - e->in > 3000u) { vm_write32(part + 0x78, 2u); e->in = 0; }
}
extern "C" void jsp_ffa_down_enter(ppu_context* ctx) { t_down = (uint32_t)ctx->gpr[3]; }
extern "C" void jsp_ffa_down_leave(ppu_context* ctx)
{
    (void)ctx;
    if (!fight_runs(400) || vm_read32(t_down) != 0x00879D60u) return;
    if (logon()) {
        static struct { uint32_t part, v[4]; } seen[16]; uint32_t v[4]; for (uint32_t k = 0; k < 4; k++) v[k] = vm_read32(t_down + 0x78 + 4 * k);
        for (auto& e : seen) if (!e.part || e.part == t_down) {
            if (e.part != t_down || std::memcmp(v, e.v, sizeof v)) { e.part = t_down; std::memcpy(e.v, v, sizeof v); std::printf("[ffawatch] message %08X, half %u kind %u: %X %X %X %X\n", t_down, vm_read32(t_down + 0x28), vm_read32(t_down + 0x74), v[0], v[1], v[2], v[3]); std::fflush(stdout); }
            break; } }
    if (vm_read32(t_down + 0x74) != 2u) { ko_message(t_down); return; }
    if (watching(vm_read32(t_down + 0x28))) vm_write32(t_down + 0x78, 2u);
}
extern "C" void jsp_ffa_frame_enter(ppu_context* ctx) { t_frame = (uint32_t)ctx->gpr[3]; }
extern "C" void jsp_ffa_frame_leave(ppu_context* ctx)
{
    (void)ctx;
    if (!fight_runs(400) || vm_read32(t_frame) != 0x00879CE0u) return;
    const uint32_t half = vm_read32(t_frame + 0x34);
    if (logon() && half < 2) {
        static uint32_t was[2][3];
        uint32_t v[3]; for (uint32_t k = 0; k < 3; k++) v[k] = vm_read32(t_frame + 0x38 + 4 * k);
        if (std::memcmp(v, was[half], sizeof v)) { std::memcpy(was[half], v, sizeof v); std::printf("[ffawatch] frame, half %u: %u %u %u\n", half, v[0], v[1], v[2]); std::fflush(stdout); }
    }
    if (watching(half)) vm_write32(t_frame + 0x40, 0u);
}
#endif   // JSP_US_CODE
