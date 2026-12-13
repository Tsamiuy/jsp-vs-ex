// ENHANCEMENT (lane menu-a; the owner 2026-11-29: "i dont like the font in the pause/training menu ... make the entire pause/training/ghost
// menu more aesthetic using other in game art assets", then "Style A"): the game's own heavy italic label lettering as a font.
//
// J-Stars has one real font (SpFt, upright). Every heavy italic word on its menus is a pre-rendered picture. This header cuts the letters
// out of those pictures at run time (the pictures are read from the player's disc copy by jsp_pick_art.h load_menu_a; nothing of the game
// is in the repository) and sets any ASCII text with them:
//   CHROME_OFF  white-to-grey letters, black rim (the Main Menu sub-list rows, menu2_off_tx_*): list rows and window headers
//   CHROME_ON   black letters, white glow (menu2_on_tx_*): the selected row
//   GOLD        orange-gold techno italic (the screen titles main_title_tx_*, option_title_tx_*, map_title_tx_*): screen titles
// The cutter: un-slant the picture, find the letter columns from the letters' bright (or, for CHROME_ON, dark) core, check that the count
// matches the known words and that no letter is far too thin or wide, keep each letter with its cap height and base line. A letter the game
// never painted (for example '/', '(', 'b', 'T' in the chrome face) is patched from SpFt: heavier, in the face's own fill and rim, slanted
// with the word (the art review's gap rule: never drop a whole word to SpFt for one missing letter).
// A short table of measured cuts (numbers about the art, not art) pins the sources the automatic search gets wrong; any other source is
// cut automatically and only kept when the checks pass. Header only, pure; host-tested by installer/tools/label_face_test.cpp on synthetic
// pictures.
#ifndef JSP_LABEL_FACE_H
#define JSP_LABEL_FACE_H

#include "jsp_pick_skin.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace jlface {

using jpart::Image;

enum Look { CHROME_OFF, CHROME_ON, GOLD };

// Un-slant (fwd false: italic -> upright) or slant (fwd true) a picture by `s` (tan of the lean). Output width w + pad, pad = |s| h + 2.
// Upright -> italic moves the upper rows right; bilinear along the row on premultiplied values (sharp true: Catmull-Rom, four taps, which
// keeps the letters' edges; the cutter measures on the bilinear picture, the letters are kept from the sharp one).
inline void cr_weights(float t, float w[4])
{
    const float t2 = t * t, t3 = t2 * t;
    w[0] = -0.5f * t3 + t2 - 0.5f * t; w[1] = 1.5f * t3 - 2.5f * t2 + 1.0f; w[2] = -1.5f * t3 + 2.0f * t2 + 0.5f * t; w[3] = 0.5f * t3 - 0.5f * t2;
}
inline Image shear(const Image& im, float s, bool fwd, bool sharp = false)
{
    Image o;
    if (!im.ok()) return o;
    const int pad = int(std::fabs(s) * im.h) + 2;
    o.w = im.w + pad; o.h = im.h; o.px.assign(size_t(o.w) * o.h * 4, 0);
    for (int y = 0; y < im.h; y++) {
        const float off = s * float(im.h - 1 - y);   // how far this row leans right in the italic picture
        for (int x = 0; x < o.w; x++) {
            const float sx = fwd ? float(x) - off : float(x) - float(pad) + off;
            const int ix = int(std::floor(sx)); const float f = sx - float(ix);
            float acc[4] = { 0, 0, 0, 0 };
            float cw[4] = { 0, 1.0f - f, f, 0 }; if (sharp) cr_weights(f, cw);
            for (int t = (sharp ? -1 : 0); t < (sharp ? 3 : 2); t++) {
                const int xx = ix + t; const float wgt = cw[t + 1];
                if (xx < 0 || xx >= im.w || wgt == 0) continue;
                const uint8_t* p = &im.px[(size_t(y) * im.w + xx) * 4]; const float a = p[3] / 255.0f;
                acc[0] += p[0] * a * wgt; acc[1] += p[1] * a * wgt; acc[2] += p[2] * a * wgt; acc[3] += a * wgt;
            }
            uint8_t* q = &o.px[(size_t(y) * o.w + x) * 4];
            if (acc[3] > 0.002f) { for (int k = 0; k < 3; k++) q[k] = uint8_t(std::clamp(acc[k] / acc[3], 0.0f, 255.0f) + 0.5f); }
            q[3] = uint8_t(std::clamp(acc[3], 0.0f, 1.0f) * 255.0f + 0.5f);
        }
    }
    return o;
}
// the letters' core: the bright body (chrome white / gold) or, for the selected look, the black body inside its glow
inline bool core_px(const uint8_t* p, Look look, int th)
{
    if (look == CHROME_ON) return p[3] > 200 && (p[0] + p[1] + p[2]) < 70 * 3;
    if (look == GOLD) return p[3] > 160 && p[0] > th && p[1] > 60;
    return p[3] > 160 && (p[0] + p[1] + p[2]) > th * 3;
}

struct Glyph { Image img; float cap = 0, base = 0, l = 0, w = 0; bool patched = false; };
struct Cut { float slant = 0; int th = 0; std::vector<std::pair<int, int>> runs; };   // runs: [x0, x1) of each letter in the upright picture

inline bool narrow_ok(char c) { return std::string("iljtfrI1-.!'():").find(c) != std::string::npos; }
inline bool wide_ok(char c) { return std::string("mwMW").find(c) != std::string::npos; }
inline std::string letters(const std::string& t) { std::string s; for (char c : t) if (c != ' ') s += c; return s; }

// the letter runs of an upright picture at one threshold; empty when the count or the widths do not fit the text
inline std::vector<std::pair<int, int>> runs_of(const Image& up, Look look, int th, const std::string& text)
{
    const std::string ch = letters(text);
    std::vector<std::pair<int, int>> r;
    int start = -1;
    for (int x = 0; x <= up.w; x++) {
        bool any = false;
        if (x < up.w) for (int y = 0; y < up.h && !any; y++) any = core_px(&up.px[(size_t(y) * up.w + x) * 4], look, th);
        if (any && start < 0) start = x;
        if (!any && start >= 0) { r.push_back({ start, x }); start = -1; }
    }
    if (r.size() != ch.size() || r.empty()) return {};
    std::vector<int> ws; for (auto& q : r) ws.push_back(q.second - q.first);
    std::vector<int> sw = ws; std::nth_element(sw.begin(), sw.begin() + sw.size() / 2, sw.end());
    const float mw = float(sw[sw.size() / 2]);
    for (size_t i = 0; i < ws.size(); i++)
        if ((ws[i] < 0.6f * mw && !narrow_ok(ch[i])) || (ws[i] > 1.9f * mw && !wide_ok(ch[i]))) return {};
    return r;
}
// The automatic search: the slant and threshold whose cut has the widest smallest gap (letters cleanly apart).
inline bool auto_cut(const Image& im, Look look, const std::string& text, Cut& out)
{
    const float lo = look == GOLD ? 0.26f : 0.30f, hi = look == GOLD ? 0.50f : 0.40f;
    static const int ths_chrome[6] = { 190, 150, 120, 220, 220, 220 }, ths_gold[6] = { 170, 200, 140, 120, 100, 185 };
    const int* ths = look == GOLD ? ths_gold : ths_chrome;
    // 1. the slant: upright letters fill the fewest columns (counted at a middle threshold, whatever the run count)
    const int ref = look == GOLD ? 140 : 150;
    struct S { float s; int cols; Image up; };
    std::vector<S> ss;
    for (int k = 0; lo + 0.02f * k <= hi + 1e-4f; k++) {
        S q; q.s = lo + 0.02f * k; q.up = shear(im, q.s, false); q.cols = 0;
        for (int x = 0; x < q.up.w; x++) { bool any = false; for (int y = 0; y < q.up.h && !any; y++) any = core_px(&q.up.px[(size_t(y) * q.up.w + x) * 4], look, ref); q.cols += any; }
        ss.push_back(std::move(q));
    }
    std::stable_sort(ss.begin(), ss.end(), [](const S& a, const S& b) { return a.cols < b.cols; });
    // 2. at the best slant that cuts at all: the threshold whose cut has the widest smallest gap (letters cleanly apart)
    for (const S& q : ss) {
        float best = -1e9f; bool found = false;
        for (int t = 0; t < (look == CHROME_ON ? 1 : look == GOLD ? 6 : 4); t++) {
            std::vector<std::pair<int, int>> r = runs_of(q.up, look, ths[t], text);
            if (r.empty()) continue;
            int mg = 9; float sum = 0;
            for (size_t i = 0; i + 1 < r.size(); i++) { const int g = r[i + 1].first - r[i].second; mg = i ? std::min(mg, g) : g; sum += float(g); }
            const float score = float(mg) + 0.01f * sum;
            if (!found || score > best) { found = true; best = score; out.slant = q.s; out.th = ths[t]; out.runs = r; }
        }
        if (found) return true;
    }
    return false;
}

// A measured cut for a source the automatic search gets wrong (desk: label_face_test --data ... --cuts). Numbers only.
struct PinnedCut { const char* name; float slant; int th; };
inline const std::vector<PinnedCut>& pinned()
{
    static const std::vector<PinnedCut> v = {};   // filled from the desk run when a source needs it (see MENU_A_RESULTS.md)
    return v;
}

struct Face {
    Look look = CHROME_OFF;
    float slant = 0.3f, track = 0.08f, space = 0.45f, cap = 0;   // track / space: in caps
    std::map<char, Glyph> g;
    int sources = 0, tried = 0;
    std::string lent;   // the letters taken from the donor face
    std::vector<float> upright;   // upright_lean of the first sources cut the ordinary way (gold: the measure for a picture drawn wider)
    std::vector<std::string> log;
    bool ok() const { return sources > 0; }
    bool has(char c) const { const auto it = g.find(c); return it != g.end() && !it->second.patched; }
    // the letters of `s` this face only has as patches
    std::string patched_in(const std::string& s) const
    {
        std::string o;
        for (char c : s) { if (c == ' ') continue; const auto it = g.find(c); if ((it == g.end() || it->second.patched) && o.find(c) == std::string::npos) o += c; }
        return o;
    }
};

inline float median(std::vector<float> v) { if (v.empty()) return 0; std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); return v[v.size() / 2]; }

// A source whose letters stand too close for the column cut (the gold titles "Main Menu", "Display Settings", "BGM Editor": their bodies
// overlap in columns even upright; the maintainer 2026-12-10: the M of "Battle Modes" was a patched letter). Each letter is one connected body
// of core pixels; a small low body (an i's dot, an accent) joins the letter it stands over or under. A letter's picture is the pixels
// nearer to its body than to any other, up to 6 px out (its rim and glow). Kept only when the bodies count as many as the letters.
// These pictures lean more than the main titles do (desk 2026-12-10: their letters stand upright at 0.84-0.88, the main titles' at
// 0.66-0.68; the letters are as wide): `slant` is what to take off so that they lean as the face's other letters do. With `score`
// nothing is kept: it gets the bodies' widths added up (the lean at which that is least stands the letters upright).
inline bool add_source_blobs_at(Face& f, const Image& im, const std::string& text, float slant, std::vector<float>& caps, float* score)
{
    const std::string ch = letters(text);
    const Image up = shear(im, slant, false), ups = score ? Image() : shear(im, slant, false, true);
    const int W = up.w, H = up.h;
    if (W <= 0 || H <= 0 || ch.empty() || (!score && (ups.w != W || ups.h != H))) return false;
    struct B { int x0, y0, x1, y1, n, root; };
    static const int ths[5] = { 170, 200, 140, 185, 120 };
    for (int t = 0; t < 5; t++) {
        std::vector<int> lab(size_t(W) * H, -1), stack;
        std::vector<B> bs;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
            if (lab[size_t(y) * W + x] >= 0 || !core_px(&up.px[(size_t(y) * W + x) * 4], f.look, ths[t])) continue;
            const int id = int(bs.size()); B b{ x, y, x + 1, y + 1, 0, id };
            stack.push_back(y * W + x); lab[size_t(y) * W + x] = id;
            while (!stack.empty()) {
                const int q = stack.back(); stack.pop_back();
                const int qx = q % W, qy = q / W;
                b.n++; b.x0 = std::min(b.x0, qx); b.x1 = std::max(b.x1, qx + 1); b.y0 = std::min(b.y0, qy); b.y1 = std::max(b.y1, qy + 1);
                for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                    const int nx = qx + dx, ny = qy + dy;
                    if (nx < 0 || ny < 0 || nx >= W || ny >= H || lab[size_t(ny) * W + nx] >= 0) continue;
                    if (!core_px(&up.px[(size_t(ny) * W + nx) * 4], f.look, ths[t])) continue;
                    lab[size_t(ny) * W + nx] = id; stack.push_back(ny * W + nx);
                }
            }
            bs.push_back(b);
        }
        std::vector<float> areas, heights;
        for (const B& b : bs) if (b.n >= 8) { areas.push_back(float(b.n)); heights.push_back(float(b.y1 - b.y0)); }
        if (areas.empty()) continue;
        const float ma = median(areas), mh = median(heights);
        for (B& b : bs) {
            if (b.n < 8) { b.root = -1; continue; }   // a speck
            if (!(float(b.n) < 0.3f * ma && float(b.y1 - b.y0) < 0.45f * mh)) continue;
            int best = -1, bo = 0;   // a dot or an accent: the letter whose columns it stands in
            for (size_t k = 0; k < bs.size(); k++) {
                const B& o = bs[k];
                if (&o == &b || o.n < 8 || (float(o.n) < 0.3f * ma && float(o.y1 - o.y0) < 0.45f * mh)) continue;
                const int ov = std::min(b.x1, o.x1) - std::max(b.x0, o.x0);
                if (ov > bo) { bo = ov; best = int(k); }
            }
            if (best >= 0 && bo * 2 >= b.x1 - b.x0) b.root = best;
        }
        std::vector<int> order;
        for (size_t k = 0; k < bs.size(); k++) if (bs[k].root == int(k)) order.push_back(int(k));
        if (order.size() != ch.size()) continue;
        for (size_t k = 0; k < bs.size(); k++) if (bs[k].root >= 0 && bs[k].root != int(k)) {
            B& o = bs[size_t(bs[k].root)]; const B& b = bs[k];
            o.y0 = std::min(o.y0, b.y0); o.y1 = std::max(o.y1, b.y1);   // the columns stay the letter's own (its place in the line)
        }
        std::sort(order.begin(), order.end(), [&](int a, int b) { return bs[size_t(a)].x0 + bs[size_t(a)].x1 < bs[size_t(b)].x0 + bs[size_t(b)].x1; });
        if (score) { *score = 0; for (int k : order) *score += float(bs[size_t(k)].x1 - bs[size_t(k)].x0); return true; }
        // every pixel's letter: its body's, spread 6 px out (nearest body first)
        std::vector<int> own(size_t(W) * H, -1), cur, next;
        for (size_t i = 0; i < own.size(); i++) if (lab[i] >= 0 && bs[size_t(lab[i])].root >= 0) { own[i] = bs[size_t(lab[i])].root; cur.push_back(int(i)); }
        for (int d = 0; d < 6 && !cur.empty(); d++) {
            next.clear();
            for (int q : cur) {
                const int qx = q % W, qy = q / W;
                for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                    const int nx = qx + dx, ny = qy + dy;
                    if (nx < 0 || ny < 0 || nx >= W || ny >= H || own[size_t(ny) * W + nx] >= 0) continue;
                    own[size_t(ny) * W + nx] = own[size_t(q)]; next.push_back(ny * W + nx);
                }
            }
            cur.swap(next);
        }
        // cap and base line as add_source takes them: from the capitals and digits, else from the tall lower-case letters
        std::vector<float> tops, bots;
        for (int pass = 0; pass < 2 && tops.empty(); pass++)
            for (size_t i = 0; i < ch.size(); i++) {
                const char q = ch[i];
                const bool upper = ((q >= 'A' && q <= 'Z') || (q >= '0' && q <= '9')) && q != 'J' && q != 'Q';
                if (pass == 0 ? !upper : std::string("bdfhklt").find(q) == std::string::npos) continue;
                const B& b = bs[size_t(order[i])]; int tp = -1, bt = -1;
                for (int y = 0; y < H; y++) for (int x = std::max(0, b.x0 - 2); x < std::min(W, b.x1 + 2); x++)
                    if (own[size_t(y) * W + x] == order[i] && core_px(&up.px[(size_t(y) * W + x) * 4], f.look, 110)) { if (tp < 0) tp = y; bt = y; }
                if (tp >= 0) { tops.push_back(float(tp)); bots.push_back(float(bt)); }
            }
        if (tops.empty()) continue;
        const float base = median(bots), cap = base - median(tops) + 1;
        if (cap < 6) continue;
        for (size_t i = 0; i < ch.size(); i++) {
            if (static_cast<unsigned char>(ch[i]) < 32) continue;   // a letter with an accent: counted, not kept
            if (f.g.count(ch[i]) && !f.g[ch[i]].patched) continue;
            const B& b = bs[size_t(order[i])];
            const int bx0 = std::max(0, b.x0 - 6), bx1 = std::min(W, b.x1 + 6);
            Glyph gl; gl.cap = cap; gl.base = base; gl.l = float(b.x0 - bx0); gl.w = float(b.x1 - b.x0);
            gl.img.w = bx1 - bx0; gl.img.h = H; gl.img.px.assign(size_t(gl.img.w) * H * 4, 0);
            for (int y = 0; y < H; y++) for (int x = bx0; x < bx1; x++)
                if (own[size_t(y) * W + x] == order[i]) std::copy_n(&ups.px[(size_t(y) * W + x) * 4], 4, &gl.img.px[(size_t(y) * gl.img.w + (x - bx0)) * 4]);
            f.g[ch[i]] = std::move(gl);
        }
        caps.push_back(cap);
        f.sources++;
        return true;
    }
    return false;
}
// The lean at which the letters of a picture stand upright: where their bodies are narrowest, added up (0: the bodies never count as
// many as the letters). Desk 2026-12-10: 0.66-0.68 in the main titles, 0.84-0.88 in "Main Menu", the option and the map titles.
inline float upright_lean(Face& f, const Image& im, const std::string& text, std::vector<float>& caps)
{
    float best = 0, best_score = 0;
    for (int i = 0; i <= 32; i++) {
        const float sl = 0.40f + 0.02f * float(i); float sc = 0;
        if (add_source_blobs_at(f, im, text, sl, caps, &sc) && (best == 0 || sc < best_score)) { best = sl; best_score = sc; }
    }
    return best;
}
inline bool add_source_blobs(Face& f, const Image& im, const std::string& text, float face_slant, std::vector<float>& caps)
{
    const float best = upright_lean(f, im, text, caps);
    if (best == 0) return false;
    // un-slanted as far as the face's other letters are: those keep what the face's slant leaves of their lean (the maintainer 2026-12-10: the M
    // of "Battle Modes" stood too far from the o; cut at the face's slant it kept more lean than its neighbours and counted as wider)
    const float keep = f.upright.empty() ? 0.0f : std::max(0.0f, median(f.upright) - face_slant);
    return add_source_blobs_at(f, im, text, std::max(0.1f, best - keep), caps, nullptr);
}

// Adds the letters of one source picture (first source wins a letter). false: the source was not cut cleanly (nothing kept).
inline bool add_source(Face& f, const std::string& name, const Image& im, const std::string& text, std::vector<float>& slants,
                       std::vector<float>& tracks, std::vector<float>& spaces, std::vector<float>& caps)
{
    f.tried++;
    Cut c; bool got = false;
    for (const PinnedCut& p : pinned()) if (name == p.name) {
        c.slant = p.slant; c.th = p.th; c.runs = runs_of(shear(im, p.slant, false), f.look, p.th, text); got = !c.runs.empty();
        if (!got) f.log.push_back(name + ": the pinned cut no longer fits");
    }
    if (!got) got = auto_cut(im, f.look, text, c);
    if (!got && f.look == GOLD && add_source_blobs(f, im, text, slants.empty() ? 0.38f : median(slants), caps)) return true;   // letters set close: by their bodies
    if (!got) { if (name.size() < 3 || name[2] != ':') f.log.push_back(name + ": not cut"); return false; }   // another language's picture ("FR:...") is an extra: a miss is not reported
    const Image up = shear(im, c.slant, false);
    const std::string ch = letters(text);
    const std::vector<std::pair<int, int>>& r = c.runs;
    // cap and base line from the capitals and digits (J and Q reach below), else from the tall lower-case letters; measured on the whole
    // body (a fixed low threshold: the cut's own threshold can miss the darker foot of the chrome letters and make the cap too small)
    const int mth = f.look == GOLD ? 110 : 100;
    std::vector<float> tops, bots;
    for (size_t i = 0; i < ch.size(); i++) {
        const char q = ch[i];
        const bool upper = ((q >= 'A' && q <= 'Z') || (q >= '0' && q <= '9')) && q != 'J' && q != 'Q';
        if (!upper) continue;
        int t = -1, b = -1;
        for (int y = 0; y < up.h; y++) for (int x = r[i].first; x < r[i].second; x++)
            if (core_px(&up.px[(size_t(y) * up.w + x) * 4], f.look, mth)) { if (t < 0) t = y; b = y; }
        if (t >= 0) { tops.push_back(float(t)); bots.push_back(float(b)); }
    }
    if (tops.empty()) {   // no capital: x-height letters would give a wrong cap; take the whole core's extent of the tallest letters
        for (size_t i = 0; i < ch.size(); i++) {
            int t = -1, b = -1;
            for (int y = 0; y < up.h; y++) for (int x = r[i].first; x < r[i].second; x++)
                if (core_px(&up.px[(size_t(y) * up.w + x) * 4], f.look, mth)) { if (t < 0) t = y; b = y; }
            if (t >= 0 && std::string("bdfhklt").find(ch[i]) != std::string::npos) { tops.push_back(float(t)); bots.push_back(float(b)); }
        }
    }
    if (tops.empty()) { f.log.push_back(name + ": no cap height"); return false; }
    const float base = median(bots), cap = base - median(tops) + 1;
    if (cap < 6) { f.log.push_back(name + ": cap too small"); return false; }
    std::vector<int> bounds; bounds.push_back(std::max(0, r[0].first - 6));
    for (size_t i = 0; i + 1 < r.size(); i++) bounds.push_back((r[i].second + r[i + 1].first) / 2);
    bounds.push_back(std::min(up.w, r.back().second + 6));
    const Image ups = shear(im, c.slant, false, true);   // the same picture, un-slanted with the sharp kernel: the letters are kept from it
    for (size_t i = 0; i < ch.size(); i++) {
        if (static_cast<unsigned char>(ch[i]) < 32) continue;   // a letter with an accent: counted, not kept
        if (f.g.count(ch[i]) && !f.g[ch[i]].patched) continue;
        Glyph gl; gl.cap = cap; gl.base = base; gl.l = float(r[i].first - bounds[i]); gl.w = float(r[i].second - r[i].first);
        gl.img.w = bounds[i + 1] - bounds[i]; gl.img.h = ups.h; gl.img.px.resize(size_t(gl.img.w) * gl.img.h * 4);
        for (int y = 0; y < ups.h; y++) std::copy_n(&ups.px[(size_t(y) * ups.w + bounds[i]) * 4], size_t(gl.img.w) * 4, &gl.img.px[size_t(y) * gl.img.w * 4]);
        f.g[ch[i]] = std::move(gl);
    }
    for (size_t i = 0; i + 1 < r.size(); i++) tracks.push_back(float(r[i + 1].first - r[i].second) / cap);
    size_t k = 0;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == ' ') { if (k > 0 && k < r.size()) spaces.push_back(float(r[k].first - r[k - 1].second) / cap); continue; }
        k++;
    }
    slants.push_back(c.slant); caps.push_back(cap);
    f.sources++;
    if (f.look == GOLD && f.upright.size() < 4) { std::vector<float> none; const float u = upright_lean(f, im, text, none); if (u > 0) f.upright.push_back(u); }
    return true;
}

// ---- patched letters (SpFt made heavy, in the face's look) ----------------------------------------------------------------------------
inline std::vector<float> dilate(const std::vector<float>& s, int W, int H, float r)
{
    std::vector<float> o(s.size(), 0.0f); const int R = int(std::ceil(r));
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        float best = 0;
        for (int dy = -R; dy <= R && best < 1.0f; dy++) for (int dx = -R; dx <= R; dx++) {
            const int xx = x + dx, yy = y + dy; if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
            const float v = s[size_t(yy) * W + xx]; if (v <= best) continue;
            const float d = std::sqrt(float(dx * dx + dy * dy)), wgt = std::clamp(r + 0.5f - d, 0.0f, 1.0f);
            best = std::max(best, v * wgt);
        }
        o[size_t(y) * W + x] = best;
    }
    return o;
}
inline Glyph patch(const jpart::Font& font, char ch, Look look, float cap)
{
    Glyph gl; gl.patched = true;
    if (!font.ok() || font.cap <= 0 || cap < 4) return gl;
    const float sc = cap / float(font.cap);
    const std::string s(1, ch);
    const float weight = std::max(1.0f, cap * 0.10f), rim = std::max(1.5f, cap * 0.10f), m = weight + rim + 3;
    const int W = int(std::ceil(font.width(s, sc) + 2 * m)), H = int(std::ceil(cap * 2.0f));
    const float base = std::round(cap * 1.45f);
    jpskin::Canvas c; c.make(W, H);
    c.text(font, m, base, s, sc, 255, 255, 255, 1.0f);
    std::vector<float> cov(size_t(W) * H);
    for (size_t i = 0; i < cov.size(); i++) cov[i] = std::min(1.0f, c.c[i * 4 + 3]);
    const std::vector<float> body = dilate(cov, W, H, weight), out = dilate(body, W, H, rim);
    gl.img.w = W; gl.img.h = H; gl.img.px.assign(size_t(W) * H * 4, 0);
    int x0 = W, x1 = -1;
    const float top = base - cap;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        const size_t i = size_t(y) * W + x; const float b = body[i], r = out[i];
        const float g = std::clamp((y - top) / cap, 0.0f, 1.0f);
        float R = 0, G = 0, B = 0, a = 0;
        if (look == CHROME_ON) { const float gl_ = r * 0.85f; a = std::max(b, gl_); const float l = a > 0 ? 255.0f * (gl_ * (1 - b)) / a : 0; R = G = B = l; }
        else if (look == GOLD) {
            a = std::max(b, r); const float k = a > 0 ? b / a : 0;
            R = (240 + (230 - 240) * g) * k + 90 * (1 - k); G = (210 + (120 - 210) * g) * k + 36 * (1 - k); B = (60 + (8 - 60) * g) * k + 8 * (1 - k);
        } else { a = std::max(b, r); const float l = (251.0f + (189.0f - 251.0f) * g) * (a > 0 ? b / a : 0); R = G = B = l; }
        if (b > 0.5f) { x0 = std::min(x0, x); x1 = std::max(x1, x); }
        if (a <= 0) continue;
        uint8_t* o = &gl.img.px[i * 4];
        o[0] = uint8_t(std::clamp(R, 0.0f, 255.0f)); o[1] = uint8_t(std::clamp(G, 0.0f, 255.0f)); o[2] = uint8_t(std::clamp(B, 0.0f, 255.0f));
        o[3] = uint8_t(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f);
    }
    gl.cap = cap; gl.base = base;
    if (x1 < x0) { gl.l = m; gl.w = font.width(s, sc); } else { gl.l = float(x0); gl.w = float(x1 - x0 + 1); }
    return gl;
}

// Builds a face from its source pictures (name, text). A letter the sources do not have is taken from `donor` (the same lettering cut
// from the game's other row size: its own cap height travels with it, so it is set at the right size); only what neither has is patched
// from `font` (the printable ASCII letters).
inline void finish_face(Face& f, std::vector<float>& slants, std::vector<float>& tracks, std::vector<float>& spaces, std::vector<float>& caps)
{
    if (!slants.empty()) f.slant = median(slants);
    if (!tracks.empty()) f.track = std::clamp(median(tracks), 0.0f, 0.3f);
    if (!spaces.empty()) f.space = std::clamp(median(spaces), 0.32f, 0.8f);
    f.cap = caps.empty() ? 28.0f : median(caps);
}
inline void lend(Face& f, const Face& donor)
{
    if (!f.ok()) return;
    for (const auto& kv : donor.g) if (!kv.second.patched && !f.has(kv.first)) { f.g[kv.first] = kv.second; f.lent += kv.first; }
}
inline void patch_rest(Face& f, const jpart::Font* font);
inline Face build(Look look, const std::vector<jpart::LabelSrc>& src, const jpart::Font* font, bool patch_now = true)
{
    Face f; f.look = look;
    std::vector<float> slants, tracks, spaces, caps;
    for (const jpart::LabelSrc& s : src) add_source(f, s.name, s.img, s.text, slants, tracks, spaces, caps);
    finish_face(f, slants, tracks, spaces, caps);
    if (patch_now) patch_rest(f, font);
    return f;
}
inline void patch_rest(Face& f, const jpart::Font* font)
{
    const Look look = f.look;
    if (font && font->ok() && f.ok())
        for (int c = 33; c < 127; c++) if (!f.g.count(char(c)) && font->g[c - 32].ok) {
            Glyph p = patch(*font, char(c), look, f.cap);
            if (p.img.ok() && p.cap > 0) f.g[char(c)] = std::move(p);   // review M3: never a zero-cap glyph (render divides by it)
        }
}
// A slash in the face's own stroke: none of the game's menu pictures shows one, and the font's thin slash looks foreign between the heavy
// letters ("Camera / HUD"). The face's plain bar (I, else l) leaned over further; marked lent, not patched.
inline constexpr float kQTail = 0.42f, kQLean = 0.9f, kQWide = 1.15f, kQTop = 0.30f, kQOut = 0.08f;   // the Q's tail, in caps: its length down
                                                                                                    // the letter, lean, width, start above the base line, reach past the O
inline void make_slash(Face& f)
{
    if (!f.ok() || f.g.count('/')) return;
    const char src = f.has('I') ? 'I' : f.has('l') ? 'l' : 0;
    if (!src) return;
    const Glyph& b = f.g[src];
    if (!b.img.ok() || b.cap <= 0) return;
    const float e = 0.42f;
    Glyph g; g.cap = b.cap; g.base = b.base;
    g.img = shear(b.img, e, true, true);
    g.l = b.l + e * (float(b.img.h - 1) - b.base); g.w = b.w + e * b.cap;
    f.g['/'] = std::move(g); f.lent += '/';
}
// A capital Q in the face's own letters: none of the game's menu pictures shows one, and the font's round Q stands out between the narrow
// heavy letters ("Quick Select"; the maintainer 2026-12-12). The face's O with a short tail across its lower right corner: the two ends of
// the face's plain bar (I, else l), set close together and leaned the other way, in the fill of the height it stands at. Where the tail
// and the O meet they are one body (the letter's fill wins over a rim). Marked lent, not patched.
inline void make_q(Face& f)
{
    if (!f.ok() || f.has('Q') || !f.has('O')) return;
    const char src = f.has('I') ? 'I' : f.has('l') ? 'l' : 0;
    if (!src) return;
    const Glyph& o = f.g['O']; const Glyph& b = f.g[src];
    if (!o.img.ok() || o.cap <= 0 || !b.img.ok() || b.cap <= 0) return;
    const Look look = f.look;
    const float cap = o.cap, k = cap / b.cap;             // the bar's pixels per O pixel: 1 / k
    const float T = kQTail * cap, e = kQLean, wide = kQWide;
    const float rim = std::min(7.0f, b.base - b.cap);     // bar rows above its body (its rim or glow), as many under it
    if (rim < 1 || T < 4) return;
    const float half = T * 0.5f / k + rim;                // bar rows in each half of the tail
    const float y0 = o.base - kQTop * cap - rim * k;      // the tail's first row in the O's picture
    const float Ht = 2 * half * k;                        // its rows
    const float xb = o.l + o.w + kQOut * cap;             // the middle of its body at its foot
    const int add_r = int(std::ceil(std::max(0.0f, xb + b.img.w * k * wide - float(o.img.w)))) + 2;
    const int add_b = int(std::ceil(std::max(0.0f, y0 + Ht - float(o.img.h)))) + 2;
    Glyph g; g.cap = o.cap; g.base = o.base; g.l = o.l; g.w = o.w + std::max(0.0f, kQOut) * cap;
    g.img.w = o.img.w + add_r; g.img.h = o.img.h + add_b; g.img.px.assign(size_t(g.img.w) * g.img.h * 4, 0);
    for (int y = 0; y < o.img.h; y++) std::memcpy(&g.img.px[size_t(y) * g.img.w * 4], &o.img.px[size_t(y) * o.img.w * 4], size_t(o.img.w) * 4);
    auto core = [look](const float* p) { const float l = std::max(p[0], std::max(p[1], p[2])) / 255.0f; return p[3] * (look == CHROME_ON ? 1.0f - l : l); };
    auto fill = [](float t) { return 251.0f + (189.0f - 251.0f) * std::clamp(t, 0.0f, 1.0f); };   // the chrome fill at a height (0 top .. 1 foot)
    const float bmid = b.l + b.w * 0.5f, btop = b.base - b.cap;
    for (int y = std::max(0, int(std::floor(y0))); y < g.img.h; y++) {
        const float ty = (float(y) + 0.5f - y0) / k;      // bar rows down the tail
        if (ty < 0 || ty >= 2 * half) continue;
        const float sy = (ty < half ? btop - rim + ty : b.base + rim - (2 * half - ty)) - 0.5f;   // the bar's row: its head, then its foot
        const float xm = xb - e * (y0 + Ht - rim * k - (float(y) + 0.5f));                        // the tail's middle on this row
        const int iy = int(std::floor(sy)); const float fy = sy - float(iy);
        const float shade = look == CHROME_ON ? 1.0f : fill((float(y) - (o.base - cap)) / cap) / fill((sy - btop) / b.cap);
        for (int x = 0; x < g.img.w; x++) {
            const float sx = bmid + (float(x) + 0.5f - xm) / (k * wide) - 0.5f;
            const int ix = int(std::floor(sx)); const float fx = sx - float(ix);
            float t[4] = { 0, 0, 0, 0 };
            for (int j = 0; j < 2; j++) for (int i = 0; i < 2; i++) {
                const int xx = ix + i, yy = iy + j; if (xx < 0 || yy < 0 || xx >= b.img.w || yy >= b.img.h) continue;
                const uint8_t* q = &b.img.px[(size_t(yy) * b.img.w + xx) * 4]; const float a = q[3] / 255.0f, w = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
                t[0] += q[0] * a * w; t[1] += q[1] * a * w; t[2] += q[2] * a * w; t[3] += a * w;
            }
            if (t[3] <= 0.004f) continue;
            for (int c = 0; c < 3; c++) t[c] = std::min(255.0f, t[c] / t[3] * shade);
            uint8_t* d = &g.img.px[(size_t(y) * g.img.w + x) * 4];
            const float have[4] = { float(d[0]), float(d[1]), float(d[2]), d[3] / 255.0f };
            const float ct = core(t), ch = core(have);
            float out[4];
            if (ct > ch + 0.02f || (ct >= ch - 0.02f && t[3] > have[3])) {   // the tail's body, or its rim where the O has less
                const float u = have[3] > 0 ? std::clamp(t[3], 0.0f, 1.0f) : 1.0f;   // its soft edge over what the O has there
                for (int c = 0; c < 3; c++) out[c] = t[c] * u + have[c] * (1 - u);
                out[3] = std::max(t[3], have[3]);
            } else continue;
            for (int c = 0; c < 3; c++) d[c] = uint8_t(std::clamp(out[c], 0.0f, 255.0f) + 0.5f);
            d[3] = uint8_t(std::clamp(out[3], 0.0f, 1.0f) * 255.0f + 0.5f);
        }
    }
    f.g['Q'] = std::move(g); f.lent += 'Q';
}
// The same letters in the titles' colours (yellow at the top to orange at the foot, a dark warm rim): a chrome face recoloured, for a
// title that needs letters the game's gold title pictures never show (U, R, H). The letter shapes are the game's own.
inline Face gilded(const Face& chrome)
{
    Face f = chrome; f.look = GOLD;
    for (auto& kv : f.g) {
        Glyph& g = kv.second; if (!g.img.ok() || g.cap <= 0) continue;
        const float top = g.base - g.cap + 1;
        for (int y = 0; y < g.img.h; y++) {
            const float t = std::clamp((float(y) - top) / g.cap, 0.0f, 1.0f), cl = 251.0f + (189.0f - 251.0f) * t;   // the chrome fill at this height
            const float gr = 255.0f + (250.0f - 255.0f) * t, gg = 222.0f + (112.0f - 222.0f) * t, gb = 30.0f + (0.0f - 30.0f) * t;
            for (int x = 0; x < g.img.w; x++) {
                uint8_t* p = &g.img.px[(size_t(y) * g.img.w + x) * 4];
                const float k = std::clamp(float(std::max(p[0], std::max(p[1], p[2]))) / cl, 0.0f, 1.0f);
                p[0] = uint8_t(gr * k + 44.0f * (1 - k) + 0.5f); p[1] = uint8_t(gg * k + 14.0f * (1 - k) + 0.5f); p[2] = uint8_t(gb * k + 0.5f);
            }
        }
    }
    return f;
}

// A set line: the picture (slanted), its base line row and the x of the first letter's foot at the base line (place the picture at
// (x - left, base_y - base)).
struct Label { Image img; float base = 0, left = 0, width = 0; int px = 1; bool ok() const { return img.ok(); } };   // px: pixels per layout unit of img
inline float advance(const Face& f, const std::string& s, float cap)
{
    float x = 0; bool first = true;
    for (char c : s) {
        if (c == ' ') { x += f.space * cap; continue; }
        const auto it = f.g.find(c); if (it == f.g.end() || it->second.cap <= 0) continue;
        if (!first) x += f.track * cap;
        x += it->second.w * cap / it->second.cap; first = false;
    }
    return x;
}
// One letter picture scaled onto a premultiplied float canvas (Catmull-Rom on premultiplied values when it grows or nearly keeps its
// size; bilinear when it shrinks a lot). Outside the picture is clear.
inline void put_sharp(jpskin::Canvas& c, const Image& im, float dx, float dy, float dw, float dh)
{
    if (!im.ok() || dw <= 0 || dh <= 0) return;
    if (dw < im.w * 0.75f) { c.image(im, dx, dy, dw, dh, 1.0f); return; }
    const int x0 = std::max(0, int(std::floor(dx))), x1 = std::min(c.w, int(std::ceil(dx + dw)));
    const int y0 = std::max(0, int(std::floor(dy))), y1 = std::min(c.h, int(std::ceil(dy + dh)));
    std::vector<float> pm(size_t(im.w) * im.h * 4);
    for (size_t i = 0; i < size_t(im.w) * im.h; i++) { const float a = im.px[i * 4 + 3] / 255.0f; for (int k = 0; k < 3; k++) pm[i * 4 + k] = im.px[i * 4 + k] / 255.0f * a; pm[i * 4 + 3] = a; }
    for (int y = y0; y < y1; y++) {
        const float v = (y + 0.5f - dy) / dh * im.h - 0.5f; const int iy = int(std::floor(v)); float wy[4]; cr_weights(v - iy, wy);
        for (int x = x0; x < x1; x++) {
            const float u = (x + 0.5f - dx) / dw * im.w - 0.5f; const int ix = int(std::floor(u)); float wx[4]; cr_weights(u - ix, wx);
            float acc[4] = { 0, 0, 0, 0 };
            for (int j = 0; j < 4; j++) {
                const int yy = iy - 1 + j; if (yy < 0 || yy >= im.h) continue;
                for (int i = 0; i < 4; i++) {
                    const int xx = ix - 1 + i; if (xx < 0 || xx >= im.w) continue;
                    const float w = wx[i] * wy[j]; const float* q = &pm[(size_t(yy) * im.w + xx) * 4];
                    acc[0] += q[0] * w; acc[1] += q[1] * w; acc[2] += q[2] * w; acc[3] += q[3] * w;
                }
            }
            const float a = std::clamp(acc[3], 0.0f, 1.0f);
            if (a <= 0.002f) continue;
            c.over(x, y, std::clamp(acc[0], 0.0f, a), std::clamp(acc[1], 0.0f, a), std::clamp(acc[2], 0.0f, a), a);
        }
    }
}
// `s` at capital height `cap` (layout units), set at `px` pixels per layout unit (the picture is px times as large; base, left and width
// stay layout units: place it at (x - left, base_y - base) with its size divided by px). Each letter is scaled once, from the game's
// picture to its final size, then the line is slanted. Empty when the face is not there (the caller writes SpFt instead: never a blank row).
inline Label render(const Face& f, const std::string& s, float cap, int px = 1)
{
    Label L;
    if (!f.ok() || s.empty() || cap < 2) return L;
    px = std::clamp(px, 1, 4);
    const float pc = cap * float(px);   // the capital height in pixels
    const float m = pc * 0.6f, w = advance(f, s, pc);
    const int H = int(std::ceil(pc * 2.0f)), W = int(std::ceil(w + 2 * m));
    const float base = std::round(pc * 1.45f);
    jpskin::Canvas c; c.make(W, H);
    float x = m; bool first = true;
    for (char ch : s) {
        if (ch == ' ') { x += f.space * pc; continue; }
        const auto it = f.g.find(ch); if (it == f.g.end() || it->second.cap <= 0 || !it->second.img.ok()) continue;
        const Glyph& g = it->second; const float k = pc / g.cap;
        if (!first) x += f.track * pc;
        put_sharp(c, g.img, x - g.l * k, base - g.base * k, g.img.w * k, g.img.h * k);
        x += g.w * k; first = false;
    }
    Image up; up.w = c.w; up.h = c.h; c.straight(up.px);
    L.img = shear(up, f.slant, true, true);
    L.px = px; L.base = base / px; L.left = (m + f.slant * float(H - 1 - base)) / px; L.width = w / px;
    return L;
}
// render() fitted into `maxw` (the cap shrinks, never below 70 %)
inline Label render_fit(const Face& f, const std::string& s, float cap, float maxw, int px = 1)
{
    const float w = advance(f, s, cap);
    if (w > maxw && w > 0) cap = std::max(cap * 0.7f, cap * maxw / w);
    return render(f, s, cap, px);
}

struct Faces {
    Face off, on, gold;      // the sub-list rows (plain / selected) and the screen titles
    Face big_off, big_on;    // the Main Menu's own rows (larger, heavier letters): the rows the port adds to that menu
    Face title;              // the row lettering in the titles' colours: a title the gold face has no letters for
    std::string summary() const
    {
        auto one = [](const char* n, const Face& f) {
            std::string have; for (const auto& kv : f.g) if (!kv.second.patched && f.lent.find(kv.first) == std::string::npos) have += kv.first;
            return std::string(n) + " " + std::to_string(f.sources) + "/" + std::to_string(f.tried) + " sources (" + have + (f.lent.empty() ? "" : " + lent " + f.lent) + ")";
        };
        return one("chrome", off) + ", " + one("chrome on", on) + ", " + one("rows", big_off) + ", " + one("rows on", big_on) + ", " + one("gold", gold);
    }
    // the face a title is set in: gold when it has every letter, else the row lettering in the titles' colours
    const Face& title_for(const std::string& s) const { return (gold.ok() && gold.patched_in(s).empty()) || !title.ok() ? gold : title; }
};
inline Faces build_all(const jpart::MenuA& m, const jpart::Font* font)
{
    Faces F;
    F.off = build(CHROME_OFF, m.chrome_off, font, false); F.on = build(CHROME_ON, m.chrome_on, font, false);
    F.big_off = build(CHROME_OFF, m.big_off, font, false); F.big_on = build(CHROME_ON, m.big_on, font, false);
    const Face off0 = F.off, on0 = F.on;
    lend(F.off, F.big_off); lend(F.on, F.big_on); lend(F.big_off, off0); lend(F.big_on, on0);
    for (Face* f : { &F.off, &F.on, &F.big_off, &F.big_on }) { make_slash(*f); make_q(*f); patch_rest(*f, font); }
    F.gold = build(GOLD, m.gold, font);
    F.title = gilded(F.big_off.ok() ? F.big_off : F.off);
    return F;
}

}  // namespace jlface

#endif
