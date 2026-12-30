/* Character Select with six fighters: the fifth and the sixth box stand left of the leaders' boxes, whose left side is straight. They are
 * copies of the partners' boxes, whose left side is slanted, and left an edge sticking out. Here the pictures of such a box get a straight left
 * side at run time (no art is shipped). The numbers are places in the game's pictures. It only draws; feat_ffa_look.cpp decides where the
 * result is shown, never in an online session (it asks jsp_session_on()). */
#include "jsp_region.h"
#if JSP_US_CODE   // addresses and functions of the US disc; its callers reach it through weak symbols
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "feat_box_shapes.h"

namespace {
struct Px { uint8_t r, g, b, a; };
struct Image { int w, h; std::vector<Px> p; Px& at(int x, int y) { return p[(size_t)y * (size_t)w + (size_t)x]; } };

/* ---- the three formats: 16 bits (A4 R4 G4 B4), and blocks of 4 x 4 without and with alpha ---- */
Px from565(uint32_t c) { return { (uint8_t)((c >> 11) * 255u / 31u), (uint8_t)(((c >> 5) & 63u) * 255u / 63u), (uint8_t)((c & 31u) * 255u / 31u), 255 }; }
uint32_t to565(const Px& c) { return (c.r * 31u + 127u) / 255u << 11 | (c.g * 63u + 127u) / 255u << 5 | (c.b * 31u + 127u) / 255u; }
int apart(const Px& a, const Px& b) { return (a.r - b.r) * (a.r - b.r) + (a.g - b.g) * (a.g - b.g) + (a.b - b.b) * (a.b - b.b); }
void colours(uint32_t c0, uint32_t c1, bool four, Px t[4])
{
    t[0] = from565(c0); t[1] = from565(c1); const Px &a = t[0], &b = t[1];
    auto mix = [&](int p, int q, int n) { return Px{ (uint8_t)((a.r * p + b.r * q) / n), (uint8_t)((a.g * p + b.g * q) / n), (uint8_t)((a.b * p + b.b * q) / n), 255 }; };
    t[2] = four ? mix(2, 1, 3) : mix(1, 1, 2); t[3] = four ? mix(1, 2, 3) : Px{ 0, 0, 0, 0 };
}
void alphas(int a0, int a1, int t[8])
{
    t[0] = a0; t[1] = a1; t[6] = 0; t[7] = 255;
    if (a0 > a1) for (int i = 1; i < 7; i++) t[i + 1] = ((7 - i) * a0 + i * a1) / 7; else for (int i = 1; i < 5; i++) t[i + 1] = ((5 - i) * a0 + i * a1) / 5;
}
Image unpack(const uint8_t* s, int w, int h, uint32_t f)
{
    Image im{ w, h, std::vector<Px>((size_t)w * (size_t)h) };
    if (f == 0x83u) { for (Px& c : im.p) { c = { (uint8_t)((s[0] & 15) * 17), (uint8_t)((s[1] >> 4) * 17), (uint8_t)((s[1] & 15) * 17), (uint8_t)((s[0] >> 4) * 17) }; s += 2; } return im; }
    for (int by = 0; by < h; by += 4) for (int bx = 0; bx < w; bx += 4) {
        int al[8] = {}; uint64_t bits = 0; const bool alpha = f == 0x88u;
        if (alpha) { alphas(s[0], s[1], al); for (int i = 0; i < 6; i++) bits |= (uint64_t)s[2 + i] << (8 * i); s += 8; }
        const uint32_t c0 = s[0] | (uint32_t)s[1] << 8, c1 = s[2] | (uint32_t)s[3] << 8, ix = s[4] | (uint32_t)s[5] << 8 | (uint32_t)s[6] << 16 | (uint32_t)s[7] << 24; s += 8;
        Px t[4]; colours(c0, c1, alpha || c0 > c1, t);
        for (int i = 0; i < 16; i++) { const int x = bx + i % 4, y = by + i / 4; if (x >= w || y >= h) continue; Px c = t[(ix >> (2 * i)) & 3u]; if (alpha) c.a = (uint8_t)al[(bits >> (3 * i)) & 7u]; im.at(x, y) = c; } }
    return im;
}
void pack(Image& im, uint8_t* o, uint32_t f)
{
    if (f == 0x83u) { for (const Px& c : im.p) { auto q = [](uint8_t v) { return (uint8_t)((v + 8) / 17); }; o[0] = (uint8_t)(q(c.a) << 4 | q(c.r)); o[1] = (uint8_t)(q(c.g) << 4 | q(c.b)); o += 2; } return; }
    for (int by = 0; by < im.h; by += 4) for (int bx = 0; bx < im.w; bx += 4) {
        Px c[16]; for (int i = 0; i < 16; i++) c[i] = im.at(std::min(bx + i % 4, im.w - 1), std::min(by + i / 4, im.h - 1));
        const bool alpha = f == 0x88u;
        if (alpha) {
            int lo = 255, hi = 0; for (const Px& q : c) { lo = std::min<int>(lo, q.a); hi = std::max<int>(hi, q.a); }
            int t[8]; alphas(hi, lo, t); uint64_t bits = 0;
            for (int i = 0; i < 16; i++) { int best = 0; for (int k = 1; k < (hi > lo ? 8 : 1); k++) if (std::abs(t[k] - c[i].a) < std::abs(t[best] - c[i].a)) best = k; bits |= (uint64_t)best << (3 * i); }
            o[0] = (uint8_t)hi; o[1] = (uint8_t)lo; for (int i = 0; i < 6; i++) o[2 + i] = (uint8_t)(bits >> (8 * i)); o += 8; }
        int a = -1, b = -1, far = -1;                               /* the two colours furthest from each other, of what can be seen */
        for (int i = 0; i < 16; i++) for (int k = i; k < 16; k++) if (c[i].a > 4 && c[k].a > 4 && apart(c[i], c[k]) > far) { far = apart(c[i], c[k]); a = i; b = k; }
        uint32_t c0 = a < 0 ? 0u : to565(c[a]), c1 = a < 0 ? 0u : to565(c[b]), ix = 0; if (c0 < c1) std::swap(c0, c1);
        if (c0 != c1) { Px t[4]; colours(c0, c1, true, t); for (int i = 0; i < 16; i++) { int best = 0; for (int k = 1; k < 4; k++) if (apart(t[k], c[i]) < apart(t[best], c[i])) best = k; ix |= (uint32_t)best << (2 * i); } }
        o[0] = (uint8_t)c0; o[1] = (uint8_t)(c0 >> 8); o[2] = (uint8_t)c1; o[3] = (uint8_t)(c1 >> 8); for (int i = 0; i < 4; i++) o[4 + i] = (uint8_t)(ix >> (8 * i)); o += 8; }
}

/* ---- the pictures ---- */
constexpr int kLeft = 28;                                          /* where the straight side stands in the frame's picture: the portrait behind it begins just inside */
/* The frame (also the cursor's). Its right half is straight already and becomes the left half too; only the cut corner at the top right stays the
 * only one: there the new corner is mitred from the plain top edge and the plain side. */
void frame(Image& im)
{
    const Image was = im; const int right = 274, mid = (kLeft + right) / 2, side = 26, plain = 150;
    auto w = [&](int x, int y) { return was.p[(size_t)y * (size_t)was.w + (size_t)x]; };
    for (int y = 0; y < im.h; y++) for (int x = 0; x < mid; x++) {
        const int d = x - kLeft;
        im.at(x, y) = d < 0 ? Px{ 0, 0, 0, 0 } : y < 40 && d < side ? (y <= d ? w(plain, y) : w(right - d, 100)) : w(right - d, y); }
}
/* the outline and the flash of the cursor, drawn turned by half: here the slanted side is on the right. `edge` = the new side's last point */
void turned(Image& im, int edge) { const Image was = im; for (int y = 0; y < im.h; y++) for (int x = edge / 2 + 1; x < im.w; x++) im.at(x, y) = x > edge ? Px{ 0, 0, 0, 255 } : was.p[(size_t)y * (size_t)was.w + (size_t)(edge - x)]; }
}

bool box_straight(uint8_t* p, uint32_t w, uint32_t h, uint32_t fmt)
{
    const uint32_t f = fmt & 0x9Fu; const int W = (int)w, H = (int)h;
    if (w == 275 && h == 215 && (f == 0x83u || f == 0x88u)) { Image im = unpack(p, W, H, f); frame(im); pack(im, p, f); return true; }
    if (f == 0x86u && ((w == 276 && h == 215) || (w == 290 && h == 225))) { Image im = unpack(p, W, H, f); turned(im, w == 276 ? 247 : 254); pack(im, p, f); return true; }
    if (f != 0x88u) return false;
    const uint32_t across = (w + 3) / 4, down = (h + 3) / 4;
    if (w == 261 && h == 40) {                                     /* the name plate: its left end with the flame moves in by 5 blocks, over the even middle */
        for (uint32_t y = 0; y < down; y++) { uint8_t* line = p + y * across * 16; std::memmove(line + 5 * 16, line, 8 * 16); std::memset(line, 0, 5 * 16); }
        return true; }
    if (w == 194 && h == 134) {                                    /* the shape the portrait is cut to, turned by half as well: everything up to the frame */
        uint8_t full[16]; std::memcpy(full, p + (across * 2 + 2) * 16, 16);
        for (uint32_t y = 0; y < down; y++) for (uint32_t x = 0; x < across; x++) { uint8_t* o = p + (y * across + x) * 16; if (x < 48) std::memcpy(o, full, 16); else std::memset(o, 0, 16); }
        return true; }
    return false;
}
#endif   // JSP_US_CODE
