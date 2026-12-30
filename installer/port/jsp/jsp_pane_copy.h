/* Copies of pieces of the game's own menu layouts (US disc addresses). A layout is a tree of pieces: a pane (class 0x00882EF0) or a
 * placement node (0x00882EC0); the table of children hangs at pane +0xE8 (class 0x00882E60: +8 records of three words {node,
 * pane, mask range}, +0xC count << 16). Place +0x98 / +0xA4, size +0x90 / +0xA0, colour +0xB4 (times) and +0xC4 (plus). */
#pragma once
#include <cstdint>
#include <cstring>
#include "ppu_recomp.h"
extern "C" uint8_t* vm_base;
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
namespace jsp_pane {
constexpr uint32_t kToc = 0x008D3888u, kPane = 0x00882EF0u, kNode = 0x00882EC0u, kTable = 0x00882E60u;
inline bool ok(uint32_t p) { return p >= 0x10000u && p < 0x30000000u; }
inline float rf(uint32_t a) { union { uint32_t w; float f; } u; u.w = vm_read32(a); return u.f; }
inline void wf(uint32_t a, float f) { union { uint32_t w; float f; } u; u.f = f; vm_write32(a, u.w); }
inline uint32_t gcall(ppu_context* base, void (*fn)(ppu_context*), uint32_t a3, uint32_t a4 = 0, uint32_t a5 = 0, uint32_t a6 = 0, uint32_t a7 = 0)
{
    ppu_context c = *base; c.lr = 0; c.gpr[1] = (base->gpr[1] - 0x800u) & ~0xFull; c.gpr[2] = kToc;
    c.gpr[3] = a3; c.gpr[4] = a4; c.gpr[5] = a5; c.gpr[6] = a6; c.gpr[7] = a7;
    fn(&c); while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = nullptr; f(&c); }
    return (uint32_t)c.gpr[3];
}
inline void name_of(uint32_t pane, char* out, int max)
{
    const uint32_t p = ok(pane) ? vm_read32(pane + 0x104) : 0; int q = 0;
    if (ok(p)) for (; q < max - 1; q++) { const char c = (char)vm_base[p + (uint32_t)q]; if (!c) break; out[q] = c; }
    out[q] = 0;
}

inline uint32_t clone(ppu_context* ctx, uint32_t src, uint32_t size)   /* size: only if the game's own block header does not tell it */
{
    const uint32_t head = vm_read32(src - 4), own = ok(head) ? vm_read32(head + 8) : 0; if (own >= 0x10 && own <= 0x1000) size = own;
    const uint32_t p = gcall(ctx, func_00717C2C, size); if (!ok(p)) return 0;
    std::memcpy(vm_base + p, vm_base + src, size); return p;
}
inline uint32_t copy_tree(ppu_context* ctx, uint32_t src, uint32_t parent, int depth)
{
    if (!ok(src) || depth > 4) return 0;
    const uint32_t c = clone(ctx, src, 0x1E0); if (!c) return 0;
    vm_write32(c + 4, parent);
    const uint32_t tb = vm_read32(src + 0xE8);
    if (vm_read32(src) == kPane && ok(tb) && vm_read32(tb) == kTable) {
        const uint32_t t2 = clone(ctx, tb, 0xE0); if (!t2) return c;
        const uint32_t a = vm_read32(tb + 8), n = vm_read32(tb + 0xC) >> 16; uint32_t a2 = 0;
        if (n && n < 64 && ok(a)) { a2 = gcall(ctx, func_00717C2C, n * 12u + 4u);
            for (uint32_t r = 0; ok(a2) && r < n; r++) for (uint32_t k = 0; k < 3; k++) { const uint32_t w = vm_read32(a + r * 12 + 4 * k); vm_write32(a2 + r * 12 + 4 * k, k < 2 && ok(w) ? copy_tree(ctx, w, c, depth + 1) : w); } }
        vm_write32(t2 + 4, c); vm_write32(t2 + 8, a2); vm_write32(c + 0xE8, t2); }
    return c;
}
inline void mirror(uint32_t src, uint32_t dst, int depth)
{
    if (!ok(src) || !ok(dst) || (depth > 4 && depth != 9) || vm_read32(src) != vm_read32(dst)) return;
    for (uint32_t o = 0x10; o < 0xD4; o += 4) vm_write32(dst + o, vm_read32(src + o));      /* flags, material, places, colours; the rest belongs to the piece itself */
    vm_write32(dst + 0x100, vm_read32(src + 0x100));
    if (vm_read32(src) == kNode) vm_write32(dst + 0xE4, vm_read32(src + 0xE4));             /* a placement node: which shape */
    if (vm_read32(src) != kPane || depth == 9) return;   /* 9: this piece only */
    const uint32_t a = vm_read32(src + 0xE8), b = vm_read32(dst + 0xE8); if (!ok(a) || !ok(b) || vm_read32(a) != kTable || vm_read32(b) != kTable) return;
    const uint32_t n = vm_read32(a + 0xC) >> 16, ra = vm_read32(a + 8), rb = vm_read32(b + 8); if (n != vm_read32(b + 0xC) >> 16 || n > 64 || !ok(ra) || !ok(rb)) return;
    for (uint32_t r = 0; r < n; r++) for (uint32_t k = 0; k < 2; k++) mirror(vm_read32(ra + r * 12 + 4 * k), vm_read32(rb + r * 12 + 4 * k), depth + 1);
}
/* The words of a pane's own colour that is added to its picture. */
inline void tint(uint32_t pn, float r, float g, float b) { wf(pn + 0xC4, r); wf(pn + 0xC8, g); wf(pn + 0xCC, b); }
}
