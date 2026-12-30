/* Pictures of a KO bar with four and five parts, made from the game's own at run time (no art is shipped). See the header.
 *
 * The bar runs from the thick outer end at the left down to the thin end at the flame; parts are cut by slanted lines. A point is
 * described by u (where its slanted line meets the middle of the bar) and v (how far below the middle it is). The places below are
 * measured in the game's pictures. It only draws: whether it is used, never in an online
 * session (jsp_session_on()), is decided by its callers. */
#include "jsp_region.h"
#if JSP_US_CODE   // addresses and functions of the US disc; its callers reach it through weak symbols
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include "feat_ffa_parts.h"

namespace {
struct Shape
{
    int w, h;                                                      // h: whole blocks
    float slant, left, right;                                      // the bar's ends in u
    float cut_of_two, mid0, mid1;                                  // the cut of the two-part bar; the second part of three
    float x0, mid_y, mid_k, half_y, half_k;                        // the middle and half the height, at x0 and how they change with x
    float scale;                                                   // of the widths of a cut, an end and the glow's edge
};
constexpr Shape kWhole = { 416, 60, 0.95f, 17.0f, 384.0f, 207.0f, 141.0f, 271.0f, 40.0f, 23.0f, 0.0485f, 11.0f, 0.0121f, 1.0f };
constexpr Shape kSplit = { 256, 48, 0.92f, 9.4f, 234.4f, 126.0f, 86.0f, 165.0f, 24.6f, 18.45f, 0.0512f, 7.9f, 0.0121f, 0.615f };
/* the shape at hand; the pictures are made one after the other, on the thread that draws */
thread_local Shape S = kWhole;
void shape_for(const PartsSize& size) { S = size.w == kPartsSplit.w ? kSplit : kWhole; }
struct Pt { float r, g, b, a; };
using Picture = std::vector<Pt>;

float middle(float x) { return S.mid_y + (x - S.x0) * S.mid_k; }
float half(float x) { return S.half_y - (x - S.x0) * S.half_k; }
/* cut k of a bar, 0 = its left end; each part is a little shorter than the one before, as in the game's */
float cut(int parts, int k)
{
    float all = 0, sum = 0; for (int i = 0; i < parts; i++) { const float w = 1.0f - 0.03f * (float)i; all += w; if (i < k) sum += w; }
    return S.left + (S.right - S.left) * sum / all;
}

Pt colour565(uint32_t c) { return { (float)(c >> 11) / 31.0f, (float)((c >> 5) & 63u) / 63.0f, (float)(c & 31u) / 31.0f, 1.0f }; }
Pt mix(const Pt& p, const Pt& q, float t) { return { p.r + (q.r - p.r) * t, p.g + (q.g - p.g) * t, p.b + (q.b - p.b) * t, p.a + (q.a - p.a) * t }; }
Picture decode(const uint8_t* b, bool alpha)
{
    const int W = S.w, H = S.h;
    Picture out((size_t)W * H);
    for (int by = 0; by < H / 4; by++) for (int bx = 0; bx < W / 4; bx++) {
        float al[16]; std::fill(al, al + 16, 1.0f);
        if (alpha) {
            const int a0 = b[0], a1 = b[1]; int t[8] = { a0, a1, 0, 0, 0, 0, 0, 255 };
            if (a0 > a1) for (int i = 1; i < 7; i++) t[i + 1] = ((7 - i) * a0 + i * a1) / 7; else for (int i = 1; i < 5; i++) t[i + 1] = ((5 - i) * a0 + i * a1) / 5;
            uint64_t bits = 0; for (int i = 0; i < 6; i++) bits |= (uint64_t)b[2 + i] << (8 * i);
            for (int i = 0; i < 16; i++) al[i] = (float)t[(bits >> (3 * i)) & 7u] / 255.0f;
            b += 8; }
        const uint32_t c0 = b[0] | (uint32_t)b[1] << 8, c1 = b[2] | (uint32_t)b[3] << 8, ix = b[4] | (uint32_t)b[5] << 8 | (uint32_t)b[6] << 16 | (uint32_t)b[7] << 24; b += 8;
        const Pt p = colour565(c0), q = colour565(c1);
        const bool four = alpha || c0 > c1; const Pt t[4] = { p, q, mix(p, q, four ? 1.0f / 3.0f : 0.5f), four ? mix(p, q, 2.0f / 3.0f) : Pt{ 0, 0, 0, 1 } };
        for (int i = 0; i < 16; i++) { Pt c = t[(ix >> (2 * i)) & 3u]; c.a = al[i]; out[(size_t)(by * 4 + i / 4) * W + bx * 4 + i % 4] = c; } }
    return out;
}
Pt at(const Picture& p, float x, float y)                          // between the points; colours count by how much of them is there
{
    const int W = S.w, H = S.h;
    const int ix = (int)std::floor(x), iy = (int)std::floor(y); const float fx = x - ix, fy = y - iy; Pt o{ 0, 0, 0, 0 };
    for (int k = 0; k < 4; k++) {
        const int a = ix + (k & 1), b = iy + (k >> 1); if (a < 0 || b < 0 || a >= W || b >= H) continue;
        const float w = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy); const Pt& c = p[(size_t)b * W + a];
        o.r += c.r * c.a * w; o.g += c.g * c.a * w; o.b += c.b * c.a * w; o.a += c.a * w; }
    if (o.a > 0.0f) { o.r /= o.a; o.g /= o.a; o.b /= o.a; }
    return o;
}
uint32_t to565(const Pt& c) { auto q = [](float v, int n) { return (uint32_t)std::lround(std::clamp(v, 0.0f, 1.0f) * (float)n); }; return q(c.r, 31) << 11 | q(c.g, 63) << 5 | q(c.b, 31); }
float apart(const Pt& p, const Pt& q) { return (p.r - q.r) * (p.r - q.r) + (p.g - q.g) * (p.g - q.g) + (p.b - q.b) * (p.b - q.b); }
void encode(const Picture& p, bool alpha, uint8_t* o)
{
    const int W = S.w, H = S.h;
    for (int by = 0; by < H / 4; by++) for (int bx = 0; bx < W / 4; bx++) {
        Pt c[16]; for (int i = 0; i < 16; i++) c[i] = p[(size_t)(by * 4 + i / 4) * W + bx * 4 + i % 4];
        if (alpha) {
            int lo = 255, hi = 0, v[16]; for (int i = 0; i < 16; i++) { v[i] = (int)std::lround(std::clamp(c[i].a, 0.0f, 1.0f) * 255.0f); lo = std::min(lo, v[i]); hi = std::max(hi, v[i]); }
            uint64_t bits = 0;
            if (hi > lo) for (int i = 0; i < 16; i++) { const int s = ((v[i] - lo) * 7 * 2 + (hi - lo)) / (2 * (hi - lo)); bits |= (uint64_t)(s == 7 ? 0 : s == 0 ? 1 : 8 - s) << (3 * i); }
            o[0] = (uint8_t)hi; o[1] = (uint8_t)lo; for (int i = 0; i < 6; i++) o[2 + i] = (uint8_t)(bits >> (8 * i));
            o += 8; }
        int a = -1, b = -1; float far = -1.0f;                     // the two colours furthest from each other, of what can be seen
        for (int i = 0; i < 16; i++) for (int k = i; k < 16; k++) if (c[i].a > 0.02f && c[k].a > 0.02f && apart(c[i], c[k]) > far) { far = apart(c[i], c[k]); a = i; b = k; }
        uint32_t c0 = a < 0 ? 0u : to565(c[a]), c1 = a < 0 ? 0u : to565(c[b]), ix = 0;
        if (c0 < c1) std::swap(c0, c1);
        if (c0 != c1) {
            const Pt x = colour565(c0), y = colour565(c1), t[4] = { x, y, mix(x, y, 1.0f / 3.0f), mix(x, y, 2.0f / 3.0f) };
            for (int i = 0; i < 16; i++) { uint32_t best = 0; for (uint32_t k = 1; k < 4; k++) if (apart(c[i], t[k]) < apart(c[i], t[best])) best = k; ix |= best << (2 * i); } }
        o[0] = (uint8_t)c0; o[1] = (uint8_t)(c0 >> 8); o[2] = (uint8_t)c1; o[3] = (uint8_t)(c1 >> 8);
        for (int i = 0; i < 4; i++) o[4 + i] = (uint8_t)(ix >> (8 * i));
        o += 8; }
}
}

void ffa_parts_empty(const uint8_t* one, const uint8_t* two, int parts, uint8_t* out, const PartsSize& size)
{
    shape_for(size); const int W = S.w, H = S.h;
    const Picture a = decode(one, true), b = decode(two, true); Picture o = a;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        const float v = (float)y - middle((float)x), u = (float)x + S.slant * v;
        for (int k = 1; k < parts; k++) {
            const float c = cut(parts, k); if (std::fabs(u - c) > 11.0f * S.scale) continue;
            const float sx = (float)x + S.cut_of_two - c;
            o[(size_t)y * W + x] = at(b, sx, middle(sx) + v * half(sx) / half((float)x)); } }
    encode(o, true, out);
}
void ffa_parts_fill(const uint8_t* one, int parts, int lit, uint8_t* out, const PartsSize& size)
{
    shape_for(size); const int W = S.w, H = S.h;
    Picture o = decode(one, true); lit = std::clamp(lit, 0, parts);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        const float u = (float)x + S.slant * ((float)y - middle((float)x)); float in = u >= cut(parts, parts - lit) ? 1.0f : 0.0f;
        for (int k = 1; k < parts; k++) { const float d = std::fabs(u - cut(parts, k)); in = std::min(in, std::clamp(d - 3.0f * S.scale, 0.0f, 1.0f)); }
        o[(size_t)y * W + x].a *= in; }
    encode(o, true, out);
}
void ffa_parts_glow(const uint8_t* mid, int parts, int first, int last, uint8_t* out, const PartsSize& size)
{
    shape_for(size); const int W = S.w, H = S.h;
    const Picture g = decode(mid, false); Picture o((size_t)W * H, Pt{ 0, 0, 0, 1 });
    for (int j = first; j <= last; j++) {
        const float c0 = cut(parts, parts - j), c1 = cut(parts, parts - j + 1), len = c1 - c0, end = std::min(24.0f * S.scale, len * 0.5f);
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            const float v = (float)y - middle((float)x), u = (float)x + S.slant * v - c0;
            if (u < -20.0f * S.scale || u > len + 20.0f * S.scale) continue;
            const float su = u < end ? S.mid0 + u : u > len - end ? S.mid1 + u - len : S.mid0 + end + (u - end) * (S.mid1 - S.mid0 - 2.0f * end) / std::max(len - 2.0f * end, 1.0f);
            const float r = half(su) / half((float)x), sv = v * r, sx = su - S.slant * sv; const Pt c = at(g, sx, middle(sx) + sv);
            Pt& d = o[(size_t)y * W + x]; d.r = std::max(d.r, c.r); d.g = std::max(d.g, c.g); d.b = std::max(d.b, c.b); } }
    encode(o, false, out);
}
#endif   // JSP_US_CODE
