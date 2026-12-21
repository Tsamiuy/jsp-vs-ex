// jsp_skip_logos.h -- the pure part of "Skip opening logos" (SKIP_LOGOS=1, off by default): which boot screens are left out and how
// the boot logo scene's list is rebuilt without them. Header only, no OS or game calls: installer/tools/skip_logos_test.sh runs it on
// the host with a fake guest memory. The game side is feat_skip_logos.cpp (US disc only for now, jsp_region.h).
//
// ENHANCEMENT (display only, opt-in). What the game does at start (US 1.00 code, read from the lift; not yet seen in a run with the
// setting on):
//   - The boot logo scene (vtable 0x0087A790) gets its textures from game/logo/logo_<region>_{m,v}.pak and builds its list of screens in
//     func_00143A84(scene, pak) @0x00143A84, the scene vtable's slot +0x90 (reached only through the vtable, no direct call). It picks
//     one of four region lists by a word at +0x10C4 of the object func_0043F41C returns; for each screen it asks the pak for the
//     texture by name (func_001423F0(pak, name) @0x001423F0), makes a 0x2C-byte screen object (func_00145B14 @0x00145B14: vtable
//     0x0087AA40, +0x20 the texture, +0x28 how long it stays) and appends the object's list cell (object + 4) to the list at scene+0x3C.
//   - The list at scene+0x3C is { +0 first cell, +4 last cell, +8 count }; a cell is { +0 next cell, +4 its screen object }. When the
//     list is built, scene+0x38 (the screen showing now) = the first cell. The update func_001447DC @0x001447DC steps scene+0x38 to the
//     next cell when the screen object says it is done; the scene ends when scene+0x38 is 0 (func_00143770 @0x00143770 sets its
//     finished bit +0x1C |= 0x40000000). The destructor func_00143834 @0x00143834 deletes each object in the list through its vtable +4.
//   - The four lists (texture names in the pak): JP logo_cpy, logo_bngi, logo_spike, logo_cri, logo_tx_maruc_JP_1, _2;
//     US logo_bngi, logo_spike, logo_cri, logo_dolby, logo_tx_maruc_US_1, _2; EU the same with _EU_; Asia with _AS_.
// What SKIP_LOGOS=1 leaves out: the company logo screens logo_bngi (Bandai Namco), logo_spike (Spike Chunsoft), logo_cri (CRI
// Middleware) and logo_dolby (Dolby). What stays: logo_tx_maruc_*_1 and _2 (maru C is the copyright mark: the rights holders'
// copyright notice, kept because it is the game's legal notice) and logo_cpy (the Japanese list only). The opening movie, the title
// screen, the first-start install, the save load and every other boot step are unchanged.
// ASSUMPTION (not recovered as text from the pictures): which company each logo_* picture shows is read from its name, and that the
// maruc pictures are the copyright notice is read from the name and from their longer time on screen (0x5DC against 0x258 for a logo).
#pragma once
#include <cstdint>
#include <cstring>

namespace jsl {

// The screens SKIP_LOGOS=1 leaves out, by their texture name in the logo pak. Never a maruc (copyright notice) screen.
static const char* const k_skipped[] = { "logo_bngi.png", "logo_spike.png", "logo_cri.png", "logo_dolby.png" };
static const int k_skipped_count = (int)(sizeof(k_skipped) / sizeof(k_skipped[0]));

inline bool is_skipped_name(const char* name)
{
    if (!name) return false;
    for (int i = 0; i < k_skipped_count; i++) if (!std::strcmp(name, k_skipped[i])) return true;
    return false;
}

// SKIP_LOGOS: on only for a value starting with '1' (unset, empty or 0 = off, the default; the settings window writes 0 or 1).
inline bool setting_on(const char* v)
{
    while (v && (*v == ' ' || *v == '\t')) v++;
    return v && v[0] == '1';
}

// Offsets of the scene and its list (see above).
constexpr uint32_t kShowing = 0x38;   // scene+0x38: the cell showing now
constexpr uint32_t kList = 0x3C;      // scene+0x3C: first, last, count
constexpr uint32_t kCellObj = 0x04;   // cell+4: the screen object
constexpr uint32_t kObjTex = 0x20;    // object+0x20: its texture
constexpr int kMaxCells = 16;         // the game builds 6; a longer chain means this is not the list described above

struct Result {
    bool changed = false;       // the list was rebuilt
    const char* why = "";       // why nothing was changed (empty when changed or when nothing matched)
    int before = 0, kept = 0;
    int dropped = 0;
    uint32_t dropped_obj[kMaxCells] = {};   // the screen objects taken out of the list (the caller deletes them)
};

// Takes the cells whose object shows one of the textures in skip_tex[] out of the scene's list, in place, keeping the order of the
// rest. A 0 in skip_tex[] (the name is not in this pak) is ignored. Changes nothing (and says why) when the list does not look like
// the one described above, when two names gave the same texture, or when nothing would be left. rd(addr) / wr(addr, v) read and write a big-endian guest word; ok(addr) says an address may
// be read (a heap or data address, 4-byte aligned).
template <class Rd, class Wr, class Ok>
Result filter(uint32_t scene, const uint32_t* skip_tex, int nskip, Rd rd, Wr wr, Ok ok)
{
    Result r;
    if (!ok(scene)) { r.why = "no scene"; return r; }
    for (int i = 0; i < nskip; i++)   // 0 = that name is not in this pak (the Japanese list has no Dolby logo): it is ignored
        for (int j = 0; j < i; j++) if (skip_tex[i] && skip_tex[j] == skip_tex[i]) { r.why = "two names gave the same texture"; return r; }
    const uint32_t list = scene + kList;
    uint32_t cells[kMaxCells]; bool drop[kMaxCells];
    int n = 0;
    for (uint32_t c = rd(list); c; c = rd(c)) {
        if (n == kMaxCells || !ok(c)) { r.why = "the list is not the logo list"; return r; }
        const uint32_t obj = rd(c + kCellObj);
        if (!ok(obj) || obj + 4u != c) { r.why = "a cell is not inside its screen object"; return r; }
        const uint32_t tex = rd(obj + kObjTex);
        bool d = false;
        for (int i = 0; i < nskip; i++) if (skip_tex[i] && tex == skip_tex[i]) d = true;
        cells[n] = c; drop[n] = d; n++;
    }
    r.before = n;
    if (n == 0) { r.why = "the list is empty"; return r; }
    if ((int)rd(list + 8) != n || rd(list + 4) != cells[n - 1]) { r.why = "the list's count or last cell does not match its cells"; return r; }
    if (rd(scene + kShowing) != cells[0]) { r.why = "the scene is already past its first screen"; return r; }
    int kept = 0;
    for (int i = 0; i < n; i++) if (!drop[i]) kept++;
    if (kept == n) { r.kept = n; return r; }           // nothing to leave out (another list, or names not in this pak)
    if (kept == 0) { r.why = "nothing would be left"; r.kept = n; return r; }
    uint32_t first = 0, last = 0;
    for (int i = 0; i < n; i++) {
        if (drop[i]) { r.dropped_obj[r.dropped++] = cells[i] - 4u; continue; }
        if (last) wr(last, cells[i]); else first = cells[i];
        last = cells[i];
    }
    wr(last, 0);
    wr(list, first); wr(list + 4, last); wr(list + 8, (uint32_t)kept);
    wr(scene + kShowing, first);
    for (int i = 0; i < n; i++) if (drop[i]) wr(cells[i], 0);   // a taken-out cell points nowhere
    r.kept = kept; r.changed = true;
    return r;
}

}  // namespace jsl
