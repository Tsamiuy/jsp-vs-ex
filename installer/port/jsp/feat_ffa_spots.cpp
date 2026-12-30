/* feat_ffa_spots.cpp: in Free For All every fighter starts (and returns after a K.O.) at a place of their own, far from the others.
 *
 * The game places a fighter with func_00097EC4(start part, position part, request): team 0 at the stage's first start place, team 1
 * at the second, partners side by side. It is used at the start of a match, again at the intros and after a K.O. When it
 * returns, the fighter gets our place instead; the game itself then tells the fighter's other parts about the new place.
 *
 * The places: units 0 and 1 keep the stage's two start places. For units 2 and 3 the stage is walked once per match from the
 * middle of those two in 16 directions, with the game's own sphere casts (a wall, a ledge or a missing ground ends a walk), and
 * the two reached places that keep the largest distance to everyone are taken; with six players four places, for units 2 to 5.
 * Nothing here is per stage.
 *
 *   FFA_SPOTS=0      off: partners start side by side, as in the game
 *   FFA_SPOTS_LOG=1  every placement in the log
 *   FFA_SPOTS_AT="x y z x y z"  test aid: these places for the third and the fourth player
 * Addresses are for the US disc. ASSUMPTION: filter 8 of the sphere cast (the ground step's) means the stage and not the fighters.
 */
#include "ppu_recomp.h"
#include "jsp_region.h"
#if JSP_US_CODE
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <windows.h>

extern "C" int jsp_ffa_live(void);      /* feat_ffa.cpp: a Free For All match (armed, not a team mode, not online) */
extern "C" int jsp_ffa_own_unit(void);
extern "C" int jsp_ffa_six(void);       /* feat_ffa.cpp: six players */
extern "C" int jsp_ffa_burst_owner(void);   /* the unit whose Victory Burst runs, or ran last */
extern "C" __attribute__((weak)) void jsp_ffa_winner_place_enter(uint32_t part, uint32_t req);   /* feat_ffa_winner.cpp */
extern "C" __attribute__((weak)) void jsp_ffa_winner_place_leave(void);
extern "C" __attribute__((weak)) int jsp_sup4_side_of(uint32_t model);   /* feat_four_supports.cpp: 0 / 1 = the extra Support of the third / fourth player has this model, -1 = no */
extern "C" int jsp_ffa_own_bar_up(void);   /* feat_ffa_look.cpp: the fight runs (not the intros) */
extern "C" __attribute__((weak)) int jsp_session_on(void);
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern "C" void ps3_indirect_call(ppu_context* ctx);

namespace {
bool enabled() { static const bool v = [] { const char* e = std::getenv("FFA_SPOTS"); return !(e && e[0] == '0'); }(); return v && !(jsp_session_on && jsp_session_on()); }
bool lg() { static const bool v = [] { const char* e = std::getenv("FFA_SPOTS_LOG"); return e && e[0] == '1'; }(); return v; }
bool ok(uint32_t a) { return a >= 0x10000u && a < 0x60000000u && !(a & 3u); }
float rf(uint32_t a) { const uint32_t w = vm_read32(a); float f; std::memcpy(&f, &w, 4); return f; }
void wf(uint32_t a, float f) { uint32_t w; std::memcpy(&w, &f, 4); vm_write32(a, w); }
struct V { float x, y, z; };
float flat(const V& a, const V& b) { return std::hypot(a.x - b.x, a.z - b.z); }

/* ---- calling the game ---- */
typedef void (*guest_fn)(ppu_context*);
void drain(ppu_context* c) { while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = 0; f(c); } }
uint32_t gcall(ppu_context* base, guest_fn fn, uint32_t a3 = 0) { ppu_context c = *base; c.lr = 0; c.gpr[1] -= 0x400; c.gpr[3] = a3; fn(&c); drain(&c); return (uint32_t)c.gpr[3]; }
void vcall(ppu_context* base, uint32_t obj, uint32_t slot)
{
    const uint32_t vt = vm_read32(obj), d = ok(vt) ? vm_read32(vt + slot) : 0u;
    if (!ok(d)) return;
    ppu_context c = *base; c.lr = 0; c.gpr[1] -= 0x400; c.gpr[3] = obj; c.ctr = vm_read32(d); c.gpr[2] = vm_read32(d + 4); ps3_indirect_call(&c); drain(&c);
}
/* a sphere moved from a to b against the stage (as the fighters' ground step does it, filter 8); true with the place it stops at */
bool cast(ppu_context* base, uint32_t world, const V& a, const V& b, float radius, V& hit)
{
    const uint32_t q = gcall(base, func_003E9EBC, world); if (!ok(q)) return false;
    const uint32_t s = ((uint32_t)base->gpr[1] - 0x200u) & ~0xFu;   /* below the caller's frame, above the frames of our calls */
    wf(s, a.x); wf(s + 4, a.y); wf(s + 8, a.z); wf(s + 12, 1.0f); wf(s + 16, radius);
    { ppu_context c = *base; c.lr = 0; c.gpr[1] -= 0x400; c.gpr[3] = q; c.gpr[4] = 4; c.gpr[5] = 8; c.gpr[6] = 0; c.gpr[7] = s; c.gpr[8] = 1; c.gpr[9] = 0; c.gpr[10] = 0; func_003EDA18(&c); drain(&c); }
    constexpr float kPerSecond = 64.0f;   /* the query takes a speed and runs for 1/64 s; the game's own ground step multiplies by 64 too */
    wf(q + 0x110, (b.x - a.x) * kPerSecond); wf(q + 0x114, (b.y - a.y) * kPerSecond); wf(q + 0x118, (b.z - a.z) * kPerSecond); wf(q + 0x11C, 0.0f);
    vcall(base, world, 0x08);
    hit = { rf(q + 0x7A0), rf(q + 0x7A4), rf(q + 0x7A8) };   /* where the sphere ended: the target when nothing was in the way */
    vcall(base, world, 0x14);
    return std::fabs(hit.x - b.x) + std::fabs(hit.y - b.y) + std::fabs(hit.z - b.z) > 0.02f;
}

/* ---- the places ---- */
constexpr float kLift = 0.76f /* the centre of a sphere of kRadius resting on the ground */, kRadius = 0.75f, kStep = 2.0f, kReach = 24.0f, kClimb = 1.6f;
/* the game sets the feet with a cast this thin, straight under the fighter; the wide sphere can rest on the edge of something beside it */
constexpr float kThin = 0.05f, kThinLift = 0.06f, kEdge = 0.9f /* an upright edge higher than this stops a walking fighter */;
struct Plan { bool ready = false; uint32_t stage = 0; V start[2] = {}, mid = {}, at[6] = {}, support[4] = {}; bool has_support[4] = {}; int tries = 0; };
Plan g_plan;
/* the ground under a place: feet height, from `up` above it to `down` below it */
bool ground(ppu_context* c, uint32_t w, const V& p, float up, float down, float lift, float& y, float radius = kRadius)
{
    V h; if (!cast(c, w, { p.x, p.y + up + lift, p.z }, { p.x, p.y - down + lift, p.z }, radius, h)) return false;
    y = h.y - lift; return true;
}
/* walk from a place in a direction; every place reached goes on the list */
void walk(ppu_context* c, uint32_t w, V p, float dx, float dz, float reach, float lift, std::vector<V>& out)
{
    for (float d = kStep; d <= reach + 0.01f; d += kStep) {
        V n = { p.x + dx * kStep, p.y, p.z + dz * kStep }, h;
        if (cast(c, w, { p.x, p.y + lift + kClimb, p.z }, { n.x, p.y + lift + kClimb, n.z }, kRadius, h)) return;
        float y; if (!ground(c, w, n, kClimb, kClimb, lift, y)) return;   /* no further down than up, so there is a way back */
        /* a big change of height must be a slope or stairs, not the edge of a crate, a wall or a ledge */
        if (std::fabs(y - p.y) > kEdge) for (float q = 0.25f, last = p.y; q < 1.1f; q += 0.25f) {
            float m; if (!ground(c, w, { p.x + dx * kStep * q, p.y, p.z + dz * kStep * q }, kClimb, kClimb, lift, m) || std::fabs(m - last) > kEdge) return;
            last = m; }
        n.y = y; out.push_back(n); p = n; }
}
bool make_plan(ppu_context* c, uint32_t stage, V s0, V s1)
{
    const uint32_t w = gcall(c, func_0005FA3C); if (!ok(w)) return false;
    /* there must be ground at a start place */
    V h; const bool hit = cast(c, w, { s0.x, s0.y + 4.0f, s0.z }, { s0.x, s0.y - 4.0f, s0.z }, kRadius, h);
    if (lg()) { std::printf("[ffaspots] first check: world %08X, %s at %.2f %.2f %.2f\n", w, hit ? "ground" : "nothing", h.x, h.y, h.z); std::fflush(stdout); }
    if (!hit) return false;
    const float lift = kLift;
    /* the stage's own start heights can be 0.1 off: the ground under them is measured */
    for (V* q : { &s0, &s1 }) { float y; if (ground(c, w, *q, kClimb, kClimb, kThinLift, y, kThin)) q->y = y; else if (lg()) { std::printf("[ffaspots] no ground under the start place %.2f %.2f %.2f\n", q->x, q->y, q->z); std::fflush(stdout); } }
    const float len = flat(s0, s1); if (len < 4.0f) return false;
    const float ux = (s1.x - s0.x) / len, uz = (s1.z - s0.z) / len;
    /* the starting points of the walks: the middle as far as it can be reached from each side, and the start places themselves */
    std::vector<V> way0, way1, all; walk(c, w, s0, ux, uz, len * 0.5f, lift, way0); walk(c, w, s1, -ux, -uz, len * 0.5f, lift, way1);
    std::vector<V> from; if (!way0.empty()) from.push_back(way0.back()); if (!way1.empty()) from.push_back(way1.back());
    from.push_back(s0); from.push_back(s1);
    for (const V& f : from) for (int k = 0; k < 16; k++) { const float a = 6.2831853f * (float)k / 16.0f; walk(c, w, f, std::sin(a), std::cos(a), kReach, lift, all); }
    /* the pair with the largest smallest distance; the last step before a wall is not used, so nobody starts against it */
    float best = 0.0f; V b2 = {}, b3 = {};
    std::vector<V> good; for (const V& p : all) if (flat(p, s0) > 8.0f && flat(p, s1) > 8.0f) {
        V x; const float y = p.y + lift + 0.4f; bool free = true;
        for (int k = 0; k < 4 && free; k++) free = !cast(c, w, { p.x, y + kClimb, p.z }, { p.x + (k == 0 ? 2.5f : k == 1 ? -2.5f : 0.0f), y + kClimb, p.z + (k == 2 ? 2.5f : k == 3 ? -2.5f : 0.0f) }, kRadius, x);
        if (free) good.push_back(p); }
    /* the ground around a place must be level: not on or right beside a bench, a step or a rock. Only looked at for the places
     * that would be taken, as every look costs eight checks */
    std::vector<signed char> known(good.size(), -1); int looks = 0;
    auto level = [&](size_t i) { if (known[i] >= 0) return known[i] == 1;
        const V& p = good[i]; looks++; float foot;
        bool ok_ = ground(c, w, p, kClimb, kClimb, kThinLift, foot, kThin) && std::fabs(foot - p.y) < 0.1f;   /* the same height right under the feet */
        for (int k = 0; k < 8 && ok_; k++) { const float an = 0.7853982f * (float)k; float gy;
            ok_ = ground(c, w, { p.x + std::sin(an) * 1.6f, p.y, p.z + std::cos(an) * 1.6f }, kClimb, kClimb, lift, gy) && std::fabs(gy - p.y) < 0.3f; }
        known[i] = ok_ ? 1 : 0; return ok_; };
    for (size_t i = 0; i < good.size(); i++) for (size_t j = i + 1; j < good.size(); j++) {
        const V &p = good[i], &q = good[j]; const float m = std::min({ flat(p, q), flat(p, s0), flat(p, s1), flat(q, s0), flat(q, s1) });
        if (m > best && level(i) && level(j)) { best = m; b2 = p; b3 = q; } }
    V more[4] = {};
    if (jsp_ffa_six()) {   /* four places: from several first ones the farthest is added each time, then each is moved as long as that helps */
        best = 0.0f; const size_t step = std::max<size_t>(1, good.size() / 24);
        for (size_t f = 0; f < good.size(); f += step) {
            if (!level(f)) continue;
            V set[6] = { s0, s1, good[f] }; int n = 3;
            auto room = [&](const V& p, int skip) { float m = 999.0f; for (int k = 0; k < n; k++) if (k != skip) m = std::min(m, flat(p, set[k])); return m; };
            auto farthest = [&](int skip, float over, V& to) { bool any = false; for (size_t i = 0; i < good.size(); i++) if (const float m = room(good[i], skip); m > over && level(i)) { over = m; to = good[i]; any = true; } return any; };
            while (n < 6) { V p; if (!farthest(-1, 0.0f, p)) break; set[n++] = p; }
            if (n < 6) continue;
            for (int pass = 0; pass < 4; pass++) { bool moved = false; for (int k = 2; k < 6; k++) moved = farthest(k, room(set[k], k) + 0.01f, set[k]) || moved; if (!moved) break; }
            float m = 999.0f; for (int k = 2; k < 6; k++) m = std::min(m, room(set[k], k));
            if (m > best) { best = m; std::copy(set + 2, set + 6, more); } }
        b2 = more[0]; b3 = more[1]; }
    if (lg()) std::printf("[ffaspots] stage %08X: start places %.1f %.1f %.1f and %.1f %.1f %.1f, %.1f apart; %zu places reached, %zu free, %d looked at; smallest distance %.1f\n", stage, s0.x, s0.y, s0.z, s1.x, s1.y, s1.z, len, all.size(), good.size(), looks, best); std::fflush(stdout);
    if (const char* e = std::getenv("FFA_SPOTS_AT")) if (std::sscanf(e, "%f %f %f %f %f %f", &b2.x, &b2.y, &b2.z, &b3.x, &b3.y, &b3.z) == 6) best = 99.0f;
    if (best < (jsp_ffa_six() ? 4.5f : 6.0f)) return false;
    g_plan.mid = { (s0.x + s1.x) * 0.5f, 0, (s0.z + s1.z) * 0.5f }; g_plan.at[0] = s0; g_plan.at[1] = s1; g_plan.at[2] = b2; g_plan.at[3] = b3; g_plan.at[4] = more[2]; g_plan.at[5] = more[3];
    if (lg() && jsp_ffa_six()) std::printf("[ffaspots] unit 4 at %.1f %.1f %.1f, unit 5 at %.1f %.1f %.1f\n", more[2].x, more[2].y, more[2].z, more[3].x, more[3].y, more[3].z);
    if (lg()) std::printf("[ffaspots] unit 2 at %.1f %.1f %.1f, unit 3 at %.1f %.1f %.1f\n", b2.x, b2.y, b2.z, b3.x, b3.y, b3.z); std::fflush(stdout);
    return true;
}
bool plan(ppu_context* c)
{
    const uint32_t mgr = gcall(c, func_0005FC38), stage = ok(mgr) ? vm_read32(mgr + 0x18) : 0u, tab = ok(stage) ? vm_read32(stage + 0x49F0) : 0u;
    if (!ok(tab) || vm_read32(tab) < 2u) return false;
    const uint32_t list = vm_read32(tab + 0x0C); if (!ok(list)) return false;
    const V s0 = { rf(list), rf(list + 4), rf(list + 8) }, s1 = { rf(list + 0x20), rf(list + 0x24), rf(list + 0x28) };
    if (g_plan.stage != stage || flat(g_plan.start[0], s0) > 0.01f || flat(g_plan.start[1], s1) > 0.01f) { g_plan = Plan(); g_plan.stage = stage; g_plan.start[0] = s0; g_plan.start[1] = s1; }
    if (!g_plan.ready && g_plan.tries < 60) { g_plan.tries++; const unsigned long long t = GetTickCount64(); g_plan.ready = make_plan(c, stage, s0, s1);
        if (lg() || (!g_plan.ready && g_plan.tries == 1)) std::printf("[ffaspots] places %s (try %d, %llu ms)\n", g_plan.ready ? "ready" : "not found: the game's own start", g_plan.tries, GetTickCount64() - t); std::fflush(stdout); }
    return g_plan.ready;
}
/* a Support's place beside their player: behind them as in the game (3.7 units), or at the side where there is room */
V beside(ppu_context* c, int unit)
{
    if (g_plan.has_support[unit]) return g_plan.support[unit];
    const V p = g_plan.at[unit]; V best = p; const uint32_t w = gcall(c, func_0005FA3C);
    const float to = std::atan2(g_plan.mid.x - p.x, g_plan.mid.z - p.z);
    bool found = false;
    for (float d : { 3.7f, 2.8f, 2.0f }) for (int k = 0; k < 7 && !found && ok(w); k++) {
        const float a = to + 3.1415927f + 0.7853982f * (float)((k + 1) / 2) * (k & 1 ? 1.0f : -1.0f); V q = { p.x + std::sin(a) * d, p.y, p.z + std::cos(a) * d }, h; float y;
        if (cast(c, w, { p.x, p.y + kLift + kClimb, p.z }, { q.x, p.y + kLift + kClimb, q.z }, kRadius, h) || !ground(c, w, q, kClimb, kClimb, kThinLift, y, kThin) || std::fabs(y - p.y) > 0.5f) continue;
        q.y = y; best = q; found = true; }
    if (lg()) { std::printf("[ffaspots] the Support of unit %d: %s %.1f %.1f %.1f\n", unit, found ? "place" : "NO ROOM, at", best.x, best.y, best.z); std::fflush(stdout); }
    g_plan.support[unit] = best; g_plan.has_support[unit] = true; return best;
}
struct Call { uint32_t part, pos, req; }; Call g_call[4]; int g_depth = 0;
/* The Victory Burst's scene (request 1 / 2) has a table of places for each size of a team, read with the character's number in it (start
 * part +0x24). The scene is one of a team of two here, while the numbers are still those of the old teams (partner 1, Support 2): both could get
 * the same place, or change places in front of the camera. So the owner is number 0 and their Support number 1 while they are placed. */
struct Number { uint32_t part = 0, was = 0; } g_number;
void burst_number(uint32_t part, uint32_t req)
{
    if (!ok(part) || req < 0x10000u || vm_read32(part) != 0x00875678u || vm_read32(req) != 1u || vm_read32(req + 4) != 2u || !jsp_ffa_live()) return;
    const int unit = (int)vm_read32(part + 0x18), own = jsp_ffa_burst_owner();
    if (own < 0 || (unit != own && (jsp_ffa_six() || (unit != 4 && unit != 5)))) return;   /* with six players 4 and 5 are players and there are no Supports */
    if (lg()) std::printf("[ffaspots] Burst of unit %d: unit %d had number %d\n", own, unit, (int)vm_read32(part + 0x24));
    g_number = { part, vm_read32(part + 0x24) }; vm_write32(part + 0x24, unit == own ? 0u : 1u);
}
}

extern "C" void jsp_ffa_spot_enter(ppu_context* c)   /* only notes the arguments; jsp_ffa_spot_leave asks enabled() */
{
    if (g_depth < 4) g_call[g_depth] = { (uint32_t)c->gpr[3], (uint32_t)c->gpr[4], (uint32_t)c->gpr[5] };
    g_depth++;
    burst_number((uint32_t)c->gpr[3], (uint32_t)c->gpr[5]);
    if (jsp_ffa_winner_place_enter) jsp_ffa_winner_place_enter((uint32_t)c->gpr[3], (uint32_t)c->gpr[5]);
}
extern "C" void jsp_ffa_spot_leave(ppu_context* c)
{
    if (g_number.part) { vm_write32(g_number.part + 0x24, g_number.was); g_number.part = 0; }
    if (jsp_ffa_winner_place_leave) jsp_ffa_winner_place_leave();
    if (g_depth <= 0) return;
    if (--g_depth >= 4) return;
    const Call k = g_call[g_depth];
    if (!enabled() || !jsp_ffa_live() || !ok(k.part) || !ok(k.pos) || k.req < 0x10000u || vm_read32(k.part) != 0x00875678u || vm_read32(k.pos) != 0x008753B8u) return;
    const uint32_t unit = vm_read32(k.part + 0x18), sub = vm_read32(k.req + 4);
    if (lg()) { std::printf("[ffaspots] unit %u request %u %u: the game's place %.1f %.1f %.1f turn %.2f\n", unit, vm_read32(k.req), sub, rf(k.pos + 0x70), rf(k.pos + 0x74), rf(k.pos + 0x78), rf(k.pos + 0xA4)); std::fflush(stdout); }
    const int extra = unit == 4u || unit == 5u ? (jsp_sup4_side_of ? jsp_sup4_side_of(vm_read32(k.part + 0x3C)) : -1) : -1;   /* one of four Supports: the third and the fourth player's stand beside them */
    if (unit > 5u || (unit > 3u && extra < 0 && !jsp_ffa_six()) || sub != 0u || !plan(c)) return;
    V p = extra >= 0 ? beside(c, 2 + extra) : g_plan.at[unit];
    /* parts of a stage can break during a match: the ground is looked at again each time (one check) */
    { const uint32_t w = gcall(c, func_0005FA3C); float y; if (ok(w) && ground(c, w, p, kClimb, kClimb, kThinLift, y, kThin)) p.y = y; else if (lg()) std::printf("[ffaspots] unit %u: no ground at the place\n", unit); }
    for (uint32_t at : { 0x70u, 0x80u }) { wf(k.pos + at, p.x); wf(k.pos + at + 4, p.y); wf(k.pos + at + 8, p.z); wf(k.pos + at + 12, 1.0f); }
    wf(k.pos + 0xA0, 0.0f); wf(k.pos + 0xA4, std::atan2(g_plan.mid.x - p.x, g_plan.mid.z - p.z)); wf(k.pos + 0xA8, 0.0f);
    if (lg()) { std::printf("[ffaspots] unit %u placed at %.2f %.2f %.2f\n", unit, p.x, p.y, p.z); std::fflush(stdout); }
}
#else
extern "C" void jsp_ffa_spot_enter(ppu_context*) {}
extern "C" void jsp_ffa_spot_leave(ppu_context*) {}
#endif   // JSP_US_CODE
