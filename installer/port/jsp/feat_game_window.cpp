/* The game's own Yes / No window with a question of ours, and two answers of ours or its own "Yes" and "No". Used for
 * the team size question (2 vs 2 / 3 vs 3) on Free Battle's 1 Player / 2 Players list and for "Exit the game?" in
 * Options. GAME_WINDOW=0: off (the callers then use the port's own
 * two-button box). Does nothing in a rollback run (jsp_session_on).
 *
 * The game's window ("hanyou_window" in the resident data, loaded on every screen): the manager *(0x00953584) has the
 * list of windows at +0xC4 (first node at +0x20: +0 next, +4 the object); the first is this one, vtable 0x00884AC8.
 *   +0x14 state: 0 closed, 1 to be opened, 2 opening, 3 open (it reads the pad), 4 answered, 5 closing
 *   +0x30 its layout (panes at +0x18: 0 the left answer's text, 1 the right answer's text)
 *   +0x34 the cursor: 0 left (Yes), 1 right (No)
 *   +0x64 what closed it: 1 Cross, 0 Circle
 *   +0x38 ten words that say what it shows (func_003DCD34 copies them in): +0 kind (0 no button, 1 OK, 2 Yes / No),
 *         +4 the question's text, +8 the pad that answers, +0xC, +0x10 1 = Circle closes it too, +0x14 and +0x18 the
 *         text's place (-1 its own), +0x1C 1 = closes by itself after +0x20 frames, +0x24
 * func_003DF5F8(window) opens it; func_003DD8E4 fills it in when it opens and writes "Yes" and "No" from the game's
 * button texts, so the two answers are written right after that function. While any window is open the game's menus
 * take no input (func_0043F5E0 asks func_003DFB88), so nothing behind it has to be held back.
 * ASSUMPTION: read from the US disc's code. */
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#endif
#include "ppu_recomp.h"
#include "jsp_region.h"
#if JSP_US_CODE   /* its hooks and addresses are the US disc's; without this file the callers use the port's own box */

extern "C" __attribute__((weak)) int jsp_session_on(void);   /* jsp_game.cpp: 1 in an online session or a rollback run */
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);

namespace {
const uint32_t kWindowVt = 0x00884AC8u, kMemSize = 0x200u;
bool enabled() { static const bool on = [] { const char* e = std::getenv("GAME_WINDOW"); return !(e && e[0] == '0'); }(); return on && !(jsp_session_on && jsp_session_on()); }
bool okp(uint32_t a) { return a >= 0x10000u && a < 0x30000000u && !(a & 3u); }
void drain(ppu_context* c) { while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = 0; f(c); } }

/* the pad side asks (IDLE -> WANTED), the game's own thread does the rest */
enum { IDLE = 0, WANTED, OPENING, OPEN, CLOSING };
std::atomic<int> g_state{ IDLE }, g_answer{ -1 };   /* answer: 0 left, 1 right, -1 none, -2 the window could not be opened */
std::atomic<unsigned long long> g_since{ 0 };
char g_text[3][48];          /* the question, the left answer, the right answer */
uint32_t g_port = 0;
bool g_yes_no = false;       /* the window's own Yes / No, cursor on No, Circle closes it */
uint32_t g_mem = 0;          /* guest bytes of ours, made once: +0 the ten words, +0x40 / +0xA0 / +0x100 the three texts */
uint32_t g_obj = 0;          /* the window while it is ours */

void put_text(uint32_t at, const char* t)
{
    uint32_t w = at;
    auto put = [&](uint16_t c) { vm_base[w] = (uint8_t)c; vm_base[w + 1] = (uint8_t)(c >> 8); w += 2; };   /* low byte first */
    for (; *t && w < at + 90u; t++) put((uint8_t)*t);
    put(0);
}
uint32_t find_window(uint32_t list)
{
    const uint32_t mgr = vm_read32(0x00953584u);
    if (!okp(list) || !okp(mgr) || vm_read32(mgr + 0xC4u) != list) return 0;
    const uint32_t node = vm_read32(list + 0x20u); if (!okp(node)) return 0;
    const uint32_t obj = vm_read32(node + 4u);
    return okp(obj) && vm_read32(obj) == kWindowVt ? obj : 0u;
}
void finish(int answer) { g_obj = 0; g_answer.store(answer); g_state.store(IDLE); }
}

/* Asks for the window; 0 when it is switched off or already up. The answer comes through jsp_gw_poll. Without the two
 * answers (null) it is a plain Yes / No question: the game's own words, the cursor on No, and Circle closes it. */
extern "C" int jsp_gw_open(const char* question, const char* left, const char* right, uint32_t port)
{
    if (!enabled() || g_state.load() != IDLE) return 0;
    std::snprintf(g_text[0], sizeof g_text[0], "%s", question);
    std::snprintf(g_text[1], sizeof g_text[1], "%s", left ? left : "Yes");
    std::snprintf(g_text[2], sizeof g_text[2], "%s", right ? right : "No");
    g_yes_no = !left || !right;
    g_port = port; g_answer.store(-1); g_since.store(GetTickCount64()); g_state.store(WANTED);
    return 1;
}
/* 0 not up (jsp_gw_poll has the answer), 1 up but not taking the pad (opening, closing), 2 open */
extern "C" int jsp_gw_active(void)
{
    const int s = g_state.load();
    if (s == WANTED && GetTickCount64() - g_since.load() > 1000) {   /* the windows are not updated here: give up */
        int want = WANTED; if (g_state.compare_exchange_strong(want, IDLE)) { g_answer.store(-2); return 0; } }
    return s == IDLE ? 0 : s == OPEN ? 2 : 1;
}
/* 0 the left answer, 1 the right one, -1 closed without an answer, -2 it could not be opened */
extern "C" int jsp_gw_poll(void) { return g_answer.load(); }

/* func_003E0A0C(list), the first step of the window list's update (every frame, on every screen) */
extern "C" void jsp_gw_tick_enter(ppu_context* ctx)
{
    const int s = g_state.load(); if (s == IDLE || !vm_base) return;
    if (s == WANTED) {
        const uint32_t obj = find_window((uint32_t)ctx->gpr[3]);
        if (!obj || vm_read32(obj + 0x14) != 0u) {   /* not there, or the game shows a message of its own */
            std::printf("[gamewin] not opened: window %08X, state %u\n", obj, obj ? vm_read32(obj + 0x14) : 0u); std::fflush(stdout); finish(-2); return; }
        if (!g_mem) {
            ppu_context c = *ctx; c.lr = 0; c.gpr[3] = kMemSize; func_00717C2C(&c); drain(&c);   /* the game's operator new */
            const uint32_t m = (uint32_t)c.gpr[3]; if (!okp(m)) { finish(-2); return; }
            g_mem = m; std::memset(vm_base + g_mem, 0, kMemSize); }
        for (uint32_t i = 0; i < 3; i++) put_text(g_mem + 0x40u + 0x60u * i, g_text[i]);
        const uint32_t words[10] = { 2u, g_mem + 0x40u, g_port, 0u, g_yes_no ? 1u : 0u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0u, 900u, 0u };
        for (uint32_t i = 0; i < 10; i++) vm_write32(g_mem + 4u * i, words[i]);
        g_obj = obj;
        int want = WANTED; if (!g_state.compare_exchange_strong(want, OPENING)) { g_obj = 0; return; }
        { ppu_context c = *ctx; c.lr = 0; c.gpr[3] = obj; c.gpr[4] = g_mem; func_003DCD34(&c); drain(&c); }
        { ppu_context c = *ctx; c.lr = 0; c.gpr[3] = obj; func_003DF5F8(&c); drain(&c); }
        std::printf("[gamewin] opened: \"%s\" %s / %s (window %08X, pad %u)\n", g_text[0], g_text[1], g_text[2], obj, g_port); std::fflush(stdout);
        return;
    }
    if (!g_obj || vm_read32(g_obj) != kWindowVt) { finish(-1); return; }
    const uint32_t ws = vm_read32(g_obj + 0x14);
    if (s == OPENING && ws == 3u) g_state.store(OPEN);
    else if (s != CLOSING && (ws == 4u || ws == 5u)) {
        const bool back = g_yes_no && vm_read32(g_obj + 0x64) == 0u;   /* Circle: the cursor's answer does not count */
        g_answer.store(back ? -1 : vm_read32(g_obj + 0x34) ? 1 : 0); g_state.store(CLOSING); }
    else if (ws == 0u) finish(g_answer.load());
}
extern "C" void jsp_gw_noop_leave(ppu_context*) {}

/* func_003DD8E4(window): it fills itself in as it opens. After it: our two answers, and the cursor on the left one (the
 * game puts it on "No"). */
static PPU_THREAD_LOCAL uint32_t t_fill = 0;
extern "C" void jsp_gw_fill_enter(ppu_context* ctx) { t_fill = (uint32_t)ctx->gpr[3]; }
extern "C" void jsp_gw_fill_leave(ppu_context* ctx)
{
    const uint32_t obj = t_fill; t_fill = 0;
    if (!obj || obj != g_obj || g_yes_no || g_state.load() == IDLE) return;
    const uint32_t lay = vm_read32(obj + 0x30), panes = okp(lay) ? vm_read32(lay + 0x18) : 0u;
    if (okp(panes)) for (uint32_t i = 0; i < 2; i++) {
        const uint32_t pane = vm_read32(panes + 4u * i);
        if (okp(pane)) { vm_write32(pane + 0x58, g_mem + 0xA0u + 0x60u * i); vm_write32(pane + 0x5C, 0u); } }
    vm_write32(obj + 0x34, 0u);
    for (uint32_t i = 0; i < 2; i++) {   /* func_003DCB90(window, button, lit, 0, 1), as when the cursor moves */
        ppu_context c = *ctx; c.lr = 0; c.gpr[3] = obj; c.gpr[4] = i ? 0u : 1u; c.gpr[5] = i ? 1u : 0u; c.gpr[6] = 0; c.gpr[7] = 1;
        func_003DCB90(&c); drain(&c); }
}
#endif   // JSP_US_CODE
