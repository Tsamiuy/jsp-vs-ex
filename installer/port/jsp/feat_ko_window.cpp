/* "KOs to win" as a window of its own on Free Battle's Stage Select: a copy of the Time Limit window, turned over,
 * under the Stage Select window, titled "KOs". Cross opens it, Left / Right choose 1 to 5 KOs, Cross confirms, Circle
 * cancels; the cursor reaches it Down / Up from Stage Select and Left / Right from Time Limit. Player 1's pad only.
 * On by default; KO_WINDOW=0 turns it off (the earlier small line with L1 / R1 instead, nothing here runs).
 *
 * Offline only: nothing here runs in a rollback run (jsp_session_on(): every entry point returns at once, the
 * screen keeps its five parts and its own cursor table, and the small line is what shows).
 * All addresses are the US disc's (BLUS31519, the build the port is lifted from). Texts are English only.
 *
 * ASSUMPTION list (measured in runs, not read from the game's code):
 *   - the Time Limit window's geometry in layout units (frame 590..1151 x 303..414, the end zones at x <= 650 and
 *     x >= 1119, piece lengths 16 / 32 / 512 per 1.0) and every place and size in "the look" below;
 *   - a layout's texture records ([layout+0x08], [layout+0x0C]; record +0x1C, +0x20, +0x34, +0x38, +0x44) and that
 *     the title is the only 310 x 40 picture of 12480 bytes in the Time Limit layout;
 *   - video memory from CFA00000 is free: the port hands the game C0000000 .. CF900000 (cellGcm's local size) and
 *     nothing else of the port commits pages between that and the stack area at D0000000;
 *   - the layout's x offset (+0x1C) is what slides a window in and out;
 *   - the cell table's five bytes per cell {left, right, up, down, item} and item 3 lighting none of the game's boxes;
 *   - the sound numbers (0 confirm, 2 back, 4 move, 8 not possible).
 * Every address found at run time (screen, manager, parts, panes, texture record) is checked by its class word or
 * its size fields again before each write.
 *
 * How the screen is built:
 *   - The screen (vtable 0x0087FCF8) owns a part manager (screen +0x3C, vtable 0x00884A78): a linked list of parts
 *     (head +0x20, tail +0x24, count +0x28; a node is part +0xC: next, the part), made by a factory (+0x1C, vtable
 *     0x0087FEC8, func_00274624(factory, kind)): kind 0 background, 1 BGM box, 2 team bar, 3 stage box, 4 Time Limit
 *     box (class 0x00880018, 0x4C bytes). The manager's calls go to every part in the list: build, draw, slide in /
 *     out, delete. Only the update goes by number: the screen (func_0026EF94) updates part 0 to factory count - 1 (5).
 *   - So a SECOND Time Limit box is made with the factory and appended to the list when the screen opens (before the
 *     parts are built). The game then builds, draws, slides and deletes it like its own, and the port calls its update
 *     (func_00279F0C) once a frame (first test run: without that it stayed in state 1). Its frame panes are
 *     turned half a turn and placed under the stage box, its texts are replaced, and it is told "selected", "opened",
 *     "left / right", "confirm", "cancel" with the commands the screen gives the Time Limit box (part vtable +0x1C,
 *     func_0027A934(part, {command, value, locked})): 1 not selected, 2 selected, 3 opened, 6 left, 7 right,
 *     4 confirm, 5 cancel.
 *   - The cursor: screen +0x54 points at a table of 5-byte cells {left, right, up, down, item} (Free Battle:
 *     0x0076528C: cell 0 stage box, 2 BGM, 3 Time Limit; item 0 stage, 1 BGM, 2 time), +0x58 is the cell. The screen
 *     gets our own table with a fifth cell (item 3: the game lights none of its boxes for it): down / up from the stage
 *     box, left / right from Time Limit. Cross on that cell never reaches the game: the port opens the box itself.
 *
 * Switches: KO_WINDOW=0 off (see above). KOW_LOG=1 log lines. Experiments builds only: KOW_DUMP (the new window's
 * panes once per visit; 2 = hex dumps and a memory search), KOW_SLIDE (the slide's numbers), KOW_C, KOW_T, KOW_S,
 * KOW_Z, KOW_WIN, KOW_ADJ, KOW_OFFSET, KOW_TITLE, KOW_SLIDE_IN, KOW_LABEL (the look, see "the look" below). */
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <map>
#ifdef _WIN32
#include <windows.h>
#endif
#include "ppu_recomp.h"
#include "jsp_region.h"
// US only for now (jsp_region.h): the window sits on hooks, guest addresses and lifted functions of the US 1.00 code, so an EU build
// compiles none of this file. Its callers reach it through weak symbols, which an EU build leaves null: the window is simply
// absent and the L1 / R1 line stays as it was.
#if JSP_US_CODE
#ifndef JSP_EXPERIMENTS
#define JSP_EXPERIMENTS 0
#endif

extern "C" __attribute__((weak)) int jsp_session_on(void);   /* jsp_game.cpp: 1 in a rollback run */
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern "C" {
int jsp_kow_free_battle(void);   /* jsp_game.cpp: the Stage Select that opens now is Free Battle's (KOs to win applies) */
int jsp_kow_fixed(void);         /* 1: the Impossible fights (Red 1, Blue 2, not to be changed) */
int jsp_kow_get(void);
void jsp_kow_set(int n);
}

namespace {
const uint32_t kScreenVt = 0x0087FCF8u, kMgrVt = 0x00884A78u, kFactoryVt = 0x0087FEC8u, kTimeVt = 0x00880018u, kBgmVt = 0x0087FE60u,
               kStageVt = 0x0087FF48u, kTeamVt = 0x0087FEE0u, kPaneVt = 0x00882EF0u, kFbTable = 0x0076528Cu;
bool envb(const char* k, bool d) { const char* e = std::getenv(k); return e && *e ? *e != '0' : d; }
bool enabled() { static const bool sw = envb("KO_WINDOW", true); return sw && !(jsp_session_on && jsp_session_on()); }   /* never in a rollback run */
/* the look's own switches and the label of the first version: Experiments builds only */
#if JSP_EXPERIMENTS
bool tsw(const char* k, bool d) { return envb(k, d); }
const char* tenv(const char* k) { return std::getenv(k); }
#else
bool tsw(const char*, bool d) { return d; }
const char* tenv(const char*) { return nullptr; }
#endif
bool logon() { static const bool v = envb("KOW_LOG", false); return v; }
bool okp(uint32_t a) { return a >= 0x10000u && a < 0x30000000u && !(a & 3u); }
float rdf(uint32_t a) { union { uint32_t w; float f; } u; u.w = vm_read32(a); return u.f; }
uint32_t fbits(float f) { union { uint32_t w; float f; } u; u.f = f; return u.w; }
void drain(ppu_context* c) { while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = 0; f(c); } }
uint32_t name_hash(const char* n) { uint32_t h = 1; for (; *n; n++) h = (h + (uint8_t)*n) * 0x89u; return h; }
/* A pane's name. Only the first layout made from a file has the name strings (+0x104); our window is a second one of the
 * Time Limit file and has none (seen in a test run), so a pane without one is named by its hash (+0x108). */
void read_name(uint32_t pane, char* out, int max)
{
    int q = 0; const uint32_t a = vm_read32(pane + 0x104);
    if (a >= 0x10000u && a < 0x30000000u) for (; q < max - 1; q++) { const char c = (char)vm_base[a + q]; if (!c) break; out[q] = (c >= 32 && c < 127) ? c : '?'; }
    out[q] = 0;
    if (q) return;
    static const char* known[] = { "_a_map_stage_002_000", "_a_map_line_001_000", "_a_map_line_001_001", "i_map_waku_005", "i_map_waku_005_000", "i_map_waku_004_000",
        "i_map_waku_004_001", "i_map_waku_004_002", "_a_map_light_000", "i_window_yazirushi_000", "i_window_yazirushi_001", "_f_c_cl00_000", "i_map_line_000_000",
        "i_map_line_000_001", "p_map_stage_light", "i_map_waku_000_000", "i_map_waku_000_001", "i_map_waku_001_000", "i_map_waku_001_001", "i_map_waku_000_002",
        "p_map_title_tx_002", "p_player_ico_tx_000", "p_rgb8_time_light", "p_window_yazirusi", "p_f_c_cl00", "p_locked", "p_time_shadow" };
    const uint32_t h = vm_read32(pane + 0x108);
    for (const char* k : known) if (name_hash(k) == h) { std::snprintf(out, (size_t)max, "%s", k); return; }
}

/* one pane of a layout we move: the six numbers of its file transform (+0x90 m00, +0x94 m01, +0x98 x, +0x9C m10, +0xA0 m11,
 * +0xA4 y) are tracked one by one: what the game last wrote (src) and what we wrote over it (out). A number that still
 * reads as our own was not touched by the game since, so its source stands; any other value is a new source. */
struct Pane {
    uint32_t pn = 0; char mode = 'K'; bool top = false, quad = false; char nm[40] = { 0 };   /* mode: see "the look"; 'S' = a top pane of another window, moved by KOW_WIN */
    float adj[5] = { 0, 0, 1, 1, 0 };   /* dx, dy, kx, ky, lean after the mode's rule */
    uint32_t src[6] = { 0 }, out[6] = { 0 }; bool have = false;
    int par = -1;   /* its parent's place in the list (-1: the root) */
};
/* The value row (its dark strip #2, the dotted lines, the lit plate) turns with the frame, which puts it in the upper half;
 * it is moved to the lower half (25 down, and 13.5 left along the slanted edge), label above, value
 * below. Arrows and text are put on it; "label" is the text pane of the label part. The row's lit lines reach to the
 * Time Limit window's straight edge and would stick out of ours on the left: a little shorter (0.965). */
/* The value text at 0.7 and the arrows at 0.8 of their size: our row is 0.6 as high as the Time Limit window's
 * (22 pixels between the dotted lines against 37), and at full size the text reached over the lower line. A text
 * pane scales about a point above the text's middle, an arrow about its pane's corner: the places make up for it. */
#define KOW_DEFAULT_ADJ "#2=U:-13.5:25,i_map_line_000_000=U:-13.5:25:0.98,i_map_line_000_001=U:-13.5:25:0.98,p_map_stage_light=P:-13.5:25," \
                        "p_window_yazirusi=M:-5.9:-12.1:0.8:0.8,i_window_yazirushi_000=A:40.5,p_f_c_cl00=M:-23:-9.6:0.7:0.7,label=M:-177.5:-40," \
                        "p_map_title_tx_002=:14.5:11:0.8:0.8," \
                        "_a_map_light_000=:5.8:0:1.009:1:-0.0302,_a_map_line_001_000=:0:0:0.965,_a_map_line_001_001=:0:0:0.965"
struct Lay { uint32_t lay = 0, root = 0; std::vector<Pane> p; int frames = 0; bool dumped = false, ready = false, ours = false, label = false;
             uint32_t osrc[2] = { 0, 0 }, oout[2] = { 0, 0 }; bool ohave = false; };   /* the layout's own offset (+0x1C x, +0x20 y): the game's value and ours */   /* names: by place in the layout's list */

struct State {
    uint32_t screen = 0, mgr = 0, part = 0, label = 0;   /* part: the KO window; label: a third Time Limit part of which only the text shows ("KOs to win") */
    unsigned long long seen_ms = 0;
    Lay mine, lbl, stage, bgm, time, team;
    int lit = -1;            /* what our box was last told: 0 not selected, 1 selected, -1 nothing yet */
    bool edit = false, on_cell = false, reselect = false;
    int saved = 3, prev = 3;  /* the count when the box was opened; the count before the last change (the text that slides out) */
    int ev_enter = 0, ev_left = 0, ev_right = 0, ev_ok = 0, ev_cancel = 0;
    uint16_t swallow = 0;
} g;
uint32_t g_mem = 0;   /* guest bytes of ours, made once: +0 the cell table (32), +0x20 a command block (16), +0x40 two texts (2 x 96), +0x100 the label */

uint32_t game_new(ppu_context* ctx, uint32_t size)
{
    ppu_context c = *ctx; c.lr = 0; c.gpr[3] = size;
    func_00717C2C(&c); drain(&c);
    return (uint32_t)c.gpr[3];
}
void part_cmd(ppu_context* ctx, uint32_t cmd)
{
    if (!g.part || !g_mem) return;
    const uint32_t blk = g_mem + 0x20u;
    vm_write32(blk, cmd); vm_write32(blk + 4, 0); vm_write32(blk + 8, 0);
    ppu_context c = *ctx; c.lr = 0; c.gpr[3] = g.part; c.gpr[4] = blk;
    func_0027A934(&c); drain(&c);
    if (logon()) { std::printf("[kow] command %u (part state %u)\n", cmd, vm_read32(g.part + 0x2C)); std::fflush(stdout); }
}
void sound(ppu_context* ctx, uint32_t id)   /* the screen's own: 0 confirm, 2 back, 4 move, 8 not possible */
{
    ppu_context c = *ctx; c.lr = 0;
    func_004874FC(&c); drain(&c);
    c.gpr[4] = 0; c.gpr[5] = id; c.gpr[6] = 0; c.lr = 0;
    func_004897A8(&c); drain(&c);
}
void write_table(bool locked)
{
    /* {left, right, up, down, item}: cell 0 stage box, 1 (the game's second stage cell, not reached), 2 BGM, 3 Time
     * Limit, 4 ours. While our box is open its cell leads nowhere. */
    static const int8_t open_t[5][5] = { { 2, 2, 4, 4, 0 }, { 3, 3, 1, 1, 0 }, { 0, 0, 3, 3, 1 }, { 4, 4, 2, 2, 2 }, { 3, 3, 0, 0, 3 } };
    for (int c = 0; c < 5; c++) for (int k = 0; k < 5; k++) {
        int8_t v = open_t[c][k];
        if (locked && c == 4 && k < 4) v = 4;
        vm_base[g_mem + (uint32_t)(c * 5 + k)] = (uint8_t)v; }
}

/* ---- the title -----------------------------------------------------------------------------------------------------
 * The windows' orange titles are pictures, one 310 x 40 DXT5 texture each (seen in a test run: "BGM" at C4727D00,
 * "Stage Select" at C4887E00, "Time Limit" at C493DE80), not font text. Every layout has its own list of texture
 * records ([layout+0x08] pointers, [layout+0x0C] how many; a record: +0x1C width, +0x20 height, +0x34 the bytes'
 * address, +0x38 their size, +0x44 the same as an offset into video memory; seen in a test run), so our window's
 * record of the Time Limit title can point to a picture of our own without the real Time Limit window changing.
 * The picture ("KOs" in the titles' look, drawn from plain shapes by a script of ours, no game art and no font in it) is put into video
 * memory above what the game was given (the game manages C0000000 .. CF900000; ours sits at CFA00000). */
static const unsigned char k_kow_title[12480] = {
#include "kow_title.inc"
};
namespace {
const uint32_t kTitleEa = 0xCFA00000u, kTitleOff = 0x0FA00000u;
bool title_bytes()
{
    static int st = 0;   /* 1 in place, -1 failed */
    if (st) return st > 0;
    MEMORY_BASIC_INFORMATION mi;   /* ASSUMPTION: free (see the header). Someone else's pages there: no title, nothing written */
    if (VirtualQuery(vm_base + kTitleEa, &mi, sizeof mi) && mi.State == MEM_COMMIT) { st = -1; std::printf("[kow] the title picture's place is in use: no title\n"); std::fflush(stdout); return false; }
    if (!VirtualAlloc(vm_base + kTitleEa, 0x10000, MEM_COMMIT, PAGE_READWRITE)) { st = -1; std::printf("[kow] no memory for the title picture\n"); std::fflush(stdout); return false; }
    std::memcpy(vm_base + kTitleEa, k_kow_title, sizeof k_kow_title);
    st = 1; return true;
}
/* our layout's record of the 310 x 40 title: points to our picture (checked every frame, cheap) */
void title_point(uint32_t lay)
{
    static const bool on = tsw("KOW_TITLE", true);
    if (!on || !okp(lay)) return;
    const uint32_t tab = vm_read32(lay + 0x08), n = vm_read32(lay + 0x0C);
    if (!okp(tab) || n == 0 || n > 64) return;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t r = vm_read32(tab + 4u * i); if (!okp(r)) continue;
        if (vm_read32(r + 0x1C) != 310u || vm_read32(r + 0x20) != 40u || vm_read32(r + 0x38) != 12480u) continue;
        const uint32_t ea = vm_read32(r + 0x34);
        if (ea == kTitleEa) return;
        if ((ea >> 28) != 0xCu || vm_read32(r + 0x44) != ea - 0xC0000000u || !title_bytes()) return;
        vm_write32(r + 0x34, kTitleEa); vm_write32(r + 0x44, kTitleOff);
        std::printf("[kow] title: texture record %08X of layout %08X now shows our picture (was %08X)\n", r, lay, ea); std::fflush(stdout);
        return; }
}
bool title_ours(uint32_t lay)
{
    const uint32_t tab = vm_read32(lay + 0x08), n = vm_read32(lay + 0x0C);
    if (!okp(tab) || n == 0 || n > 64) return false;
    for (uint32_t i = 0; i < n; i++) { const uint32_t r = vm_read32(tab + 4u * i); if (okp(r) && vm_read32(r + 0x34) == kTitleEa) return true; }
    return false;
}
}

/* ---- the look ---------------------------------------------------------------------------------------------------- */
/* Our window is the Time Limit window's layout, turned half a turn and made smaller. Two ways of turning:
 *
 * The FRAME (edges, corners, body, yellow frame, shadow) is resized like a window, not like a picture: its two ends
 * keep their shape and only the middle is stretched. The Time Limit frame runs from x 590 to 1151; its slanted end is
 * made of pieces at x <= 650, its straight end of pieces at x >= 1119, and between them lie the stretched edges and
 * the body. A place x goes to F(x): both end zones are scaled by E (the same as the height's scale, so the slanted
 * edge keeps the angle of the game's boxes (at the width's scale the edge leaned more than
 * the Stage Select box's above it)), the middle takes what is left between our window's two ends XL and XR.
 *   T  frame piece: place = (F(x), turned y); a piece's own axis is scaled by E, a stretched piece (own scale over 2;
 *      32 units long per 1.0 for named edge pieces, 16 for the unnamed body quads) so that its far end lands on F(far end)
 *   Z  pane that only holds frame pieces (the yellow frame): place as T, matrix kept; its children are z
 *   z  child of a Z pane: as T, with its place measured from its parent's
 *   W  the shadow's stretched piece: its length so that the shadow ends at our window's end
 *
 * What lies inside (value row, its lit plate) is turned about the window's middle C, scaled by S and put at T:
 *   U  turned: matrix = -S x matrix, place = T + S x (C - place)
 *   P  pane that only holds others: place as U, matrix kept; its children are C
 *   C  child of a P pane: matrix = -S x matrix, place = -S x place
 * and what is read (arrows, text) is only moved:
 *   M  moved: place + (T - C)          K  kept (a child follows its parent)          H  hidden
 *   I  the title pane: as M once its texture record shows our picture ("the title" above), hidden until then
 *   A  kept, then the pane's own numbers
 * then + dx, dy, the pane's own x / y axis times kx, ky, and a lean (its y axis gets that much x per unit of height)
 * (KOW_ADJ="name=MODE:dx:dy:kx:ky:lean,...", by name).
 *
 * The yellow frame's glow (_a_map_light_000) is ONE picture of the whole window's outline, so it cannot be resized like
 * a window: scaled to our width its slanted end leans more than our frame's (0.42 against 0.32 per pixel of height)
 * and showed as a second yellow line inside the bottom right corner (seen in a test run). It gets half of the missing
 * lean and is centred on the frame: about 1.7 pixels off at the four corners instead of 7 at one. */
struct Rule { char mode = 0; float dx = 0, dy = 0, kx = 1, ky = 1, sh = 0; };
struct Look {
    float cx = 870.5f, cy = 358.5f;   /* KOW_C="x,y": the Time Limit window's middle (frame 590..1151 x 303..414, seen in a test run) */
    float tx = 370.0f, ty = 415.3f;   /* KOW_T="x,y": our window's middle (138..602 x 382..449: under the stage box, as wide as it) */
    float sx = 0.827f, sy = 0.60f;    /* KOW_S="x,y": our frame's size against the Time Limit window's */
    float xl = 138.0f, xr = 591.5f, se = 0.0f;   /* KOW_Z="xl,xr,e": our frame's left end, where the slanted end's outermost point (590) goes, the end zones' scale (0 = S's y) */
    float win[4][2] = { { 0, -25 }, { 0, 12 }, { 0, 31 }, { 0, 22 } };   /* KOW_WIN="sx,sy,bx,by,tx,ty,vx,vy": the stage, BGM, Time Limit windows and the team bar moved by x, y */
    std::map<std::string, Rule> adj;  /* KOW_ADJ="name=M:dx:dy:kx:ky,name=H,..." (an empty mode keeps the default one) */
};
const Look& kow_look()
{
    static const Look L = [] {
        Look l;
        if (const char* e = tenv("KOW_C")) std::sscanf(e, "%f,%f", &l.cx, &l.cy);
        if (const char* e = tenv("KOW_T")) std::sscanf(e, "%f,%f", &l.tx, &l.ty);
        if (const char* e = tenv("KOW_S")) std::sscanf(e, "%f,%f", &l.sx, &l.sy);
        if (const char* e = tenv("KOW_Z")) std::sscanf(e, "%f,%f,%f", &l.xl, &l.xr, &l.se);
        if (l.se <= 0.0f) l.se = l.sy;
        if (const char* e = tenv("KOW_WIN")) std::sscanf(e, "%f,%f,%f,%f,%f,%f,%f,%f", &l.win[0][0], &l.win[0][1], &l.win[1][0], &l.win[1][1], &l.win[2][0], &l.win[2][1], &l.win[3][0], &l.win[3][1]);
        std::string s = KOW_DEFAULT_ADJ;
        if (const char* e = tenv("KOW_ADJ")) { s += ","; s += e; }
        size_t at = 0;
        while (at < s.size()) {
            size_t end = s.find(',', at); if (end == std::string::npos) end = s.size();
            std::string item = s.substr(at, end - at); at = end + 1;
            const size_t eq = item.find('='); if (eq == std::string::npos || eq == 0) continue;
            Rule r; auto it = l.adj.find(item.substr(0, eq)); if (it != l.adj.end()) r = it->second;
            std::vector<std::string> f; size_t q = eq + 1;
            while (q <= item.size()) { size_t e2 = item.find(':', q); if (e2 == std::string::npos) e2 = item.size(); f.push_back(item.substr(q, e2 - q)); q = e2 + 1; }
            if (!f.empty() && !f[0].empty()) r.mode = f[0][0];
            float* v[5] = { &r.dx, &r.dy, &r.kx, &r.ky, &r.sh };
            for (size_t k = 1; k < f.size() && k <= 5; k++) if (!f[k].empty()) *v[k - 1] = (float)std::atof(f[k].c_str());
            l.adj[item.substr(0, eq)] = r; }
        return l; }();
    return L;
}
bool has(const char* nm, const char* part) { return std::strstr(nm, part) != nullptr; }
/* the frame's x: see "the look" */
const float kZa = 590.0f, kZb = 650.0f, kZc = 1119.0f, kZd = 1151.0f;
float zone_f(const Look& lk, float x)
{
    const float fb = lk.xr - (kZb - kZa) * lk.se, fc = lk.xl + (kZd - kZc) * lk.se;
    if (x <= kZb) return lk.xr - (x - kZa) * lk.se;
    if (x >= kZc) return lk.xl + (kZd - x) * lk.se;
    return fb + (x - kZb) * (fc - fb) / (kZc - kZb);
}
/* a piece's own axis (its x part v) at place x: what it becomes; unit = how long the piece is per 1.0 */
float zone_axis(const Look& lk, float x, float v, float unit)
{
    if (v > 2.0f || v < -2.0f) return (zone_f(lk, x + v * unit) - zone_f(lk, x)) / unit;
    if (x <= kZb || x >= kZc) return -lk.se * v;
    const float fb = lk.xr - (kZb - kZa) * lk.se, fc = lk.xl + (kZd - kZc) * lk.se;
    return -v * (fb - fc) / (kZc - kZb);
}
bool by_offset() { static const bool v = tsw("KOW_OFFSET", true); return v; }   /* KOW_OFFSET=0: the other windows' top panes are moved one by one instead */
/* What a layout draws is a tree (as on Character Select): the root pane [layout+0x10], and under each pane its child
 * table (+0xE8, class 0x00882E60: +0x08 records of 12 bytes {child, child, u16}, +0x0C count in the high half). The named
 * panes (class 0x00882EF0) are also in the layout's list; the pictures themselves are unnamed quads (class 0x00882EC0)
 * under them, and a window's dark body is a handful of such quads directly under the root (seen in a test run). Those
 * get the names #0, #1, ... in the order they are drawn. */
void tree_walk(Lay& L, uint32_t pn, int depth, char parent_mode, int& quads, int par = -1)
{
    const uint32_t tb = vm_read32(pn + 0xE8);
    if (!okp(tb) || vm_read32(tb) != 0x00882E60u || depth > 6) return;
    const uint32_t arr = vm_read32(tb + 0x08), n = vm_read32(tb + 0x0C) >> 16;
    if (!okp(arr) || n == 0 || n > 128) return;
    const Look& lk = kow_look();
    for (uint32_t r = 0; r < n; r++) for (uint32_t w = 0; w < 2; w++) {
        const uint32_t c = vm_read32(arr + r * 12 + w * 4); if (!okp(c)) continue;
        const uint32_t vt = vm_read32(c);
        Pane p; p.pn = c; p.top = depth == 0; p.quad = vt != kPaneVt; p.par = par;
        if (!p.quad) read_name(c, p.nm, 40);
        else if (depth == 0) std::snprintf(p.nm, sizeof p.nm, "#%d", quads++);
        const char* rule = p.nm;
        if (L.label) {   /* the label: only the text pane, everything else of the window hidden */
            const bool text = depth == 0 && !std::strcmp(p.nm, "p_f_c_cl00");
            p.mode = text ? 'M' : depth == 0 ? 'H' : 'K'; rule = text ? "label" : "";
        } else if (depth == 0) {
            if (p.quad) p.mode = 'T';
            else p.mode = (has(p.nm, "waku") || has(p.nm, "shadow")) ? 'T' : (has(p.nm, "rgb8") && has(p.nm, "light")) ? 'Z' : has(p.nm, "title") ? 'I' : !p.nm[0] ? 'K' : 'M';
        } else if (parent_mode == 'T' && par >= 0 && has(L.p[(size_t)par].nm, "shadow") && rdf(c + 0x90) > 2.0f) p.mode = 'W';
        else p.mode = parent_mode == 'P' ? 'C' : parent_mode == 'Z' ? 'z' : 'K';   /* under a turned pane a child is turned with it (seen in a test run: moving such a child as well tore the shadow) */
        if (rule[0]) { auto it = lk.adj.find(rule);
            if (it != lk.adj.end()) { if (it->second.mode) p.mode = it->second.mode; p.adj[0] = it->second.dx; p.adj[1] = it->second.dy; p.adj[2] = it->second.kx; p.adj[3] = it->second.ky; p.adj[4] = it->second.sh; } }
        L.p.push_back(p);
        tree_walk(L, c, depth + 1, p.mode, quads, (int)L.p.size() - 1);
    }
}
void lay_build(Lay& L, uint32_t lay, bool ours)
{
    L.lay = lay; L.p.clear(); L.ours = ours; L.root = vm_read32(lay + 0x10);
    if (!okp(L.root)) { L.root = 0; return; }
    /* set up = the root has children whose parent it is (the panes get their names and parents some frames after the part is made) */
    const uint32_t tb = vm_read32(L.root + 0xE8);
    if (!okp(tb) || vm_read32(tb) != 0x00882E60u) return;
    const uint32_t arr = vm_read32(tb + 0x08), n = vm_read32(tb + 0x0C) >> 16;
    if (!okp(arr) || n == 0 || n > 128) return;
    bool hung = false;
    for (uint32_t r = 0; r < n && !hung; r++) for (uint32_t w = 0; w < 2; w++) { const uint32_t c = vm_read32(arr + r * 12 + w * 4);
        if (okp(c) && (!ours || (vm_read32(c) == kPaneVt && vm_read32(c + 0x04) == L.root && okp(vm_read32(c + 0x104))))) hung = true; }
    if (!hung) return;
    if (ours) { int quads = 0; tree_walk(L, L.root, 0, 'K', quads); }
    L.ready = true;
}
/* Another window is moved as a whole with its layout's own offset (+0x1C x, +0x20 y: what the game slides the windows in
 * and out with; the window's body is not among the listed panes, seen in a test run). Before and after the layout's
 * calculation, so the game's own writes while it slides are followed in the same frame. */
void lay_offset(Lay& L, int which)
{
    if (L.ours || !by_offset() || which > 3) return;
    const Look& lk = kow_look();
    for (int k = 0; k < 2; k++) {
        const uint32_t a = L.lay + (k ? 0x20u : 0x1Cu), v = vm_read32(a);
        if (!L.ohave || v != L.oout[k]) L.osrc[k] = v;
        union { uint32_t w; float f; } u; u.w = L.osrc[k]; u.f += lk.win[which][k]; if (u.f == 0.0f) u.f = 0.0f;
        L.oout[k] = u.w; if (v != u.w) vm_write32(a, u.w); }
    L.ohave = true;
}
/* Our window slides in and out with the others. The
 * game slides a window with its layout's x offset (+0x1C: 732 to 0 in nine frames when the screen opens, back when it
 * closes; seen in a test run), written from outside the part, so a part of ours gets none: ours takes
 * the Time Limit window's, in the same frame. */
void slide_follow(uint32_t lay)
{
    static const bool on = tsw("KOW_SLIDE_IN", true);
    if (!on || !okp(lay) || !okp(g.time.lay)) return;
    const uint32_t v = vm_read32(g.time.lay + 0x1Cu);
    const uint32_t src = (g.time.ohave && v == g.time.oout[0]) ? g.time.osrc[0] : v;   /* the game's own value, without our shift of that window */
    if (vm_read32(lay + 0x1Cu) != src) vm_write32(lay + 0x1Cu, src);
}
#if JSP_EXPERIMENTS
float src_of(const Lay& L, uint32_t pn, int k)   /* the game's own value of a pane's number k (m00, m01, x, m10, m11, y) */
{
    static const uint32_t off[6] = { 0x90u, 0x94u, 0x98u, 0x9Cu, 0xA0u, 0xA4u };
    for (const Pane& q : L.p) if (q.pn == pn && q.have) { union { uint32_t w; float f; } u; u.w = q.src[k]; return u.f; }
    return rdf(pn + off[k]);
}
void tree_dump(uint32_t pn, int depth, const Lay& L)
{
    if (!okp(pn) || depth > 6) return;
    char nm[40]; read_name(pn, nm, 40); char mode = '-';
    for (const Pane& q : L.p) if (q.pn == pn) { mode = q.mode; if (!nm[0]) std::snprintf(nm, sizeof nm, "%s", q.nm); }
    std::printf("[kowtree] %*s%08X vt %08X %-24s %c src %.2f %.2f %.1f %.2f %.2f %.1f | vis %u rt %.1f %.1f rs %.2f %.2f file %.2f %.2f %.1f %.2f %.2f %.1f a %.2f\n", depth * 2, "", pn, vm_read32(pn), nm, mode, src_of(L, pn, 0), src_of(L, pn, 1), src_of(L, pn, 2), src_of(L, pn, 3), src_of(L, pn, 4), src_of(L, pn, 5), vm_read32(pn + 0x100) & 1u,
                rdf(pn + 0x18), rdf(pn + 0x1C), rdf(pn + 0x20), rdf(pn + 0x24), rdf(pn + 0x90), rdf(pn + 0x94), rdf(pn + 0x98), rdf(pn + 0x9C), rdf(pn + 0xA0), rdf(pn + 0xA4), rdf(pn + 0xC0));
    const uint32_t tb = vm_read32(pn + 0xE8);
    if (!okp(tb) || vm_read32(tb) != 0x00882E60u) return;
    const uint32_t arr = vm_read32(tb + 0x08), n = vm_read32(tb + 0x0C) >> 16;
    if (!okp(arr) || n == 0 || n > 128) return;
    for (uint32_t r = 0; r < n; r++) { tree_dump(vm_read32(arr + r * 12), depth + 1, L); tree_dump(vm_read32(arr + r * 12 + 4), depth + 1, L); }
}
#endif
void lay_frame(Lay& L, int which)   /* which: 0 stage, 1 BGM, 2 Time Limit, 3 team bar, 4 ours, 5 our label */
{
    const Look& lk = kow_look();
    /* a pane's six numbers: +0x90, +0x94 where its own x axis points on screen (x part, y part), +0x98 its place x;
     * +0x9C, +0xA0 its own y axis (x part, y part), +0xA4 its place y (seen in a test run: a frame edge is a piece
     * with x axis (0, 1) and y axis (-14.72, 0), stretched along the screen's x) */
    static const uint32_t off[6] = { 0x90u, 0x94u, 0x98u, 0x9Cu, 0xA0u, 0xA4u };
    /* a layout's panes get their names and parents some frames after the part is made (seen in a test run: our window's
     * were read too early and every pane counted as a top pane): nothing is written before the layout is set up */
    if (which >= 4) slide_follow(L.lay);
    if (!L.ready) { lay_build(L, L.lay, L.ours); if (!L.ready) return;
                    if (logon()) { std::printf("[kow] layout %08X is set up: root %08X, %u panes of ours\n", L.lay, L.root, (unsigned)L.p.size()); std::fflush(stdout); } }
    L.frames++;
    lay_offset(L, which);
    if (which == 4) title_point(L.lay);
    for (Pane& p : L.p) {
        if (vm_read32(p.pn) != (p.quad ? 0x00882EC0u : kPaneVt)) continue;
        char mode = p.mode;
        if (mode == 'I') mode = (which == 4 && title_ours(L.lay)) ? 'M' : 'H';   /* the title: only with our picture, never the Time Limit one */
        if (mode == 'H' && !p.quad) { if (vm_read32(p.pn + 0x100) & 1u) vm_write32(p.pn + 0x100, vm_read32(p.pn + 0x100) & ~1u); continue; }
        if (p.mode == 'I' && !(vm_read32(p.pn + 0x100) & 1u)) vm_write32(p.pn + 0x100, vm_read32(p.pn + 0x100) | 1u);
        if (p.mode == 'K') continue;
        if (which == 4 && !p.quad && jsp_kow_fixed() && !std::strcmp(p.nm, "p_window_yazirusi") && (vm_read32(p.pn + 0x100) & 1u))
            vm_write32(p.pn + 0x100, vm_read32(p.pn + 0x100) & ~1u);   /* an Impossible fight: the counts are fixed, no arrows */
        float s[6];
        for (int k = 0; k < 6; k++) { const uint32_t v = vm_read32(p.pn + off[k]); if (!p.have || v != p.out[k]) p.src[k] = v; union { uint32_t w; float f; } u; u.w = p.src[k]; s[k] = u.f; }
        float o[6] = { s[0], s[1], s[2], s[3], s[4], s[5] };
        if (p.mode == 'S') { o[2] = s[2] + lk.win[which][0]; o[5] = s[5] + lk.win[which][1]; }
        else if (mode == 'M') { o[2] = s[2] + (lk.tx - lk.cx); o[5] = s[5] + (lk.ty - lk.cy); }
        else if (p.mode == 'P') { o[2] = lk.tx + lk.sx * (lk.cx - s[2]); o[5] = lk.ty + lk.sy * (lk.cy - s[5]); }
        else if (p.mode == 'U' || p.mode == 'C') {
            o[0] = -lk.sx * s[0]; o[3] = -lk.sx * s[3]; o[1] = -lk.sy * s[1]; o[4] = -lk.sy * s[4];
            if (p.mode == 'U') { o[2] = lk.tx + lk.sx * (lk.cx - s[2]); o[5] = lk.ty + lk.sy * (lk.cy - s[5]); }
            else { o[2] = -lk.sx * s[2]; o[5] = -lk.sy * s[5]; } }
        else if (p.mode == 'Z') { o[2] = zone_f(lk, s[2]); o[5] = lk.ty + lk.sy * (lk.cy - s[5]); }
        else if (p.mode == 'T' || p.mode == 'z') {
            float px = 0.0f;   /* a z piece's place is measured from its parent's */
            if (p.mode == 'z' && p.par >= 0) { union { uint32_t w; float f; } u; u.w = L.p[(size_t)p.par].src[2]; px = u.f; }
            const float x = px + s[2];
            const float unit = has(p.nm, "_a_map_light") ? 512.0f : p.quad ? 16.0f : 32.0f;   /* the glow is one picture as wide as the window */
            if (has(p.nm, "_a_map_light")) { o[0] = (zone_f(lk, x + s[0] * unit) - zone_f(lk, x)) / unit; o[3] = -lk.se * s[3]; }
            else { o[0] = zone_axis(lk, x, s[0], unit); o[3] = zone_axis(lk, x, s[3], unit); }
            o[1] = -lk.sy * s[1]; o[4] = -lk.sy * s[4];
            if (p.mode == 'T') { o[2] = zone_f(lk, x); o[5] = lk.ty + lk.sy * (lk.cy - s[5]); }
            else { o[2] = zone_f(lk, x) - zone_f(lk, px); o[5] = -lk.sy * s[5]; } }
        else if (p.mode == 'W') { o[0] = ((lk.xr - lk.xl) / lk.se - s[2]) / 50.0f; }   /* the shadow: a 50 wide end piece, then this one (50 per 1.0) to the window's end */
        else if (p.mode == 'H') { o[0] = o[1] = o[3] = o[4] = 0.0f; }   /* a quad has no visible bit of its own: no size */
        /* 'A': only the pane's own dx, dy, kx, ky below */
        if (which >= 4) { o[2] += p.adj[0]; o[5] += p.adj[1]; o[0] *= p.adj[2]; o[1] *= p.adj[2]; o[3] *= p.adj[3]; o[4] *= p.adj[3]; o[3] += p.adj[4] * s[4]; }
        for (int k = 0; k < 6; k++) {
            if (o[k] == 0.0f) o[k] = 0.0f;   /* no minus zero */
            p.out[k] = fbits(o[k]);
            if (vm_read32(p.pn + off[k]) != p.out[k]) vm_write32(p.pn + off[k], p.out[k]); }
        p.have = true;
    }
#if JSP_EXPERIMENTS
    static const bool slide = envb("KOW_SLIDE", false);   /* KOW_SLIDE=1 (test): what the game moves while a window slides: the layout's offset, the root, one top pane */
    if (slide && (which == 2 || which == 4 || which == 0) && L.frames < 400) {
        uint32_t pn = 0; const uint32_t tb = vm_read32(L.root + 0xE8);
        if (okp(tb)) { const uint32_t arr = vm_read32(tb + 0x08), n = vm_read32(tb + 0x0C) >> 16;
            for (uint32_t r = 0; okp(arr) && r < n && r < 128 && !pn; r++) { const uint32_t c = vm_read32(arr + r * 12); if (okp(c) && vm_read32(c) == kPaneVt) pn = c; } }
        std::printf("[kowslide] %d f %d off %.1f %.1f | root %.2f %.2f %.1f %.2f %.2f %.1f a %.2f vis %u | pane %.1f %.1f a %.2f | lay", which, L.frames, rdf(L.lay + 0x1C), rdf(L.lay + 0x20),
                    rdf(L.root + 0x90), rdf(L.root + 0x94), rdf(L.root + 0x98), rdf(L.root + 0x9C), rdf(L.root + 0xA0), rdf(L.root + 0xA4), rdf(L.root + 0xC0), vm_read32(L.root + 0x100) & 1u,
                    pn ? src_of(L, pn, 2) : 0.0f, pn ? src_of(L, pn, 5) : 0.0f, pn ? rdf(pn + 0xC0) : 0.0f);
        for (uint32_t o = 0x1C; o < 0x34; o += 4) std::printf(" %08X", vm_read32(L.lay + o));
        std::printf("\n");
    }
    static const bool dump = envb("KOW_DUMP", false);
    static const int dump2 = [] { const char* e = std::getenv("KOW_DUMP"); return e ? std::atoi(e) : 0; }();
    if (dump2 >= 2 && which == 4 && !L.dumped && L.frames == 90) {   /* KOW_DUMP=2: where a quad's picture comes from (the title's) */
        auto hex = [](const char* what, uint32_t a, uint32_t n) {
            for (uint32_t o = 0; o < n; o += 0x20) { std::printf("[kowhex] %s %08X +%03X:", what, a, o); for (uint32_t k = 0; k < 0x20; k += 4) std::printf(" %08X", vm_read32(a + o + k)); std::printf("\n"); } };
        for (const Pane& q : L.p) if (!std::strcmp(q.nm, "p_map_title_tx_002") || !std::strcmp(q.nm, "p_locked") || !std::strcmp(q.nm, "p_player_ico_tx_000") || (q.par >= 0 && (!std::strcmp(L.p[(size_t)q.par].nm, "p_map_title_tx_002") || !std::strcmp(L.p[(size_t)q.par].nm, "p_locked") || !std::strcmp(L.p[(size_t)q.par].nm, "p_player_ico_tx_000")))) {
            char w[64]; std::snprintf(w, sizeof w, "%s%s", q.par >= 0 && q.quad ? "quad of " : "", q.quad && q.par >= 0 ? L.p[(size_t)q.par].nm : q.nm); hex(w, q.pn, 0x140); }
        hex("layout", L.lay, 0x80);
        static const uint32_t want[] = { 0x04727D00u, 0x04887E00u, 0x0493DE80u, 0x03790D00u, 0xC4727D00u, 0xC4887E00u, 0xC493DE80u, 0xC3790D00u };
        uint32_t sw[8]; for (int k = 0; k < 8; k++) sw[k] = _byteswap_ulong(want[k]);
        int lines = 0;
        for (uint64_t a = 0x00880000ull; a < 0x40000000ull && lines < 200; ) {
            MEMORY_BASIC_INFORMATION mi; if (!VirtualQuery(vm_base + a, &mi, sizeof mi)) break;
            const uint64_t end = (uint64_t)((uint8_t*)mi.BaseAddress - vm_base) + mi.RegionSize;
            if (mi.State == MEM_COMMIT && (mi.Protect & (PAGE_READWRITE | PAGE_READONLY)) && !(mi.Protect & PAGE_GUARD)) {
                for (uint64_t x = (a + 3) & ~3ull; x + 4 <= end && x < 0x40000000ull && lines < 200; x += 4) {
                    uint32_t v; std::memcpy(&v, vm_base + x, 4);
                    for (int k = 0; k < 8; k++) if (v == sw[k]) { lines++;
                        std::printf("[kowfind] %08X at %08X:", want[k], (uint32_t)x); for (int o = -0x20; o < 0x40; o += 4) std::printf("%s%08X", o == 0 ? " [" : " ", vm_read32((uint32_t)x + o)); std::printf("\n"); break; } } }
            a = end; }
        std::fflush(stdout);
    }
    if (dump && !L.dumped && L.frames == 90) {
        L.dumped = true;
        static const char* wn[6] = { "stage", "bgm", "time", "team", "ours", "label" };
        std::printf("[kowtree] layout %08X (%s) root %08X offset %.1f %.1f, %u panes of ours\n", L.lay, wn[which], vm_read32(L.lay + 0x10), rdf(L.lay + 0x1C), rdf(L.lay + 0x20), (unsigned)L.p.size());
        tree_dump(vm_read32(L.lay + 0x10), 0, L);
        std::fflush(stdout);
    }
#endif
}

/* ---- texts ------------------------------------------------------------------------------------------------------- */
void put_text(uint32_t at, uint16_t first, const char* t)
{
    uint32_t w = at; auto put = [&](uint16_t c) { vm_base[w] = (uint8_t)c; vm_base[w + 1] = (uint8_t)(c >> 8); w += 2; };   /* low byte first */
    if (first) put(first);
    for (; *t && w < at + 90u; t++) put((uint8_t)*t);
    put(0);
}
void count_text(int n, char* out, size_t max)
{
    if (jsp_kow_fixed()) std::snprintf(out, max, "Red 1 / Blue 2");
    else std::snprintf(out, max, n == 1 ? "%d KO" : "%d KOs", n);
}
}  // namespace

extern "C" void kow_noop_leave(ppu_context*) {}   /* the leave half of this file's hooks: nothing to do */
extern "C" int jsp_kow_on(void) { return enabled() && g.part != 0 && GetTickCount64() - g.seen_ms < 300; }
extern "C" uint32_t jsp_kow_part(void) { return enabled() ? g.part : 0u; }

/* func_0026FEE8 (screen vtable +0x90): the screen opens: its parts are built here. Ours joins the list first. */
extern "C" void kow_open_enter(ppu_context* ctx)
{
    g.part = 0; g.label = 0; g.screen = 0; g.mgr = 0; g.lit = -1; g.edit = false; g.on_cell = false; g.reselect = false;
    g.mine = Lay(); g.lbl = Lay(); g.stage = Lay(); g.bgm = Lay(); g.time = Lay(); g.team = Lay();
    if (!enabled() || !vm_base) return;
    const uint32_t screen = (uint32_t)ctx->gpr[3];
    if (!okp(screen) || vm_read32(screen) != kScreenVt || !jsp_kow_free_battle()) return;
    const uint32_t mgr = vm_read32(screen + 0x3C);
    if (!okp(mgr) || vm_read32(mgr) != kMgrVt) return;
    const uint32_t fac = vm_read32(mgr + 0x1C);
    if (!okp(fac) || vm_read32(fac) != kFactoryVt) return;
    uint32_t parts[8]; int n = 0;
    for (uint32_t node = vm_read32(mgr + 0x20); okp(node) && n < 8; node = vm_read32(node)) parts[n++] = vm_read32(node + 4);
    if (n >= 6 && n <= 7 && okp(parts[5]) && vm_read32(parts[5]) == kTimeVt && (n == 6 || (okp(parts[6]) && vm_read32(parts[6]) == kTimeVt))) {   /* the screen opens again with our parts still in its list */
        g.part = parts[5]; g.label = n == 7 ? parts[6] : 0u; g.screen = screen; g.mgr = mgr;
        std::printf("[kow] screen %08X opens again, our parts %08X %08X are in its list\n", screen, g.part, g.label); std::fflush(stdout);
        return; }
    if (n != 5 || vm_read32(mgr + 0x28) != 5u || !okp(parts[4]) || vm_read32(parts[4]) != kTimeVt || vm_read32(parts[4] + 0x10) != parts[4]) {
        std::printf("[kow] the part list is not as expected (%d parts, count %u): no KO window\n", n, vm_read32(mgr + 0x28)); std::fflush(stdout);
        return; }
    if (!g_mem) { g_mem = game_new(ctx, 0x180u); if (!okp(g_mem)) { g_mem = 0; return; } std::memset(vm_base + g_mem, 0, 0x180u); put_text(g_mem + 0x100u, 0, "KOs to win"); }
    uint32_t made[2] = { 0, 0 };
    static const int n_parts = tsw("KOW_LABEL", false) ? 2 : 1;   /* KOW_LABEL=1: the "KOs to win" text label of the first version (a third Time Limit part of which only the text shows) */
    for (int k = 0; k < n_parts; k++) {
        ppu_context c = *ctx; c.lr = 0; c.gpr[3] = fac; c.gpr[4] = 4;
        func_00274624(&c); drain(&c);
        const uint32_t part = (uint32_t)c.gpr[3];
        if (!okp(part) || vm_read32(part) != kTimeVt || vm_read32(part + 0x10) != part) {
            std::printf("[kow] the factory gave %08X (vtable %08X, +0x10 %08X): not used\n", part, okp(part) ? vm_read32(part) : 0u, okp(part) ? vm_read32(part + 0x10) : 0u); std::fflush(stdout);
            break; }
        const uint32_t node = part + 0xCu, tail = vm_read32(mgr + 0x24);
        vm_write32(node, 0); vm_write32(tail, node); vm_write32(mgr + 0x24, node); vm_write32(mgr + 0x28, vm_read32(mgr + 0x28) + 1u);
        made[k] = part; }
    if (!made[0]) return;
    g.part = made[0]; g.label = made[1]; g.screen = screen; g.mgr = mgr; g.prev = g.saved = jsp_kow_get();
    write_table(false);
    std::printf("[kow] screen %08X: KO window part %08X and label part %08X added to the list (manager %08X)\n", screen, g.part, g.label, mgr); std::fflush(stdout);
}

static void kow_texts();
/* func_002701D4 (screen vtable +0x14), every frame the screen is up. */
extern "C" void kow_screen_enter(ppu_context* ctx)
{
    if (!enabled()) return;
    const uint32_t screen = (uint32_t)ctx->gpr[3];
    if (!g.part || screen != g.screen || !vm_base) return;
    if (vm_read32(g.part) != kTimeVt || vm_read32(screen) != kScreenVt) { g.part = 0; g.label = 0; return; }
    if (g.label && vm_read32(g.label) != kTimeVt) g.label = 0;
    g.seen_ms = GetTickCount64();
    /* the layouts of the four windows */
    for (uint32_t node = vm_read32(g.mgr + 0x20); okp(node); node = vm_read32(node)) {
        const uint32_t part = vm_read32(node + 4); if (!okp(part)) break;
        const uint32_t vt = vm_read32(part), lobj = vm_read32(part + 0x28), lay = okp(lobj) ? vm_read32(lobj + 4) : 0u;
        if (!okp(lay)) continue;
        Lay* L = part == g.part ? &g.mine : part == g.label ? &g.lbl : vt == kTimeVt ? &g.time : vt == kBgmVt ? &g.bgm : vt == kStageVt ? &g.stage : vt == kTeamVt ? &g.team : nullptr;
        if (L && L->lay != lay) { *L = Lay(); L->lay = lay; L->ours = part == g.part || part == g.label; L->label = part == g.label; if (logon()) { std::printf("[kow] part %08X (vtable %08X): layout %08X\n", part, vt, lay); std::fflush(stdout); } }
    }
    /* the screen updates its parts one by one, as many as the factory has kinds (5): ours is updated here */
    { ppu_context c = *ctx; c.lr = 0; c.gpr[3] = g.part; func_00279F0C(&c); drain(&c); }
    if (g.label) { ppu_context c = *ctx; c.lr = 0; c.gpr[3] = g.label; func_00279F0C(&c); drain(&c); }
    kow_texts();   /* the update has just set the Time Limit texts */
    if (vm_read32(screen + 0x54) == kFbTable) { vm_write32(screen + 0x54, g_mem); if (logon()) { std::printf("[kow] our cell table is in\n"); std::fflush(stdout); } }
    const bool ours = vm_read32(screen + 0x54) == g_mem;
    const uint32_t state = vm_read32(screen + 0x48), cell = vm_read32(screen + 0x58);
    g.on_cell = ours && state == 9u && cell == 4u && !g.edit;
    const int en = g.ev_enter, el = g.ev_left, er = g.ev_right, eo = g.ev_ok, ec = g.ev_cancel;
    g.ev_enter = g.ev_left = g.ev_right = g.ev_ok = g.ev_cancel = 0;
    if (g.edit) {
        int n = jsp_kow_get();
        if (eo) { g.edit = false; g.reselect = true; g.swallow = 0x6000; write_table(false); part_cmd(ctx, 4); sound(ctx, 0);
                  std::printf("[kow] confirmed: %d KOs to win\n", n); std::fflush(stdout); }
        else if (ec) { g.edit = false; g.reselect = true; g.swallow = 0x6000; write_table(false); g.prev = n; jsp_kow_set(g.saved); part_cmd(ctx, 5); sound(ctx, 2); }
        else if (el || er) {
            const uint32_t ps = vm_read32(g.part + 0x2C);
            if (ps != 3u && ps != 4u) {   /* not while the last change still slides */
                g.prev = n; n += er ? 1 : -1; if (n > 5) n = 1; if (n < 1) n = 5;
                jsp_kow_set(n); part_cmd(ctx, er ? 7 : 6); sound(ctx, 4); } }
    } else if (state == 9u && ours) {
        const int want = cell == 4u ? 1 : 0;
        if (g.reselect) {   /* after confirm / cancel the box plays its closing first */
            const uint32_t ps = vm_read32(g.part + 0x2C);
            if (ps == 0u || ps == 2u) { g.reselect = false; g.lit = -1; } }
        if (!g.reselect && want != g.lit) { part_cmd(ctx, want ? 2 : 1); g.lit = want; }
        if (en && cell == 4u && !g.reselect) {
            if (jsp_kow_fixed()) sound(ctx, 8);
            else { g.edit = true; g.on_cell = false; g.saved = g.prev = jsp_kow_get(); write_table(true); part_cmd(ctx, 3); sound(ctx, 0); } }
    }
}

/* The texts. The Time Limit box sets its two texts in its update (func_00279F0C); ours get their own right after it. */
static void kow_texts()
{
    if (g.label && g_mem) {   /* the label part: both of its texts */
        const uint32_t lobj = vm_read32(g.label + 0x28), boxes = okp(lobj) ? vm_read32(lobj + 0x18) : 0u;
        if (okp(boxes)) for (uint32_t i = 0; i < 2; i++) { const uint32_t box = vm_read32(boxes + 4u * i); if (okp(box)) { vm_write32(box + 0x58, g_mem + 0x100u); vm_write32(box + 0x5C, 0); } } }
    const uint32_t part = g.part;
    if (!part || !g_mem) return;
    const uint32_t lobj = vm_read32(part + 0x28); if (!okp(lobj)) return;
    const uint32_t boxes = vm_read32(lobj + 0x18); if (!okp(boxes)) return;
    const uint32_t ps = vm_read32(part + 0x2C);
    for (uint32_t i = 0; i < 2; i++) {
        const uint32_t box = vm_read32(boxes + 4u * i); if (!okp(box)) continue;
        const uint32_t was = vm_read32(box + 0x58);
        uint16_t first = 0;
        if (okp(was & ~3u) && was != g_mem + 0x40u && was != g_mem + 0xA0u) { const uint16_t c0 = (uint16_t)(vm_base[was] | (vm_base[was + 1] << 8)); if (c0 && c0 < 32) first = c0; }
        char t[48]; count_text((i == 1 && (ps == 3u || ps == 4u)) ? g.prev : jsp_kow_get(), t, sizeof t);
        const uint32_t at = g_mem + 0x40u + 0x60u * i;
        put_text(at, first, t);
        vm_write32(box + 0x58, at); vm_write32(box + 0x5C, 0);
        static int said = 0; if (logon() && said < 4) { said++; std::printf("[kow] text box %u %08X: \"%s\" (the game's text at %08X, first unit %04X, kind %u)\n", i, box, t, was, first, vm_read32(box + 0x5C)); std::fflush(stdout); }
    }
}

/* before a layout's calculation (jsp_six_calc_enter) */
extern "C" void jsp_kow_layout_pre(ppu_context*, uint32_t layout)
{
    if (!enabled() || !g.part || !layout || GetTickCount64() - g.seen_ms > 1000) return;
    if (layout == g.mine.lay || layout == g.lbl.lay) { slide_follow(layout); return; }
    Lay* L = layout == g.stage.lay ? &g.stage : layout == g.bgm.lay ? &g.bgm : layout == g.time.lay ? &g.time : layout == g.team.lay ? &g.team : nullptr;
    if (L && L->ready) lay_offset(*L, L == &g.stage ? 0 : L == &g.bgm ? 1 : L == &g.time ? 2 : 3);
}
/* after a layout's calculation (jsp_six_calc_leave): the windows' places */
extern "C" void jsp_kow_layout_frame(ppu_context*, uint32_t layout)
{
    if (!enabled() || !g.part || !layout || GetTickCount64() - g.seen_ms > 1000) return;
    if (layout == g.mine.lay) lay_frame(g.mine, 4);
    else if (layout == g.lbl.lay) lay_frame(g.lbl, 5);
    else if (layout == g.stage.lay) lay_frame(g.stage, 0);
    else if (layout == g.bgm.lay) lay_frame(g.bgm, 1);
    else if (layout == g.time.lay) lay_frame(g.time, 2);
    else if (layout == g.team.lay) lay_frame(g.team, 3);
}

/* the pad, before the game reads it (Player 1) */
extern "C" void jsp_kow_pad(int port, uint16_t* b, uint16_t* lx, uint16_t* ly)
{
    if (port != 0 || !b || !enabled()) return;
    static uint16_t prev = 0; static int psx = 0;
    const uint16_t CROSS = 0x4000, CIRCLE = 0x2000, START = 0x0008, LEFT = 0x0080, RIGHT = 0x0020, UP = 0x0010, DOWN = 0x0040, L1 = 0x0400, R1 = 0x0800;
    const uint16_t cur = *b, pressed = (uint16_t)(cur & ~prev); prev = cur;
    const int sx = lx ? (*lx < 64 ? -1 : *lx > 192 ? 1 : 0) : 0; const int sedge = sx != psx ? sx : 0; psx = sx;
    if (!jsp_kow_on()) { g.swallow = 0; return; }
    g.swallow = (uint16_t)(g.swallow & cur);
    if (g.edit) {
        if ((pressed & LEFT) || sedge < 0) g.ev_left++;
        if ((pressed & RIGHT) || sedge > 0) g.ev_right++;
        if (pressed & CROSS) g.ev_ok++;
        if (pressed & CIRCLE) g.ev_cancel++;
        *b = (uint16_t)(cur & ~(CROSS | CIRCLE | START | LEFT | RIGHT | UP | DOWN | L1 | R1));
        if (lx) *lx = 128; if (ly) *ly = 128;
        return; }
    if (g.on_cell) { if (pressed & CROSS) g.ev_enter++; *b = (uint16_t)(*b & ~CROSS); }
    *b = (uint16_t)(*b & ~g.swallow);
}
#endif   // JSP_US_CODE
