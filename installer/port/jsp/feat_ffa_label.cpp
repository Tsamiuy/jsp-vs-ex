/* feat_ffa_label.cpp : the "WATCHING <name>" plate of Free For All, drawn after the battle screen's own parts.
 *
 * What it shows: a player without lives watches another fighter (feat_ffa_watch.cpp). The plate says whom, in that fighter's colour, and that
 * L1 and R1 change it.
 *
 * The look: a black strip that fades out at both ends with a silver line under it and slanted gold letters on a slanted black tab, as the
 * game's TIME strip, and the yellow arrows of the game's choice windows, all drawn here. The buttons are the game's own pictures, the ones of
 * its hint bars, read from the game's video memory (none is stored in the port); a drawn button stands in when they are not found. The letters come from the menu font file the overlay uses (menu_font.jmf; its planes 2 and 3
 * are the letters' rim and body), coloured from top to bottom here because the overlay's own text has one colour only.
 *
 * It only draws. Whether there is anything to show, never in an online session (jsp_session_on()), is decided by feat_ffa_watch.cpp.
 *
 * ffa_switch_hint(size) is the other picture: L1 / R1, for the title of the KOs window of this mode.
 * ffa_label(name, colour, size) gives a finished straight-alpha picture; it is made again only when one of the three changes. */
#include "jsp_region.h"
#if JSP_US_CODE   // addresses and functions of the US disc; its callers reach it through weak symbols
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif
#include "feat_ffa_label.h"
#include "feat_ffa_draw.h"

extern "C" uint8_t* vm_base;

using namespace ffa_draw;
namespace {
/* The game's button pictures: 35 pictures of 64 x 64 in video memory, one after the other, A R G B in Z order. They are there from the start of
 * the game and do not move; should a version have them somewhere else, the Cross picture is looked for in the first 4 MB. */
constexpr int kPadL1 = 8, kPadR1 = 11, kPadCross = 7;
constexpr uint32_t kPadPics = 0xC00CF800u, kPadPic = 0x4000u;
struct PadPic { std::vector<uint8_t> px; int x0 = 0, y0 = 0, x1 = 0, y1 = 0; };   // R G B A; the box that is not empty
bool pad_cross_at(uint32_t base)
{
    const uint8_t* p = vm_base + base + kPadCross * kPadPic + 0x3000u;
    uint64_t h = 0xCBF29CE484222325ull;
    for (int i = 0; i < 256; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    return h == 0x8B7C78FDA815F843ull;
}
const PadPic* pad_picture(int n)
{
    static PadPic pic[2]; static int state = 0;   // 0 not looked yet, 1 there, 2 not found
    if (!state) {
        uint32_t base = 0;
        if (pad_cross_at(kPadPics)) base = kPadPics;
        for (uint32_t a = 0xC0000000u; !base && a < 0xC0400000u; a += 0x800u) if (pad_cross_at(a)) base = a;
        state = base ? 1 : 2;
        std::printf("[ffa] button pictures: %s %08X\n", base ? "found at" : "not found, drawn ones instead", base);
        for (int k = 0; base && k < 2; k++) {
            const uint8_t* q = vm_base + base + (uint32_t)(k ? kPadR1 : kPadL1) * kPadPic;
            PadPic& o = pic[k]; o.px.resize(64 * 64 * 4); o.x0 = o.y0 = 64;
            for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) {
                uint32_t m = 0;
                for (int b = 0; b < 6; b++) m |= (uint32_t)((x >> b) & 1) << (2 * b) | (uint32_t)((y >> b) & 1) << (2 * b + 1);
                const uint8_t* t = q + 4u * m; uint8_t* d = &o.px[(size_t)(y * 64 + x) * 4];
                d[0] = t[1]; d[1] = t[2]; d[2] = t[3]; d[3] = t[0];
                if (t[0] > 24) { o.x0 = std::min(o.x0, x); o.y0 = std::min(o.y0, y); o.x1 = std::max(o.x1, x + 1); o.y1 = std::max(o.y1, y + 1); }
            }
            if (o.x1 <= o.x0) state = 2;
        }
    }
    return state == 1 ? &pic[n == kPadR1] : nullptr;
}
void button(Canvas& cv, float cx, float cy, float s, const char* t)
{
    if (const PadPic* p = pad_picture(t[0] == 'R' ? kPadR1 : kPadL1)) {
        const float k = 29.0f * s / (float)(p->y1 - p->y0), w = (p->x1 - p->x0) * k, h = 29.0f * s, x0 = cx - w * 0.5f, y0 = cy - h * 0.5f;
        cv.each(x0, y0, x0 + w, y0 + h, [&](float x, float y, Rgb& c, float& a) {
            const float u = (x - x0) / k + p->x0 - 0.5f, v = (y - y0) / k + p->y0 - 0.5f, fu = u - std::floor(u), fv = v - std::floor(v);
            const int iu = (int)std::floor(u), iv = (int)std::floor(v);
            float sum[4] = {};
            for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) {
                const int X = iu + i, Y = iv + j;
                if (X < 0 || Y < 0 || X > 63 || Y > 63) continue;
                const uint8_t* d = &p->px[(size_t)(Y * 64 + X) * 4];
                const float q = (i ? fu : 1 - fu) * (j ? fv : 1 - fv) * d[3] / 255.0f;
                sum[0] += d[0] / 255.0f * q; sum[1] += d[1] / 255.0f * q; sum[2] += d[2] / 255.0f * q; sum[3] += q;
            }
            if (sum[3] > 0.0f) { c = { sum[0] / sum[3], sum[1] / sum[3], sum[2] / sum[3] }; a = sum[3]; } });
        return;
    }
    const float hw = 17.0f * s, hh = 14.5f * s, r = 6.0f * s;
    cv.each(cx - hw, cy - hh, cx + hw, cy + hh, [&](float x, float y, Rgb& c, float& a) {
        const float d = inside(x, y, cx - hw, cy - hh, cx + hw, cy + hh, r) / s;
        if (d < 0.0f) return;
        const float v = (y - (cy - hh)) / (2.0f * hh);
        a = 1.0f;
        if (d < 1.6f) c = { 0.03f, 0.03f, 0.03f };                                       // the black edge
        else if (d < 3.4f) { const float g = 0.62f - 0.46f * v; c = { g, g, g }; }         // the light falls on it from above
        else { const float g = 0.27f - 0.20f * v; c = { g, g, g }; } });
    static const Shade white{ { 1, 1, 1 }, { 1, 1, 1 }, { 0.82f, 0.82f, 0.82f }, 0.55f };
    const float sc = 0.56f * s;
    cv.text(cx - font().width(t) * sc * 0.5f, cy - font().cap() * sc * 0.5f, t, sc, white, 0.8f);
}
void arrow(Canvas& cv, float cx, float cy, float s, int dir)   // -1 to the left, 1 to the right
{
    const float L = 10.0f * s, H = 7.0f * s;
    cv.each(cx - L, cy - H - 2, cx + L, cy + H + 2, [&](float x, float y, Rgb& c, float& a) {
        const float u = (x - cx) * (float)dir / L + 0.5f;                                  // 0 at the foot, 1 at the tip
        const float d = std::min(u * L, ((1.0f - u) * H - std::fabs(y - cy)) * L / std::hypot(L, H));
        if (d < 0.0f) return;
        a = 1.0f; c = d < 1.5f * s ? Rgb{ 0.10f, 0.07f, 0.0f } : mix({ 1.0f, 0.96f, 0.35f }, { 0.95f, 0.62f, 0.02f }, (y - cy + H) / (2.0f * H)); });
}
}  // namespace

const FfaLabel* ffa_label(const char* name, uint32_t rgba, float s)
{
    static FfaLabel made[4]; static std::string key[4]; static int next = 0;
    if (!font().ok) return nullptr;
    char k[96]; std::snprintf(k, sizeof k, "%s|%08X|%.2f", name, rgba, s);
    for (int i = 0; i < 4; i++) if (key[i] == k) return &made[i];
    const Font& f = font();
    float ns = 0.86f * s; const float room = 226.0f * s;
    float nw = f.width(name) * ns; if (nw > room) { ns *= room / nw; nw = room; }
    const char* word = "WATCHING";
    const float ws = 0.50f * s, ww = f.width(word) * ws;
    const float half = std::max(nw * 0.5f, 62.0f * s) + 34.0f * s;                          // from the middle to an arrow
    const int W = 2 * (int)std::ceil(half + 58.0f * s), H = (int)std::ceil(62.0f * s);
    const float cx = W * 0.5f, y0 = 20.0f * s, y1 = 56.0f * s, cy = (y0 + y1) * 0.5f;
    Canvas cv(W, H);
    /* the strip: black, fading out at both ends, a silver line at its foot */
    cv.each(0, y0, (float)W, y1 + 3.0f * s, [&](float x, float y, Rgb& c, float& a) {
        const float e = std::clamp((cx - std::fabs(x - cx)) / (52.0f * s), 0.0f, 1.0f), fade = e * e * (3 - 2 * e);
        if (y < y1) { const float g = 0.13f - 0.12f * (y - y0) / (y1 - y0); c = { g, g, g }; a = 0.84f * fade; if (y < y0 + 1.2f * s) { c = { 0.55f, 0.55f, 0.55f }; a = 0.55f * fade; } }
        else { const float g = 0.90f - 0.45f * (y - y1) / (3.0f * s); c = { g, g, g }; a = fade; } });
    /* the tab with the word, slanted as the letters are */
    const float th = 22.0f * s, tw = ww * 0.5f + 16.0f * s, ty = 3.0f * s;
    cv.each(cx - tw - 12 * s, ty, cx + tw + 12 * s, ty + th, [&](float x, float y, Rgb& c, float& a) {
        const float lean = (ty + th * 0.5f - y) * 0.42f, d = std::min({ tw - std::fabs(x - cx - lean), y - ty, ty + th - y });
        if (d < 0.0f) return;
        const float v = (y - ty) / th;
        a = 1.0f; if (d < 1.3f * s) { const float g = 0.85f - 0.40f * v; c = { g, g, g }; } else { const float g = 0.10f * (1 - v); c = { g, g, g }; } });
    cv.text(cx - ww * 0.5f, ty + (th - f.cap() * ws) * 0.5f, word, ws, kGold, 1.0f);
    /* the name in the watched fighter's colour: nearly white at the top, deep at the foot */
    Rgb col{ (rgba & 255) / 255.0f, ((rgba >> 8) & 255) / 255.0f, ((rgba >> 16) & 255) / 255.0f };
    const float pale = std::min({ col.r, col.g, col.b }) * 0.8f;                            // the feed's pale colours, made strong again
    if (pale < 0.7f) { auto full = [&](float v) { return (v - pale) / (1.0f - pale); }; col = { full(col.r), full(col.g), full(col.b) }; }
    const Shade own{ mix(col, { 1, 1, 1 }, 0.80f), col, mix(col, { 0, 0, 0 }, 0.42f), 0.50f };
    const float ny = cy + 3.0f * s;
    cv.text(cx - nw * 0.5f, ny - f.cap() * ns * 0.5f, name, ns, own, 1.4f);
    arrow(cv, cx - half, ny, s, -1); arrow(cv, cx + half, ny, s, 1);
    button(cv, cx - half - 30.0f * s, ny, s, "L1"); button(cv, cx + half + 30.0f * s, ny, s, "R1");
    FfaLabel& o = made[next]; key[next] = k; next = (next + 1) % 4;
    finish(cv, W, H, o);
    return &o;
}

const FfaLabel* ffa_switch_hint(float s)
{
    static FfaLabel o; static float have = 0.0f;
    if (have == s) return &o;
    if (!font().ok) return nullptr;
    const int W = (int)std::ceil(104.0f * s), H = (int)std::ceil(34.0f * s);
    const float cx = W * 0.5f, cy = H * 0.5f, sc = 1.0f * s;
    Canvas cv(W, H);
    button(cv, cx - 32.0f * s, cy, s, "L1"); button(cv, cx + 32.0f * s, cy, s, "R1");
    cv.text(cx - font().width("/") * sc * 0.5f, cy - font().cap() * sc * 0.5f, "/", sc, kGold, 1.4f);
    finish(cv, W, H, o); have = s;
    return &o;
}
/* for the KOs window's title (feat_ko_window.cpp), which is shown at 0.8 of its size */
extern "C" const uint8_t* jsp_ffa_rule_hint(int* w, int* h)
{
    const FfaLabel* l = ffa_switch_hint(0.76f);
    if (!l) return nullptr;
    *w = l->w; *h = l->h; return l->px.data();
}
#endif   // JSP_US_CODE
