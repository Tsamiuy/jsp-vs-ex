// feat_skip_logos.cpp -- "Skip opening logos", off unless SKIP_LOGOS=1 (the settings window's Display box, the Port Settings Display row).
//
// ENHANCEMENT (opt-in, off by default, display only; next start): the boot logo scene's list of screens is built without the four
// company logos (Bandai Namco, Spike Chunsoft, CRI Middleware, Dolby). The copyright notice screens (logo_tx_maruc_*), the opening movie
// with its sound, the title screen and every other boot step stay as they are. What the game does and which screens are left out:
// jsp_skip_logos.h, which also holds the list rebuild (host test installer/tools/skip_logos_test.sh).
//
// How: the list builder func_00143A84(scene, pak) @0x00143A84 is reached only through the scene's vtable (slot +0x90 of 0x0087A790),
// so it is wrapped at run time through jsp_hook_chain and the lift stays as it is. After the game's own builder has run, the wrapper
// asks the pak for the four logo textures with the game's own lookup func_001423F0(pak, name) @0x001423F0 (the call the builder makes
// for each screen) and takes the cells that show them out of the list before the first screen is drawn. The screen objects taken out
// are deleted the way the scene's destructor func_00143834 deletes its objects: through their vtable +4 (func_00145A70 @0x00145A70 for
// the screen class 0x0087AA40). Nothing is timed, waited for or pressed: the game shows the screens that are left, then goes on.
// ASSUMPTION: func_001423F0 only looks the name up (the pak's resource search func_0051BDC8); a second lookup of a name gives the
// texture the builder stored. Not yet run in the game with the setting on (code and host test only).
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "ps3emu/ps3types.h"
#include "ppu_recomp.h"
#include "jsp_region.h"
#include "jsp_skip_logos.h"

extern "C" void ppu_register_function(uint64_t addr, void (*fn)(ppu_context*));
#include "jsp_hook_chain.h"   // after the declaration it uses

// US only for now (jsp_region.h): the builder, the lookup, the screen class and the name strings are the US 1.00 code's. An EU build
// compiles only the registration below, which says so in the log when the setting is on and changes nothing.
#if JSP_US_CODE
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);   // the lift's tail-call slot: a guest function called from here may leave its last call in it

namespace {

typedef void (*fn_t)(ppu_context*);
fn_t g_orig_build = nullptr;

constexpr uint32_t kBuilder = 0x00143A84u;      // func_00143A84(scene, pak): builds the boot logo list
constexpr uint32_t kScreenVtable = 0x0087AA40u; // the screen class made by func_00145B14
// The game's own name strings in the US 1.00 program (its .rodata; the builder loads them through the TOC), in jsl::k_skipped order.
// Each is checked against the name before use.
constexpr uint32_t kNameAddr[jsl::k_skipped_count] = { 0x007BA9E8u, 0x007BA9F8u, 0x007BAA08u, 0x007BAA48u };

bool ok(uint32_t a) { return a >= 0x10000u && a < 0xF0000000u && !(a & 3u); }

bool guest_string_is(uint32_t at, const char* s)
{
    for (uint32_t i = 0;; i++) {
        const uint8_t g = vm_read8(at + i);
        if (g != (uint8_t)s[i]) return false;
        if (!g) return true;
    }
}

uint32_t gcall(const ppu_context* base, fn_t fn, uint32_t a3, uint32_t a4)
{
    ppu_context c = *base; c.lr = 0; c.gpr[3] = a3; c.gpr[4] = a4;
    fn(&c); while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = 0; f(&c); }
    return (uint32_t)c.gpr[3];
}

void build_wrap(ppu_context* c)
{
    const uint32_t scene = (uint32_t)c->gpr[3], pak = (uint32_t)c->gpr[4];
    g_orig_build(c);   // the game's own list, as always
    uint32_t tex[jsl::k_skipped_count] = {};
    for (int i = 0; i < jsl::k_skipped_count; i++) {
        if (!guest_string_is(kNameAddr[i], jsl::k_skipped[i])) {
            std::fprintf(stderr, "[skiplogos] the name at %08X is not %s: this is not the US 1.00 program, the logos stay\n", kNameAddr[i], jsl::k_skipped[i]);
            return;
        }
        tex[i] = ok(pak) ? gcall(c, func_001423F0, pak, kNameAddr[i]) : 0u;
    }
    const jsl::Result r = jsl::filter(scene, tex, jsl::k_skipped_count,
                                      [](uint32_t a) { return (uint32_t)vm_read32(a); },
                                      [](uint32_t a, uint32_t v) { vm_write32(a, v); }, ok);
    if (!r.changed) {
        std::fprintf(stderr, "[skiplogos] boot logos: %d screens, none left out%s%s\n", r.before, r.why[0] ? ": " : "", r.why);
        return;
    }
    int deleted = 0;
    for (int i = 0; i < r.dropped; i++) {
        const uint32_t obj = r.dropped_obj[i];
        if (vm_read32(obj) != kScreenVtable) continue;   // not the screen class: left alone (a small leak, never a wrong call)
        gcall(c, func_00145A70, obj, 0);                 // its vtable +4: the deleting destructor, as the scene's destructor calls it
        deleted++;
    }
    std::fprintf(stderr, "[skiplogos] boot logos: %d screens, %d left out (company logos), %d kept (copyright notice); %d deleted\n",
                 r.before, r.dropped, r.kept, deleted);
}

}  // namespace
#endif

extern "C" void jsp_register_skip_logos_overrides(void)
{
    if (!jsl::setting_on(std::getenv("SKIP_LOGOS"))) return;
#if !JSP_US_CODE
    std::fprintf(stderr, "[skiplogos] SKIP_LOGOS set, but Skip opening logos is " JSP_NOT_THIS_DISC ": the logos stay\n");
#else
    if (jsp_hook_chain::install<fn_t>(kBuilder, build_wrap, &g_orig_build))
        std::fprintf(stderr, "[skiplogos] SKIP_LOGOS=1: the company logos are left out of the boot logo list (the copyright notice stays)\n");
    else
        std::fprintf(stderr, "[skiplogos] no lifted function at %08X: the logos stay\n", kBuilder);
#endif
}
