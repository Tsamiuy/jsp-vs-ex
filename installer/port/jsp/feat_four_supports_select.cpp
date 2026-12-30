/* Four Supports on Character Select (Free For All): every fighter box has its own Support box right under it.
 *
 * The game has one Support slot per side (slots 4 and 5) with one box each. Its cursor table already has two cells per
 * Support slot (2 and 3, 6 and 7), one under each fighter box, both leading to the same slot. Here the second cell stands for a
 * second Support: while a cursor is on it, the game's slot holds the second Support's record and the game's box stands on the
 * right; the other record is kept here and a copy of the box shows it on the left. So everything the game does with a slot
 * (opening the list, picking, random, the lit frame) works for both without the game knowing.
 *
 *   - records: the game's own at 0x009540E8 + 0x2C * slot and the screen's at +0x3C + 0x2C * slot: {locked, mode (0 picked,
 *     1 random, 2 none), character, side, controller, ...}
 *   - cursor: screen +0x3C8 + 0x1C * player: +4 the cell table, +8 the cell
 *   - a box is a run of records in the child table of the layout's root; the copies are added at its end and take the look of
 *     their sources every frame (feat notes: a copy does not run animations by itself)
 *   - names are text boxes; the screen is given two more when it makes its own (func_00329D6C)
 *
 * US disc addresses. Offline only. FOUR_SUPPORTS=0 turns it off. */
#include "jsp_region.h"
#if JSP_US_CODE   // addresses and functions of the US disc; its callers reach it through weak symbols
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "ppu_recomp.h"
#include "jsp_pane_copy.h"
extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" __attribute__((weak)) int jsp_ffa_on(void);
extern "C" int jsp_on_charsel(void);
extern "C" uint32_t jsp_cs_screen(void);
extern "C" int jsp_cs_is_3v3(void);
void jsp_sup4_row_layout(ppu_context* ctx, uint32_t lay);   /* feat_four_supports_rows.cpp */

namespace {
using namespace jsp_pane;
constexpr uint32_t kRecords = 0x009540E8u, kRecord = 0x2Cu;
bool on()
{
    static const bool off = [] { const char* e = std::getenv("FOUR_SUPPORTS"); return e && e[0] == '0'; }();
    return !off && jsp_ffa_on && jsp_ffa_on() && !jsp_cs_is_3v3() && !(jsp_session_on && jsp_session_on());
}
/* ---- the picks ---- */
uint32_t g_other[2][11];             /* per side: the record that is not in the game's slot now */
bool g_have = false;
int g_half[2] = { 0, 0 };            /* what the game's slot holds: 0 the left fighter's Support (the game's own), 1 the right one's */
int g_chosen_skill[2] = { 0, 0 };     /* and which of the character's Support skills (record +0x24) */
int g_chosen[2] = { -1, -1 };        /* the right ones' characters for the match, settled when the screen is left */
bool g_leaving = false;

void first_time()
{
    if (g_have) return;
    for (uint32_t s = 0; s < 2; s++) { for (uint32_t o = 0; o < 11; o++) g_other[s][o] = vm_read32(kRecords + kRecord * (4 + s) + 4 * o); g_other[s][0] = 0; g_other[s][1] = 1; }
    g_have = true;
}
void swap(ppu_context* ctx, uint32_t screen, int s)
{
    const uint32_t a = kRecords + kRecord * (uint32_t)(4 + s), b = screen + 0x3Cu + kRecord * (uint32_t)(4 + s);
    for (uint32_t o = 0; o < 11; o++) { const uint32_t w = vm_read32(a + 4 * o); vm_write32(a + 4 * o, g_other[s][o]); if (ok(screen)) vm_write32(b + 4 * o, g_other[s][o]); g_other[s][o] = w; }
    g_half[s] ^= 1;
    if (ok(screen)) gcall(ctx, func_0019A3D0, screen, (uint32_t)(4 + s), 1, 0);   /* the box again: name, "Support" sign, lock */
    std::printf("[sup4sel] side %d: the box now holds the %s Support (mode %u, character %u)\n", s, g_half[s] ? "right" : "left", vm_read32(a + 4), vm_read32(a + 8)); std::fflush(stdout);
}
int random_pick(ppu_context* ctx, uint32_t obj, int s)   /* the game's own choice; not the character the other side's second Support has */
{
    int c = -1;
    for (int k = 0; k < 8; k++) { c = (int)gcall(ctx, func_001882D4, obj, (uint32_t)(4 + s)); if (!s || c != g_chosen[0]) break; }
    return c;
}
uint32_t cell(uint32_t screen, uint32_t player) { return vm_read32(screen + 0x3C8u + 0x1Cu * player + 8); }

/* The game's box goes where a cursor is. When the cursor leaves it for a fighter it stays: what still fades out belongs to it.
 * Done as soon as a cursor has moved, before the game lights the box in that frame. */
void follow(ppu_context* ctx, uint32_t screen)
{
    if (g_leaving) return;
    for (uint32_t s = 0; s < 2; s++) {
        const uint32_t left = 2 + 4 * s, a = cell(screen, 0), b = cell(screen, 1);
        const int want = a == left + 1 || b == left + 1 ? 1 : a == left || b == left ? 0 : g_half[s];
        if (want != g_half[s]) swap(ctx, screen, (int)s); }
}

/* ---- the boxes ---- */
enum Kind { SHIFT, TURN, TEXT, BAR, LIGHT_BAR };
struct Piece { uint32_t src = 0, copy = 0; Kind kind = SHIFT; uint32_t parent = 0; float base[4] = { 0, 0, 1, 1 }, wrote[4] = { 0, 0, 0, 0 }; bool have = false; };
struct Side { Piece p[24]; int n = 0; int frame = -1, light = -1; uint32_t face = 0, sign = 0, text = 0; };
Side g_side[2];
uint32_t g_table = 0, g_array = 0;
uint32_t g_over_from = 0, g_over_end = 0, g_over_by = 0;   /* the game's records that belong over everything, and how far they move */
float tune(const char* k, float d) { const char* e = std::getenv(k); return e ? (float)std::atof(e) : d; }

Piece& add(Side& sd, uint32_t src, Kind k, uint32_t parent = 0) { static Piece none; if (sd.n >= 24) return none; Piece& p = sd.p[sd.n++]; p = Piece(); p.src = src; p.kind = k; p.parent = parent; return p; }

/* What the game draws over all the boxes comes last in its list: the letters and the bursts of a pick, and the shadow while the list
 * of characters is open. These get their names only after the first frames. They have to lie over the added boxes too, so each moves
 * behind them; and a Support box's own ones go where that box goes. */
void over_all()
{
    for (uint32_t q = g_over_from; q < g_over_end; q++) {
        const uint32_t from = g_array + q * 12, pn = vm_read32(from + 4); char nm[48]; int s = 0; if (!ok(pn)) continue;
        name_of(pn, nm, 48); if (!nm[0]) continue;
        std::memcpy(vm_base + from + g_over_by * 12, vm_base + from, 12); std::memset(vm_base + from, 0, 12);
        Kind k = SHIFT; bool ours = false;
        if (std::sscanf(nm, "p_don_%d", &s) == 1) { s -= 4; ours = true; }
        else if (std::sscanf(nm, "p_support_waku_effect_%d", &s) == 1 || std::sscanf(nm, "p_support_waku_hilight_%d", &s) == 1) { k = TURN; ours = true; }
        if (ours && s >= 0 && s < 2) add(g_side[s], pn, k);
        else if (!std::strncmp(nm, "p_window_shadow", 15)) { std::printf("[sup4sel] effects and shadow lie over the added boxes\n"); std::fflush(stdout); }
    }
}
bool build(ppu_context* ctx, uint32_t root)
{
    const uint32_t tb = vm_read32(root + 0xE8); if (!ok(tb) || vm_read32(tb) != kTable) return false;
    const uint32_t a = vm_read32(tb + 8), n = vm_read32(tb + 0xC) >> 16; if (!ok(a) || n < 100 || n > 600) return false;
    uint32_t recs[2][8][3], over = 0; int nr[2] = { 0, 0 };
    for (int s = 0; s < 2; s++) {
        Side& sd = g_side[s]; sd = Side();
        char ca[16], mask[24], face[32], sign[32], light[32], text[32], ico[32], lock[24];
        std::snprintf(ca, 16, "_ca_%03d", 4 + s); std::snprintf(mask, 24, "p_support_mask_%03d", s); std::snprintf(face, 32, "p_rgb8_256_chara_ico_%03d", 4 + s); std::snprintf(sign, 32, "p_support_defolt_%03d", s);
        std::snprintf(light, 32, "p_support_light_%03d", s); std::snprintf(text, 32, "_f_c_cl00_003_%03d", s); std::snprintf(ico, 32, "p_player_ico_tx_%03d", 4 + s); std::snprintf(lock, 24, "p_locked_%03d", 4 + s);
        bool in = false; int quads = 0;
        auto copied = [&](uint32_t q, Kind k) { Piece& p = add(sd, vm_read32(a + q * 12) ? vm_read32(a + q * 12) : vm_read32(a + q * 12 + 4), k); p.copy = copy_tree(ctx, p.src, root, 0);
            uint32_t* r = recs[s][nr[s]++]; const bool t = vm_read32(a + q * 12) != 0; r[0] = t ? p.copy : 0; r[1] = t ? 0 : p.copy; r[2] = vm_read32(a + q * 12 + 8); return p.copy; };
        for (uint32_t q = 0; q < n; q++) {
            const uint32_t t = vm_read32(a + q * 12), p = vm_read32(a + q * 12 + 4);
            if (in && ok(t) && !p) { if (quads++ == 0) copied(q, BAR); else { copied(q, TURN); sd.frame = sd.n - 1; } continue; }
            if (!ok(p)) continue;
            char nm[48]; name_of(p, nm, 48);
            if (!std::strcmp(nm, ca)) { in = true; copied(q, SHIFT); }
            else if (!std::strcmp(nm, mask)) copied(q, TURN);
            else if (!std::strcmp(nm, face)) sd.face = copied(q, SHIFT);
            else if (!std::strcmp(nm, sign)) sd.sign = copied(q, SHIFT);
            else if (!std::strcmp(nm, text)) sd.text = copied(q, TEXT);
            else if (!std::strcmp(nm, light)) { add(sd, p, TURN); sd.light = sd.n - 1;
                const uint32_t lt = vm_read32(p + 0xE8), la = ok(lt) ? vm_read32(lt + 8) : 0, ln = ok(lt) ? vm_read32(lt + 0xC) >> 16 : 0;
                for (uint32_t r = 0; ok(la) && r < ln && r < 32; r++) for (uint32_t k = 0; k < 2; k++) { const uint32_t c = vm_read32(la + r * 12 + 4 * k); if (!ok(c)) continue;
                    name_of(c, nm, 48); if (!std::strncmp(nm, "_a_support_light_00", 19)) add(sd, c, LIGHT_BAR, p); } }
            else if (!std::strcmp(nm, ico)) add(sd, p, SHIFT);
            else if (!std::strcmp(nm, lock)) { add(sd, p, SHIFT); in = false; if (q >= over) over = q + 1; }
        }
        if (nr[s] != 7 || sd.frame < 0 || !sd.face || !sd.sign || !sd.text) { std::printf("[sup4sel] side %d: %d pieces of 7 found, left as it is\n", s, nr[s]); std::fflush(stdout); return false; }
    }
    const uint32_t a2 = gcall(ctx, func_00717C2C, (2 * n - over + 16u) * 12u + 4u); if (!ok(a2)) return false;
    std::memcpy(vm_base + a2, vm_base + a, n * 12u);
    uint32_t at = n;
    for (int s = 0; s < 2; s++) for (int k = 0; k < 7; k++, at++) { uint32_t w = recs[s][k][2]; const bool mask = (w >> 16) != 0; if (mask) w = ((at + 2u) << 16) | (w & 0xFFFFu);   /* a mask holds up to this record: the face, then an empty one */
        vm_write32(a2 + at * 12, recs[s][k][0]); vm_write32(a2 + at * 12 + 4, recs[s][k][1]); vm_write32(a2 + at * 12 + 8, w);
        if (k == 3) { at++; vm_write32(a2 + at * 12, 0); vm_write32(a2 + at * 12 + 4, 0); vm_write32(a2 + at * 12 + 8, 0); } }
    g_over_from = over; g_over_end = n; g_over_by = at - over; std::memset(vm_base + a2 + at * 12, 0, (n - over) * 12); at += n - over;   /* room for them, see over_all() */
    vm_write32(tb + 8, a2); vm_write32(tb + 0xC, (at << 16) | (vm_read32(tb + 0xC) & 0xFFFFu));
    g_table = tb; g_array = a2;
    std::printf("[sup4sel] two more Support boxes: records %u to %u\n", n, at - 1); std::fflush(stdout);
    return true;
}
/* where a piece stands for the left (0) or the right (1) box, from its own place in the game's layout */
void pose(const Side& sd, const Piece& p, int half, float* o)
{
    static const float dx = tune("SUP4_DX", 289.0f), ts = tune("SUP4_TEXT", 0.62f), tx = tune("SUP4_TX", -45.0f), ty0 = tune("SUP4_TY0", -16.0f), ty1 = tune("SUP4_TY1", 11.0f), bs = tune("SUP4_BAR", 0.46f), bh = tune("SUP4_BARH", 0.7f), by0 = tune("SUP4_BY0", -18.0f), by1 = tune("SUP4_BY1", 9.0f);
    const float* b = p.base; const float* f = sd.p[sd.frame].base; const float cx = f[0] + 86.0f, cy = f[1] + 31.5f;
    for (int k = 0; k < 4; k++) o[k] = b[k];
    const float lx = sd.light >= 0 ? sd.p[sd.light].base[0] : 0, ly = sd.light >= 0 ? sd.p[sd.light].base[1] : 0;
    switch (p.kind) {
    case SHIFT: if (half) o[0] += dx; break;
    case TURN: if (half) { o[0] = 2 * cx - b[0] + dx; o[1] = 2 * cy - b[1]; o[2] = -b[2]; o[3] = -b[3]; } break;
    case TEXT: o[0] += tx; o[1] += half ? ty1 : ty0; o[2] *= ts; o[3] *= ts; break;
    case BAR: o[2] *= half ? -bs : bs; o[3] *= bh; o[1] += half ? by1 : by0; o[0] += half ? 168.0f : 5.0f; break;
    case LIGHT_BAR: { const float wx = lx + b[0], wy = ly + b[1], x = half ? wx + 168.0f + 6.0f * bs : wx + 5.0f, y = wy + (half ? by1 : by0) + 29.0f * (1.0f - bh), sx = half ? -bs : bs, sy = b[3] * bh;
        /* like the bar, but it hangs on the light, which is turned round with the box */
        if (half) { o[0] = 2 * cx - lx + dx - x; o[1] = 2 * cy - ly - y; o[2] = -sx; o[3] = -sy; } else { o[0] = x - lx; o[1] = y - ly; o[2] = sx; o[3] = sy; } break; } }
}
/* A piece's children as they stand when nothing moves. The game's animations swap and fade them when a slot gets a character;
 * the copy shows the other record, so it does not follow those. */
void rest(uint32_t pn, uint32_t shape)
{
    const uint32_t tb = vm_read32(pn + 0xE8), n = ok(tb) && vm_read32(tb) == kTable ? vm_read32(tb + 0xC) >> 16 : 0, a = n ? vm_read32(tb + 8) : 0;
    for (uint32_t r = 0; ok(a) && r < n && r < 16; r++) for (uint32_t k = 0; k < 2; k++) { const uint32_t c = vm_read32(a + r * 12 + 4 * k); if (!ok(c)) continue;
        wf(c + 0x98, 0); wf(c + 0xA4, 0); wf(c + 0x90, 1); wf(c + 0xA0, 1);
        for (uint32_t o = 0xB4; o < 0xC4; o += 4) wf(c + o, 1); for (uint32_t o = 0xC4; o < 0xD4; o += 4) wf(c + o, 0);
        if (vm_read32(c) == kNode) vm_write32(c + 0xE4, shape); else rest(c, shape); }
}
void put(uint32_t pn, const float* o) { wf(pn + 0x98, o[0]); wf(pn + 0xA4, o[1]); wf(pn + 0x90, o[2]); wf(pn + 0xA0, o[3]); }

void frame(ppu_context* ctx, uint32_t lay, uint32_t screen)
{
    for (int s = 0; s < 2; s++) {
        Side& sd = g_side[s];
        for (int k = 0; k < sd.n; k++) { Piece& p = sd.p[k]; const float now[4] = { rf(p.src + 0x98), rf(p.src + 0xA4), rf(p.src + 0x90), rf(p.src + 0xA0) };
            if (!p.have || std::memcmp(now, p.wrote, sizeof now)) { std::memcpy(p.base, now, sizeof now); p.have = true; } }   /* the game (its animations) wrote a new place */
        for (int k = 0; k < sd.n; k++) { Piece& p = sd.p[k]; float o[4];
            if (p.copy) { const bool still = p.copy == sd.face || p.copy == sd.sign; mirror(p.src, p.copy, still ? 9 : 0); if (still) rest(p.copy, p.copy == sd.face ? 0x002A0000u : 0x00230000u); pose(sd, p, g_half[s] ^ 1, o); put(p.copy, o); }
            pose(sd, p, g_half[s], o); put(p.src, o); for (int q = 0; q < 4; q++) p.wrote[q] = o[q]; }
        /* what the copy shows: the other record */
        const uint32_t mode = g_other[s][1], chr = g_other[s][2]; const bool random = mode == 1 || chr == 0x1F4;
        const uint32_t ft = vm_read32(sd.face + 0xE8), fa = ok(ft) ? vm_read32(ft + 8) : 0, chara = ok(fa) ? vm_read32(fa + 4) : 0, arc = vm_read32(screen + 0x3F8);
        const uint32_t buf = (uint32_t)(ctx->gpr[1] - 0x300u) & ~0xFu;   /* below this frame, above the called functions' */
        if (ok(chara) && ok(arc) && ok(buf)) { char nm[48]; std::snprintf(nm, sizeof nm, "_rgb8_256_chara_ico_%03d.png", random ? (s ? 306 : 304) : chr >= 500 ? 305 : (int)chr); std::memcpy(vm_base + buf, nm, std::strlen(nm) + 1);
            const uint32_t tex = gcall(ctx, func_0051C0D8, arc, buf); if (ok(tex)) gcall(ctx, func_00333FE0, chara, tex); }
        vm_write32(sd.sign + 0x100, (vm_read32(sd.sign + 0x100) & ~1u) | (random ? 1u : 0u));
        const uint32_t holder = vm_read32(screen + 0x28); if (!ok(holder)) continue;
        const uint32_t boxes = vm_read32(holder + 0x18), nb = vm_read32(holder + 0x1C) & 0x7FFFFFFFu; if (nb != 16 || !ok(boxes)) continue;
        const uint32_t box = vm_read32(boxes + 4u * (uint32_t)(14 + s)), like = vm_read32(boxes + 4u * (uint32_t)(4 + s)), e = vm_read32(kToc - 0x2CC4u) + 16u * (uint32_t)(4 + s); if (!ok(box) || !ok(like)) continue;
        for (uint32_t o = 0x20; o < 0x58; o += 4) vm_write32(box + o, vm_read32(like + o));
        const uint32_t names = gcall(ctx, func_00339E18, 0), str = random ? gcall(ctx, func_0033A100, names) : gcall(ctx, func_0033A1A0, names, chr);
        const uint32_t align = vm_read32(e + 8);
        gcall(ctx, func_0032A248, box, align); gcall(ctx, func_0032A05C, box, align);
        gcall(ctx, func_0033CA68, box, sd.text, lay + 0x1C, lay + 0x1C); gcall(ctx, func_0033C2BC, box, 0);
        gcall(ctx, func_0033A918, box, str);
    }
}
uint32_t find_root(uint32_t lay)
{
    const uint32_t list = ok(lay) ? vm_read32(lay + 0x14) : 0; if (!ok(list)) return 0;
    const uint32_t arr = vm_read32(list + 8), cnt = vm_read32(list + 0xC); if (cnt < 200u || cnt > 400u || !ok(arr)) return 0;
    for (uint32_t i = 0; i < cnt; i++) { char n[48]; const uint32_t p = vm_read32(arr + i * 4); name_of(p, n, 48); if (!std::strcmp(n, "p_support_mask_000")) return vm_read32(p + 4); }
    return 0;
}
thread_local uint32_t t_screen = 0, t_player = 0, t_dir = 0, t_cell = 0, t_order = 0, t_who = 0, t_was = 0;
}

/* Once a frame for every layout, after its animations. */
void jsp_sup4_select_layout(ppu_context* ctx, uint32_t lay)
{
    const uint32_t screen = jsp_cs_screen(); if (!on()) return;
    if (!ok(screen)) { jsp_sup4_row_layout(ctx, lay); return; }
    const uint32_t holder = vm_read32(screen + 0x28); if (!ok(holder) || vm_read32(holder + 4) != lay) return;
    const uint32_t root = find_root(lay); if (!ok(root)) return;
    first_time();
    const uint32_t tb = vm_read32(root + 0xE8);
    if (tb != g_table || vm_read32(tb + 8) != g_array) { g_array = 0; if (!build(ctx, root)) return; }
    { static const bool lg = std::getenv("FOUR_SUP_CSLOG") != nullptr; static uint32_t c0 = 99, c1 = 99; const uint32_t a = cell(screen, 0), b = cell(screen, 1);
      if (lg && (a != c0 || b != c1)) { c0 = a; c1 = b; std::printf("[sup4sel] screen %08X cells %u %u leaving %d\n", screen, a, b, g_leaving); std::fflush(stdout); } }
    over_all();
    follow(ctx, screen);
#if JSP_EXPERIMENTS
    /* FOUR_SUP_P2BLUE=1 (test): Player 2 plays the top right fighter, the CPU the bottom left one, which the settings windows do not offer. */
    { static const bool p2 = [] { const char* e = std::getenv("FOUR_SUP_P2BLUE"); return e && e[0] == '1'; }();
      const uint32_t bases[3] = { kRecords, screen + 0x3Cu, screen + 0x16Cu }; if (p2) for (const uint32_t base : bases) { vm_write32(base + kRecord + 0x10, 1); if (vm_read32(base + kRecord * 2 + 0x10) == 1) vm_write32(base + kRecord * 2 + 0x10, 2); } }
#endif
    frame(ctx, lay, screen);
}
/* The player state machine of the screen ran (obj): +0x4C = 3 while the players choose, something else (5, 7) from the moment the screen is left. */
void jsp_sup4_select_state(ppu_context* ctx, uint32_t obj)
{
    if (!on() || !ok(obj) || !g_have) return;
    { static const bool lg = std::getenv("FOUR_SUP_CSLOG") != nullptr; static uint32_t w[4]; const uint32_t n[4] = { vm_read32(obj + 0x4C), vm_read32(obj + 0x50), vm_read32(obj + 0x60), vm_read32(obj + 0x74) };
      if (lg && std::memcmp(w, n, sizeof w)) { std::memcpy(w, n, sizeof w); std::printf("[sup4sel] state %u %u, players %u %u\n", n[0], n[1], n[2], n[3]); std::fflush(stdout); } }
    const bool leaving = vm_read32(obj + 0x4C) != 3 || (vm_read32(obj + 0x60) == 4 && vm_read32(obj + 0x74) == 4);   /* or both players are ready */
    if (leaving && !g_leaving) {
        for (int s = 0; s < 2; s++) if (g_half[s]) swap(ctx, jsp_cs_screen(), s);
        for (int s = 0; s < 2; s++) { const bool own = g_other[s][1] == 0 && g_other[s][2] < 0x1F4; g_chosen_skill[s] = own && g_other[s][9] < 4 ? (int)g_other[s][9] : 0; g_chosen[s] = own ? (int)g_other[s][2] : random_pick(ctx, obj, s); }
        std::printf("[sup4sel] left (%u, %u): the right-hand fighters' Supports are %d and %d\n", vm_read32(obj + 0x4C), vm_read32(obj + 0x50), g_chosen[0], g_chosen[1]); std::fflush(stdout); }
    g_leaving = leaving;
}
/* the character of side s's second Support for the match, -1 = none */
int jsp_sup4_chosen_skill(int s) { return on() && s >= 0 && s < 2 ? g_chosen_skill[s] : 0; }
int jsp_sup4_chosen(int s) { return on() && s >= 0 && s < 2 ? g_chosen[s] : -1; }

/* func_0019ACA4(screen): does what +0x30 asks for; 1 = put the cursor of player +0x34 on slot +0x38, 17 = after a pick: the next slot.
 * The game takes the slot's first cell. After the left Support the right one follows, unless it has its character already;
 * and a cursor that stays on its slot stays on its half. */
extern "C" void jsp_sup4_order_enter(ppu_context* ctx)
{
    t_order = (uint32_t)ctx->gpr[3]; if (!ok(t_order)) { t_order = 0; return; }
    t_who = vm_read32(t_order + 0x34); t_was = t_who < 2 ? cell(t_order, t_who) : 99u;
    static const bool lg = std::getenv("FOUR_SUP_CSLOG") != nullptr;
    if (lg && vm_read32(t_order + 0x30) && vm_read32(t_order + 0x30) != 2) { std::printf("[sup4sel] order %u player %u slot %u, cell %u\n", vm_read32(t_order + 0x30), t_who, vm_read32(t_order + 0x38), t_was); std::fflush(stdout); }
    { const uint32_t what = vm_read32(t_order + 0x30); if (what != 1 && what != 17) t_order = 0; }
}
extern "C" void jsp_sup4_order_leave(ppu_context* ctx)
{
    while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = nullptr; f(ctx); }
    if (!t_order || t_who > 1 || t_was > 7 || !(t_was & 2u) || !g_array || !on()) return;
    const uint32_t slot = vm_read8(vm_read32(t_order + 0x3C8u + 0x1Cu * t_who + 4) + 5 * cell(t_order, t_who) + 4), s = t_was >> 2;
    uint32_t to = 99;
    if (slot == 4 + s) to = t_was;
    else if (!(t_was & 1u) && slot != (s ? 3u : 1u) && g_other[s][1] == 1) to = t_was + 1;
    if (to < 8) vm_write32(t_order + 0x3C8u + 0x1Cu * t_who + 8, to);
    if (t_order == jsp_cs_screen() && g_have) follow(ctx, t_order);
}
/* func_001990AC(screen, player, direction): moves a player's cursor to another box (0 up, 1 down, 2 left, 3 right; -1 only
 * looks whether the other player stands there). Left and right on a Support box go to the other Support box. */
extern "C" void jsp_sup4_cursor_enter(ppu_context* ctx) { t_screen = (uint32_t)ctx->gpr[3]; t_player = (uint32_t)ctx->gpr[4]; t_dir = (uint32_t)ctx->gpr[5]; t_cell = ok(t_screen) && t_player < 2 ? cell(t_screen, t_player) : 99u; }
extern "C" void jsp_sup4_cursor_leave(ppu_context* ctx)
{
    while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = nullptr; f(ctx); }   /* the function's last part is a jump: let it finish first */
    static const bool lg = std::getenv("FOUR_SUP_CSLOG") != nullptr;
    if (lg) { std::printf("[sup4sel] cursor: screen %08X (%08X) player %u direction %d, cell %u -> %u (on %d, copies %d)\n", t_screen, jsp_cs_screen(), t_player, (int)t_dir, t_cell, ok(t_screen) && t_player < 2 ? cell(t_screen, t_player) : 99u, on(), g_array != 0); std::fflush(stdout); }
    if (!on() || t_cell > 7 || !g_array || t_screen != jsp_cs_screen()) return;
    if (!(t_cell & 2u)) { if (g_have) follow(ctx, t_screen); return; }
    const uint32_t at = t_screen + 0x3C8u + 0x1Cu * t_player + 8, now = vm_read32(at);
    uint32_t to = now;
    if ((t_dir == 2 || t_dir == 3) && now == t_cell) to = now ^ 1u;
    if (to == now) { if (g_have) follow(ctx, t_screen); return; }
    vm_write32(at, to); if (g_have) follow(ctx, t_screen);
    gcall(ctx, func_00198B04, t_screen, t_player); gcall(ctx, func_00197C4C, t_screen);
    const uint32_t snd = gcall(ctx, func_004874FC, 0); gcall(ctx, func_004897A8, snd, 0, 4, 0);
}
/* func_00329D6C(holder, n): a screen makes its text boxes. Character Select (n = 14) gets two more for the two names. */
extern "C" void jsp_sup4_boxes_enter(ppu_context* ctx) { if (ctx->lr >= 0x00197B24u && ctx->lr < 0x00197C4Cu && ctx->gpr[4] == 14 && on()) ctx->gpr[4] = 16; }
extern "C" void jsp_sup4_boxes_leave(ppu_context*) {}
#endif   // JSP_US_CODE
