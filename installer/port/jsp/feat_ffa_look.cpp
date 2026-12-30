/* Free For All's own look: every player has a colour of their own (red, blue, yellow, green, and with six players purple and orange) in place of the two team
 * colours, on Character Select, on Stage Select, on the VS screen and in the match.
 *
 * How: the game draws a box, a bar or a plate of a team from a red picture or from a blue one. The renderer asks this file
 * for every interface draw (g_rsx_ui_tex, toolkit patch 8116) which picture to use, with the draw's place on the screen.
 * When the picture is one of the game's team pictures (known by its bytes), the draw gets a copy of the picture in that
 * player's colour. The copies are made at run time from the game's own bytes, so no art is shipped, and the game's own
 * pictures stay as they are.
 *
 *   FFA_LOOK=0         off: the game's two team colours
 *   FFA_LOOK_LOG=1     the copies as they are made
 * Addresses, pane names and picture bytes are for the US disc. */
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#ifdef _WIN32
#include <windows.h>
#endif
#include "feat_box_shapes.h"
#include "ppu_recomp.h"
#include "jsp_region.h"
#if JSP_US_CODE

extern "C" uint32_t (*g_rsx_ui_tex)(uint32_t rt_off, const float* box, uint32_t ea, uint32_t w, uint32_t h, uint32_t fmt, uint32_t mips, uint32_t pitch);   /* rsx_d3d12_backend.c */
extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" int jsp_ffa_on(void);   /* feat_ffa.cpp: the mode is chosen */
extern "C" int jsp_ffa_own_unit(void);   /* feat_ffa.cpp: the battle unit of the (first) player, -1 = none */
extern "C" int jsp_ffa_seen_unit(int u);    /* feat_ffa_watch.cpp: whose HUD that player sees */
extern "C" int jsp_ffa_player_unit(int n);   /* feat_ffa.cpp: the unit of player 0 or 1 when two people play, else -1 */
extern "C" int jsp_ffa_burst_owner(void);       /* feat_ffa.cpp: whose Burst runs, or ran last */
extern "C" int ffa_gauge_row(float cy);          /* feat_ffa_gauge.cpp: the arc at this height, 0 to 2 */
extern "C" int ffa_gauge_bar_row(float cy);      /* the row of KO bars at this height */
extern "C" int ffa_bars_third(uint32_t ea);      /* feat_ffa_bars.cpp: a picture of the third row's bars: its side, else -1 */
extern "C" int jsp_ffa_six(void);                /* feat_ffa.cpp: six players */
extern "C" int jsp_cs_is_3v3(void);              /* jsp_game.cpp: six fighters, in this mode or in a 3 vs 3 */
extern "C" int ffa_gauge_on(void);
extern "C" int jsp_on_stagesel(void);
extern "C" int jsp_on_charsel(void);
extern "C" int jsp_fight_hud_up(void);
extern "C" int jsp_main_list_open(void);
__attribute__((weak)) int jsp_sup4_intro_side();   /* feat_four_supports_intro.cpp: the side whose extra Support has its intro now, -1 = none */

namespace {
bool env_is(const char* n, char v) { const char* e = std::getenv(n); return e && e[0] == v; }
uint32_t name_hash(const char* n) { uint32_t h = 1; for (; *n; n++) h = (h + (uint8_t)*n) * 0x89u; return h; }   /* the game's hash of a pane name */
/* ---- which picture is what ----
 * The game's team pictures, known by their bytes (FNV-1a over the whole picture; US disc). With other pictures nothing is
 * recoloured. Where a picture belongs to one place only, the colour is in the list; where two players share it, the place decides. */
enum Colour { RED = 0, BLUE, YELLOW, GREEN, PALE, GREY, PURPLE, ORANGE, PALE_BOX, PLAIN_BOX, kColours, KEEP = 100, BOX_TOP, BOX_BOTTOM, BAR_LEFT, BAR_RIGHT, ROW_LEFT, ROW_RIGHT, INTRO, WORD, OWN_RED, OWN_BLUE, MATE_RED, MATE_BLUE, HALF_RED, HALF_BLUE, HALF_WORD, ARC, MARK_LEFT, MARK_RIGHT, ASK_RED, ASK_BLUE, BURST_RED, BURST_BLUE, SUP_RED, SUP_BLUE, LINE_RED, LINE_BLUE, SBAR_RED, SBAR_BLUE, PLACE_0, PLACE_1, PLACE_2, PLACE_3, PLACE_4, PLACE_5, PART_TOP, PART_BOTTOM, CURSOR, SHAPE };   /* PLACE_4 / 5: the third of the red / the blue side */
struct Art { uint16_t w, h; uint8_t fmt; uint32_t fnv; int rule; };
const Art kArt[] = {
    /* Character Select: a box's frame and name plate (top left red stays), the Supports' frames and plates */
    { 275, 215, 0xA3, 0x527326C6u, PART_TOP }, { 275, 215, 0xA3, 0xC131AE84u, YELLOW }, { 275, 215, 0xA3, 0xB709DA50u, PART_BOTTOM },
    { 261, 40, 0xA8, 0xD9C6E2E9u, PART_TOP }, { 261, 40, 0xA8, 0x1C1B5DC5u, YELLOW }, { 261, 40, 0xA8, 0x78F7DAB5u, PART_BOTTOM },
    { 172, 63, 0xA3, 0x5B6D61C3u, SUP_RED }, { 172, 63, 0xA3, 0x7DE3A37Fu, SUP_BLUE }, { 256, 35, 0xA8, 0x8F06562Fu, LINE_RED }, { 256, 35, 0xA8, 0xF72BFE2Bu, LINE_BLUE },
    /* nobody picked yet: the silhouettes (fighters red and blue, the second Support) */
    { 256, 220, 0xA5, 0xFCD4D1FAu, BOX_TOP }, { 256, 220, 0xA5, 0x11596984u, BOX_BOTTOM }, { 256, 220, 0xA5, 0xF7ADD67Du, SUP_RED }, { 256, 220, 0xA5, 0x853C458Au, SUP_BLUE },
    /* the cursor is yellow in the game; here yellow is a player, so the cursor is white */
    { 275, 215, 0xA8, 0x36BF835Au, PALE }, { 275, 215, 0xA8, 0x2714064Fu, CURSOR }, { 261, 40, 0xA8, 0xD9DC0927u, PALE }, { 261, 40, 0xA8, 0x5E2E3FDCu, CURSOR },
    { 172, 63, 0xA8, 0x053F7E93u, PALE }, { 175, 62, 0xA6, 0x1D328119u, PALE }, { 276, 215, 0xA6, 0xB0DDDF1Eu, CURSOR }, { 290, 225, 0xA6, 0xDCF42239u, CURSOR },
    { 320, 70, 0xA6, 0x9FF5EA37u, PALE }, { 170, 64, 0xA6, 0x5F7D1A87u, PALE }, { 230, 100, 0xA8, 0xB943E19Cu, PALE }, { 400, 300, 0xA6, 0x5C83214Au, PALE },
    { 194, 134, 0xA8, 0x51FE1D28u, SHAPE },                        /* the shape a portrait is cut to */
    /* Stage Select's row of fighters: frames, the Supports' frames and lines, the two backgrounds */
    { 185, 101, 0xA3, 0x3D029506u, BAR_LEFT }, { 185, 101, 0xA3, 0xA7BBD72Cu, BAR_RIGHT }, { 162, 50, 0xA3, 0xB620CC7Du, SBAR_RED }, { 162, 50, 0xA3, 0x344FFB6Eu, SBAR_BLUE }, { 64, 28, 0xA8, 0x7A18F025u, YELLOW },
    { 128, 220, 0xA6, 0xAC72210Du, GREY }, { 128, 220, 0xA6, 0x823A643Bu, GREY },
    /* the VS screen: the flame and the line of a name, the second Support's line */
    { 128, 64, 0x88, 0x12503390u, ROW_LEFT }, { 128, 64, 0x88, 0xBBD6CF03u, ROW_RIGHT }, { 512, 32, 0x88, 0x4A4BA2F0u, ROW_LEFT }, { 512, 32, 0x88, 0x82CA68B7u, ROW_RIGHT },
    { 512, 16, 0x88, 0x9FCB6395u, YELLOW },
    /* the intros' band with a flame */
    { 512, 64, 0x83, 0xB282406Cu, INTRO }, { 512, 64, 0x83, 0x4A784411u, INTRO }, { 256, 32, 0x88, 0x6CC4928Au, WORD }, { 256, 32, 0x88, 0x012803C7u, WORD },
    /* the match: the plate of a floating health bar and the arrow on the round map, one picture per place (side * 3 + place) */
    { 179, 74, 0xA8, 0x387EC86Eu, PLACE_0 }, { 179, 74, 0xA8, 0x18AAFD40u, PLACE_1 }, { 179, 74, 0xA8, 0x102B666Du, PLACE_2 }, { 179, 74, 0xA8, 0xE5A0863Fu, PLACE_3 }, { 179, 74, 0xA8, 0x77D0D9D6u, PLACE_4 }, { 179, 74, 0xA8, 0xBF0E90E0u, PLACE_5 },
    { 16, 16, 0x88, 0x8A4C8637u, PLACE_0 }, { 16, 16, 0x88, 0xEA0B18C4u, PLACE_1 }, { 16, 16, 0x88, 0xFEC27596u, PLACE_2 }, { 16, 16, 0x88, 0x7CB06C24u, PLACE_3 }, { 16, 16, 0x88, 0xF16EAF5Au, PLACE_4 }, { 16, 16, 0x88, 0x076C3BD0u, PLACE_5 },
    /* the match: the player's own bars at the bottom left (plate, health) and the small health bar of the fighter shown next to them */
    { 505, 140, 0xA3, 0xB216B7E3u, OWN_RED }, { 264, 32, 0xA8, 0x6721648Cu, OWN_RED }, { 64, 32, 0x85, 0xEC3F86A7u, MATE_RED },
    { 505, 140, 0xA3, 0x64507628u, OWN_BLUE }, { 264, 32, 0xA8, 0x463D253Eu, OWN_BLUE }, { 64, 32, 0x85, 0xFEA2C1EBu, MATE_BLUE },
    /* two people: the backgrounds of a half (top, bottom) and its "Red Team" / "Blue Team" */
    { 640, 127, 0xA8, 0x0DE7D2E7u, HALF_RED }, { 640, 233, 0xA8, 0x4AC616A9u, HALF_RED }, { 640, 127, 0xA8, 0xB4FCBDE3u, HALF_BLUE }, { 640, 233, 0xA8, 0xE72A978Bu, HALF_BLUE },
    { 640, 233, 0xA8, 0x80859AA8u, HALF_RED }, { 640, 233, 0xA8, 0x7D08CDC6u, HALF_BLUE },     /* the lower one is another picture on the right (red) and on the left (blue) */
    { 256, 32, 0x88, 0xD4D07A69u, HALF_WORD }, { 256, 32, 0x88, 0x71354175u, HALF_WORD },
    /* the match: the Burst gauge (feat_ffa_gauge.cpp): the arc, its two marks; "press R3" (arch, frame); a running Burst's bolts, the plates of its banner
     * and the rays around the screen; some have an own picture in the split screen */
    { 256, 64, 0x88, 0x16B52873u, ARC }, { 256, 64, 0x88, 0x97A26570u, ARC }, { 32, 32, 0x88, 0x65BA39AEu, MARK_LEFT }, { 32, 32, 0x88, 0xFC62DCF4u, MARK_RIGHT },
    { 256, 64, 0x88, 0xC4C38D38u, ASK_RED }, { 256, 64, 0x88, 0x944FB091u, ASK_RED }, { 256, 64, 0x88, 0x166C37DEu, ASK_RED }, { 256, 64, 0x88, 0x5438B123u, ASK_RED }, { 256, 64, 0x88, 0xD719E897u, ASK_BLUE }, { 256, 64, 0x88, 0x984913FDu, ASK_BLUE },
    { 256, 64, 0x88, 0xBBE63362u, ASK_BLUE }, { 256, 64, 0x88, 0xD41EC990u, ASK_BLUE },
    { 252, 83, 0xA8, 0x340C6B5Eu, BURST_RED }, { 252, 83, 0xA8, 0xFE7E6357u, BURST_BLUE }, { 512, 47, 0xA8, 0xCE53925Bu, BURST_RED }, { 512, 47, 0xA8, 0x01AD753Au, BURST_BLUE },
    { 256, 100, 0xA8, 0xFC1F8725u, BURST_RED }, { 256, 100, 0xA8, 0xB281034Cu, BURST_BLUE }, { 582, 328, 0xA6, 0x841191C9u, BURST_RED }, { 582, 328, 0xA6, 0x7E1EB201u, BURST_BLUE },
    /* the marks at the round map's edge for a player outside of it, one picture per place (a small mark on a big clear square) */
    { 256, 256, 0x88, 0x860AA43Au, PLACE_1 }, { 256, 256, 0x88, 0x924F525Eu, PLACE_2 }, { 256, 256, 0x88, 0x2FAF8A16u, PLACE_3 }, { 256, 256, 0x88, 0x16C8815Eu, PLACE_4 }, { 256, 256, 0x88, 0x43D14DFEu, PLACE_5 },
};
constexpr int LOWER_ARC = PALE, THIRD_ARC = GREY;                   /* copies with green on the left and yellow on the right, and with purple and orange */
constexpr int kArtN = (int)(sizeof kArt / sizeof kArt[0]);
uint32_t size_of(uint32_t w, uint32_t h, uint32_t fmt)
{
    const uint32_t f = fmt & 0x9Fu, blocks = ((w + 3) / 4) * ((h + 3) / 4);
    return f == 0x86u ? blocks * 8u : f == 0x87u || f == 0x88u ? blocks * 16u : f == 0x85u ? w * h * 4u : f == 0x83u ? w * h * 2u : 0u;
}
uint32_t fnv1a(const uint8_t* p, uint32_t n) { uint32_t h = 0x811C9DC5u; for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u; return h; }
uint32_t samples(const uint8_t* p, uint32_t n) { uint32_t h = 0x811C9DC5u; for (uint32_t i = 0; i < 64; i++) h = (h ^ p[(uint64_t)i * (n - 1) / 63u]) * 0x01000193u; return h; }
/* the picture's number in kArt, or -1. The whole picture is only read when its samples changed, and again every few seconds:
 * the next match loads its pictures to the same places, a picture may still have been loading, and two that differ in little
 * more than the colour can have the same samples. */
int art_of(uint32_t ea, uint32_t w, uint32_t h, uint32_t fmt)
{
    bool maybe = false;
    for (const Art& a : kArt) if (a.w == w && a.h == h && a.fmt == (fmt & 0xFFu)) { maybe = true; break; }
    if (!maybe) return -1;
    struct Seen { uint32_t s; int art; int tries; unsigned long long t; };
    static std::map<uint64_t, Seen> seen;
    const uint32_t n = size_of(w, h, fmt), s = samples(vm_base + ea, n);
    Seen& e = seen[((uint64_t)ea << 32) | (w << 16) | (h << 8 ^ (fmt & 0xFFu))];
    const unsigned long long now = GetTickCount64();
    if (e.s == s && now - e.t < (e.art >= 0 || e.tries >= 5 ? 3000u : 400u)) return e.art;
    const int was = e.s == s ? e.art : -2;
    e.tries = e.s == s ? e.tries + 1 : 0; e.s = s; e.t = now; e.art = -1;
    const uint32_t f = fnv1a(vm_base + ea, n);
    for (int i = 0; i < kArtN; i++) if (kArt[i].fnv == f && kArt[i].w == w && kArt[i].h == h) { e.art = i; break; }
    if (e.art != was && env_is("FFA_LOOK_LOG", '1')) { std::printf("[ffalook] t=%llu %08X %ux%u %02X sum %08X: %s %d (try %d)\n", now, ea, w, h, fmt & 0xFFu, f, e.art < 0 ? "not in the list" : "picture", e.art, e.tries); std::fflush(stdout); }
    return e.art;
}
/* ---- the recoloured copies ---- */
/* Yellow and green with the depth of the game's red and blue: there a dark place is a deeper colour and a bright one leans to
 * the next (red to orange, blue to light blue). How far a pixel leans is read from the picture and done the same way here:
 * dark gold to yellow, deep green to lime. */
constexpr int SHADED = 10;   /* + YELLOW, GREEN, PURPLE or ORANGE */
void shade(int c, int& r, int& g, int& b)
{
    const float mx = (float)std::max(r, std::max(g, b)), mn = (float)std::min(r, std::min(g, b)), d = mx - mn;
    if (mx <= 0.0f || d <= 0.0f) return;
    float h = mx == (float)r ? 60.0f * (float)(g - b) / d : mx == (float)g ? 120.0f + 60.0f * (float)(b - r) / d : 240.0f + 60.0f * (float)(r - g) / d;
    if (h > 300.0f) h -= 360.0f;
    const float s = d / mx, v = mx / 255.0f, t = std::min(1.0f, std::max(0.0f, h < 120.0f ? h / 45.0f : (225.0f - h) / 45.0f));
    const float H = c == PURPLE ? 268.0f + 22.0f * t : c == ORANGE ? 15.0f + 11.0f * t : c == GREEN ? 132.0f - 46.0f * t : 45.0f + 11.0f * t - 9.0f * std::max(0.0f, 1.0f - v / 0.75f) * s;
    const float V = mx * (1.0f - (c == GREEN ? 0.20f : c == PURPLE ? 0.0f : 0.06f) * (1.0f - t) * s);
    auto part = [&](float n) { const float k = std::fmod(n + H / 60.0f, 6.0f); return (int)std::lround(V * (1.0f - s * std::max(0.0f, std::min(1.0f, std::min(k, 4.0f - k))))); };
    r = part(5.0f); g = part(3.0f); b = part(1.0f);
}
void paint(int c, int& r, int& g, int& b)
{
    static const float kTo[kColours][3] = { { 1.0f, 0.04f, 0.04f }, { 0.05f, 0.30f, 1.0f }, { 1.0f, 0.80f, 0.0f }, { 0.05f, 0.80f, 0.15f }, {}, {}, { 0.62f, 0.14f, 1.0f }, { 1.0f, 0.45f, 0.0f }, {}, {} };
    if (c >= SHADED) { shade(c - SHADED, r, g, b); return; }
    const int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    if (c == PALE) { r = g = b = mx; return; }
    if (c == GREY) { r = g = b = mx * 5 / 8; return; }
    if (mx == 0) return;
    const float s = (float)(mx - mn) / (float)mx; int* o[3] = { &r, &g, &b };
    for (int k = 0; k < 3; k++) *o[k] = (int)std::lround((float)mx * (1.0f - s + s * kTo[c][k]));
}
uint16_t paint565(int c, uint16_t v)
{
    int r = ((v >> 11) & 31) * 255 / 31, g = ((v >> 5) & 63) * 255 / 63, b = (v & 31) * 255 / 31; paint(c, r, g, b);
    return (uint16_t)((((r * 31 + 127) / 255) << 11) | (((g * 63 + 127) / 255) << 5) | ((b * 31 + 127) / 255));
}
/* the 8 colour bytes of a block. In an 8-byte block the order of the two colours also chooses between four colours and three
 * plus see-through, so it is kept (a swap then changes the picks with it). */
void paint_block(int c, uint8_t* p, bool order_matters)
{
    const uint16_t c0 = (uint16_t)(p[0] | (p[1] << 8)), c1 = (uint16_t)(p[2] | (p[3] << 8));
    uint32_t ix; std::memcpy(&ix, p + 4, 4);
    uint16_t n0 = paint565(c, c0), n1 = paint565(c, c1);
    if (order_matters) {
        if (c0 > c1) { if (n0 < n1) { const uint16_t t = n0; n0 = n1; n1 = t; ix ^= 0x55555555u; } else if (n0 == n1) ix = 0; }
        else if (n0 > n1) { const uint16_t t = n0; n0 = n1; n1 = t; ix ^= ~(ix >> 1) & 0x55555555u; } }
    p[0] = (uint8_t)n0; p[1] = (uint8_t)(n0 >> 8); p[2] = (uint8_t)n1; p[3] = (uint8_t)(n1 >> 8); std::memcpy(p + 4, &ix, 4);
}
void paint_picture(int c, uint8_t* p, uint32_t n, uint32_t fmt)
{
    const uint32_t f = fmt & 0x9Fu;
    if (f == 0x86u) for (uint32_t i = 0; i + 8 <= n; i += 8) paint_block(c, p + i, true);
    else if (f == 0x87u || f == 0x88u) for (uint32_t i = 0; i + 16 <= n; i += 16) paint_block(c, p + i + 8, false);
    else if (f == 0x85u) for (uint32_t i = 0; i + 4 <= n; i += 4) { int r = p[i + 1], g = p[i + 2], b = p[i + 3]; paint(c, r, g, b); p[i + 1] = (uint8_t)r; p[i + 2] = (uint8_t)g; p[i + 3] = (uint8_t)b; }
    else if (f == 0x83u) for (uint32_t i = 0; i + 2 <= n; i += 2) { int r = (p[i] & 15) * 17, g = (p[i + 1] >> 4) * 17, b = (p[i + 1] & 15) * 17; paint(c, r, g, b);
        p[i] = (uint8_t)((p[i] & 0xF0) | ((r + 8) / 17)); p[i + 1] = (uint8_t)((((g + 8) / 17) << 4) | ((b + 8) / 17)); }
}
/* The KO bars (feat_ffa_bars.cpp): the format follows from the size. false = a size this does not know. */
}
/* A page there may already be in memory without being anyone's: the game's address space gets its pages at the first touch,
 * and the drawing code reads past the end of video memory when it fills a new render target. Such a page is all zero;
 * anything else is someone's and stays. */
bool ffa_look_take(uint32_t ea, uint32_t size)
{
    if (!VirtualAlloc(vm_base + ea, size, MEM_COMMIT, PAGE_READWRITE)) return false;
    for (uint32_t i = 0; i < size; i += 8) { uint64_t v; std::memcpy(&v, vm_base + ea + i, 8); if (v) return false; }
    return true;
}
bool ffa_look_shade(int c, uint8_t* p, uint32_t w, uint32_t h, uint32_t size)
{
    const uint32_t blocks = ((w + 3) / 4) * ((h + 3) / 4), fmt = size == blocks * 8u ? 0x86u : size == blocks * 16u ? 0x88u : size == w * h * 4u ? 0x85u : 0u;
    if (!fmt) return false;
    paint_picture(c + SHADED, p, size, fmt); return true;
}
namespace {
/* The intros: the word "Red Team" / "Blue Team" becomes the player's colour (own pictures, drawn from a Windows font). */
const uint8_t kWord[6][8192] = { {
#include "ffa_word_red.inc"
}, {
#include "ffa_word_blue.inc"
}, {
#include "ffa_word_yellow.inc"
}, {
#include "ffa_word_green.inc"
}, {
#include "ffa_word_purple.inc"
}, {
#include "ffa_word_orange.inc"
} };
int word_of(int c) { return c >= PURPLE ? c - PURPLE + 4 : c; }
/* The same for the halves of the split screen (left-aligned, in the player's colour). */
const uint8_t kHalfWord[6][8192] = { {
#include "ffa_half_red.inc"
}, {
#include "ffa_half_blue.inc"
}, {
#include "ffa_half_yellow.inc"
}, {
#include "ffa_half_green.inc"
}, {
#include "ffa_half_purple.inc"
}, {
#include "ffa_half_orange.inc"
} };
/* The copies are only read by the renderer, so they need no video memory. ASSUMPTION: nothing of the game is at 7F000000; looked at before use. */
const uint32_t kOurs = 0x7F000000u, kOursEnd = 0x7F800000u;
bool our_place() { static const bool got = ffa_look_take(kOurs, kOursEnd - kOurs); return got; }
uint32_t copy_of(int art, int c, uint32_t ea, uint32_t w, uint32_t h, uint32_t fmt)
{
    static uint32_t made[kArtN][kColours]; static uint32_t next = 0; static bool off = false;
    if (made[art][c]) return made[art][c];
    if (off) return 0;
    if (!next) {
        if (!our_place()) {
            off = true; std::printf("[ffalook] no place for the coloured pictures: the game's colours stay\n"); std::fflush(stdout); return 0; }
        next = kOurs; }
    const uint32_t n = size_of(w, h, fmt);
    if (next + n > kOursEnd) {   /* full, after matches in many colours: start over, what is still shown is made anew at its next draw (the drawing code looks at the bytes) */
        static unsigned long long t = 0; const unsigned long long now = GetTickCount64(); if (t && now - t < 10000u) return 0;
        t = now; std::memset(made, 0, sizeof made); next = kOurs; std::printf("[ffalook] the place for coloured pictures was full: starting over\n"); std::fflush(stdout); }
    std::memcpy(vm_base + next, vm_base + ea, n); if (kArt[art].rule == WORD) std::memcpy(vm_base + next, kWord[word_of(c)], sizeof kWord[0]); else if (kArt[art].rule == HALF_WORD) std::memcpy(vm_base + next, kHalfWord[word_of(c)], sizeof kHalfWord[0]);
    else if (kArt[art].rule == ARC) { for (uint32_t row = 0, line = (w + 3) / 4 * 16; row < n / line; row++) { paint_picture(SHADED + (c == THIRD_ARC ? PURPLE : GREEN), vm_base + next + row * line, line / 2, fmt); paint_picture(SHADED + (c == THIRD_ARC ? ORANGE : YELLOW), vm_base + next + row * line + line / 2, line / 2, fmt); } }
    else if (c == PLAIN_BOX) box_straight(vm_base + next, w, h, fmt);
    else if (kArt[art].rule == CURSOR || kArt[art].rule == PART_TOP || kArt[art].rule == PART_BOTTOM) { paint_picture(c == PALE_BOX ? (int)PALE : c, vm_base + next, n, fmt); if (c == PALE_BOX || c == PURPLE || c == ORANGE) box_straight(vm_base + next, w, h, fmt); }
    else paint_picture(kArt[art].rule >= MARK_LEFT && (c == YELLOW || c == GREEN || c == PURPLE || c == ORANGE) ? SHADED + c : c, vm_base + next, n, fmt);
    made[art][c] = next; next += (n + 0x7Fu) & ~0x7Fu;
    if (env_is("FFA_LOOK_LOG", '1')) { std::printf("[ffalook] picture %d in colour %d at %08X (%u of %u bytes used)\n", art, c, made[art][c], next - kOurs, kOursEnd - kOurs); std::fflush(stdout); }
    return made[art][c];
}
std::atomic<int> g_intro_unit{ -1 };
std::atomic<unsigned long long> g_own_bar_t{ 0 };   /* when a player's own health bar was last drawn: it is there in the fight, not in the intros */
/* the colour of the player whose intro is on (battle units 0 1 2 3 = boxes 0 2 1 3; 4 and 5 = the Supports), or KEEP */
int unit_colour(int u) { static const int k[6] = { RED, YELLOW, BLUE, GREEN, RED, YELLOW }; return u < 0 || u > 5 ? KEEP : u > 3 && jsp_ffa_six() ? (u == 4 ? PURPLE : ORANGE) : k[u]; }
int intro_colour() { const int u = g_intro_unit.load(); return u == 6 ? BLUE : u == 7 ? GREEN : unit_colour(u); }   /* 6 and 7 = the extra Supports */
/* The place (0 to 2) of a side on the map and over the fighters: the side's units in order, but on their own side the one who looks is always the first */
int place_colour(int side, int place, int viewer)
{
    int k = 0; if (viewer >= 0 && (viewer & 1) == side) { if (!place) return unit_colour(viewer); k = 1; }
    for (int u = side; u < 6; u += 2) if (u != viewer && k++ == place) return unit_colour(u);
    return KEEP;
}
/* Character Select with six players: the fifth and the sixth player's boxes are copies far left of the second and the fourth (their places before
 * the screen's own shrinking, feat_3v3.cpp's layout); two players' screen has everything further right */
bool left_copy(float cx) { return jsp_cs_is_3v3() && jsp_on_charsel() && cx < ((vm_read8(0x00954304u) & 2u) ? 390.0f : 100.0f); }
int colour_of(int rule, float cx, float cy)
{
    const bool bar = jsp_on_stagesel() != 0, six = jsp_ffa_six() != 0;
    if (!jsp_ffa_on()) return (rule == PART_TOP || rule == PART_BOTTOM || rule == CURSOR || rule == SHAPE) && left_copy(cx) ? PLAIN_BOX : KEEP;   /* a 3 vs 3: only the shape of the two boxes */
    switch (rule) {
    case CURSOR: return left_copy(cx) ? PALE_BOX : PALE;
    case SHAPE: return left_copy(cx) ? PLAIN_BOX : KEEP;
    case PART_TOP: return left_copy(cx) ? PURPLE : BLUE;
    case PART_BOTTOM: return left_copy(cx) ? ORANGE : GREEN;
    case BOX_TOP: return bar ? (cx < 317.0f ? KEEP : cx < 450.0f ? BLUE : PURPLE) : left_copy(cx) ? PURPLE : cy > 190.0f ? KEEP : BLUE;             /* the right box stands higher than the left one */
    case BOX_BOTTOM: return bar ? (cx < 870.0f ? YELLOW : cx < 1010.0f ? GREEN : ORANGE) : left_copy(cx) ? ORANGE : cy > 452.0f ? YELLOW : GREEN;
    case BAR_LEFT: return cx < 317.0f ? KEEP : cx < 450.0f ? BLUE : six ? PURPLE : GREY;             /* the third place of a side is empty with four players */
    case BAR_RIGHT: return cx < 874.0f ? YELLOW : cx < 1010.0f ? GREEN : six ? ORANGE : GREY;
    /* Character Select's Support boxes, one under each fighter (feat_four_supports_select.cpp); two players' screen has them further right */
    case SUP_RED: return !six && jsp_on_charsel() && cx > ((vm_read8(0x00954304u) & 2u) ? 636.0f : 350.0f) ? BLUE : KEEP;
    case SUP_BLUE: return !six && jsp_on_charsel() && cx > ((vm_read8(0x00954304u) & 2u) ? 636.0f : 350.0f) ? GREEN : YELLOW;
    case SBAR_RED: return !six && cx > 295.0f ? BLUE : KEEP;                                                   /* the row on Stage Select (feat_four_supports_rows.cpp) */
    case SBAR_BLUE: return !six && cx > 842.0f ? GREEN : YELLOW;
    case LINE_RED: return !six && jsp_on_charsel() && cy > 322.0f ? BLUE : KEEP;                              /* the lines behind their names, one above the other */
    case LINE_BLUE: return !six && jsp_on_charsel() && cy > 584.0f ? GREEN : YELLOW;
    case ROW_LEFT: return six ? (cy < 442.0f ? KEEP : cy < 544.0f ? BLUE : PURPLE) : cy < 478.0f ? KEEP : BLUE;
    case ROW_RIGHT: return six ? (cy < 442.0f ? YELLOW : cy < 544.0f ? GREEN : ORANGE) : cy < 478.0f ? YELLOW : GREEN;
    case INTRO: { const int c = intro_colour(); return c == RED ? KEEP : c; }
    case WORD: return intro_colour();
    case HALF_RED: case HALF_BLUE: case HALF_WORD: {
        const int c = unit_colour(jsp_ffa_player_unit(cx < 640.0f ? 0 : 1));
        return c == (rule == HALF_RED ? RED : rule == HALF_BLUE ? BLUE : KEEP) ? KEEP : c; }
    case ARC: { const int r = ffa_gauge_row(cy); return r == 2 ? THIRD_ARC : r ? LOWER_ARC : KEEP; }   /* the oval's lower half, the third arc */
    case MARK_LEFT: { const int r = ffa_gauge_row(cy); return r == 2 ? PURPLE : r ? GREEN : KEEP; }
    case MARK_RIGHT: { const int r = ffa_gauge_row(cy); return r == 2 ? ORANGE : r ? YELLOW : KEEP; }
    case BURST_RED: case BURST_BLUE: { const int c = unit_colour(jsp_ffa_burst_owner()); return !ffa_gauge_on() || c == (rule == BURST_RED ? RED : BLUE) ? KEEP : c; }
    case ASK_RED: case ASK_BLUE: {
        if (!ffa_gauge_on()) return KEEP;
        const int two = jsp_ffa_player_unit(cx < 640.0f ? 0 : 1), c = unit_colour(two >= 0 ? two : jsp_ffa_own_unit());
        return c == (rule == ASK_RED ? RED : BLUE) ? KEEP : c; }
    case OWN_RED: case OWN_BLUE: case MATE_RED: case MATE_BLUE: {   /* units 0 and 2, and 1 and 3, are the game's pairs */
        /* two people: the screen is split, player 1's half is on the left */
        const int two = jsp_ffa_player_unit(cx < 640.0f ? 0 : 1), u = jsp_ffa_seen_unit(two >= 0 ? two : jsp_ffa_own_unit()), c = u < 0 || (u > 3 && !six) ? KEEP : unit_colour(rule == MATE_RED || rule == MATE_BLUE ? u ^ 2 : u);
        return c == (rule == OWN_RED || rule == MATE_RED ? RED : BLUE) ? KEEP : c; }
    case PLACE_0: case PLACE_1: case PLACE_2: case PLACE_3: case PLACE_4: case PLACE_5: {
        const int two = jsp_ffa_player_unit(cx < 640.0f ? 0 : 1), u = jsp_ffa_seen_unit(two >= 0 ? two : jsp_ffa_own_unit());
        const int c = rule >= PLACE_4 ? place_colour(rule - PLACE_4, 2, u) : place_colour((rule - PLACE_0) / 2, (rule - PLACE_0) % 2, u);
        if (rule >= PLACE_4 && !six) return KEEP;
        return rule == PLACE_0 && c == RED ? KEEP : c; }
    default: return rule; }
}
/* a KO bar's picture in the third row's colour; made anew when the picture at that place is another one */
uint32_t third_copy(uint32_t ea, int c, uint32_t n, uint32_t fmt)
{
    constexpr uint32_t from = 0x7F800000u, to = 0x7FC00000u;
    struct Copy { uint32_t at = 0, n = 0, s = 0; unsigned long long t = 0; }; static std::map<uint32_t, Copy> all; static uint32_t next = from;
    static const bool got = ffa_look_take(from, to - from); if (!got || !n) return 0;
    Copy& k = all[ea]; const unsigned long long now = GetTickCount64();
    if (k.at && k.n == n && now - k.t < 1000u) return k.at;
    const uint32_t s = samples(vm_base + ea, n) ^ (uint32_t)c * 0x9E3779B9u; k.t = now;
    if (k.at && k.n == n && k.s == s) return k.at;
    if (!k.at || k.n < n) { if (next + n > to) { all.clear(); next = from; return 0; } k.at = next; next += (n + 0x7Fu) & ~0x7Fu; }
    k.n = n; k.s = s; std::memcpy(vm_base + k.at, vm_base + ea, n); paint_picture(SHADED + c, vm_base + k.at, n, fmt);
    return k.at;
}
uint32_t ui_tex(uint32_t, const float* box, uint32_t ea, uint32_t w, uint32_t h, uint32_t fmt, uint32_t mips, uint32_t)
{
    if (mips > 1 || !w || !h || (ea >> 28) != 0xCu || (!jsp_ffa_on() && !(jsp_cs_is_3v3() && jsp_on_charsel())) || (jsp_session_on && jsp_session_on())) return 0;
    if (env_is("FFA_LOOK_LOG", '2')) {   /* a finder: every picture of the interface once, with its place */
        static std::map<uint64_t, uint32_t> told; const uint32_t n = size_of(w, h, fmt), sm = n ? samples(vm_base + ea, n) : 0u;
        const float x = (box[0] + box[2] + 2.0f) * 320.0f, y = (2.0f - box[1] - box[3]) * 180.0f;
        uint32_t& t = told[((uint64_t)ea << 16) ^ (uint64_t)(int)(x / 8.0f) << 8 ^ (uint64_t)(int)(y / 8.0f)];
        if (n && t != sm) { t = sm; std::printf("[ffalook] at %.0f %.0f (%.0fx%.0f): %08X %ux%u %02X sum %08X fight %d units %d %d\n", x, y, (box[2] - box[0]) * 640.0f, (box[3] - box[1]) * 360.0f, ea, w, h, fmt & 0xFFu, fnv1a(vm_base + ea, n), jsp_fight_hud_up(), jsp_ffa_player_unit(0), jsp_ffa_player_unit(1)); std::fflush(stdout); } }
    if (env_is("FFA_LOOK_DUMP", '1') && (w <= 64 || w == 256 || w == 582 || w == 128) && h <= 328 && jsp_fight_hud_up()) {   /* small pictures of the match as raw files */
        static std::map<uint32_t, bool> had; const uint32_t n = size_of(w, h, fmt); char nm[80];
        if (n && !had[ea]) { had[ea] = true; std::snprintf(nm, sizeof nm, "ui_%08X_%ux%u_%02X.bin", ea, w, h, fmt & 0xFFu); if (FILE* f = std::fopen(nm, "wb")) { std::fwrite(vm_base + ea, 1, n, f); std::fclose(f); } } }
    if (jsp_ffa_six()) {   /* the third row of KO bars */
        const int side = ffa_bars_third(ea);
        if (side >= 0 && ffa_gauge_bar_row((2.0f - box[1] - box[3]) * 180.0f) == 2) return third_copy(ea, side ? ORANGE : PURPLE, size_of(w, h, fmt), fmt); }
    const int art = art_of(ea, w, h, fmt);
    if (art < 0) return 0;
    if (kArt[art].rule == OWN_RED || kArt[art].rule == OWN_BLUE) g_own_bar_t = GetTickCount64();
    const int c = colour_of(kArt[art].rule, (box[0] + box[2] + 2.0f) * 320.0f, (2.0f - box[1] - box[3]) * 180.0f);
    return c == KEEP ? 0 : copy_of(art, c, ea, w, h, fmt);
}
struct Install { Install() { if (!env_is("FFA_LOOK", '0')) g_rsx_ui_tex = ui_tex; } } g_install;
}

void ffa_look_reserve() { our_place(); }   /* the first frame, before a fight can run */
extern "C" int jsp_ffa_own_bar_up(void) { return GetTickCount64() - g_own_bar_t.load() < 200u ? 1 : 0; }

/* The VS screen: a box is a white shape with a gloss picture over it, a name's flame has a glow pane. Their colour is on the
 * pane (vtable 0x00882EF0): +0xB4 is multiplied with the picture, +0xC4 is added (R G B A floats). A fighter's box has its red
 * or blue in the vertices, so the difference to the player's colour is added. Called after the layout was worked out, once a frame. */
void ffa_look_vs(uint32_t lay)
{
    if (!jsp_ffa_on() || env_is("FFA_LOOK", '0') || jsp_on_charsel() || jsp_on_stagesel() || jsp_fight_hud_up() || jsp_main_list_open() || lay < 0x10000u || lay >= 0x30000000u) return;
    auto ok = [](uint32_t a) { return a >= 0x10000u && a < 0x30000000u && !(a & 3u); };
    const uint32_t list = vm_read32(lay + 0x14); if (!ok(list)) return;
    const uint32_t arr = vm_read32(list + 0x08), cnt = vm_read32(list + 0x0C); if (!ok(arr) || !cnt || cnt > 400u) return;
    static const uint32_t kBox[6] = { name_hash("p_vs_chara_fr_000_000"), name_hash("p_vs_chara_fr_000_001"), name_hash("p_vs_chara_fr_000_002"), name_hash("p_vs_chara_fr_000_003"),
                                      name_hash("p_vs_chara_fr_s_000_000"), name_hash("p_vs_chara_fr_s_000_001") };
    static const uint32_t kRow[6] = { name_hash("p_player_rd_000"), name_hash("p_player_rd_001"), name_hash("p_player_bl_000"), name_hash("p_player_bl_001"), name_hash("p_player_rd_002"), name_hash("p_player_bl_002") };
    constexpr uint32_t kGlow = 0x1530D7C2u;   /* the hash of the glow pane's name */
    static const int kOf[6] = { RED, BLUE, GREEN, YELLOW, RED, YELLOW };   /* the right side is drawn from the outside in: slot 3, then slot 2 */
    static const float kFill[6][3] = { { 0.96f, 0.17f, 0.19f }, { 0.0f, 0.34f, 0.90f }, { 0.96f, 0.74f, 0.02f }, { 0.04f, 0.66f, 0.16f }, { 0.60f, 0.16f, 0.92f }, { 0.96f, 0.44f, 0.02f } };   /* red and blue are the game's own */
    static const float kGlowCol[6][3] = { { 1.0f, 0.60f, 0.0f }, { 0.0f, 0.40f, 1.0f }, { 1.0f, 0.86f, 0.05f }, { 0.05f, 0.90f, 0.20f }, { 0.68f, 0.20f, 1.0f }, { 1.0f, 0.48f, 0.05f } };
    auto rd = [](uint32_t a) { const uint32_t w = vm_read32(a); float f; std::memcpy(&f, &w, 4); return f; };
    auto wr = [](uint32_t a, float f) { uint32_t w; std::memcpy(&w, &f, 4); vm_write32(a, w); };
    for (uint32_t i = 0; i < cnt; i++) {
        const uint32_t pn = vm_read32(arr + 4u * i); if (!ok(pn) || vm_read32(pn) != 0x00882EF0u) continue;
        const uint32_t h = vm_read32(pn + 0x108);
        if (h == kGlow) {
            const uint32_t par = vm_read32(pn + 0x04), ph = ok(par) ? vm_read32(par + 0x108) : 0u;
            for (int r = 0; r < 6; r++) if (ph == kRow[r]) for (int k = 0; k < 3; k++) { wr(pn + 0xB4 + 4u * k, 0.0f); wr(pn + 0xC4 + 4u * k, kGlowCol[r][k]); }   /* rows = slots */
            continue; }
        for (int b = 0; b < 6; b++) if (h == kBox[b]) {
            const float* c = kFill[kOf[b]];
            if (b >= 4) { if (kOf[b] != RED && rd(pn + 0xCC) > rd(pn + 0xC4) + 0.2f) for (int k = 0; k < 3; k++) wr(pn + 0xC4 + 4u * k, c[k]); break; }
            if (kOf[b] == RED) break;
            const float* own = kFill[b < 2 ? RED : BLUE];
            for (int k = 0; k < 3; k++) { const uint32_t a = pn + 0xC4 + 4u * k; const float add = rd(a), d = c[k] - own[k];   /* a flash (up to 0.33 white added) stays a flash */
                if (std::fabs(add - d) > 0.001f) wr(a, d + (add > 0.0f && add <= 0.34f ? add : 0.0f)); }
            break; }
    }
}
/* the VS screen with six players: the two copied boxes follow the second and the fourth player's, so only the difference between the colours is new */
void ffa_look_vs_copy(uint32_t src, uint32_t copy, int side)
{
    if (!jsp_ffa_on() || !jsp_ffa_six() || env_is("FFA_LOOK", '0')) return;
    const uint32_t h = vm_read32(src + 0x108); if (h != name_hash("p_vs_chara_fr_000_001") && h != name_hash("p_vs_chara_fr_000_002")) return;
    static const float kFrom[2][3] = { { 0.0f, 0.34f, 0.90f }, { 0.04f, 0.66f, 0.16f } }, kToFill[2][3] = { { 0.60f, 0.16f, 0.92f }, { 0.96f, 0.44f, 0.02f } };
    for (uint32_t k = 0; k < 3; k++) { uint32_t w = vm_read32(src + 0xC4 + 4 * k); float f; std::memcpy(&f, &w, 4); f += kToFill[side][k] - kFrom[side][k]; std::memcpy(&w, &f, 4); vm_write32(copy + 0xC4 + 4 * k, w); }
}
/* the match's HUD asks for a part (func_00104854): parts 0x1A..0x1F are the intro plates of battle units 0..5 */
void ffa_look_part(uint32_t part, uint32_t lr) { if (lr == 0x000EFE1Cu)   /* the plate comes in; the call for its way out can be later than the next one's way in */
    if (part >= 0x1Au && part <= 0x1Fu) {   /* kept until the next plate comes in: the last one is still on the screen when the next intro is picked */
        const int s = jsp_sup4_intro_side ? jsp_sup4_intro_side() : -1; g_intro_unit = s >= 0 ? 6 + s : (int)(part - 0x1Au); } }
#else
#include <cstdint>
void ffa_look_vs(uint32_t) {}
void ffa_look_vs_copy(uint32_t, uint32_t, int) {}
void ffa_look_part(uint32_t, uint32_t) {}
void ffa_look_reserve() {}
#endif   // JSP_US_CODE
