// Host test of "Skip opening logos" (installer/port/jsp/jsp_skip_logos.h): the names left out, the setting's rule, and the boot logo
// list rebuilt in a fake big-endian guest memory laid out as the game's builder leaves it (func_00143A84: a cell is screen object + 4,
// { +0 next, +4 object }; the list { first, last, count } at scene+0x3C; scene+0x38 = the first cell). Run by skip_logos_test.sh.
#include "../port/jsp/jsp_skip_logos.h"

#include <cstdio>
#include <map>
#include <string>
#include <vector>

static int g_fail = 0, g_checks = 0;
#define CHECK(x) do { g_checks++; if (!(x)) { g_fail++; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

struct Mem {
    std::map<uint32_t, uint32_t> w;
    uint32_t rd(uint32_t a) const { auto it = w.find(a); return it == w.end() ? 0u : it->second; }
    void wr(uint32_t a, uint32_t v) { w[a] = v; }
};

constexpr uint32_t kScene = 0x30001000u;
constexpr uint32_t kTexBase = 0x40000000u;

// The game's builder for a list of texture ids: object i at 0x30100000 + 0x40 * i, its texture kTexBase + 0x100 * id.
static std::vector<uint32_t> build(Mem& m, const std::vector<int>& ids)
{
    std::vector<uint32_t> objs;
    uint32_t first = 0, last = 0;
    for (size_t i = 0; i < ids.size(); i++) {
        const uint32_t obj = 0x30100000u + 0x40u * (uint32_t)i, cell = obj + 4u;
        m.wr(obj, 0x0087AA40u); m.wr(obj + 8u, obj); m.wr(obj + 0x20u, kTexBase + 0x100u * (uint32_t)ids[i]); m.wr(obj + 0x28u, 0x258u);
        if (last) m.wr(last, cell); else first = cell;
        m.wr(cell, 0); last = cell;
        objs.push_back(obj);
    }
    m.wr(kScene + 0x3C, first); m.wr(kScene + 0x40, last); m.wr(kScene + 0x44, (uint32_t)ids.size());
    m.wr(kScene + 0x38, first);
    return objs;
}

// The list as the scene's update walks it: the texture ids in order, from scene+0x38.
static std::vector<int> walk(const Mem& m)
{
    std::vector<int> out;
    for (uint32_t c = m.rd(kScene + 0x38); c && out.size() < 32; c = m.rd(c)) out.push_back((int)((m.rd(m.rd(c + 4) + 0x20) - kTexBase) / 0x100u));
    return out;
}

static jsl::Result run(Mem& m, const uint32_t* tex, int n)
{
    return jsl::filter(kScene, tex, n, [&](uint32_t a) { return m.rd(a); }, [&](uint32_t a, uint32_t v) { m.wr(a, v); },
                       [](uint32_t a) { return a >= 0x10000u && a < 0xF0000000u && !(a & 3u); });
}

static uint32_t T(int id) { return kTexBase + 0x100u * (uint32_t)id; }

int main()
{
    // ---- the names and the setting ----
    CHECK(jsl::k_skipped_count == 4);
    for (const char* n : { "logo_bngi.png", "logo_spike.png", "logo_cri.png", "logo_dolby.png" }) CHECK(jsl::is_skipped_name(n));
    // the copyright notice screens and the Japanese list's logo_cpy are never left out
    for (const char* n : { "logo_tx_maruc_US_1.png", "logo_tx_maruc_US_2.png", "logo_tx_maruc_EU_1.png", "logo_tx_maruc_EU_2.png",
                           "logo_tx_maruc_JP_1.png", "logo_tx_maruc_JP_2.png", "logo_tx_maruc_AS_1.png", "logo_tx_maruc_AS_2.png",
                           "logo_cpy.png", "logo_bngi", "", (const char*)nullptr })
        CHECK(!jsl::is_skipped_name(n));
    CHECK(!jsl::setting_on(nullptr) && !jsl::setting_on("") && !jsl::setting_on("0") && !jsl::setting_on("off") && !jsl::setting_on("2"));
    CHECK(jsl::setting_on("1") && jsl::setting_on(" 1") && jsl::setting_on("1 "));

    // ids: 1 bngi, 2 spike, 3 cri, 4 dolby, 5 maruc_1, 6 maruc_2, 7 cpy
    const uint32_t skip[4] = { T(1), T(2), T(3), T(4) };

    // ---- the US list: bngi, spike, cri, dolby, maruc 1, maruc 2 -> maruc 1, maruc 2 ----
    { Mem m; const auto objs = build(m, { 1, 2, 3, 4, 5, 6 });
      const jsl::Result r = run(m, skip, 4);
      CHECK(r.changed && r.before == 6 && r.kept == 2 && r.dropped == 4 && !r.why[0]);
      CHECK(walk(m) == std::vector<int>({ 5, 6 }));
      CHECK(m.rd(kScene + 0x3C) == objs[4] + 4 && m.rd(kScene + 0x40) == objs[5] + 4 && m.rd(kScene + 0x44) == 2);
      CHECK(m.rd(objs[5] + 4) == 0);                                    // the last cell ends the chain
      for (int i = 0; i < 4; i++) { CHECK(r.dropped_obj[i] == objs[(size_t)i]); CHECK(m.rd(objs[(size_t)i] + 4) == 0); }
      // the destructor's walk (func_00143834) from scene+0x3C reaches only the kept objects
      int n = 0; for (uint32_t c = m.rd(kScene + 0x3C); c; c = m.rd(c)) n++;
      CHECK(n == 2);
      // a second run finds nothing left to take out and changes nothing
      const Mem before = m; const jsl::Result r2 = run(m, skip, 4);
      CHECK(!r2.changed && r2.kept == 2 && r2.dropped == 0 && m.w == before.w); }

    // ---- the Japanese list: cpy, bngi, spike, cri, maruc 1, maruc 2 (no Dolby logo in its pak: texture 0) -> cpy, maruc 1, maruc 2 ----
    { Mem m; build(m, { 7, 1, 2, 3, 5, 6 });
      const uint32_t jp[4] = { T(1), T(2), T(3), 0 };
      const jsl::Result r = run(m, jp, 4);
      CHECK(r.changed && r.kept == 3 && r.dropped == 3);
      CHECK(walk(m) == std::vector<int>({ 7, 5, 6 }));
      CHECK(m.rd(kScene + 0x44) == 3 && m.rd(kScene + 0x38) == m.rd(kScene + 0x3C)); }

    // ---- a logo between kept screens keeps the order of the rest ----
    { Mem m; build(m, { 5, 3, 6, 1 });
      const jsl::Result r = run(m, skip, 4);
      CHECK(r.changed && walk(m) == std::vector<int>({ 5, 6 }) && m.rd(kScene + 0x40) == 0x30100000u + 0x40u * 2 + 4); }

    // ---- nothing is changed when ... ----
    auto unchanged = [&](Mem& m, const uint32_t* tex, int n, const char* why) {
        const Mem before = m; const jsl::Result r = run(m, tex, n);
        CHECK(!r.changed && m.w == before.w);
        if (why) { CHECK(std::string(r.why) == why); if (std::string(r.why) != why) std::printf("  why: %s\n", r.why); }
    };
    { Mem m; build(m, { 1, 2, 3, 4 }); unchanged(m, skip, 4, "nothing would be left"); }          // only logos: the scene keeps them
    { Mem m; build(m, { 5, 6 }); unchanged(m, skip, 4, ""); }                                    // no logo in the list
    { Mem m; build(m, { 1, 5, 6 }); const uint32_t none[4] = { 0, 0, 0, 0 }; unchanged(m, none, 4, ""); }   // no logo found in the pak
    { Mem m; build(m, { 1, 5, 6 }); const uint32_t dup[4] = { T(1), T(1), 0, 0 }; unchanged(m, dup, 4, "two names gave the same texture"); }
    { Mem m; unchanged(m, skip, 4, "the list is empty"); }
    { Mem m; build(m, { 1, 5, 6 }); m.wr(kScene + 0x44, 5); unchanged(m, skip, 4, "the list's count or last cell does not match its cells"); }
    { Mem m; const auto o = build(m, { 1, 5, 6 }); m.wr(kScene + 0x38, o[1] + 4); unchanged(m, skip, 4, "the scene is already past its first screen"); }
    { Mem m; const auto o = build(m, { 1, 5, 6 }); m.wr(o[1] + 8, 0x30200000u); unchanged(m, skip, 4, "a cell is not inside its screen object"); }
    { Mem m; const auto o = build(m, { 1, 5, 6 }); m.wr(o[2] + 4, o[0] + 4); unchanged(m, skip, 4, "the list is not the logo list"); }   // a loop
    { Mem m; build(m, { 1, 5, 6 }); m.wr(kScene + 0x3C, 0x30100002u); unchanged(m, skip, 4, "the list is not the logo list"); }          // unaligned
    { Mem m; const jsl::Result r = jsl::filter(0, skip, 4, [&](uint32_t a) { return m.rd(a); }, [&](uint32_t a, uint32_t v) { m.wr(a, v); },
                                               [](uint32_t a) { return a >= 0x10000u; });
      CHECK(!r.changed && std::string(r.why) == "no scene" && m.w.empty()); }

    std::printf("skip_logos_test: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
