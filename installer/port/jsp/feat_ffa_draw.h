/* feat_ffa_draw.h : what the drawn pictures of Free For All share (feat_ffa_label.cpp, feat_ffa_table.cpp): the letters of the overlay's menu
 * font file (menu_font.jmf; its third and fourth picture are the letters' rim and body), coloured from top to bottom, and a canvas. It only draws: whether it is used, never in an online
 * session (jsp_session_on()), is decided by its callers. */
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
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

namespace ffa_draw {
constexpr int SS = 3;                               // drawn three times as large, then made smaller: smooth edges

struct Font {
    uint32_t hd[10] = {}; std::vector<uint16_t> met; std::vector<uint8_t> px; bool ok = false;
    void load()
    {
        std::string dir[3];
        if (const char* e = std::getenv("JSP_MENU_LABEL_DIR")) dir[0] = std::string(e) + "/";
#ifdef _WIN32
        char p[1024]; const DWORD n = GetModuleFileNameA(nullptr, p, sizeof p);
        if (n && n < sizeof p) { dir[1] = p; dir[1].resize(dir[1].find_last_of("\\/") + 1); }
#endif
        for (const std::string& d : dir) {
            FILE* f = std::fopen((d + "menu_font.jmf").c_str(), "rb");
            if (!f) continue;
            if (std::fread(hd, 4, 10, f) == 10 && !std::memcmp(hd, "JMF1", 4) && hd[1] <= 8192 && hd[2] <= 8192 && hd[3] >= 4 && hd[5] <= 256) {
                met.resize((size_t)hd[5] * 8); px.resize((size_t)hd[1] * hd[2] * 4);
                ok = std::fread(met.data(), 16, hd[5], f) == hd[5] && std::fread(px.data(), 4, (size_t)hd[1] * hd[2], f) == (size_t)hd[1] * hd[2];
            }
            if (ok) {
                ok = hd[4] <= 63 && hd[5] > 63 - hd[4] && hd[6] && hd[6] <= hd[2]
                     && hd[7] <= hd[6] && hd[8] <= hd[2] && hd[9] && hd[9] <= hd[6];
                for (size_t i = 0; ok && i < met.size(); i += 8)
                    ok = met[i] + met[i+2] <= hd[1] && met[i+1] + 3*hd[8] + hd[6] <= hd[2];
            }
            std::fclose(f);
            return;
        }
    }
    const uint16_t* glyph(char ch) const { uint32_t c = (unsigned char)ch; if (c < hd[4] || c >= hd[4] + hd[5]) c = '?'; return &met[(size_t)(c - hd[4]) * 8]; }
    float cap() const { return (float)hd[9]; }
    float width(const char* s) const { float w = 0; for (; *s; s++) w += glyph(*s)[4] / 16.0f; return w; }
    float alpha(const uint16_t* m, int plane, float x, float y) const   // 0 to 1, between the picture's points
    {
        const int cw = m[2], ch = (int)hd[6], ix = (int)std::floor(x), iy = (int)std::floor(y);
        if (ix < -1 || iy < -1 || ix >= cw || iy >= ch) return 0.0f;
        const float fx = x - ix, fy = y - iy;
        auto at = [&](int a, int b) { return a < 0 || b < 0 || a >= cw || b >= ch ? 0.0f : px[((size_t)(m[1] + plane * (int)hd[8] + b) * hd[1] + m[0] + a) * 4 + 3] / 255.0f; };
        return (at(ix, iy) * (1 - fx) + at(ix + 1, iy) * fx) * (1 - fy) + (at(ix, iy + 1) * (1 - fx) + at(ix + 1, iy + 1) * fx) * fy;
    }
};
inline Font& font() { static Font f; static const bool once = (f.load(), true); (void)once; return f; }

struct Rgb { float r, g, b; };
inline Rgb mix(Rgb a, Rgb b, float t) { t = std::clamp(t, 0.0f, 1.0f); return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t }; }
struct Shade { Rgb top, mid, low; float at;             // from the letters' top to their bottom, `at` = where mid sits
    Rgb of(float t) const { return t < at ? mix(top, mid, t / at) : mix(mid, low, (t - at) / (1.0f - at)); } };

struct Canvas {
    int w, h; std::vector<float> px;                    // premultiplied; sizes in drawing points, stored SS times as large
    Canvas(int W, int H) : w(W * SS), h(H * SS), px((size_t)w * h * 4) {}
    void put(int x, int y, Rgb c, float a)
    {
        if (a <= 0.0f || x < 0 || y < 0 || x >= w || y >= h) return;
        a = std::min(a, 1.0f); float* p = &px[((size_t)y * w + x) * 4];
        p[0] = c.r * a + p[0] * (1 - a); p[1] = c.g * a + p[1] * (1 - a); p[2] = c.b * a + p[2] * (1 - a); p[3] = a + p[3] * (1 - a);
    }
    template <class F> void each(float x0, float y0, float x1, float y1, F f)   // f(x, y) gives a colour and how much of it
    {
        for (int y = std::max(0, (int)(y0 * SS)); y < std::min(h, (int)std::ceil(y1 * SS)); y++)
            for (int x = std::max(0, (int)(x0 * SS)); x < std::min(w, (int)std::ceil(x1 * SS)); x++) {
                Rgb c{}; float a = 0.0f; f((x + 0.5f) / SS, (y + 0.5f) / SS, c, a); put(x, y, c, a); }
    }
    void text(float x, float y, const char* s, float sc, const Shade& sh, float rim, float aspect = 1.0f, float lean = 0.0f)   // y = the capitals' top
    {
        const Font& f = font();
        for (int plane = 2; plane < 4; plane++) {
            float pen = x;
            for (const char* t = s; *t; t++) {
                const uint16_t* m = f.glyph(*t);
                const float gx = pen - (int16_t)m[3] * sc * aspect, gy = y + f.cap() * sc - f.hd[7] * sc;
                if (m[2]) each(gx - lean * f.hd[6] * sc, gy, gx + (m[2] * aspect + lean * f.hd[6]) * sc, gy + f.hd[6] * sc, [&](float X, float Y, Rgb& c, float& a) {
                    a = f.alpha(m, plane, (X - gx + lean * (Y - y - f.cap() * sc * 0.5f)) / (sc * aspect) - 0.5f, (Y - gy) / sc - 0.5f);
                    if (plane == 2) { c = { 0.05f, 0.04f, 0.03f }; a = std::min(1.0f, a * rim); } else c = sh.of((Y - y) / (f.cap() * sc)); });
                pen += m[4] / 16.0f * sc * aspect;
            }
        }
    }
};
/* how far (x, y) is inside a box with round corners; below 0 = outside */
inline float inside(float x, float y, float x0, float y0, float x1, float y1, float r)
{
    const float qx = std::fabs(x - (x0 + x1) * 0.5f) - ((x1 - x0) * 0.5f - r), qy = std::fabs(y - (y0 + y1) * 0.5f) - ((y1 - y0) * 0.5f - r);
    return r - (std::hypot(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f));
}
/* made smaller, straight alpha */
template <class Picture> void finish(const Canvas& cv, int W, int H, Picture& o)
{
    o.w = W; o.h = H; o.px.assign((size_t)W * H * 4, 0);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        float t[4] = {};
        for (int b = 0; b < SS; b++) for (int a = 0; a < SS; a++) { const float* p = &cv.px[((size_t)(y * SS + b) * cv.w + x * SS + a) * 4]; for (int i = 0; i < 4; i++) t[i] += p[i]; }
        uint8_t* d = &o.px[((size_t)y * W + x) * 4];
        if (t[3] <= 0.0f) continue;
        for (int i = 0; i < 3; i++) d[i] = (uint8_t)std::lround(std::clamp(t[i] / t[3], 0.0f, 1.0f) * 255.0f);
        d[3] = (uint8_t)std::lround(std::min(t[3] / (SS * SS), 1.0f) * 255.0f);
    }
}
inline const Shade kGold{ { 1.0f, 0.99f, 0.72f }, { 1.0f, 0.80f, 0.16f }, { 0.78f, 0.42f, 0.02f }, 0.45f };
}  // namespace ffa_draw
