/* Four Supports on Stage Select and on the VS screen (Free For All): the two extra Supports get a box next to the game's own.
 *
 * Both screens have one layout with a small box per side for slots 4 and 5: Stage Select's bar at the bottom (a face, a frame, the
 * words "Support Characters" next to it) and the VS screen's row under the fighters (frame pieces, a face, the same words in the
 * middle). The box is a run of records in the child table of the layout's root. The run is copied to the end of the table; a copy
 * takes the look of its source every frame, stands one box further, and shows the other Support's face. The words make room.
 *
 * US disc addresses. Offline only (jsp_sup4_chosen answers -1 otherwise). FOUR_SUPPORTS=0 turns it off. */
#include "jsp_region.h"
#if JSP_US_CODE   // addresses and functions of the US disc; its callers reach it through weak symbols
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "ppu_recomp.h"
#include "jsp_pane_copy.h"
extern "C" __attribute__((weak)) int jsp_session_on(void);
int jsp_sup4_chosen(int side);   /* feat_four_supports_select.cpp */

namespace {
using namespace jsp_pane;
struct Words { const char* name; float dx, dy, size; };
struct Row {
    const char *first[2], *last[2], *face[2]; bool to_node;   /* the run of a side: from one piece to another (to_node: to the first plain node after it) */
    float step[2]; Words words[2]; const char* fill;          /* fill: the piece whose own colour is the player's, null = the picture is recoloured */
    uint32_t src[2][24], copy[2][24]; bool filled[2][24]; int n[2]; uint32_t facec[2], word[2]; float base[2][4], wrote[2][4]; bool have[2]; uint32_t table, array, pictures;
};
/* Side 1's order from left to right is the third fighter, then the fourth on Stage Select; the VS screen is drawn from the outside in. */
Row g_bar = { { "_ca_006", "_ca_007" }, { "p_rgb8_256_chara_ico_006", "p_rgb8_256_chara_ico_007" }, { "p_rgb8_256_chara_ico_006", "p_rgb8_256_chara_ico_007" }, true,
              { 140.0f, 140.0f }, { { "p_support_tx_000", 140.0f, 5.0f, 0.62f }, { "p_support_tx_001", 140.0f, 5.0f, 0.62f } }, nullptr };
Row g_vs = { { "p_vs_chara_fr_s_000_000", "p_vs_chara_fr_s_000_001" }, { "p_vs_chara_fr_s_002_000", "p_vs_chara_fr_s_002_001" }, { "p_rgb8_256_chara_ico_004", "p_rgb8_256_chara_ico_005" }, false,
             { 190.0f, -190.0f }, { { "p_vs_chara_tx_001", 66.0f, 6.0f, 0.74f }, { nullptr, 0, 0, 1 } }, "p_vs_chara_fr_s_000_" };
const float kFill[2][3] = { { 0.0f, 0.34f, 0.90f }, { 0.04f, 0.66f, 0.16f } };   /* blue, green: as the fighters' boxes there */

bool build(ppu_context* ctx, Row& w, uint32_t root)
{
    const uint32_t tb = vm_read32(root + 0xE8), a = vm_read32(tb + 8), n = vm_read32(tb + 0xC) >> 16; if (!ok(a) || n < 20 || n > 300) return false;
    int from[2] = { -1, -1 }, to[2] = { -1, -1 }; w.word[0] = w.word[1] = 0; w.have[0] = w.have[1] = false;
    for (uint32_t r = 0; r < n; r++) {
        const uint32_t p = vm_read32(a + r * 12 + 4), node = vm_read32(a + r * 12); char nm[48]; name_of(p, nm, 48);
        for (int s = 0; s < 2; s++) {
            if (w.words[s].name && !std::strcmp(nm, w.words[s].name)) w.word[s] = p;
            if (!std::strcmp(nm, w.first[s])) from[s] = (int)r;
            if (from[s] < 0 || to[s] >= 0) continue;
            static bool past[2]; if ((int)r == from[s]) past[s] = false;
            if (!std::strcmp(nm, w.last[s])) { past[s] = true; if (!w.to_node) to[s] = (int)r; }
            else if (w.to_node && past[s] && ok(node)) to[s] = (int)r; } }
    for (int s = 0; s < 2; s++) if (from[s] < 0 || to[s] < from[s] || to[s] - from[s] >= 24) { std::printf("[sup4row] side %d: the box was not found, left as it is\n", s); std::fflush(stdout); return false; }
    const uint32_t a2 = gcall(ctx, func_00717C2C, (n + 48u) * 12u + 4u); if (!ok(a2)) return false;
    std::memcpy(vm_base + a2, vm_base + a, n * 12u);
    uint32_t at = n;
    for (int s = 0; s < 2; s++) {
        w.n[s] = 0; w.facec[s] = 0; const uint32_t base = at;
        for (int r = from[s]; r <= to[s]; r++, at++) {
            uint32_t mask = vm_read32(a + (uint32_t)r * 12 + 8); if (mask >> 16) mask = (((mask >> 16) - (uint32_t)from[s] + base) << 16) | (mask & 0xFFFFu);   /* a mask holds up to a record: moved with the run */
            for (uint32_t k = 0; k < 2; k++) { const uint32_t p = vm_read32(a + (uint32_t)r * 12 + 4 * k), c = ok(p) ? copy_tree(ctx, p, root, 0) : 0; vm_write32(a2 + at * 12 + 4 * k, c); if (!c) continue;
                char nm[48]; name_of(p, nm, 48); const int i = w.n[s]++; w.src[s][i] = p; w.copy[s][i] = c; w.filled[s][i] = w.fill && !std::strncmp(nm, w.fill, std::strlen(w.fill));
                if (!std::strcmp(nm, w.face[s])) w.facec[s] = c; }
            vm_write32(a2 + at * 12 + 8, mask); } }
    vm_write32(tb + 8, a2); vm_write32(tb + 0xC, (at << 16) | (vm_read32(tb + 0xC) & 0xFFFFu)); w.table = tb; w.array = a2;
    std::printf("[sup4row] %s: two more Support boxes, records %u to %u\n", w.fill ? "VS screen" : "Stage Select", n, at - 1); std::fflush(stdout);
    return true;
}
void frame(ppu_context* ctx, Row& w)
{
    for (int s = 0; s < 2; s++) {
        for (int i = 0; i < w.n[s]; i++) { const uint32_t c = w.copy[s][i]; mirror(w.src[s][i], c, 0); wf(c + 0x98, rf(c + 0x98) + w.step[s]);
            if (w.filled[s][i]) tint(c, kFill[s][0], kFill[s][1], kFill[s][2]); }
        const uint32_t buf = (uint32_t)(ctx->gpr[1] - 0x300u) & ~0xFu;   /* below this frame, above the called functions' */
        if (ok(w.facec[s]) && ok(w.pictures) && ok(buf)) { char nm[48]; std::snprintf(nm, sizeof nm, "_rgb8_256_chara_ico_%03d.png", jsp_sup4_chosen(s)); std::memcpy(vm_base + buf, nm, std::strlen(nm) + 1);
            const uint32_t tex = gcall(ctx, func_0051C0D8, w.pictures, buf); if (ok(tex)) gcall(ctx, func_00333FE0, w.facec[s], tex); }
        const uint32_t p = w.word[s]; if (!ok(p)) continue;
        const float now[4] = { rf(p + 0x98), rf(p + 0xA4), rf(p + 0x90), rf(p + 0xA0) };
        if (!w.have[s] || std::memcmp(now, w.wrote[s], sizeof now)) { std::memcpy(w.base[s], now, sizeof now); w.have[s] = true; }   /* the game wrote a new place */
        const float o[4] = { w.base[s][0] + w.words[s].dx, w.base[s][1] + w.words[s].dy, w.base[s][2] * w.words[s].size, w.base[s][3] * w.words[s].size };
        wf(p + 0x98, o[0]); wf(p + 0xA4, o[1]); wf(p + 0x90, o[2]); wf(p + 0xA0, o[3]); std::memcpy(w.wrote[s], o, sizeof o);
    }
}
}

/* Once a frame for every layout, after its animations, outside of Character Select. */
void jsp_sup4_row_layout(ppu_context* ctx, uint32_t lay)
{
    if ((jsp_session_on && jsp_session_on()) || jsp_sup4_chosen(0) < 0 || jsp_sup4_chosen(1) < 0 || !ok(lay)) return;
    const uint32_t list = vm_read32(lay + 0x14); if (!ok(list) || vm_read32(list + 0xC) != 67u) return;   /* both have 67 panes */
    const uint32_t arr = vm_read32(list + 8); if (!ok(arr)) return;
    Row* w = nullptr; uint32_t root = 0;
    for (uint32_t i = 0; i < 67u && !w; i++) { const uint32_t p = vm_read32(arr + i * 4); char nm[48]; name_of(p, nm, 48);
        if (!std::strcmp(nm, g_bar.words[0].name)) w = &g_bar; else if (!std::strcmp(nm, g_vs.words[0].name)) w = &g_vs;
        if (w) root = vm_read32(p + 4); }
    const uint32_t tb = w && ok(root) ? vm_read32(root + 0xE8) : 0; if (!ok(tb) || vm_read32(tb) != kTable) return;
    if (tb != w->table || vm_read32(tb + 8) != w->array) { w->array = 0; if (!build(ctx, *w, root)) return; }
    frame(ctx, *w);
}
/* The parts that own the faces put them on their panes: Stage Select's bar (func_00274BF0, pictures at +0x50), the VS screen's portraits (func_002F0E84, +0x178). */
extern "C" void jsp_sup4_bar_enter(ppu_context* ctx) { const uint32_t p = (uint32_t)ctx->gpr[3]; if (ok(p)) g_bar.pictures = vm_read32(p + 0x50); }
extern "C" void jsp_sup4_bar_leave(ppu_context*) {}
extern "C" void jsp_sup4_vs_enter(ppu_context* ctx) { const uint32_t p = (uint32_t)ctx->gpr[3]; if (ok(p)) g_vs.pictures = vm_read32(p + 0x178); }
extern "C" void jsp_sup4_vs_leave(ppu_context*) {}
#endif   // JSP_US_CODE
