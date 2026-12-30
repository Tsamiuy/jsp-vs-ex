/* Free For All: no orders for a team mate nobody has.
 *
 * In a team battle the D-pad gives the player's CPU team mate an order, shown in the small box over the health bar: Normal,
 * attack the same target (right), attack another one (down), spend without holding back (up), save (left). The orders live
 * in the battle's order manager (class 0x00874EA8, 0x28 bytes): +0x04 the list of records, +0x08 their count, +0x0C / +0x10
 * the order of each team, +0x20 / +0x24 per half of the screen: 1 = the box is shown. A record (one per fighter): +0x00 the order, +0x04 the
 * one of the frame before, +0x14 the orders its buttons may give (a mask; 0 for a fighter without a team mate). func_000780E4
 * runs once a frame: it reads the buttons (func_000777DC, which returns at once when the mask is 0), sends a changed order to
 * the CPU fighters of the team, and fills the box.
 *
 * In Free For All everything is put into the state the game itself uses for a fighter without a team mate, before that step:
 * no box, no buttons, no order, and the CPU fighters keep the way they fight without one.
 *
 * Offline only (the mode is). FFA_ORDERS=1: the game's orders stay. FFA_ORDERS_LOG=1. */
#include "jsp_region.h"
#if JSP_US_CODE   // addresses and functions of the US disc; its callers reach it through weak symbols
#include "ppu_recomp.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" int jsp_ffa_live(void);

namespace {
bool on() { static const bool v = [] { const char* e = std::getenv("FFA_ORDERS"); return !(e && *e == '1'); }(); return v && !(jsp_session_on && jsp_session_on()); }
bool logon() { static const bool v = [] { const char* e = std::getenv("FFA_ORDERS_LOG"); return e && *e == '1'; }(); return v; }
bool heap(uint32_t p) { return p >= 0x10000000u && p < 0x30000000u && !(p & 3u); }
void zero(uint32_t ea) { if (vm_read32(ea)) vm_write32(ea, 0); }
}

extern "C" void jsp_ffa_orders_enter(ppu_context* ctx)
{
    const uint32_t m = (uint32_t)ctx->gpr[3];
    if (!heap(m) || vm_read32(m) != 0x00874EA8u) return;
    const uint32_t list = vm_read32(m + 0x04), n = vm_read32(m + 0x08) & 0x7FFFFFFFu;
    if (!heap(list) || n > 8) return;
    const bool take = on() && jsp_ffa_live();
    if (logon()) {   // what the game would work with, whenever it changes
        static uint32_t last = 0xFFFFFFFFu;
        uint32_t sum = (take ? 1u : 0u) | vm_read32(m + 0x20) << 1 | vm_read32(m + 0x24) << 2;
        for (uint32_t i = 0; i < n; i++) { const uint32_t r = vm_read32(list + 4 * i); if (heap(r)) sum = sum * 31u + vm_read32(r) * 64u + vm_read32(r + 0x14); }
        if (sum != last) {
            last = sum;
            std::printf("[ffaorders] %s: box %u %u, order/mask", take ? "taken out" : "left alone", vm_read32(m + 0x20), vm_read32(m + 0x24));
            for (uint32_t i = 0; i < n; i++) { const uint32_t r = vm_read32(list + 4 * i); if (heap(r)) std::printf(" %u/%02X", vm_read32(r), vm_read32(r + 0x14)); }
            std::printf("\n"); std::fflush(stdout);
        }
    }
    if (!take) return;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t r = vm_read32(list + 4 * i);
        if (heap(r)) { zero(r + 0x00); zero(r + 0x14); }   // +0x04 stays: an order given before would be taken back by the game itself
    }
    zero(m + 0x0C); zero(m + 0x10); zero(m + 0x20); zero(m + 0x24);
}
extern "C" void jsp_ffa_orders_leave(ppu_context* ctx) { (void)ctx; }
#endif   // JSP_US_CODE
