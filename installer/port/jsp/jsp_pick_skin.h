// ENHANCEMENT (menus in the game's own look): the painter the port's menus draw with (the Training and Ghost menus, jsp_train_skin.h and
// jsp_label_face.h): panels, rules, the row band and the gold cursor, button glyphs and arrows, the guide line and text in the game's
// own art (jsp_pick_art.h), into an RGBA picture the overlay blits (jsp_overlay_blit_rgba) plus a few texts in the overlay's menu-label
// font. Header only and pure (no Windows, toolkit or game calls); host-tested by installer/tools/pick_art_test.cpp.
//
// Every piece has a drawn fallback in the same palette, used when the player's game data did not give it (art == nullptr or the piece
// missing): black glass panel with a light rim, a gold gradient cursor, drawn circle glyphs, and the overlay font for the text.
// Layout space: 1280 x 720 (the overlay stretches it). Motion: `open` 0..1 fades the frame in and lifts it 12 px; `sweep` 0..1 grows the
// cursor's gold sweep after a move.
#ifndef JSP_PICK_SKIN_H
#define JSP_PICK_SKIN_H

#include "jsp_pick_art.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace jpskin {

using jpart::Image;
enum Mode { OVER, GLOW };   // GLOW: an additive picture (black = nothing) drawn as light over the frame

// Premultiplied float RGBA picture. w x h are its pixels. `s` is how many pixels one layout unit is (1 unless the painter asked for a
// sharper picture with make(W, H, S)): fill, hgrad, image and text take layout coordinates and draw s times as large, so a picture
// painted for a large window is set at that size instead of being stretched afterwards. over() and c[] are pixels.
struct Canvas {
    int w = 0, h = 0, s = 1;
    std::vector<float> c;
    void make(int W, int H, int S = 1) { s = std::clamp(S, 1, 4); w = std::max(W, 1) * s; h = std::max(H, 1) * s; c.assign(size_t(w) * size_t(h) * 4, 0.0f); }
    void over(int x, int y, float r, float g, float b, float a)   // premultiplied source
    {
        if (x < 0 || y < 0 || x >= w || y >= h || a <= 0.0f) return;
        float* d = &c[(size_t(y) * w + x) * 4];
        const float k = 1.0f - std::min(a, 1.0f);
        d[0] = r + d[0] * k; d[1] = g + d[1] * k; d[2] = b + d[2] * k; d[3] = std::min(a, 1.0f) + d[3] * k;
    }
    void fill(float x, float y, float W, float H, uint8_t r, uint8_t g, uint8_t b, float a)
    {
        x *= s; y *= s; W *= s; H *= s;
        for (int yy = int(std::floor(y)); yy < int(std::ceil(y + H)); yy++)
            for (int xx = int(std::floor(x)); xx < int(std::ceil(x + W)); xx++) over(xx, yy, r / 255.0f * a, g / 255.0f * a, b / 255.0f * a, a);
    }
    // a horizontal gradient of one colour, alpha a0 at the left to a1 at the right
    void hgrad(float x, float y, float W, float H, uint8_t r, uint8_t g, uint8_t b, float a0, float a1)
    {
        x *= s; y *= s; W *= s; H *= s;
        for (int xx = int(x); xx < int(x + W); xx++) {
            const float t = W > 1 ? (xx - x) / (W - 1) : 0.0f, a = a0 + (a1 - a0) * t;
            for (int yy = int(y); yy < int(y + H); yy++) over(xx, yy, r / 255.0f * a, g / 255.0f * a, b / 255.0f * a, a);
        }
    }
    // src rect of `im` stretched onto the dst rect (bilinear, clamped inside the src rect); tint multiplies the colour
    void image(const Image& im, float sx, float sy, float sw, float sh, float dx, float dy, float dw, float dh, float alpha, Mode mode = OVER,
               float tr = 1, float tg = 1, float tb = 1)
    {
        dx *= s; dy *= s; dw *= s; dh *= s;
        if (!im.ok() || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0 || alpha <= 0) return;
        const int x0 = std::max(0, int(std::floor(dx))), x1 = std::min(w, int(std::ceil(dx + dw)));
        const int y0 = std::max(0, int(std::floor(dy))), y1 = std::min(h, int(std::ceil(dy + dh)));
        const float lo_x = sx, hi_x = sx + sw - 1, lo_y = sy, hi_y = sy + sh - 1;
        const float i255 = 1.0f / 255.0f, i255sq = i255 * i255;
        for (int y = y0; y < y1; y++) {
            const float v = std::clamp(sy + (y + 0.5f - dy) / dh * sh - 0.5f, lo_y, hi_y);
            const int iy = std::min(int(v), im.h - 1), jy = std::min(iy + 1, std::min(int(hi_y), im.h - 1)); const float fy = v - iy;
            const uint8_t *r0 = &im.px[size_t(iy) * im.w * 4], *r1 = &im.px[size_t(jy) * im.w * 4];
            float* d = &c[(size_t(y) * w + x0) * 4];
            for (int x = x0; x < x1; x++, d += 4) {
                const float u = std::clamp(sx + (x + 0.5f - dx) / dw * sw - 0.5f, lo_x, hi_x);
                const int ix = std::min(int(u), im.w - 1), jx = std::min(ix + 1, std::min(int(hi_x), im.w - 1)); const float fx = u - ix;
                const uint8_t *p00 = r0 + size_t(ix) * 4, *p10 = r0 + size_t(jx) * 4, *p01 = r1 + size_t(ix) * 4, *p11 = r1 + size_t(jx) * 4;
                // bilinear on premultiplied values: each texel's weight times its alpha
                const float w00 = (1 - fx) * (1 - fy) * p00[3], w10 = fx * (1 - fy) * p10[3], w01 = (1 - fx) * fy * p01[3], w11 = fx * fy * p11[3];
                float sa = (w00 + w10 + w01 + w11) * i255;
                if (sa <= 0.0f) continue;
                const float sr = (p00[0] * w00 + p10[0] * w10 + p01[0] * w01 + p11[0] * w11) * i255sq, sg = (p00[1] * w00 + p10[1] * w10 + p01[1] * w01 + p11[1] * w11) * i255sq,
                            sb = (p00[2] * w00 + p10[2] * w10 + p01[2] * w01 + p11[2] * w11) * i255sq;
                if (mode == GLOW) sa = std::max(sr, std::max(sg, sb));
                const float a = sa * alpha;
                if (a <= 0.0f) continue;
                const float k = 1.0f - std::min(a, 1.0f);
                d[0] = sr * tr * alpha + d[0] * k; d[1] = sg * tg * alpha + d[1] * k; d[2] = sb * tb * alpha + d[2] * k; d[3] = std::min(a, 1.0f) + d[3] * k;
            }
        }
    }
    void image(const Image& im, float dx, float dy, float dw, float dh, float alpha, Mode mode = OVER) { image(im, 0, 0, float(im.w), float(im.h), dx, dy, dw, dh, alpha, mode); }
    // text in the game's font; (x, baseline) in this canvas; colour 0..255
    float text(const jpart::Font& f, float x, float base, const std::string& s, float scale, uint8_t r, uint8_t g, uint8_t b, float alpha)
    {
        const float top = base - f.base * scale;
        for (unsigned char ch : s) {
            const jpart::Glyph& q = f.g[(ch >= 32 && ch < 127 ? ch : '?') - 32];
            if (!q.ok) continue;
            if (q.w > 0 && q.h > 0 && ch != ' ')
                image(f.atlas, float(q.ax), float(q.ay), float(q.w), float(q.h), x + q.l * scale, top + q.top * scale, q.w * scale, q.h * scale, alpha, OVER,
                      r / 255.0f, g / 255.0f, b / 255.0f);
            x += (q.l + q.w + q.r) * scale;
        }
        return x;
    }
    void straight(std::vector<uint8_t>& out) const
    {
        const size_t n = size_t(w) * size_t(h);
        out.assign(n * 4, 0);
        for (size_t i = 0; i < n; i++) {
            const float a = c[i * 4 + 3];
            if (a <= 0.0f) continue;   // clear: stays 0, 0, 0, 0
            const float inv = 255.0f / a;
            for (int k = 0; k < 3; k++) out[i * 4 + k] = uint8_t(std::clamp(c[i * 4 + k] * inv, 0.0f, 255.0f) + 0.5f);
            out[i * 4 + 3] = uint8_t(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f);
        }
    }
};

// ---- what the menus pass in -----------------------------------------------------------------------------------------------------------
enum Tone { WHITE, GREY, AMBER, DIM };   // DIM: a row that was not chosen (grey at half strength)
struct Guide { int glyph = jpart::PG_CROSS, glyph2 = -1; std::string s; };   // glyph2: drawn on the same spot (Left + Right: one D-pad, both arms lit)

// A text the overlay draws in its own font (when the game font is missing), on top of the picture.
struct TextOp { float x, y; std::string s; float scale; uint32_t rgba; int style; };

inline uint32_t rgba(uint8_t r, uint8_t g, uint8_t b, float a) { return uint32_t(r) | uint32_t(g) << 8 | uint32_t(b) << 16 | uint32_t(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f) << 24; }

// The painter of one frame: the canvas, its place on screen and the overlay texts.
class Painter {
public:
    using Measure = std::function<float(const std::string&, float)>;   // the overlay font's width (0 when it has none)
    Painter(const jpart::Art* art, Measure ov) : a_(art), ov_(std::move(ov)) {}
    bool font() const { return a_ && a_->font.ok(); }
    float tw(const std::string& s, float scale) const
    {
        if (font()) return a_->font.width(s, scale);
        const float w = ov_ ? ov_(s, scale * kOvScale) : 0.0f;
        return w > 0 ? w : float(s.size()) * 14.0f * scale;
    }
    // s cut to w pixels at this scale ("..." when cut)
    std::string fit(const std::string& s, float w, float scale) const
    {
        if (tw(s, scale) <= w) return s;
        std::string t = s;
        while (!t.empty() && tw(t + "...", scale) > w) t.pop_back();
        while (!t.empty() && t.back() == ' ') t.pop_back();
        return t.empty() ? std::string() : t + "...";
    }
    // body text: the game's font, else the overlay font (style 0) placed at the same baseline
    void text(Canvas& c, int fx, int fy, float x, float base, const std::string& s, float scale, int tone, float alpha, std::vector<TextOp>& ops,
              bool dark = false) const
    {
        uint8_t r = 255, g = 255, b = 255;
        if (dark) r = g = b = 24; else if (tone == GREY) r = g = b = 190; else if (tone == AMBER) { r = 255; g = 204; b = 40; }
        else if (tone == DIM) { r = g = b = 190; alpha *= 0.5f; }
        if (font()) { c.text(a_->font, x, base, s, scale, r, g, b, alpha); return; }
        ops.push_back({ fx + x, fy + base - 21.0f * scale * kOvScale, s, scale * kOvScale, rgba(r, g, b, alpha), dark ? 1 : 0 });
    }
    // the 9-slice pause panel (corner size k: 64 = as authored)
    void panel(Canvas& c, float x, float y, float W, float H, float k, float al) const
    {
        if (a_ && a_->panel_ok()) {
            const Image* p = a_->pl;
            const float xs[3] = { x, x + k, x + W - k }, ws[3] = { k, W - 2 * k, k }, ys[3] = { y, y + k, y + H - k }, hs[3] = { k, H - 2 * k, k };
            for (int r = 0; r < 3; r++) for (int q = 0; q < 3; q++) c.image(p[r * 3 + q], xs[q], ys[r], ws[q], hs[r], al);
            return;
        }
        c.fill(x + 2, y + 2, W - 4, H - 4, 0, 0, 0, 0.75f * al);         // fallback: black glass, opaque header band, light rim
        c.fill(x + 2, y + 2, W - 4, std::min(k - 6, H - 4), 0, 0, 0, 0.25f * al);
        c.fill(x, y, W, 2, 200, 200, 200, 0.9f * al); c.fill(x, y + H - 2, W, 2, 200, 200, 200, 0.9f * al);
        c.fill(x, y, 2, H, 200, 200, 200, 0.9f * al); c.fill(x + W - 2, y, 2, H, 200, 200, 200, 0.9f * al);
    }
    void rule(Canvas& c, float x, float y, float W, float al) const
    {
        if (a_ && a_->rule.ok()) c.image(a_->rule, x, y, W, 8, al);
        else c.hgrad(x, y + 3, W, 2, 255, 255, 255, 0.0f, 0.9f * al);
    }
    void row_band(Canvas& c, float x, float y, float W, float H, float al) const
    {
        if (a_ && a_->band.ok()) c.image(a_->band, 0, 0, float(a_->band.w), 50, x, y, W, H, 0.55f * al);
        else c.hgrad(x, y, W, H, 255, 255, 255, 0.0f, 0.22f * al);
    }
    void cursor(Canvas& c, float x, float y, float W, float H, float sweep, float al) const
    {
        const float sw = std::max(1.0f, W * (0.35f + 0.65f * std::clamp(sweep, 0.0f, 1.0f)));
        if (a_ && a_->cursor.ok() && a_->cursorline.ok()) {
            c.image(a_->cursor, 0, 1, float(a_->cursor.w), 41, x + W - sw, y, sw, H, al, GLOW);
            c.image(a_->cursorline, 0, 0, float(a_->cursorline.w), 26, x, y + H - 13, W, 26, al, GLOW);
            return;
        }
        c.hgrad(x + W - sw, y, sw, H, 255, 176, 0, 0.0f, 0.85f * al);
        c.hgrad(x, y + H - 2, W, 2, 255, 220, 80, 0.2f * al, 1.0f * al);
    }
    // a button glyph, size s (fallback: a dark disc with the drawn symbol)
    void glyph(Canvas& c, int g, float x, float y, float s, float al) const
    {
        if (a_ && g >= 0 && g < jpart::PG_N && a_->pad[g].ok()) { c.image(a_->pad[g], x, y, s, s, al); return; }
        const float cx = x + s / 2, cy = y + s / 2, R = s * 0.45f;
        for (int yy = int(y); yy < int(y + s); yy++)
            for (int xx = int(x); xx < int(x + s); xx++) {
                const float dx = xx + 0.5f - cx, dy = yy + 0.5f - cy, d = std::sqrt(dx * dx + dy * dy);
                float cov = std::clamp(R - d + 0.5f, 0.0f, 1.0f);
                if (cov <= 0) continue;
                uint8_t r = 50, gg = 50, b = 56;
                const float u = dx / R, v = dy / R;
                bool mark = false;
                if (g == jpart::PG_CROSS) { mark = (std::fabs(u - v) < 0.2f || std::fabs(u + v) < 0.2f) && std::fabs(u) < 0.55f && std::fabs(v) < 0.55f; if (mark) { r = 130; gg = 150; b = 255; } }
                else if (g == jpart::PG_CIRCLE) { const float q = std::sqrt(u * u + v * v); mark = q > 0.36f && q < 0.6f; if (mark) { r = 255; gg = 80; b = 90; } }
                else { const float t = g == jpart::PG_UP ? -v : g == jpart::PG_DOWN ? v : g == jpart::PG_LEFT ? -u : u, o = (g == jpart::PG_UP || g == jpart::PG_DOWN) ? u : v;
                       mark = t > -0.15f && t < 0.55f && std::fabs(o) < (0.55f - t) * 0.9f; if (mark) { r = 255; gg = 140; b = 0; } }
                c.over(xx, yy, r / 255.0f * cov * al, gg / 255.0f * cov * al, b / 255.0f * cov * al, cov * al);
            }
    }
    // the guide strip; returns its width (measure only when c is null)
    // a plain arrowhead (the value arrows of the game's own character select): dir -1 left, +1 right, s px tall
    void arrow(Canvas& c, int dir, float x, float y, float s, bool amber, float al) const
    {
        const uint8_t r = 255, g = amber ? 204 : 255, b = amber ? 40 : 255;
        const float w = s * 0.62f;
        for (int yy = int(y); yy < int(y + s); yy++)
            for (int xx = int(x); xx < int(x + w + 1); xx++) {
                const float v = std::fabs(yy + 0.5f - (y + s / 2)) / (s / 2), u = (xx + 0.5f - x) / w;   // u 0..1 across, v 0..1 from the axis
                const float t = dir < 0 ? u : 1.0f - u;                                                   // 0 at the tip
                const float cov = std::clamp((t - v) * w + 0.5f, 0.0f, 1.0f) * (u >= 0 && u <= 1 ? 1.0f : 0.0f);
                if (cov > 0) c.over(xx, yy, r / 255.0f * cov * al, g / 255.0f * cov * al, b / 255.0f * cov * al, cov * al);
            }
    }
    // the guide strip at (x, y), `width` wide (0: as wide as its items); returns its width. The game's sizes: glyph 26 px, text cap 18 px.
    float guide(Canvas* c, int fx, int fy, float x, float y, const std::vector<Guide>& gs, float al, std::vector<TextOp>* ops, float width = 0) const
    {
        const float H = 39, gs_ = 26, sc = 0.75f;
        float w = 36;
        for (const Guide& g : gs) w += gs_ + 6 + tw(g.s, sc) + 24;
        w = std::max(w + 6, width);
        if (!c) return w;
        if (a_ && a_->guide_ok()) {
            const float lw = 32, rw = 32;
            c->image(a_->guide[0], x, y, lw, H, al); c->image(a_->guide[1], x + lw, y, w - lw - rw, H, al); c->image(a_->guide[2], x + w - rw, y, rw, H, al);
        } else { c->fill(x + 10, y + 3, w - 20, H - 6, 196, 196, 196, 0.95f * al); c->fill(x + 10, y + 3, w - 20, 3, 30, 30, 30, al); c->fill(x + 10, y + H - 6, w - 20, 3, 30, 30, 30, al); }
        float px = x + 36;
        for (const Guide& g : gs) {
            glyph(*c, g.glyph, px, y + (H - gs_) / 2, gs_, al);
            if (g.glyph2 >= 0) glyph(*c, g.glyph2, px, y + (H - gs_) / 2, gs_, al);   // the same D-pad with the second arm lit too
            px += gs_;
            px += 6;
            text(*c, fx, fy, px, y + 28, g.s, sc, WHITE, al, *ops, true);
            px += tw(g.s, sc) + 24;
        }
        return w;
    }
    // a menu title, as the game's title plates ("Pause Menu", "Main Menu"): the overlay's heavy-italic menu-label font in its "off" style
    // (white-to-grey letters, black rim, the italic lean), at the plate's cap height (kTitleCap); (x, top) = the top-left of the capitals
    void title(float x, float top, const std::string& s, float al, std::vector<TextOp>& ops) const
    {
        ops.push_back({ x, top, s, kTitleCap / 21.0f, rgba(255, 255, 255, al), 0 });
    }
    static constexpr float kTitleCap = 31.0f;   // the "Pause Menu" plate's capitals at 720p (its letters, rim included, span 37 px)
    // the dotted rule of the game's notice window (else a faint line)
    void dots(Canvas& c, float x, float y, float W, float al) const
    {
        if (a_ && a_->dots.ok()) c.image(a_->dots, x, y, W, 4, 0.7f * al);
        else c.hgrad(x, y + 1, W, 1, 255, 255, 255, 0.35f * al, 0.0f);
    }
    static constexpr float kOvScale = 0.9f;   // the overlay font is wider: a little smaller at the same nominal size
private:
    const jpart::Art* a_;
    Measure ov_;
};

}  // namespace jpskin

#endif
