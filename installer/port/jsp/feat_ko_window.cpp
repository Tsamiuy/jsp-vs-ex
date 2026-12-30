/* "KOs to win" as a window of its own on Free Battle's Stage Select: a copy of the Time Limit window, turned over,
 * under the Stage Select window, titled "KOs". Cross opens it, Left / Right choose 1 to 5 KOs, Cross confirms, Circle
 * cancels; the cursor reaches it Down / Up from Stage Select and Left / Right from Time Limit. Player 1's pad only.
 * On by default; KO_WINDOW=0 turns it off (the earlier small line with L1 / R1 instead, nothing here runs).
 *
 * Offline only: nothing here runs in a rollback run (jsp_session_on: every entry point returns at once, the
 * screen keeps its five parts and its own cursor table, and the small line is what shows).
 * All addresses are the US disc's (BLUS31519, the build the port is lifted from). Texts are English only.
 *
 * The Turbo window (only in a build with feat_turbo.cpp; TURBO_WINDOW=0 turns it off): a second window of the same
 * kind next to the KO window, titled "Turbo", with Off / On. The KO window is half as wide with it. Right from the
 * KO window and Left from Time Limit reach it; it opens, changes and closes like the KO window. What it shows is
 * feat_turbo.cpp's Stage Select switch, and while this screen is up that file is told every frame what the fight
 * that follows gets (turbo_stage). Fixed "Off" in an Impossible fight, fixed "On" from the
 * Turbo Mode row (jsp_tbw_fixed).
 *
 * L1 / R1 change the open window from "KOs" to "Lives" and back; Left / Right then choose how many lives.
 * The two buttons stand in the title's own picture, right of the word, so they slide, light up and dim with the window.
 *
 * ASSUMPTION list (measured in runs, not read from the game's code):
 *   - the Time Limit window's geometry in layout units (frame 590..1151 x 303..414, the end zones at x <= 650 and
 *     x >= 1119, piece lengths 16 / 32 / 512 per 1.0) and every place and size in "the look" below;
 *   - a layout's texture records ([layout+0x08], [layout+0x0C]; record +0x1C, +0x20, +0x34, +0x38, +0x44) and that
 *     the title is the only 310 x 40 picture of 12480 bytes in the Time Limit layout;
 *   - a sixth cell of the cursor table works like the fifth (the Turbo window's);
 *   - video memory from CFA00000 is free: the port hands the game C0000000 .. CF900000 (cellGcm's local size) and
 *     nothing else of the port writes between that and the stack area at D0000000 (the drawing code reads there:
 *     see title_bytes);
 *   - the layout's x offset (+0x1C) is what slides a window in and out;
 *   - the cell table's five bytes per cell {left, right, up, down, item} and item 3 lighting none of the game's boxes;
 *   - the sound numbers (0 confirm, 2 back, 4 move, 8 not possible);
 *   - the pair of text records every Time Limit part shares ([TOC + 0x584], a text's look at +0xC and +0x1C);
 *   - the button line (screen +0x40, func_003D6634 with the numbers the screen gives it for its own windows);
 *   - the names of the second copies an animation brings into a window's tree (first_of).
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
 *     (func_00279F0C) once a frame (without that it stayed in state 1). Its frame panes are
 *     turned half a turn and placed under the stage box, its texts are replaced, and it is told "selected", "opened",
 *     "left / right", "confirm", "cancel" with the commands the screen gives the Time Limit box (part vtable +0x1C,
 *     func_0027A934(part, {command, value, locked})): 1 not selected, 2 selected, 3 opened, 6 left, 7 right,
 *     4 confirm, 5 cancel.
 *   - The cursor: screen +0x54 points at a table of 5-byte cells {left, right, up, down, item} (Free Battle:
 *     0x0076528C: cell 0 stage box, 2 BGM, 3 Time Limit; item 0 stage, 1 BGM, 2 time), +0x58 is the cell. The screen
 *     gets our own table with a fifth cell (item 3: the game lights none of its boxes for it): down / up from the stage
 *     box, left / right from Time Limit. Cross on that cell never reaches the game: the port opens the box itself.
 *
 * Switches: KO_WINDOW=0 off (see above). TURBO_WINDOW=0 no Turbo window (the Turbo Mode row of the Battle Modes
 * page instead). KOW_LOG=1 log lines. Experiments builds only: KOW2_T, KOW2_S, KOW2_Z, KOW2_ADJ, KOW2_RECT (the half-wide KO
 * window's look; KOW2_RECT=0 its slanted end as the game's) and TBW_T, TBW_S, TBW_Z, TBW_ADJ (the Turbo window's), and KOW_DUMP (the new window's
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
// US only for now (jsp_region.h): the windows sit on hooks, guest addresses and lifted functions of the US 1.00 code, so an EU build
// compiles none of this file. Its callers reach it through weak symbols, which an EU build leaves null: the windows are simply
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
__attribute__((weak)) int jsp_tbw_fixed(void);     /* jsp_game.cpp: 0 the player chooses, 1 fixed Off, 2 fixed On */
__attribute__((weak)) int turbo_pick_get(void);    /* feat_turbo.cpp: its Stage Select switch (0 off, 1 on) */
__attribute__((weak)) void turbo_pick_set(int on);
__attribute__((weak)) void turbo_stage(int on);    /* what the fight after this Stage Select gets */
}

/* feat_ffa.cpp: Free For All is chosen; it plays with lives instead of KOs; choose that */
extern "C" __attribute__((weak)) int jsp_ffa_on(void);
extern "C" __attribute__((weak)) int jsp_ffa_lives(void);
extern "C" __attribute__((weak)) void jsp_ffa_set_lives(int on);
extern "C" __attribute__((weak)) int tl_can(void);       /* feat_team_lives.cpp: Free Battle can be played with lives */
extern "C" __attribute__((weak)) int tl_pick(void);
extern "C" __attribute__((weak)) void tl_set(int on);
extern "C" __attribute__((weak)) void tl_stage(int on);   /* what the fight after this Stage Select is played with */
/* feat_ffa_label.cpp: L1 / R1 as a picture (R G B A, straight alpha); 0 = there is none */
extern "C" __attribute__((weak)) const uint8_t* jsp_ffa_rule_hint(int* w, int* h);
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
/* the Turbo window: a build with feat_turbo.cpp's switch, and the setting */
bool tb_enabled() { static const bool sw = envb("TURBO_WINDOW", true); return sw && enabled() && turbo_pick_get && turbo_pick_set && turbo_stage; }
bool okp(uint32_t a) { return a >= 0x10000u && a < 0x30000000u && !(a & 3u); }
float rdf(uint32_t a) { union { uint32_t w; float f; } u; u.w = vm_read32(a); return u.f; }
uint32_t fbits(float f) { union { uint32_t w; float f; } u; u.f = f; return u.w; }
void drain(ppu_context* c) { while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = 0; f(c); } }
uint32_t name_hash(const char* n) { uint32_t h = 1; for (; *n; n++) h = (h + (uint8_t)*n) * 0x89u; return h; }
/* A pane's name. Only the first layout made from a file has the name strings (+0x104); our window is a second one of the
 * Time Limit file and has none, so a pane without one is named by its hash (+0x108). */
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
 * it is moved to the lower half (25 down, and 13.5 left along the slanted edge): label above, value
 * below. Arrows and text are put on it; "label" is the text pane of the label part. The row's lit lines reach to the
 * Time Limit window's straight edge and would stick out of ours on the left: a little shorter (0.965). */
/* The value text at 0.7 and the arrows at 0.8 of their size: our row is 0.6 as high as the Time Limit window's
 * (22 pixels between the dotted lines against 37), and at full size the text reached over the lower line. A text
 * pane scales about a point above the text's middle, an arrow about its pane's corner: the places make up for it. */
#define KOW_DEFAULT_ADJ "#2=U:-13.5:25,i_map_line_000_000=U:-13.5:25:0.98,i_map_line_000_001=U:-13.5:25:0.98,p_map_stage_light=P:-13.5:25," \
                        "p_window_yazirusi=M:-5.9:-12.1:0.8:0.8,i_window_yazirushi_000=A:40.5,p_f_c_cl00=M:-23:-9.6:0.7:0.7,label=M:-177.5:-40," \
                        "p_map_title_tx_002=:14.5:11:0.8:0.8," \
                        "_a_map_light_000=:5.8:0:1.009:1:-0.0302,_a_map_line_001_000=:0:0:0.965,_a_map_line_001_001=:0:0:0.965"
/* With the Turbo window the KO window is half as wide (138..357) and the Turbo window has the other half (370..591.5).
 * What is only moved (arrows, text, title) gets its place in the narrower window here, on top of the rules above:
 * the arrows with the wider gap on the slanted side, as in the Time Limit window, and the text in their middle.
 * The dotted lines are a little shorter again (0.93), or they stick out on the left. The frame's glow is hidden: it
 * is one picture of the whole outline (see below), and at this width its slanted end is about 8 pixels off the
 * frame's and showed as a second yellow line next to the window. The yellow frame itself stays. */
#define KOW_HALF_ADJ    "p_window_yazirusi=:100.1,i_window_yazirushi_000=:-202.5,p_f_c_cl00=:-19.2,p_map_title_tx_002=:134.5," \
                        "i_map_line_000_000=:::0.93,i_map_line_000_001=:::0.93,_a_map_light_000=H"
/* With a straight end (see "a straight end") the half-wide KO window is a rectangle: the body's slanted end piece is
 * not drawn (the stretched body already reaches the straight end, and the two on top of each other showed as a darker
 * triangle), and the arrows stand as far from both ends, with the text and the open row's light in their middle. */
#define KOW_RECT_ADJ    "#0=H,i_window_yazirushi_000=:-181.25,p_f_c_cl00=:-10.7,p_map_stage_light=:-4"
#define TBW_DEFAULT_ADJ "p_window_yazirusi=:98.8,i_window_yazirushi_000=:-200,p_f_c_cl00=:-19.5,p_map_title_tx_002=:133.2," \
                        "i_map_line_000_000=:::0.93,i_map_line_000_001=:::0.93,_a_map_light_000=H"
struct Lay { uint32_t lay = 0, root = 0, sig = 0; std::vector<Pane> p; int frames = 0; bool dumped = false, ready = false, ours = false, label = false;
             int look = 0;   /* which look its panes follow: 0 the KO window alone, 1 the half-wide KO window, 2 the Turbo window */
             uint32_t osrc[2] = { 0, 0 }, oout[2] = { 0, 0 }; bool ohave = false; };   /* the layout's own offset (+0x1C x, +0x20 y): the game's value and ours */   /* names: by place in the layout's list */

/* one window of ours: the KO window (0) or the Turbo window (1) */
struct Box {
    uint32_t part = 0;       /* its Time Limit part (0: not on this screen) */
    int lit = -1;            /* what the box was last told: 0 not selected, 1 selected, -1 nothing yet */
    bool edit = false, reselect = false;
    uint32_t look[2] = { 0, 0 };   /* its two texts' look (see "the value's lit look"): 0 plain, 4 lit */
    int saved = 0, prev = 0; /* the value when the box was opened; the value before the last change (the text that slides out) */
};
struct State {
    uint32_t screen = 0, mgr = 0, label = 0;   /* label: one more Time Limit part of which only the text shows ("KOs to win", a test switch) */
    Box bx[2];
    unsigned long long seen_ms = 0;
    Lay mine, tb, lbl, stage, bgm, time, team;
    int on_cell = -1;        /* the cursor is on window 0 / 1 of ours and that window is closed (-1: on neither) */
    int ev_enter = 0, ev_left = 0, ev_right = 0, ev_ok = 0, ev_cancel = 0, ev_switch = 0;
    uint16_t swallow = 0;
} g;
const uint32_t kMemSize = 0x240u;
uint32_t g_mem = 0;   /* guest bytes of ours, made once: +0 the cell table (32), +0x20 a command block (16), +0x40 the KO window's two texts (2 x 96), +0x100 the label, +0x180 the Turbo window's two texts */

uint32_t game_new(ppu_context* ctx, uint32_t size)
{
    ppu_context c = *ctx; c.lr = 0; c.gpr[3] = size;
    func_00717C2C(&c); drain(&c);
    return (uint32_t)c.gpr[3];
}
/* The value's lit look. A Time Limit part's update gives its two texts their look from ONE pair of records that every
 * Time Limit part shares ([TOC + 0x584]: 16 bytes a text, +0xC the look: 0 plain, 4 the lit look of an opened window;
 * func_002F935C(holder, records, 2)), and the commands "opened" and "selected" write that look for all of them
 * (func_0027A134: 4 on command 3, 0 on command 2). With several parts of that kind on the screen the value of every
 * one lit up as soon as one was opened. So a window of ours keeps a look of its own: the shared pair holds it only
 * while that window is given a command or updated, and has the game's own values again right after. */
uint32_t g_rec = 0;   /* the shared pair (0: not found) */
struct LookSwap {
    Box* b = nullptr; uint32_t keep[2] = { 0, 0 };
    explicit LookSwap(Box& bx)
    {
        if (!okp(g_rec)) return;
        keep[0] = vm_read32(g_rec + 0x0Cu); keep[1] = vm_read32(g_rec + 0x1Cu);
        if ((keep[0] | keep[1]) > 0xFFu) return;   /* not what was expected there: left alone */
        b = &bx; vm_write32(g_rec + 0x0Cu, bx.look[0]); vm_write32(g_rec + 0x1Cu, bx.look[1]);
    }
    ~LookSwap()
    {
        if (!b) return;
        b->look[0] = vm_read32(g_rec + 0x0Cu); b->look[1] = vm_read32(g_rec + 0x1Cu);
        vm_write32(g_rec + 0x0Cu, keep[0]); vm_write32(g_rec + 0x1Cu, keep[1]);
    }
};
void part_cmd(ppu_context* ctx, Box& b, uint32_t cmd)
{
    const uint32_t part = b.part;
    if (!part || !g_mem) return;
    LookSwap own(b);
    const uint32_t blk = g_mem + 0x20u;
    vm_write32(blk, cmd); vm_write32(blk + 4, 0); vm_write32(blk + 8, 0);
    ppu_context c = *ctx; c.lr = 0; c.gpr[3] = part; c.gpr[4] = blk;
    func_0027A934(&c); drain(&c);
    if (logon()) { std::printf("[kow] part %08X: command %u (part state %u)\n", part, cmd, vm_read32(part + 0x2C)); std::fflush(stdout); }
}
void sound(ppu_context* ctx, uint32_t id)   /* the screen's own: 0 confirm, 2 back, 4 move, 8 not possible */
{
    ppu_context c = *ctx; c.lr = 0;
    func_004874FC(&c); drain(&c);
    c.gpr[4] = 0; c.gpr[5] = id; c.gpr[6] = 0; c.lr = 0;
    func_004897A8(&c); drain(&c);
}
/* The button line at the bottom, as the screen sets it for a window of its own (func_002701D4: state 0xA when a
 * window opens, state 8 when the cursor is back): an open window shows Confirm and Back only, without Start. */
void button_line(ppu_context* ctx, uint32_t screen, bool open)
{
    const uint32_t line = vm_read32(screen + 0x40);
    if (!okp(line)) return;
    ppu_context c = *ctx; c.lr = 0; c.gpr[3] = line; c.gpr[4] = 0; c.gpr[5] = 0xD; c.gpr[6] = open ? 0x55 : 0x31;
    c.gpr[7] = c.gpr[8] = c.gpr[9] = c.gpr[10] = 0x55;
    func_003D6634(&c); drain(&c);
}
void write_table(int locked)   /* locked: the cell of ours that is open (4 or 5), -1 none */
{
    /* {left, right, up, down, item}: cell 0 stage box, 1 (the game's second stage cell, not reached), 2 BGM, 3 Time
     * Limit, 4 the KO window, 5 the Turbo window. While a box of ours is open its cell leads nowhere. */
    static const int8_t one_t[6][5] = { { 2, 2, 4, 4, 0 }, { 3, 3, 1, 1, 0 }, { 0, 0, 3, 3, 1 }, { 4, 4, 2, 2, 2 }, { 3, 3, 0, 0, 3 }, { 4, 3, 0, 0, 3 } };
    static const int8_t two_t[6][5] = { { 2, 2, 4, 4, 0 }, { 3, 3, 1, 1, 0 }, { 0, 0, 3, 3, 1 }, { 5, 4, 2, 2, 2 }, { 3, 5, 0, 0, 3 }, { 4, 3, 0, 0, 3 } };
    const int8_t (*tab)[5] = g.bx[1].part ? two_t : one_t;
    for (int c = 0; c < 6; c++) for (int k = 0; k < 5; k++) {
        int8_t v = tab[c][k];
        if (locked >= 4 && c == locked && k < 4) v = (int8_t)locked;
        vm_base[g_mem + (uint32_t)(c * 5 + k)] = (uint8_t)v; }
}

/* ---- the title -----------------------------------------------------------------------------------------------------
 * The windows' orange titles are pictures, one 310 x 40 DXT5 texture each (seen in a test run: "BGM" at C4727D00,
 * "Stage Select" at C4887E00, "Time Limit" at C493DE80), not font text. Every layout has its own list of texture
 * records ([layout+0x08] pointers, [layout+0x0C] how many; a record: +0x1C width, +0x20 height, +0x34 the bytes'
 * address, +0x38 their size, +0x44 the same as an offset into video memory; seen in a test run), so our window's
 * record of the Time Limit title can point to a picture of our own without the real Time Limit window changing.
 * The picture ("KOs" in the titles' look, drawn from plain shapes by a script of ours, no game art and no font in it) is put into video
 * memory above what the game was given (the game manages C0000000 .. CF900000; ours sit at CFA00000, one every
 * 0x3100: "KOs", "Turbo", "Lives", and for Free For All "KOs" and "Lives" with L1 / R1; other pictures of the port start
 * at CFA10000). */
static const unsigned char k_kow_title[12480] = {
#include "kow_title.inc"
};
static const unsigned char k_tbw_title[12480] = {
#include "tbw_title.inc"
};
static const unsigned char k_lives_title[12480] = {   /* window_title_art.py Lives */
#include "kow_title_lives.inc"
};
namespace {
const uint32_t kTitleEa = 0xCFA00000u, kTitleStep = 0x3100u;   /* picture k at kTitleEa + k * kTitleStep */
const int kTitles = 5;          /* 0 "KOs", 1 "Turbo", 2 "Lives", 3 and 4 "KOs" and "Lives" with L1 / R1 */
static_assert(kTitles * kTitleStep <= 0x10000u && kTitleStep >= sizeof k_kow_title);
/* one 4 x 4 block of a DXT5 picture from 16 points (R G B A): the two colours are the pair of its points that fits best */
void dxt5_block(const uint8_t t[16][4], uint8_t* o)
{
    int hi = 0, lo = 255;
    for (int i = 0; i < 16; i++) { hi = t[i][3] > hi ? t[i][3] : hi; lo = t[i][3] < lo ? t[i][3] : lo; }
    uint64_t ab = 0;
    if (hi > lo) for (int i = 0; i < 16; i++) {
        const int q = ((hi - t[i][3]) * 14 + (hi - lo)) / (2 * (hi - lo));   /* 0 = hi .. 7 = lo */
        ab |= (uint64_t)(q == 0 ? 0 : q == 7 ? 1 : q + 1) << (3 * i); }
    o[0] = (uint8_t)hi; o[1] = (uint8_t)lo;
    for (int i = 0; i < 6; i++) o[2 + i] = (uint8_t)(ab >> (8 * i));
    auto pack = [](const uint8_t* c) { return (uint16_t)(((c[0] * 31 + 127) / 255) << 11 | ((c[1] * 63 + 127) / 255) << 5 | ((c[2] * 31 + 127) / 255)); };
    long best = -1; uint16_t b0 = 0, b1 = 0; uint32_t bi = 0;
    for (int m = 0; m < 16; m++) for (int n = m; n < 16; n++) {
        if (t[m][3] < 8 || t[n][3] < 8) continue;
        const uint16_t c0 = pack(t[m]), c1 = pack(t[n]);
        int pal[4][3];
        for (int k = 0; k < 2; k++) { const uint16_t c = k ? c1 : c0; pal[k][0] = (c >> 11) * 255 / 31; pal[k][1] = ((c >> 5) & 63) * 255 / 63; pal[k][2] = (c & 31) * 255 / 31; }
        for (int j = 0; j < 3; j++) { pal[2][j] = (2 * pal[0][j] + pal[1][j]) / 3; pal[3][j] = (pal[0][j] + 2 * pal[1][j]) / 3; }
        long err = 0; uint32_t ix = 0;
        for (int i = 0; i < 16; i++) {
            long e = -1; int w = 0;
            for (int k = 0; k < 4; k++) { long d = 0; for (int j = 0; j < 3; j++) d += (long)(t[i][j] - pal[k][j]) * (t[i][j] - pal[k][j]); if (e < 0 || d < e) { e = d; w = k; } }
            err += e * t[i][3] / 255; ix |= (uint32_t)w << (2 * i); }
        if (best < 0 || err < best) { best = err; b0 = c0; b1 = c1; bi = ix; } }
    o[8] = (uint8_t)b0; o[9] = (uint8_t)(b0 >> 8); o[10] = (uint8_t)b1; o[11] = (uint8_t)(b1 >> 8);
    for (int i = 0; i < 4; i++) o[12 + i] = (uint8_t)(bi >> (8 * i));
}
/* a title (310 x 40) with L1 / R1 right of its word. The picture is shown at 0.8 of its size with its left edge about 12
 * inside the window's, so the buttons' right end at 246 is as far inside on the right. The word ends before 112. */
bool title_with_hint(uint8_t* to, const unsigned char* title)
{
    int w = 0, h = 0; const uint8_t* px = jsp_ffa_rule_hint ? jsp_ffa_rule_hint(&w, &h) : nullptr;
    if (!px || w <= 0 || h <= 0 || w > 132 || h > 40) return false;
    std::memcpy(to, title, sizeof k_kow_title);
    const int x0 = 246 - w, y0 = 20 - h / 2;
    for (int by = y0 / 4; by <= (y0 + h - 1) / 4 && by < 10; by++) for (int bx = x0 / 4; bx <= (x0 + w - 1) / 4; bx++) {
        uint8_t t[16][4] = {};
        for (int i = 0; i < 16; i++) { const int x = bx * 4 + i % 4 - x0, y = by * 4 + i / 4 - y0; if (x >= 0 && y >= 0 && x < w && y < h) std::memcpy(t[i], px + ((size_t)y * w + x) * 4, 4); }
        dxt5_block(t, to + (size_t)(by * 78 + bx) * 16); }
    return true;
}
bool title_bytes()
{
    static int st = 0;   /* 1 in place, -1 failed */
    if (st) return st > 0;
    if (!VirtualAlloc(vm_base + kTitleEa, 0x10000, MEM_COMMIT, PAGE_READWRITE)) { st = -1; std::printf("[kow] no memory for the title picture\n"); std::fflush(stdout); return false; }
    /* ASSUMPTION: free (see the header). A page there may already be in memory without being anyone's: the port gives
     * the game's address space its pages at the first touch, and the drawing code reads past the end of video memory
     * when it fills a new render target from the game's memory (seen in a test run: a fight read every page from
     * CF900000 to D0000000, and the titles were missing on a Stage Select opened after it). Such a page is all zero.
     * Anything else there is someone's: no title, nothing written. */
    for (uint32_t i = 0; i < kTitles * kTitleStep; i++)
        if (vm_base[kTitleEa + i]) { st = -1; std::printf("[kow] the title picture's place is in use: no title\n"); std::fflush(stdout); return false; }
    std::memcpy(vm_base + kTitleEa, k_kow_title, sizeof k_kow_title);
    std::memcpy(vm_base + kTitleEa + kTitleStep, k_tbw_title, sizeof k_tbw_title);
    std::memcpy(vm_base + kTitleEa + 2 * kTitleStep, k_lives_title, sizeof k_lives_title);
    st = 1; return true;
}
/* the picture for the KO window: with L1 / R1 in Free For All, made when it is first needed */
int title_rule(bool lives, bool ffa)
{
    static int st = 0;   /* 1 made, -1 not possible: the plain titles */
    if (ffa && !st && title_bytes()) {
        st = title_with_hint(vm_base + kTitleEa + 3 * kTitleStep, k_kow_title) && title_with_hint(vm_base + kTitleEa + 4 * kTitleStep, k_lives_title) ? 1 : -1;
        std::printf("[kow] L1 / R1 in the title: %s\n", st > 0 ? "yes" : "no picture for them"); std::fflush(stdout); }
    return ffa && st > 0 ? (lives ? 4 : 3) : lives ? 2 : 0;
}
/* our layout's record of the 310 x 40 title: points to our picture (checked every frame, cheap) */
void title_point(uint32_t lay, int which)   /* which: see kTitles */
{
    const uint32_t mine = kTitleEa + (uint32_t)which * kTitleStep;
    static const bool on = tsw("KOW_TITLE", true);
    if (!on || !okp(lay)) return;
    const uint32_t tab = vm_read32(lay + 0x08), n = vm_read32(lay + 0x0C);
    if (!okp(tab) || n == 0 || n > 64) return;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t r = vm_read32(tab + 4u * i); if (!okp(r)) continue;
        if (vm_read32(r + 0x1C) != 310u || vm_read32(r + 0x20) != 40u || vm_read32(r + 0x38) != 12480u) continue;
        const uint32_t ea = vm_read32(r + 0x34);
        if (ea == mine) return;
        if ((ea >> 28) != 0xCu || vm_read32(r + 0x44) != ea - 0xC0000000u || !title_bytes()) return;
        vm_write32(r + 0x34, mine); vm_write32(r + 0x44, mine - 0xC0000000u);
        std::printf("[kow] title: texture record %08X of layout %08X now shows our picture (was %08X)\n", r, lay, ea); std::fflush(stdout);
        return; }
}
bool title_ours(uint32_t lay)
{
    const uint32_t tab = vm_read32(lay + 0x08), n = vm_read32(lay + 0x0C);
    if (!okp(tab) || n == 0 || n > 64) return false;
    for (uint32_t i = 0; i < n; i++) { const uint32_t r = vm_read32(tab + 4u * i); if (okp(r) && vm_read32(r + 0x34) - kTitleEa < kTitles * kTitleStep) return true; }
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
 * edge keeps the angle of the game's boxes; at the width's scale it leaned more
 * than the Stage Select box's above it), the middle takes what is left between our window's two ends XL and XR.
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
 * and showed as a second yellow line inside the bottom right corner. It gets half of the missing
 * lean and is centred on the frame: about 1.7 pixels off at the four corners instead of 7 at one. */
struct Rule { char mode = 0; float dx = 0, dy = 0, kx = 1, ky = 1, sh = 0; };
struct Look {
    float cx = 870.5f, cy = 358.5f;   /* KOW_C="x,y": the Time Limit window's middle (frame 590..1151 x 303..414, seen in a test run) */
    float tx = 370.0f, ty = 415.3f;   /* KOW_T="x,y": our window's middle (138..602 x 382..449: under the stage box, as wide as it) */
    float sx = 0.827f, sy = 0.60f;    /* KOW_S="x,y": our frame's size against the Time Limit window's */
    float xl = 138.0f, xr = 591.5f, se = 0.0f;   /* KOW_Z="xl,xr,e": our frame's left end, where the slanted end's outermost point (590) goes, the end zones' scale (0 = S's y) */
    float win[4][2] = { { 0, -25 }, { 0, 12 }, { 0, 31 }, { 0, 22 } };   /* KOW_WIN="sx,sy,bx,by,tx,ty,vx,vy": the stage, BGM, Time Limit windows and the team bar moved by x, y */
    float rk = 0.0f;                  /* KOW2_RECT="k": the slanted end made straight (see "a straight end"); 0 = slanted as the game's */
    std::map<std::string, Rule> adj;  /* KOW_ADJ="name=M:dx:dy:kx:ky,name=H,..." (an empty mode keeps the default one) */
};
const float kZy0 = 303.0f, kZy1 = 414.0f;   /* the Time Limit frame's top and bottom */
/* id: 0 the KO window alone, 1 the half-wide KO window, 2 the Turbo window */
Look make_look(int id)
{
    static const char* const key[3][4] = { { "KOW_T", "KOW_S", "KOW_Z", "KOW_ADJ" }, { "KOW2_T", "KOW2_S", "KOW2_Z", "KOW2_ADJ" }, { "TBW_T", "TBW_S", "TBW_Z", "TBW_ADJ" } };
    {
        Look l;
        /* half as wide: the middle and the inside's scale in the same ratio as the frame */
        if (id == 1) { l.tx = 250.0f; l.sx = 0.399f; l.xr = 357.0f; }
        if (id == 2) { l.tx = 483.3f; l.sx = 0.404f; l.xl = 370.0f; }
        if (const char* e = tenv("KOW_C")) std::sscanf(e, "%f,%f", &l.cx, &l.cy);
        if (const char* e = tenv(key[id][0])) std::sscanf(e, "%f,%f", &l.tx, &l.ty);
        if (const char* e = tenv(key[id][1])) std::sscanf(e, "%f,%f", &l.sx, &l.sy);
        if (const char* e = tenv(key[id][2])) std::sscanf(e, "%f,%f,%f", &l.xl, &l.xr, &l.se);
        if (l.se <= 0.0f) l.se = l.sy;
        /* A straight end: next to the Turbo window, whose left end is straight, the half-wide KO window is a rectangle.
         * The slanted end's pieces are pictures with the slant in them, so they are leaned back by
         * as much as the slant leans (0.315 across per unit of height: from 590 at the bottom to 625 at the top), about
         * the end's top, where the top edge ends. Every piece then lies on the inner side of a straight line at the
         * slant's innermost place, so the end goes that much further out to stand where the outermost point stood
         * (also with a KOW2_Z: its right end is where the window ends on screen). */
        if (id == 1) { l.rk = 0.315f; if (const char* e = tenv("KOW2_RECT")) l.rk = (float)std::atof(e);
                       if (l.rk != 0.0f) l.xr += l.rk * (kZy1 - kZy0) * l.se; }
        if (const char* e = tenv("KOW_WIN")) std::sscanf(e, "%f,%f,%f,%f,%f,%f,%f,%f", &l.win[0][0], &l.win[0][1], &l.win[1][0], &l.win[1][1], &l.win[2][0], &l.win[2][1], &l.win[3][0], &l.win[3][1]);
        std::string s = KOW_DEFAULT_ADJ;
        if (id == 1) { s += ","; s += KOW_HALF_ADJ; }
        if (id == 1 && l.rk != 0.0f) { s += ","; s += KOW_RECT_ADJ; }
        if (id == 2) { s += ","; s += TBW_DEFAULT_ADJ; }
        if (const char* e = tenv(key[id][3])) { s += ","; s += e; }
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
        return l; }
}
const Look& look_of(int id)
{
    static const Look L[3] = { make_look(0), make_look(1), make_look(2) };
    return L[id < 0 || id > 2 ? 0 : id];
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
/* The game's animations bring second copies of some panes into a window's tree when they first play (seen in a test
 * run, when a window is opened: the frame's glow, the lit row and its two lines, which flash when the window is
 * opened and when it is confirmed). A copy follows the rule of its first; without one it was drawn at the Time Limit
 * window's size where our window stands, a yellow frame across the middle of the screen. */
const char* first_of(const char* nm)
{
    static const char* const tw[][2] = { { "_a_map_light_001", "_a_map_light_000" }, { "_a_map_stage_002_001", "_a_map_stage_002_000" },
                                         { "_a_map_line_002_000", "_a_map_line_001_000" }, { "_a_map_line_002_001", "_a_map_line_001_001" } };
    for (const auto& w : tw) if (!std::strcmp(nm, w[0])) return w[1];
    return nm;
}
/* which panes a tree has: changes when panes join it */
uint32_t tree_sig(uint32_t pn, int depth)
{
    const uint32_t tb = vm_read32(pn + 0xE8);
    if (!okp(tb) || vm_read32(tb) != 0x00882E60u || depth > 6) return 0;
    const uint32_t arr = vm_read32(tb + 0x08), n = vm_read32(tb + 0x0C) >> 16;
    if (!okp(arr) || n == 0 || n > 128) return 0;
    uint32_t s = n;
    for (uint32_t r = 0; r < n; r++) for (uint32_t w = 0; w < 2; w++) {
        const uint32_t c = vm_read32(arr + r * 12 + w * 4); if (!okp(c)) continue;
        s = (s * 31u + c) * 31u + tree_sig(c, depth + 1); }
    return s;
}
bool by_offset() { static const bool v = tsw("KOW_OFFSET", true); return v; }   /* KOW_OFFSET=0: the other windows' top panes are moved one by one instead */
/* What a layout draws is a tree (as on Character Select): the root pane [layout+0x10], and under each pane its child
 * table (+0xE8, class 0x00882E60: +0x08 records of 12 bytes {child, child, u16}, +0x0C count in the high half). The named
 * panes (class 0x00882EF0) are also in the layout's list; the pictures themselves are unnamed quads (class 0x00882EC0)
 * under them, and a window's dark body is a handful of such quads directly under the root. Those
 * get the names #0, #1, ... in the order they are drawn. */
void tree_walk(Lay& L, uint32_t pn, int depth, char parent_mode, int& quads, int par = -1)
{
    const uint32_t tb = vm_read32(pn + 0xE8);
    if (!okp(tb) || vm_read32(tb) != 0x00882E60u || depth > 6) return;
    const uint32_t arr = vm_read32(tb + 0x08), n = vm_read32(tb + 0x0C) >> 16;
    if (!okp(arr) || n == 0 || n > 128) return;
    const Look& lk = look_of(L.look);
    for (uint32_t r = 0; r < n; r++) for (uint32_t w = 0; w < 2; w++) {
        const uint32_t c = vm_read32(arr + r * 12 + w * 4); if (!okp(c)) continue;
        const uint32_t vt = vm_read32(c);
        Pane p; p.pn = c; p.top = depth == 0; p.quad = vt != kPaneVt; p.par = par;
        if (!p.quad) read_name(c, p.nm, 40);
        else if (depth == 0) std::snprintf(p.nm, sizeof p.nm, "#%d", quads++);
        const char* rule = first_of(p.nm);
        if (L.label) {   /* the label: only the text pane, everything else of the window hidden */
            const bool text = depth == 0 && !std::strcmp(p.nm, "p_f_c_cl00");
            p.mode = text ? 'M' : depth == 0 ? 'H' : 'K'; rule = text ? "label" : "";
        } else if (depth == 0) {
            if (p.quad) p.mode = 'T';
            else p.mode = (has(p.nm, "waku") || has(p.nm, "shadow")) ? 'T' : (has(p.nm, "rgb8") && has(p.nm, "light")) ? 'Z' : has(p.nm, "title") ? 'I' : !p.nm[0] ? 'K' : 'M';
        } else if (parent_mode == 'T' && par >= 0 && has(L.p[(size_t)par].nm, "shadow") && rdf(c + 0x90) > 2.0f) p.mode = 'W';
        else if (lk.rk != 0.0f && parent_mode == 'T' && par >= 0 && has(L.p[(size_t)par].nm, "shadow")) p.mode = 'w';   /* the shadow's end piece under a straight end */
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
    if (ours) { int quads = 0; tree_walk(L, L.root, 0, 'K', quads); L.sig = tree_sig(L.root, 0); }
    L.ready = true;
}
/* Another window is moved as a whole with its layout's own offset (+0x1C x, +0x20 y: what the game slides the windows in
 * and out with; the window's body is not among the listed panes, seen in a test run). Before and after the layout's
 * calculation, so the game's own writes while it slides are followed in the same frame. */
void lay_offset(Lay& L, int which)
{
    if (L.ours || !by_offset() || which > 3) return;
    const Look& lk = look_of(0);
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
int tb_fixed();
bool ffa_rules() { return jsp_ffa_on && jsp_ffa_lives && jsp_ffa_set_lives && jsp_ffa_on(); }   /* Free For All: KOs or lives in one window */
bool team_rules() { return tl_can && tl_pick && tl_set && tl_stage && !ffa_rules() && !jsp_kow_fixed() && tl_can(); }   /* the same in Free Battle */
bool two_rules() { return ffa_rules() || team_rules(); }
bool lives_on() { return ffa_rules() ? jsp_ffa_lives() != 0 : team_rules() && tl_pick(); }
void lay_frame(Lay& L, int which)   /* which: 0 stage, 1 BGM, 2 Time Limit, 3 team bar, 4 the KO window, 5 our label, 6 the Turbo window */
{
    const Look& lk = look_of(L.look);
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
    if (L.ours) {   /* panes joined the tree (see first_of): the list again; what is known of a pane stays */
        const uint32_t sig = tree_sig(L.root, 0);
        if (sig != L.sig) {
            std::vector<Pane> old; old.swap(L.p); int quads = 0; tree_walk(L, L.root, 0, 'K', quads); L.sig = sig;
            for (Pane& p : L.p) for (const Pane& q : old) if (q.pn == p.pn) { std::memcpy(p.src, q.src, sizeof p.src); std::memcpy(p.out, q.out, sizeof p.out); p.have = q.have; break; }
            if (logon()) { std::printf("[kow] layout %08X: its tree changed, %u panes of ours now (were %u)\n", L.lay, (unsigned)L.p.size(), (unsigned)old.size()); std::fflush(stdout); } } }
    lay_offset(L, which);
    if (which == 4 || which == 6) title_point(L.lay, which == 6 ? 1 : title_rule(lives_on(), two_rules()));
    for (Pane& p : L.p) {
        if (vm_read32(p.pn) != (p.quad ? 0x00882EC0u : kPaneVt)) continue;
        char mode = p.mode;
        if (mode == 'I') mode = ((which == 4 || which == 6) && title_ours(L.lay)) ? 'M' : 'H';   /* the title: only with our picture, never the Time Limit one */
        if (mode == 'H' && !p.quad) { if (vm_read32(p.pn + 0x100) & 1u) vm_write32(p.pn + 0x100, vm_read32(p.pn + 0x100) & ~1u); continue; }
        if (p.mode == 'I' && !(vm_read32(p.pn + 0x100) & 1u)) vm_write32(p.pn + 0x100, vm_read32(p.pn + 0x100) | 1u);
        if (p.mode == 'K') continue;
        if (!p.quad && ((which == 4 && jsp_kow_fixed()) || (which == 6 && tb_fixed())) && !std::strcmp(p.nm, "p_window_yazirusi") && (vm_read32(p.pn + 0x100) & 1u))
            vm_write32(p.pn + 0x100, vm_read32(p.pn + 0x100) & ~1u);   /* a fixed value (an Impossible fight's counts, ...): no arrows */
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
            float py = 0.0f;   /* a z piece's parent on screen (its matrix is kept) */
            if (p.mode == 'z' && p.par >= 0) { union { uint32_t w; float f; } u; u.w = L.p[(size_t)p.par].src[5]; py = lk.ty + lk.sy * (lk.cy - u.f); }
            if (p.mode == 'T') { o[2] = zone_f(lk, x); o[5] = lk.ty + lk.sy * (lk.cy - s[5]); }
            else { o[2] = zone_f(lk, x) - zone_f(lk, px); o[5] = -lk.sy * s[5]; }
            /* a straight end: the slanted end's own pieces (not the stretched edges and body, not the shadow's pane) lean back */
            if (lk.rk != 0.0f && x <= kZb && !has(p.nm, "shadow") && !has(p.nm, "_a_map_light") &&
                std::fabs(s[0]) <= 2.0f && std::fabs(s[1]) <= 2.0f && std::fabs(s[3]) <= 2.0f && std::fabs(s[4]) <= 2.0f) {
                const float k = lk.rk * lk.se / lk.sy;
                o[0] += k * o[1]; o[3] += k * o[4]; o[2] += k * (py + o[5] - (lk.ty + lk.sy * (lk.cy - kZy0))); }
            /* ... and a stretched edge that starts at the slanted end starts where its leaned corner piece now ends
             * (1.5 over it: the seam leans, and without it a line of the background showed through) */
            else if (lk.rk != 0.0f && x <= kZb && !p.quad && !has(p.nm, "shadow") && !has(p.nm, "_a_map_light")) {
                float d = lk.rk * lk.se / lk.sy * (py + o[5] - (lk.ty + lk.sy * (lk.cy - kZy0)));
                d = d < -1.5f ? d + 1.5f : 0.0f;
                if (std::fabs(s[3]) > 2.0f) o[3] -= d / unit; else if (std::fabs(s[0]) > 2.0f) o[0] -= d / unit;
                o[2] += d; } }
        else if (p.mode == 'w') { o[0] = o[1] = o[3] = o[4] = 0.0f; }   /* a straight end: the shadow's slanted end piece is not drawn, the stretched one covers the whole window */
        else if (p.mode == 'W') {   /* the shadow: a 50 wide end piece, then this one (50 per 1.0) to the window's end; with a straight end from that end on */
            const float x0 = lk.rk != 0.0f ? lk.rk * (kZy1 - kZy0) : s[2];
            o[2] = x0; o[0] = ((lk.xr - lk.xl) / lk.se - x0) / 50.0f; }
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
    if (slide && (which == 2 || which == 4 || which == 0 || which == 6) && L.frames < 400) {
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
    if (dump2 >= 2 && (which == 4 || which == 6) && !L.dumped && L.frames == 90) {   /* KOW_DUMP=2: where a quad's picture comes from (the title's) */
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
        static const char* wn[7] = { "stage", "bgm", "time", "team", "ours", "label", "turbo" };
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
    else if (n > 5) std::snprintf(out, max, n == 6 ? "%d Life" : "%d Lives", n - 5);
    else std::snprintf(out, max, n == 1 ? "%d KO" : "%d KOs", n);
}
/* a window's value: the KO count (1 to 5; 6 to 10 are 1 to 5 lives), the Turbo switch (0 off, 1 on) */
int tb_fixed() { return jsp_tbw_fixed ? jsp_tbw_fixed() : 0; }
bool box_fixed(int k) { return k == 0 ? jsp_kow_fixed() != 0 : tb_fixed() != 0; }
int box_get(int k) { if (k == 0) return jsp_kow_get() + (lives_on() ? 5 : 0); const int f = tb_fixed(); return f ? f - 1 : (turbo_pick_get() ? 1 : 0); }
void box_set(int k, int n) { if (k) { turbo_pick_set(n); return; } if (two_rules()) { if (ffa_rules()) jsp_ffa_set_lives(n > 5); else tl_set(n > 5); if (n > 5) n -= 5; } jsp_kow_set(n); }
int box_step(int k, int n, int dir) { if (k == 1) return n ? 0 : 1; const int lo = n > 5 ? 6 : 1; n += dir; return n > lo + 4 ? lo : n < lo ? lo + 4 : n; }
void box_text(int k, int n, char* out, size_t max) { if (k == 0) count_text(n, out, max); else std::snprintf(out, max, "%s", n ? "On" : "Off"); }
}  // namespace

extern "C" void kow_noop_leave(ppu_context*) {}   /* the leave half of this file's hooks: nothing to do */
extern "C" int jsp_kow_enabled(void) { return enabled() ? 1 : 0; }
extern "C" int jsp_kow_on(void) { return enabled() && g.bx[0].part != 0 && GetTickCount64() - g.seen_ms < 300; }
extern "C" uint32_t jsp_kow_part(void) { return enabled() ? g.bx[0].part : 0u; }

/* func_0026FEE8 (screen vtable +0x90): the screen opens: its parts are built here. Ours join the list first. */
extern "C" void kow_open_enter(ppu_context* ctx)
{
    g.bx[0] = Box(); g.bx[1] = Box(); g.label = 0; g.screen = 0; g.mgr = 0; g.on_cell = -1;
    g.mine = Lay(); g.tb = Lay(); g.lbl = Lay(); g.stage = Lay(); g.bgm = Lay(); g.time = Lay(); g.team = Lay();
    if (tl_stage) tl_stage(0);
    if (turbo_stage) turbo_stage(0);   /* any Stage Select: the switch counts again only once its window is up */
    if (!enabled() || !vm_base) return;
    const uint32_t screen = (uint32_t)ctx->gpr[3];
    if (!okp(screen) || vm_read32(screen) != kScreenVt || !jsp_kow_free_battle()) return;
    const uint32_t mgr = vm_read32(screen + 0x3C);
    if (!okp(mgr) || vm_read32(mgr) != kMgrVt) return;
    const uint32_t fac = vm_read32(mgr + 0x1C);
    if (!okp(fac) || vm_read32(fac) != kFactoryVt) return;
    /* our parts, in this order: the KO window, the Turbo window (when it is on), the label (a test switch) */
    static const bool with_label = tsw("KOW_LABEL", false);   /* KOW_LABEL=1: the "KOs to win" text label of the first version (one more Time Limit part of which only the text shows) */
    const bool with_tb = tb_enabled();
    const int n_parts = 1 + (with_tb ? 1 : 0) + (with_label ? 1 : 0);
    uint32_t parts[8]; int n = 0;
    for (uint32_t node = vm_read32(mgr + 0x20); okp(node) && n < 8; node = vm_read32(node)) parts[n++] = vm_read32(node + 4);
    bool again = n == 5 + n_parts;
    for (int k = 5; again && k < n; k++) again = okp(parts[k]) && vm_read32(parts[k]) == kTimeVt;
    if (again) {   /* the screen opens again with our parts still in its list */
        g.bx[0].part = parts[5]; g.bx[1].part = with_tb ? parts[6] : 0u; g.label = with_label ? parts[n - 1] : 0u; g.screen = screen; g.mgr = mgr;
        g.bx[0].prev = g.bx[0].saved = box_get(0); if (with_tb) g.bx[1].prev = g.bx[1].saved = box_get(1);
        if (g_mem) write_table(-1);
        std::printf("[kow] screen %08X opens again, our parts %08X %08X %08X are in its list\n", screen, g.bx[0].part, g.bx[1].part, g.label); std::fflush(stdout);
        return; }
    if (n != 5 || vm_read32(mgr + 0x28) != 5u || !okp(parts[4]) || vm_read32(parts[4]) != kTimeVt || vm_read32(parts[4] + 0x10) != parts[4]) {
        std::printf("[kow] the part list is not as expected (%d parts, count %u): no KO window\n", n, vm_read32(mgr + 0x28)); std::fflush(stdout);
        return; }
    if (!g_mem) { g_mem = game_new(ctx, kMemSize); if (!okp(g_mem)) { g_mem = 0; return; } std::memset(vm_base + g_mem, 0, kMemSize); put_text(g_mem + 0x100u, 0, "KOs to win"); }
    uint32_t made[3] = { 0, 0, 0 };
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
    const bool tb_made = with_tb && made[1] != 0;
    g.bx[0].part = made[0]; g.bx[1].part = tb_made ? made[1] : 0u; g.label = with_label ? made[n_parts - 1] : 0u; g.screen = screen; g.mgr = mgr;
    g.bx[0].prev = g.bx[0].saved = box_get(0); if (tb_made) g.bx[1].prev = g.bx[1].saved = box_get(1);
    write_table(-1);
    std::printf("[kow] screen %08X: KO window part %08X, Turbo window part %08X and label part %08X added to the list (manager %08X)\n", screen, g.bx[0].part, g.bx[1].part, g.label, mgr); std::fflush(stdout);
}

static void kow_texts();
/* func_002701D4 (screen vtable +0x14), every frame the screen is up. */
extern "C" void kow_screen_enter(ppu_context* ctx)
{
    if (!enabled()) return;
    const uint32_t screen = (uint32_t)ctx->gpr[3];
    if (!g.bx[0].part || screen != g.screen || !vm_base) return;
    if (vm_read32(g.bx[0].part) != kTimeVt || vm_read32(screen) != kScreenVt || (g.bx[1].part && vm_read32(g.bx[1].part) != kTimeVt)) { g.bx[0].part = 0; g.bx[1].part = 0; g.label = 0; return; }
    if (g.label && vm_read32(g.label) != kTimeVt) g.label = 0;
    g.seen_ms = GetTickCount64();
    /* the layouts of the windows */
    for (uint32_t node = vm_read32(g.mgr + 0x20); okp(node); node = vm_read32(node)) {
        const uint32_t part = vm_read32(node + 4); if (!okp(part)) break;
        const uint32_t vt = vm_read32(part), lobj = vm_read32(part + 0x28), lay = okp(lobj) ? vm_read32(lobj + 4) : 0u;
        if (!okp(lay)) continue;
        const bool ours = part == g.bx[0].part || part == g.bx[1].part || part == g.label;
        Lay* L = part == g.bx[0].part ? &g.mine : part == g.bx[1].part ? &g.tb : part == g.label ? &g.lbl : vt == kTimeVt ? &g.time : vt == kBgmVt ? &g.bgm : vt == kStageVt ? &g.stage : vt == kTeamVt ? &g.team : nullptr;
        if (L && L->lay != lay) { *L = Lay(); L->lay = lay; L->ours = ours; L->label = part == g.label; L->look = L == &g.tb ? 2 : (ours && g.bx[1].part) ? 1 : 0;
            if (logon()) { std::printf("[kow] part %08X (vtable %08X): layout %08X\n", part, vt, lay); std::fflush(stdout); } }
    }
    /* the screen updates its parts one by one, as many as the factory has kinds (5): ours are updated here */
    if (!g_rec) { const uint32_t r = vm_read32((uint32_t)ctx->gpr[2] + 0x584u); if (okp(r)) g_rec = r; }   /* this function's TOC is the Time Limit part's */
    for (int k = 0; k < 2; k++) if (g.bx[k].part) { LookSwap own(g.bx[k]); ppu_context c = *ctx; c.lr = 0; c.gpr[3] = g.bx[k].part; func_00279F0C(&c); drain(&c); }
    if (g.label) { ppu_context c = *ctx; c.lr = 0; c.gpr[3] = g.label; func_00279F0C(&c); drain(&c); }
    kow_texts();   /* the update has just set the Time Limit texts */
    if (tl_stage) tl_stage(team_rules() && lives_on() ? 1 : 0);
    if (g.bx[1].part) turbo_stage(box_get(1));   /* the fight that follows this screen: Turbo as the window shows it */
    if (vm_read32(screen + 0x54) == kFbTable) { vm_write32(screen + 0x54, g_mem); if (logon()) { std::printf("[kow] our cell table is in\n"); std::fflush(stdout); } }
    const bool ours = vm_read32(screen + 0x54) == g_mem;
    const uint32_t state = vm_read32(screen + 0x48), cell = vm_read32(screen + 0x58);
    const int at = (ours && state == 9u) ? (cell == 4u ? 0 : (cell == 5u && g.bx[1].part) ? 1 : -1) : -1;   /* the window of ours the cursor is on */
    g.on_cell = (g.bx[0].edit || g.bx[1].edit) ? -1 : at;
    const int en = g.ev_enter, el = g.ev_left, er = g.ev_right, eo = g.ev_ok, ec = g.ev_cancel;
    const int es = g.ev_switch;
    g.ev_enter = g.ev_left = g.ev_right = g.ev_ok = g.ev_cancel = g.ev_switch = 0;
    for (int k = 0; k < 2; k++) {
        Box& b = g.bx[k]; if (!b.part) continue;
        if (b.edit) {
            const int n = box_get(k);
            if (eo) { b.edit = false; b.reselect = true; g.swallow = 0x6000; write_table(-1); part_cmd(ctx, b, 4); sound(ctx, 0); button_line(ctx, screen, false);
                      if (k == 0) std::printf("[kow] confirmed: %d %s\n", n > 5 ? n - 5 : n, n > 5 ? "lives" : "KOs to win"); else std::printf("[kow] confirmed: Turbo %s\n", n ? "on" : "off");
                      std::fflush(stdout); }
            else if (ec) { b.edit = false; b.reselect = true; g.swallow = 0x6000; write_table(-1); b.prev = n; box_set(k, b.saved); part_cmd(ctx, b, 5); sound(ctx, 2); button_line(ctx, screen, false); }
            else if (el || er || (es && k == 0 && two_rules())) {
                const uint32_t ps = vm_read32(b.part + 0x2C);
                if (ps != 3u && ps != 4u) {   /* not while the last change still slides */
                    const int to = (el || er) ? box_step(k, n, er ? 1 : -1) : n > 5 ? n - 5 : n + 5;   /* L1 / R1: the other rule, as many */
                    b.prev = n; box_set(k, to); part_cmd(ctx, b, (er || (es && !el && to > 5)) ? 7 : 6); sound(ctx, 4); } }
        } else if (state == 9u && ours) {
            const int want = at == k ? 1 : 0;
            if (b.reselect) {   /* after confirm / cancel the box plays its closing first */
                const uint32_t ps = vm_read32(b.part + 0x2C);
                if (ps == 0u || ps == 2u) { b.reselect = false; b.lit = -1; } }
            if (!b.reselect && want != b.lit) { part_cmd(ctx, b, want ? 2 : 1); b.lit = want; }
            if (en && at == k && !b.reselect && !g.bx[1 - k].edit) {
                if (box_fixed(k)) sound(ctx, 8);
                else { b.edit = true; g.on_cell = -1; b.saved = b.prev = box_get(k); write_table(4 + k); part_cmd(ctx, b, 3); sound(ctx, 0); button_line(ctx, screen, true); } }
        }
    }
}

/* The texts. The Time Limit box sets its two texts in its update (func_00279F0C); ours get their own right after it. */
static void kow_texts()
{
    if (g.label && g_mem) {   /* the label part: both of its texts */
        const uint32_t lobj = vm_read32(g.label + 0x28), boxes = okp(lobj) ? vm_read32(lobj + 0x18) : 0u;
        if (okp(boxes)) for (uint32_t i = 0; i < 2; i++) { const uint32_t box = vm_read32(boxes + 4u * i); if (okp(box)) { vm_write32(box + 0x58, g_mem + 0x100u); vm_write32(box + 0x5C, 0); } } }
    for (int k = 0; k < 2; k++) {
        const uint32_t part = g.bx[k].part;
        if (!part || !g_mem) continue;
        const uint32_t lobj = vm_read32(part + 0x28); if (!okp(lobj)) continue;
        const uint32_t boxes = vm_read32(lobj + 0x18); if (!okp(boxes)) continue;
        const uint32_t ps = vm_read32(part + 0x2C), base = g_mem + (k ? 0x180u : 0x40u);
        for (uint32_t i = 0; i < 2; i++) {
            const uint32_t box = vm_read32(boxes + 4u * i); if (!okp(box)) continue;
            const uint32_t was = vm_read32(box + 0x58);
            uint16_t first = 0;
            if (okp(was & ~3u) && was != base && was != base + 0x60u) { const uint16_t c0 = (uint16_t)(vm_base[was] | (vm_base[was + 1] << 8)); if (c0 && c0 < 32) first = c0; }
            char t[48]; box_text(k, (i == 1 && (ps == 3u || ps == 4u)) ? g.bx[k].prev : box_get(k), t, sizeof t);
            const uint32_t at = base + 0x60u * i;
            put_text(at, first, t);
            vm_write32(box + 0x58, at); vm_write32(box + 0x5C, 0);
            static int said = 0; if (logon() && said < 8) { said++; std::printf("[kow] window %d text box %u %08X: \"%s\" (the game's text at %08X, first unit %04X, kind %u)\n", k, i, box, t, was, first, vm_read32(box + 0x5C)); std::fflush(stdout); }
        }
    }
}

/* before a layout's calculation (jsp_six_calc_enter) */
extern "C" void jsp_kow_layout_pre(ppu_context*, uint32_t layout)
{
    if (!enabled() || !g.bx[0].part || !layout || GetTickCount64() - g.seen_ms > 1000) return;
    if (layout == g.mine.lay || layout == g.tb.lay || layout == g.lbl.lay) { slide_follow(layout); return; }
    Lay* L = layout == g.stage.lay ? &g.stage : layout == g.bgm.lay ? &g.bgm : layout == g.time.lay ? &g.time : layout == g.team.lay ? &g.team : nullptr;
    if (L && L->ready) lay_offset(*L, L == &g.stage ? 0 : L == &g.bgm ? 1 : L == &g.time ? 2 : 3);
}
/* after a layout's calculation (jsp_six_calc_leave): the windows' places */
extern "C" void jsp_kow_layout_frame(ppu_context*, uint32_t layout)
{
    if (!enabled() || !g.bx[0].part || !layout || GetTickCount64() - g.seen_ms > 1000) return;
    if (layout == g.mine.lay) lay_frame(g.mine, 4);
    else if (layout == g.tb.lay) lay_frame(g.tb, 6);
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
    if (vm_base) title_bytes();   /* the titles take their place from the first frame on, before a fight can run */
    static uint16_t prev = 0; static int psx = 0;
    const uint16_t CROSS = 0x4000, CIRCLE = 0x2000, START = 0x0008, LEFT = 0x0080, RIGHT = 0x0020, UP = 0x0010, DOWN = 0x0040, L1 = 0x0400, R1 = 0x0800;
    const uint16_t cur = *b, pressed = (uint16_t)(cur & ~prev); prev = cur;
    const int sx = lx ? (*lx < 64 ? -1 : *lx > 192 ? 1 : 0) : 0; const int sedge = sx != psx ? sx : 0; psx = sx;
    if (!jsp_kow_on()) { g.swallow = 0; return; }
    g.swallow = (uint16_t)(g.swallow & cur);
    if (g.bx[0].edit || g.bx[1].edit) {
        if ((pressed & LEFT) || sedge < 0) g.ev_left++;
        if ((pressed & RIGHT) || sedge > 0) g.ev_right++;
        if (pressed & (L1 | R1)) g.ev_switch++;
        if (pressed & CROSS) g.ev_ok++;
        if (pressed & CIRCLE) g.ev_cancel++;
        *b = (uint16_t)(cur & ~(CROSS | CIRCLE | START | LEFT | RIGHT | UP | DOWN | L1 | R1));
        if (lx) *lx = 128; if (ly) *ly = 128;
        return; }
    if (g.on_cell >= 0) { if (pressed & CROSS) g.ev_enter++; *b = (uint16_t)(*b & ~CROSS); }
    *b = (uint16_t)(*b & ~g.swallow);
}
#endif   // JSP_US_CODE
