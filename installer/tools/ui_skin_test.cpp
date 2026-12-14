// Host test of the online menu drawing groundwork (installer/port/jsp/jsp_ui_draw.h, jsp_ui_text.h): pixel checks of every primitive on
// small synthetic canvases (anti-aliased edges, slant angle, insets and rims, gradient endpoints, the gold edge line, blur and shadow
// falloff, the shadow cache, halftone density and stagger, tinted / masked / mirrored blits, duotone and darken, the page tone), the
// heavy-italic text on a synthetic .jmf (gold ramp, rim, shadow, width, "..." cuts, right alignment, ASCII), and broken inputs (NaN,
// huge or off-canvas values, a missing font). Synthetic data only: no game files, no GPU; nothing is written.
#include "../port/jsp/jsp_ui_text.h"

#include <chrono>
#include <memory>
#include <system_error>
#include <thread>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
#define CHECKF(c, ...) do { if (!(c)) { std::printf("FAIL line %d: %s: ", __LINE__, #c); std::printf(__VA_ARGS__); std::printf("\n"); fails++; } } while (0)
using namespace jpui;
using jpart::Bytes;

static void px(const Canvas& c, int x, int y, float o[4])   // straight 0..255 colour, alpha 0..1
{
    const float* d = &c.c[(size_t(y) * c.w + x) * 4];
    o[3] = d[3];
    for (int k = 0; k < 3; k++) o[k] = d[3] > 0 ? d[k] / d[3] * 255.0f : 0.0f;
}
static bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }
static Canvas canvas(int w, int h) { Canvas c; c.make(w, h); return c; }

// ---- shapes --------------------------------------------------------------------------------------------------------------------------
static void test_shapes()
{
    // whole-pixel rectangle: exact
    Mask r = rect_mask(2, 3, 5, 4);
    CHECK(r.x == 2 && r.y == 3 && r.w == 5 && r.h == 4 && near(r.sum(), 20, 1e-3f));
    CHECK(r.at(2, 3) == 1.0f && r.at(6, 6) == 1.0f && r.at(1, 3) == 0.0f && r.at(7, 3) == 0.0f);
    // half-pixel left edge: that column half covered, area kept
    Mask h = rect_mask(2.5f, 3, 5, 4);
    CHECK(near(h.at(2, 4), 0.5f, 1e-3f) && near(h.at(7, 4), 0.5f, 1e-3f) && near(h.at(4, 4), 1.0f, 1e-4f) && near(h.sum(), 20, 1e-2f));
    // horizontal edge at a fractional y: within 1/32 (16 sub-rows)
    Mask v = rect_mask(0, 0.25f, 4, 2);
    CHECK(near(v.at(1, 0), 0.75f, 1.0f / 32) && near(v.at(1, 2), 0.25f, 1.0f / 32) && near(v.sum(), 8, 0.2f));
    // the design's plate: area (w - lean h) h, and the slant of its left edge is the lean (7 degrees)
    const float W = 100, H = 50;
    Mask p = para_mask(10, 10, W, H, kLean);
    CHECKF(near(p.sum(), (W - kLean * H) * H, 0.002f * W * H), "area %.2f want %.2f", p.sum(), (W - kLean * H) * H);
    auto left_edge = [&](int y) {   // x where coverage crosses 0.5 on row y
        for (int x = p.x; x < p.x + p.w - 1; x++) {
            const float a = p.at(x, y), b = p.at(x + 1, y);
            if (a < 0.5f && b >= 0.5f) return float(x) + (0.5f - a) / (b - a) + 0.5f;
            if (a >= 0.5f) return float(x) + 0.5f;
        }
        return -1.0f;
    };
    const float e1 = left_edge(14), e2 = left_edge(54), slope = (e1 - e2) / 40.0f;
    CHECKF(near(slope, kLean, 0.004f), "slope %.4f (%.2f deg) want %.4f", slope, std::atan(slope) * 57.2958f, kLean);
    CHECK(near(lean_deg(7), 0.1228f, 0.0005f) && near(std::atan(kLean) * 57.2958f, 6.84f, 0.02f));
    // anti-aliased edges: on every row at most two partly covered pixels at the slanted edge, solid inside, empty outside
    for (int y = 12; y < 58; y++) {
        int partial = 0;
        const float e = left_edge(y);
        for (int x = int(e) - 3; x < int(e) + 3; x++) { const float a = p.at(x, y); partial += a > 0.02f && a < 0.98f; }
        CHECKF(partial >= 1 && partial <= 2, "row %d: %d partial pixels", y, partial);
        CHECK(p.at(int(e) + 3, y) == 1.0f && p.at(int(e) - 3, y) == 0.0f);
    }
    // inset / outset of a rectangle and the rim between them
    const Contour rc{ { 0, 0 }, { 100, 0 }, { 100, 50 }, { 0, 50 } };
    const Contour in = inset(rc, 5), out = inset(rc, -3);
    CHECK(near(in[0].x, 5, 1e-3f) && near(in[0].y, 5, 1e-3f) && near(in[2].x, 95, 1e-3f) && near(in[2].y, 45, 1e-3f));
    CHECK(near(out[0].x, -3, 1e-3f) && near(out[2].y, 53, 1e-3f));
    CHECKF(near(ring_mask(rc, 5).sum(), 100 * 50 - 90 * 40, 2.0f), "ring %.1f", ring_mask(rc, 5).sum());
    CHECKF(near(ring_mask(rc, -3).sum(), 106 * 56 - 100 * 50, 2.0f), "outer ring %.1f", ring_mask(rc, -3).sum());
    const Contour ccw = reversed(rc);   // the other orientation insets the same way
    CHECK(near(inset(ccw, 5)[0].x, 5, 1e-3f) || near(inset(ccw, 5)[0].x, 95, 1e-3f));
    CHECK(near(ring_mask(ccw, 5).sum(), 1400, 2.0f));
    // the slanted plate's inset keeps its lean: corners move along the normals of slanted edges
    const Contour pc = para(0, 0, 100, 50), pi = inset(pc, 4);
    CHECK(near((pi[0].x - pi[3].x) / (pi[3].y - pi[0].y), kLean, 1e-3f));
    // clipped to the canvas
    Mask cm = para_mask(-20, -10, 80, 40, kLean, Clip{ 0, 0, 30, 20 });
    CHECK(cm.x == 0 && cm.y == 0 && cm.w == 30 && cm.h == 20 && cm.at(5, 5) == 1.0f);
    CHECK(poly_mask(Contour{}).empty() && poly_mask(Contour{ { 0, 0 }, { 10, 0 } }).sum() == 0.0f);
}

// ---- gradients and lines ---------------------------------------------------------------------------------------------------------------
static void test_gradients()
{
    float o[4];
    Canvas c = canvas(6, 10);
    vgrad(c, 0, 0, 6, 10, Ramp{ { 0.0f, { 0, 0, 0 } }, { 1.0f, { 255, 255, 255 } } });
    px(c, 2, 0, o); CHECK(near(o[0], 0, 0.01f) && near(o[3], 1, 1e-5f));
    px(c, 2, 9, o); CHECK(near(o[0], 255, 0.01f));
    float prev = -1;
    for (int y = 0; y < 10; y++) { px(c, 2, y, o); CHECK(o[0] > prev); prev = o[0]; }
    px(c, 2, 3, o); CHECK(near(o[0], 255 * 3 / 9.0f, 0.05f));
    Canvas hcv = canvas(11, 3);
    hgrad(hcv, 0, 0, 11, 3, Ramp{ { 0.0f, { 255, 0, 0 } }, { 0.5f, { 0, 255, 0 } }, { 1.0f, { 0, 0, 255, 0.0f } } });
    px(hcv, 0, 1, o); CHECK(near(o[0], 255, 0.01f) && near(o[1], 0, 0.01f) && near(o[3], 1, 1e-5f));
    px(hcv, 5, 1, o); CHECK(near(o[1], 255, 0.01f) && near(o[0], 0, 0.01f));
    CHECK(hcv.c[(1 * 11 + 10) * 4 + 3] == 0.0f);   // the last column is the last stop: alpha 0
    px(hcv, 8, 1, o); CHECK(near(o[3], 0.4f, 0.01f) && near(o[2], 255 * 0.6f, 0.5f));
    // a gradient through a slanted mask: gold from top (hi) to bottom (lo)
    Canvas g = canvas(80, 40);
    const Mask m = para_mask(5, 5, 70, 30, kLean, clip_of(g));
    fill_vgrad(g, m, gold_ramp(), 5, 34);
    px(g, 40, 5, o); CHECK(near(o[0], kGoldHi.r, 1) && near(o[1], kGoldHi.g, 1) && near(o[2], kGoldHi.b, 1));
    px(g, 40, 34, o); CHECK(near(o[1], kGoldLo.g, 1) && near(o[2], kGoldLo.b, 1));
    CHECK(g.c[(20 * 80 + 2) * 4 + 3] == 0.0f);    // outside the plate
    // the gold edge line: full gold at its start, fading along it, 2 px thick and anti-aliased across
    Canvas e = canvas(100, 40);
    edge_line(e, { 10, 20.5f }, { 90, 20.5f }, 2.0f, gold_fade_ramp());
    px(e, 11, 20, o); CHECK(near(o[0], kGold.r, 3) && near(o[1], kGold.g, 3) && near(o[3], 1.0f, 0.03f));
    px(e, 11, 19, o); CHECK(near(o[3], 0.5f, 0.05f));
    px(e, 11, 21, o); CHECK(near(o[3], 0.5f, 0.05f));
    CHECK(e.c[(18 * 100 + 11) * 4 + 3] == 0.0f && e.c[(22 * 100 + 11) * 4 + 3] == 0.0f);
    px(e, 88, 20, o); CHECK(o[3] < 0.08f);
    float last = 2;
    for (int x = 60; x < 89; x += 4) { px(e, x, 20, o); CHECK(o[3] < last); last = o[3]; }
    // a rim inside a polygon's edge
    Canvas rr = canvas(40, 40);
    rim(rr, Contour{ { 5, 5 }, { 35, 5 }, { 35, 35 }, { 5, 35 } }, 2.0f, { 200, 0, 0 });
    CHECK(rr.c[(20 * 40 + 6) * 4 + 3] == 1.0f && rr.c[(20 * 40 + 8) * 4 + 3] == 0.0f && rr.c[(20 * 40 + 4) * 4 + 3] == 0.0f);
}

// ---- blur, shadow ----------------------------------------------------------------------------------------------------------------------
static void test_shadow()
{
    const float sigma = 4;
    const Mask sq = rect_mask(0, 0, 40, 40);
    const Mask b = blur(sq, sigma);
    const auto r = box_radii(sigma);
    CHECK(b.x == -(r[0] + r[1] + r[2]) && b.w == 40 + 2 * (r[0] + r[1] + r[2]));
    CHECKF(near(b.sum(), 1600, 1600 * 0.005f), "sum %.1f", b.sum());   // blur keeps the mass
    CHECK(b.at(20, 20) > 0.99f);                                          // deep inside: solid
    CHECKF(near(b.at(0, 20), 0.5f, 0.07f) || near((b.at(0, 20) + b.at(-1, 20)) / 2, 0.5f, 0.05f), "edge %.3f %.3f", b.at(-1, 20), b.at(0, 20));
    // falloff: monotonic outward, about the Gaussian's tail (1 sigma out: ~0.16, 3 sigma: < 0.01)
    float prev = 2;
    for (int x = 10; x > b.x; x--) { CHECK(b.at(x, 20) <= prev + 1e-6f); prev = b.at(x, 20); }
    CHECKF(near(b.at(-int(sigma), 20), 0.159f, 0.05f), "1 sigma %.3f", b.at(-int(sigma), 20));
    CHECKF(b.at(-3 * int(sigma), 20) < 0.012f, "3 sigma %.4f", b.at(-3 * int(sigma), 20));
    CHECKF(b.at(b.x, 20) < 5e-3f, "reach %.4f", b.at(b.x, 20));   // the blur's reach ends at the buffer's edge
    // the cache: one blur per size
    ShadowCache sc;
    const Mask& a1 = sc.para(60, 30, kLean, 6);
    const Mask& a2 = sc.para(60, 30, kLean, 6);
    CHECK(&a1 == &a2 && sc.builds() == 1);
    sc.para(61, 30, kLean, 6);
    CHECK(sc.builds() == 2 && sc.size() == 2);
    sc.clear(); CHECK(sc.size() == 0);
    // drawn shifted, in its colour, at its alpha
    Canvas c = canvas(120, 120);
    shadow(c, b, 40, 30, { 0, 0, 0 }, 0.6f);
    float o[4]; px(c, 60, 50, o);
    CHECK(near(o[3], 0.6f, 0.01f) && near(o[0], 0, 0.01f));
    CHECK(c.c[(50 * 120 + 39 - 3 * int(sigma)) * 4 + 3] < 0.01f);
    CHECK(blur(sq, 0.1f).w == 40);   // tiny sigma: unchanged
    // dilate: one pixel grows to a (2r + 1) square
    Mask dot; dot.make(10, 10, 1, 1); dot.a[0] = 1;
    const Mask dl = dilate(dot, 3);
    CHECK(dl.x == 7 && dl.w == 7 && near(dl.sum(), 49, 1e-4f) && dl.at(7, 13) == 1.0f && dl.at(6, 10) == 0.0f);
    // blur_canvas: a flat canvas stays flat to its edges (edges repeated, no dark rim); a hard step becomes a smooth ramp
    Canvas flat = canvas(64, 32);
    fill(flat, rect_mask(0, 0, 64, 32), { 100, 150, 200 });
    const Canvas fb = blur_canvas(flat, 6);
    px(fb, 0, 0, o); CHECK(near(o[0], 100, 0.5f) && near(o[3], 1, 1e-3f));
    px(fb, 63, 31, o); CHECK(near(o[2], 200, 0.5f) && near(o[3], 1, 1e-3f));
    std::vector<uint8_t> fr;   // straight into RGBA8, dimmed by 40 %: flat stays flat, colour times 0.6, alpha kept
    CHECK(blur_rgba(flat, 12, fr, 0.4f) && fr.size() == size_t(64) * 32 * 4);
    CHECK(near(fr[0], 60, 1) && near(fr[1], 90, 1) && near(fr[2], 120, 1) && fr[3] == 255 && near(fr[(31 * 64 + 63) * 4 + 2], 120, 1));
    CHECK(!blur_rgba(Canvas(), 12, fr));
    Canvas step = canvas(64, 8);
    fill(step, rect_mask(0, 0, 32, 8), { 255, 255, 255 });
    fill(step, rect_mask(32, 0, 32, 8), { 0, 0, 0 });
    const Canvas sbl = blur_canvas(step, 4);
    float l0 = 999;
    bool mono = true;
    for (int x = 20; x < 44; x++) { px(sbl, x, 4, o); mono = mono && o[0] <= l0 + 0.5f; l0 = o[0]; }
    px(sbl, 31, 4, o); const float mid = o[0];
    CHECKF(mono && mid > 100 && mid < 200, "mid %.0f", mid);
    px(sbl, 4, 4, o); CHECK(o[0] > 250);
}

// ---- halftone --------------------------------------------------------------------------------------------------------------------------
static void test_halftone()
{
    for (const auto& [step, r] : { std::pair<int, float>{ 6, 1.0f }, { 7, 1.3f }, { 4, 0.8f } }) {
        const Halftone t(step, r);
        const float want = 3.14159f * r * r / float(step * step);
        CHECKF(near(t.density(), want, want * 0.15f), "step %d r %.1f: density %.4f want %.4f", step, r, t.density(), want);
        Canvas c = canvas(84, 84);
        t.draw(c, 0, 0, 84, 84, { 255, 255, 255 }, 60 / 255.0f);
        double s = 0;
        for (int i = 0; i < 84 * 84; i++) s += c.c[size_t(i) * 4 + 3];
        CHECKF(near(float(s / (84 * 84)), t.density() * 60 / 255.0f, 0.002f), "drawn density %.4f", float(s / (84 * 84)));
    }
    // the stagger: a dot on (0, 0) and (3, 6), none on (0, 6) with step 6
    const Halftone t(6, 1.0f);
    CHECK(t.at(0, 0) > 0.9f && t.at(6, 0) > 0.9f && t.at(3, 6) > 0.9f && t.at(0, 6) < 0.05f && t.at(3, 3) == 0.0f);
    // low alpha: a dot centre gets the alpha; inside a mask only
    Canvas c = canvas(30, 30);
    const Mask m = rect_mask(0, 0, 15, 30);
    t.draw(c, 0, 0, 30, 30, { 150, 150, 156 }, 60 / 255.0f, &m);
    float o[4]; px(c, 12, 12, o);
    CHECK(near(o[3], 60 / 255.0f, 0.01f) && near(o[0], 150, 0.5f));
    CHECK(c.c[(12 * 30 + 18) * 4 + 3] == 0.0f);
}

// ---- pictures and tone filters ---------------------------------------------------------------------------------------------------------
static Image solid(int w, int h, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    Image im; im.w = w; im.h = h; im.px.resize(size_t(w) * h * 4);
    for (size_t i = 0; i < im.px.size(); i += 4) { im.px[i] = r; im.px[i + 1] = g; im.px[i + 2] = b; im.px[i + 3] = a; }
    return im;
}
static void test_pictures()
{
    float o[4];
    // tint multiplies; alpha scales
    Canvas c = canvas(8, 8);
    Tint t; t.r = 1; t.g = 0.5f; t.b = 0;
    image(c, solid(2, 2, 255, 255, 255, 255), 0, 0, 8, 8, 0.5f, t);
    px(c, 4, 4, o); CHECK(near(o[0], 255, 0.5f) && near(o[1], 127.5f, 0.5f) && near(o[2], 0, 0.5f) && near(o[3], 0.5f, 1e-3f));
    // mix 1: a flat silhouette in the tint colour (person icons in gold / grey), the picture's alpha kept
    Canvas s = canvas(8, 8);
    Tint gold; gold.to = kGold; gold.mix = 1;
    image(s, solid(2, 2, 10, 200, 90, 128), 0, 0, 8, 8, 1.0f, gold);
    px(s, 3, 3, o); CHECK(near(o[0], kGold.r, 0.6f) && near(o[1], kGold.g, 0.6f) && near(o[3], 128 / 255.0f, 2e-3f));
    // mirrored: left red / right blue swaps
    Image lr = solid(2, 1, 255, 0, 0, 255);
    lr.px[4] = 0; lr.px[6] = 255;
    Canvas f = canvas(20, 2);
    image(f, lr, 0, 0, 20, 2, 1.0f, Tint(), nullptr, true);
    px(f, 1, 0, o); CHECK(o[2] > 250 && o[0] < 5);
    px(f, 18, 0, o); CHECK(o[0] > 250 && o[2] < 5);
    // through a mask (an art window's alpha ramp): coverage scales the picture
    Canvas w = canvas(20, 4);
    Mask ramp; ramp.make(0, 0, 20, 4);
    for (int x = 0; x < 20; x++) for (int y = 0; y < 4; y++) ramp.a[size_t(y) * 20 + x] = x / 19.0f;
    image(w, solid(4, 4, 255, 255, 255, 255), 0, 0, 20, 4, 1.0f, Tint(), &ramp);
    CHECK(w.c[3] == 0.0f && near(w.c[(2 * 20 + 19) * 4 + 3], 1.0f, 1e-4f) && near(w.c[(2 * 20 + 10) * 4 + 3], 10 / 19.0f, 1e-3f));
    // a canvas blitted onto another (the cached backdrop under the live layers)
    Canvas src = canvas(4, 4), dst = canvas(10, 10);
    fill(src, rect_mask(0, 0, 4, 4), { 0, 0, 255 }, 0.5f);
    fill(dst, rect_mask(0, 0, 10, 10), { 255, 0, 0 });
    blit(dst, src, 3, 3);
    px(dst, 4, 4, o); CHECK(near(o[0], 127.5f, 0.5f) && near(o[2], 127.5f, 0.5f) && near(o[3], 1, 1e-4f));
    px(dst, 1, 1, o); CHECK(near(o[0], 255, 0.1f) && o[2] < 0.1f);
    blit(dst, src, 8, 8);   // clipped at the corner, no overrun
    // alpha_mask: the silhouette of a picture
    Image half = solid(2, 2, 255, 255, 255, 255); half.px[3] = 0; half.px[11] = 0;   // left column transparent
    const Mask am = alpha_mask(half, 0, 0, 10, 10);
    CHECK(am.at(2, 5) == 0.0f && am.at(7, 5) == 1.0f);
    // duotone: luminance onto dark / mid / light, alpha kept, only in the region
    Canvas d = canvas(3, 2);
    const float lv[3] = { 0, 0.5f, 1 };
    for (int x = 0; x < 3; x++) { float* p = &d.c[size_t(x) * 4]; p[0] = p[1] = p[2] = lv[x] * 0.8f; p[3] = 0.8f; }
    for (int x = 0; x < 3; x++) { float* p = &d.c[size_t(3 + x) * 4]; p[0] = p[1] = p[2] = 0.4f; p[3] = 1; }
    duotone(d, 0, 0, 3, 1, { 8, 8, 10 }, { 42, 36, 16 }, { 110, 86, 24 });
    px(d, 0, 0, o); CHECK(near(o[0], 8, 0.6f) && near(o[3], 0.8f, 1e-4f));
    px(d, 1, 0, o); CHECK(near(o[0], 42, 0.6f) && near(o[1], 36, 0.6f));
    px(d, 2, 0, o); CHECK(near(o[0], 110, 0.6f) && near(o[1], 86, 0.6f) && near(o[2], 24, 0.6f));
    px(d, 1, 1, o); CHECK(near(o[0], 102, 0.6f));   // untouched
    darken(d, 0, 1, 3, 1, 0.5f);
    px(d, 1, 1, o); CHECK(near(o[0], 51, 0.6f));
    // tone_image (the page tone): the darkest pixel goes to `dark`, the lightest to `light`, transparency reads as white paper
    Image g; g.w = 4; g.h = 1; g.px = { 50, 50, 50, 255, 100, 100, 100, 255, 200, 200, 200, 255, 0, 0, 0, 0 };
    const Image tn = tone_image(g, 0, 0, 4, 1, { 162, 162, 168 }, { 207, 207, 211 }, { 236, 236, 238 }, 0.0f);
    CHECK(tn.ok() && tn.px[0] == 162 && tn.px[2] == 168 && tn.px[12] == 236 && tn.px[15] == 255 && tn.px[4] > 162 && tn.px[4] < tn.px[8]);
    const Image tf = tone_image(g, 0, 0, 4, 1, { 0, 0, 0 }, { 128, 128, 128 }, { 255, 255, 255 }, 0.0f, true);
    CHECK(tf.px[12] == 0 && tf.px[0] == 255);   // mirrored
    CHECK(!tone_image(Image(), 0, 0, 1, 1, {}, {}, {}).ok());
}

// ---- text ------------------------------------------------------------------------------------------------------------------------------
// A .jmf in the layout of menu_font_art.py: every glyph a 12 x 20 cell, baseline row 15, cap 10, advance 10 px; plane 2 (rim) fills
// columns 1..10 rows 3..16, plane 3 (body) columns 2..9 rows 5..14; the space has no cell.
static Bytes make_jmf(int nst = 6, int cw = 12, int chh = 20, int base = 15, int cap = 10)
{
    const int first = 32, count = 95, per = 1024 / cw, rows = (count + per - 1) / per, stride = rows * chh, aw = 1024, ah = stride * nst;
    Bytes b(40 + size_t(count) * 16 + size_t(aw) * ah * 4, 0);
    auto w32 = [&b](size_t o, uint32_t v) { for (int k = 0; k < 4; k++) b[o + k] = uint8_t(v >> (8 * k)); };
    auto w16 = [&b](size_t o, uint32_t v) { b[o] = uint8_t(v); b[o + 1] = uint8_t(v >> 8); };
    std::memcpy(b.data(), "JMF1", 4);
    const uint32_t h[9] = { uint32_t(aw), uint32_t(ah), uint32_t(nst), uint32_t(first), uint32_t(count), uint32_t(chh), uint32_t(base), uint32_t(stride), uint32_t(cap) };
    for (int i = 0; i < 9; i++) w32(4 + size_t(i) * 4, h[i]);
    uint8_t* at = &b[40 + size_t(count) * 16];
    for (int g = 0; g < count; g++) {
        const int gx = (g % per) * cw, gy = (g / per) * chh;
        const size_t r = 40 + size_t(g) * 16;
        const bool space = g == 0;
        w16(r, uint32_t(gx)); w16(r + 2, uint32_t(gy)); w16(r + 4, space ? 0 : uint32_t(cw)); w16(r + 6, 0); w16(r + 8, 10 * 16);
        if (space) continue;
        for (int p = 0; p < nst; p++)
            for (int y = 0; y < chh; y++)
                for (int x = 0; x < cw; x++) {
                    const bool rimp = x >= 1 && x <= 10 && y >= 3 && y <= 16, body = x >= 2 && x <= 9 && y >= 5 && y <= 14;
                    const bool on = p == 2 ? rimp : p == 3 ? body : p == 0 ? rimp : false;
                    uint8_t* q = &at[((size_t(gy) + size_t(p) * stride + y) * aw + gx + x) * 4];
                    const uint8_t v = p == 2 ? 0 : 255;
                    q[0] = q[1] = q[2] = v; q[3] = on ? 255 : 0;
                }
    }
    return b;
}
static void test_text()
{
    Jmf f;
    std::string why;
    const Bytes good = make_jmf();
    CHECK(jmf_parse(good, f, &why) && f.ok() && f.planes() && f.cap == 10 && f.base == 15);
    CHECK(near(f.width("AAA", 2.0f), 60, 1e-4f) && near(f.width("", 1.0f), 0, 0));
    // refused: wrong magic, truncated, a header that lies, a cell outside the atlas, no glyphs
    Jmf bad;
    Bytes b1 = good; b1[0] = 'X'; CHECK(!jmf_parse(b1, bad));
    Bytes b2(good.begin(), good.end() - 1); CHECK(!jmf_parse(b2, bad));
    Bytes b3 = good; b3[24] = 0xFF; b3[25] = 0x7F; CHECK(!jmf_parse(b3, bad));   // cell_h huge
    Bytes b4 = good; b4[40 + 16 * 5] = 0xF8; b4[40 + 16 * 5 + 1] = 0x03; CHECK(!jmf_parse(b4, bad, &why) && why.find("outside") != std::string::npos);   // x = 1016 + 12 > 1024
    Bytes b5 = good; b5[20] = 0; CHECK(!jmf_parse(b5, bad));
    CHECK(!jmf_parse(Bytes(), bad) && !jmf_load("Z:/no/such/menu_font.jmf", bad));
    // gold heavy text: the body runs gold from its top (hi) to its bottom (lo); the rim shows round it in the rim colour
    Canvas c = canvas(80, 50);
    HeavyStyle st;   // gold ramp over the cap height (base - 10 .. base + 2)
    const float adv = heavy_text(c, f, 20, 30, "AA", 1.0f, st);
    CHECK(near(adv, 20, 1e-4f));
    float o[4];
    // glyph 0 cell at x 20, top 30 - 15 = 15: body columns 22..29, rows 20..29; rim columns 21..30, rows 18..31
    px(c, 25, 20, o); const float top_g = o[1];
    px(c, 25, 29, o); const float bot_g = o[1];
    // the ramp runs from the cap top (row 20: hi) to 2 px under the baseline (row 32): body row 29 is at t 0.75
    CHECKF(near(top_g, kGoldHi.g, 1.5f) && near(bot_g, 190 - 66 * (0.30f / 0.55f), 2.0f) && near(o[3], 1, 1e-3f), "gold top g %.0f bottom g %.0f", top_g, bot_g);
    float pg = 999;
    for (int y = 20; y < 30; y++) { px(c, 25, y, o); CHECK(o[1] < pg); pg = o[1]; }
    px(c, 25, 20, o); CHECK(near(o[0], 255, 2) && near(o[2], kGoldHi.b, 12));
    px(c, 21, 25, o); CHECK(near(o[0], 10, 1) && near(o[3], 1, 1e-3f));   // rim
    CHECK(c.c[(25 * 80 + 19) * 4 + 3] == 0.0f);
    // shadow: a hard shadow of the whole label shifted (3, 3) at 0.7
    Canvas sh = canvas(80, 50);
    HeavyStyle ss; ss.shadow = { 0, 0, 0, 0.7f }; ss.shadow_dx = 3; ss.shadow_dy = 3; ss.rim.a = 0;
    heavy_text(sh, f, 20, 30, "A", 1.0f, ss);
    px(sh, 32, 33, o); CHECK(near(o[3], 0.7f, 0.02f) && o[0] < 1);   // right of the rim (col 30), inside the shifted silhouette (to col 33)
    px(sh, 25, 25, o); CHECK(o[0] > 200);                             // body on top
    CHECK(sh.c[(25 * 80 + 35) * 4 + 3] == 0.0f);
    // soft shadow: blurred, so it reaches further out at lower alpha
    Canvas sb = canvas(80, 50);
    ss.shadow_blur = 2; heavy_text(sb, f, 20, 30, "A", 1.0f, ss);
    px(sb, 35, 33, o); CHECK(o[3] > 0.01f && o[3] < 0.5f);
    // ellipsis and boxes (every glyph advances 10 px)
    auto wf = [&](const std::string& q) { return f.width(q, 1.0f); };
    CHECK(ellipsize("ABCDEFGHIJ", 100, wf) == "ABCDEFGHIJ");
    CHECK(ellipsize("ABCDEFGHIJ", 65, wf) == "ABC...");
    CHECK(ellipsize("AB DEFGHIJ", 65, wf) == "AB...");   // trailing space dropped
    CHECK(ellipsize("ABCDEFGHIJ", 35, wf).empty());
    Canvas bx = canvas(200, 40);
    const Box box{ 40, 5, 100, 30 };
    CHECK(heavy_box(bx, f, box, "ABC", 1.0f, RIGHT) == "ABC");
    // right aligned: the last glyph's body ends at the box's right edge (pen 110..140, body cols +2..+9)
    const int base = int(box.y + (box.h + 10) / 2);
    CHECK(bx.c[(size_t(base - 5) * 200 + 138) * 4 + 3] > 0.9f && bx.c[(size_t(base - 5) * 200 + 142) * 4 + 3] == 0.0f);
    CHECK(bx.c[(size_t(base - 5) * 200 + 111) * 4 + 3] > 0.9f && bx.c[(size_t(base - 5) * 200 + 100) * 4 + 3] == 0.0f);
    CHECK(heavy_box(bx, f, box, "ABCDEFGHIJKLMN", 1.0f, LEFT) == "ABCDEFG...");
    Canvas cc = canvas(200, 40);
    heavy_box(cc, f, box, "AB", 1.0f, CENTER);   // pens 80, 90: bodies 82..99
    CHECK(cc.c[(size_t(base - 5) * 200 + 82) * 4 + 3] > 0.9f && cc.c[(size_t(base - 5) * 200 + 79) * 4 + 3] == 0.0f);
    // ASCII only: anything else prints '?' (one per UTF-8 sequence)
    CHECK(ascii("\xC3\x89t\xC3\xA9 \x01ok\xE2\x82\xAC") == "?t? ?ok?");
    CHECK(near(f.width("\xC3\xA9", 1.0f), 10, 1e-4f));
    // a 2-style atlas (no planes): drawn as the body, no rim, no crash
    Jmf old;
    CHECK(jmf_parse(make_jmf(2), old) && !old.planes());
    Canvas oc = canvas(80, 50);
    heavy_text(oc, old, 20, 30, "A", 1.0f);
    px(oc, 25, 25, o); CHECK(o[3] > 0.9f);
    // scaled: 2x makes the body twice as wide
    Canvas s2 = canvas(120, 80);
    heavy_text(s2, f, 10, 60, "A", 2.0f);
    px(s2, 15, 50, o); const float g15 = o[1]; px(s2, 28, 50, o); const float g28 = o[1]; px(s2, 31, 50, o);
    CHECKF(g15 > 150 && g28 > 150 && o[1] < 40 && o[3] > 0.6f, "%.0f %.0f %.0f", g15, g28, o[1]);   // body to x 29, then the rim (its edge at 32)
    // body_box with the game's system font (jpart::Font): right aligned, cut
    jpart::Font gf;
    gf.atlas = solid(8, 8, 255, 255, 255, 255); gf.line = 8; gf.base = 7; gf.cap = 6;
    for (auto& q : gf.g) { q.ok = true; q.w = 5; q.h = 6; q.ax = 0; q.ay = 0; q.l = 0; q.r = 1; q.top = 1; }
    gf.g[0].w = 0;
    Canvas bb = canvas(100, 20);
    CHECK(body_box(bb, gf, Box{ 10, 0, 50, 20 }, "Player name that is long", 1.0f, RIGHT, { 228, 228, 234 }) == "Playe...");   // 6 px a letter, 50 px
    CHECK(bb.c[(10 * 100 + 58) * 4 + 3] > 0.9f && bb.c[(10 * 100 + 61) * 4 + 3] == 0.0f);
}

// ---- broken inputs never crash, hang or allocate without bound ------------------------------------------------------
static void test_robustness()
{
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    Canvas c = canvas(64, 48);
    // (1) a missing or refused menu_font.jmf: every text call draws nothing and returns 0 / ""
    Jmf none;
    CHECK(!none.ok() && none.width("Online Battle", 1.0f) == 0.0f && none.glyph('A')[4] == 0 && none.glyph('A')[2] == 0);
    CHECK(heavy_box(c, none, Box{ 0, 0, 60, 30 }, "Online Battle", 1.0f, RIGHT).empty());
    CHECK(heavy_text(c, none, 4, 30, "Rooms", 1.0f) == 0.0f && jmf_mask(none, 0, 30, "A", 1.0f, 3).empty());
    Jmf refused; Bytes junk(100, 0x41); CHECK(!jmf_parse(junk, refused) && heavy_box(c, refused, Box{ 0, 0, 60, 30 }, "x", 1.0f, LEFT).empty());
    // (9) a plane the file does not have
    Jmf two; CHECK(jmf_parse(make_jmf(2), two));
    CHECK(jmf_mask(two, 0, 30, "A", 1.0f, 3).empty() && jmf_mask(two, 0, 30, "A", 1.0f, -1).empty() && !jmf_mask(two, 0, 30, "A", 1.0f, 1).empty());
    CHECK(jmf_mask(two, nan, 30, "A", 1.0f, 0).empty() && jmf_mask(two, 0, 30, "A", inf, 0).empty());
    // (3) NaN, inf and huge coordinates: empty shapes, no writes out of bounds, no float-to-int overflow
    CHECK(poly_mask(Contour{ { 0, 0 }, { nan, 0 }, { 10, 10 } }).empty());
    CHECK(poly_mask(Contour{ { 0, 0 }, { inf, 0 }, { 10, 10 } }).empty());
    CHECK(para_mask(nan, 0, 10, 10).empty() && rect_mask(3e9f, 0, 10, 10).empty() && rect_mask(0, 0, 10, nan).empty());
    const Contour tri{ { 0, 0 }, { 0, 0 }, { 0, 0 } };
    CHECK(poly_mask(tri).sum() == 0.0f);
    edge_line(c, { nan, 1 }, { 10, 1 }, 2, gold_fade_ramp());
    image(c, solid(2, 2, 255, 255, 255, 255), nan, 0, 10, 10, 1.0f);
    { Canvas cs = canvas(64, 48); image(cs, solid(2, 2, 255, 255, 255, 255), 0, 0, 1e-30f, 10, 1.0f); }   // a sliver: at most one column, no int overflow
    CHECK(alpha_mask(solid(2, 2, 0, 0, 0, 255), nan, 0, 4, 4).empty() && alpha_mask(solid(2, 2, 0, 0, 0, 255), 0, 0, 1e-30f, 4).w <= 1);
    CHECK(blur(rect_mask(0, 0, 4, 4), nan).w == 4 && blur(rect_mask(0, 0, 4, 4), inf).sum() > 15.0f);
    Jmf f; CHECK(jmf_parse(make_jmf(), f));
    CHECK(heavy_text(c, f, nan, 30, "A", 1.0f) == 10.0f);   // the advance is still reported, nothing is drawn
    double alpha_sum = 0; for (size_t i = 3; i < c.c.size(); i += 4) alpha_sum += c.c[i];
    CHECKF(alpha_sum == 0, "broken calls drew %.1f", alpha_sum);
    // (7) sizes: a mask larger than kMaxMaskPx comes back empty instead of allocating
    CHECK(rect_mask(0, 0, 5e6f, 5e6f).empty() && para_mask(0, 0, 8192, 4096).empty() && !rect_mask(0, 0, 4096, 4096).empty());
    ShadowCache sc; CHECK(sc.para(1e6f, 1e6f, kLean, 16).empty());
    // (8) shapes and pictures entirely left of / above the canvas: nothing drawn, no pointer formed out of range (checked by libc++ hardening)
    Canvas d = canvas(32, 32);
    fill(d, rect_mask(-100, -100, 20, 20), { 255, 0, 0 });
    fill(d, rect_mask(0, 0, 10, 10), { 255, 0, 0 }, 1.0f, -100, 0);
    fill(d, rect_mask(0, 0, 10, 10), { 255, 0, 0 }, 1.0f, 0, -100);
    Canvas src = canvas(8, 8); fill(src, rect_mask(0, 0, 8, 8), { 0, 255, 0 });
    blit(d, src, -100, 0); blit(d, src, 0, -100); blit(d, src, 100, 0); blit(d, src, -8, -8);
    Halftone(6, 1).draw(d, -100, 0, 50, 32, { 255, 255, 255 }, 1.0f); Halftone(6, 1).draw(d, 0, -100, 32, 50, { 255, 255, 255 }, 1.0f);
    image(d, solid(4, 4, 255, 255, 255, 255), -100, -100, 50, 50, 1.0f);
    vgrad(d, -100, 0, 50, 10, gold_ramp()); hgrad(d, 0, -100, 10, 50, gold_ramp());
    duotone(d, -100, 0, 50, 10, {}, {}, {}); darken(d, 0, -100, 10, 50, 0.5f);
    double ds = 0; for (size_t i = 3; i < d.c.size(); i += 4) ds += d.c[i];
    CHECKF(ds == 0, "off-canvas calls drew %.1f", ds);
    blit(d, src, -4, -4);   // partly on: the overlap only
    CHECK(d.c[(3 * 32 + 3) * 4 + 3] == 1.0f && d.c[(4 * 32 + 4) * 4 + 3] == 0.0f);
}


int main()
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);   // progress shows even if a check crashes
    test_shapes(); test_gradients(); test_shadow(); test_halftone(); test_pictures(); test_text(); test_robustness();
    if (fails) { std::printf("ui_skin_test: %d FAILED\n", fails); return 1; }
    std::printf("ui_skin_test: all passed\n");
    return 0;
}
