/* The two-window Training pause menu (in the style of a fighting game's practice mode menu). Part of the "Remastered menus" switch
 * (REMASTER_MENUS=1, off by default: the restyled menus are an opt-in; the settings window's Display tab and
 * the Port Settings Display page): off, Training keeps the game's own pause menu with its Training settings row (jsp_game.cpp pause_open),
 * as with TRAIN_MENU=0 (developer switch) or a disc copy whose art could not be read. The Ghost category, its Workshop, Quick Select and
 * the Skill table in the right window are pages of this menu, so they are there only with the switch on.
 * Does nothing in a rollback run (jsp_tr_session): Training stays offline only.
 *
 * Start in a Training fight opens the game's own pause menu as before (that is what pauses the fight), but it is not
 * drawn (jsp_game.cpp ui_scale asks train_menu_hide for every HUD draw: the ones inside the pause panel's place go off
 * screen) and the port draws two windows in the middle of the screen on the overlay layer (toolkit 2517):
 *   - the smaller left window, "Training Menu": the categories, then the game's own rows Skill table, Re-select character(s), Return to
 *     main menu. Up / Down move, Cross enters a category or does the row, Circle (or Start) closes the menu.
 *   - the bigger right window: the options of the category the selector is on. They only show (darkened) until Cross
 *     enters the category; then Up / Down move, Left / Right change the value (Cross too), Circle goes back. The
 *     window scrolls when a category has more rows than fit.
 *   - the window that is not in use is darkened; the game's guide strip under them names the buttons.
 * IN-GAME ART ONLY (the owner 2026-11-29, "Redo all in game art"): every panel, band, cursor, star, arrow, glyph and word is the game's own
 * art and its system font SpFt, decoded at run time from the player's disc copy (jsp_train_skin.h; nothing of the game is in the repository).
 * No code-drawn shape and no overlay (Fira) text. The art is read once on a background thread (jsp_train_art_start: from the main menu's
 * first frame, or the first Training pad read); a disc copy that does not give every piece keeps the game's own pause menu with its Training
 * settings row (train_menu_on 0), never a drawn stand-in.
 * "Close menu" and "Restart" are not rows any more. The rows that belong to the game are done by the game: the
 * port walks the hidden pause menu's selector to that row (Down presses until jsp_tr_pause_info says it is there) and
 * presses Cross; the game's own Yes / No box and Skill table then show as always, and our windows come back if the
 * pause list does. Closing is Cross on the hidden "Close menu".
 * The values are jsp_game.cpp's Training settings (jsp_tr_flag) and feat_training_opts.cpp's (train_opt_value /
 * train_opt_reset). TRAIN_MENU_LOG=1 logs the steps.
 * GHOST EXTENSION POINT: the weak jsp_ghost_menu_* hooks below. No build defines them today, so there is no Ghost category; the GT0 lane
 * defines them in feat_ghost_training.cpp and the category appears after "CPU Settings", painted like the others (jsp_train_skin.h).
 * The addresses and the pause menu's layout are the US disc's (the build the port is lifted from).
 */
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "jsp_region.h"
// US only for now (jsp_region.h): the two-window Training menu sits on hooks, guest addresses and lifted functions of the US 1.00 code, so an EU build
// compiles none of this file. Its callers (jsp_game.cpp, the other feat_*.cpp) reach it through weak symbols, which an EU build
// leaves null: the feature is simply absent; its lift hooks are in the US lift only (firstrun.py, lift_game_hooks.json).
#if JSP_US_CODE
#include "jsp_train_skin.h"   // before windows.h (std::min / std::max)
#include "jsp_ghost_gt.h"     // GT1: jgt::Panel (the ghost screens' data) and the explainer text
#include "jsp_ghost_ui.h"     // creative control (lane 5): jgw::Model, the Ghost Workshop
#include "jsp_settings.h"     // jps::remaster_menus_on / train_menu_runs (the "Remastered menus" gate, host-tested in settings_test)
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "ppu_recomp.h"
#include "jsp_overlay_api.h"

extern "C" int jsp_tr_active(void);                       // jsp_game.cpp: plain Training
extern "C" int jsp_tr_pause_info(int* depth, int* row);   // the game's pause menu: depth 0 = its list, row from 1
extern "C" void jsp_tr_pause_set_row(int row);            // puts the hidden list's selector on a row
extern "C" int jsp_tr_flag(int which, int set);           // 0 Unlimited Stamina, 1 Free Camera, 2 Hide HUD, 3 Group Camera
extern "C" int jsp_tr_has_groupcam(void);
extern "C" int train_opt_value(int what, int set);        // feat_training_opts.cpp: 0 CPU Level, 1 CPU Behavior, 2 Support cooldown off, 3 Infinite Victory Burst, 4 Turbo Mode
extern "C" __attribute__((weak)) int turbo_there(void);  // feat_turbo.cpp
extern "C" __attribute__((weak)) int tswap_on(void);                    // feat_training_swap.cpp: Quick Select (1 = on)
extern "C" __attribute__((weak)) void tswap_sync(void);                 // the picks are taken from the running fight (once)
extern "C" __attribute__((weak)) int tswap_value(int what, int dir);    // what 0..6 (jsp_train_skin.h V_QS0), dir -1 / +1 moves the pick
extern "C" __attribute__((weak)) int tswap_rows(void);                  // bits 0..5 the fields of this fight, bit 8 the opponent is Player 2, bits 16.. a change count
extern "C" __attribute__((weak)) const char* tswap_text(int what);
extern "C" __attribute__((weak)) void tswap_start(void);                // Apply Changes: the Re-select row was asked of the game
extern "C" void train_opt_reset(int kind);                // 1 start positions, 2 close together, 3 the CPU to Player 1, 4 saved positions, 5 save now
extern "C" int train_opt_saved(void);                     // positions are saved in this fight
extern "C" int train_opt_on(void);                        // 0 with TRAIN_OPTS=0: the rows of that file are left out
extern "C" int jsp_tr_fight(void);                        // jsp_game.cpp: the fight HUD is up
extern "C" __attribute__((weak)) int jsp_fight_end_state(void);   // jsp_fight_hash.cpp: the round result (-1 unknown, 0 running, 1-3 decided)
extern "C" int jsp_tr_session(void);                      // jsp_game.cpp: an online session is on or its ticks are run again: this menu stays away
extern "C" const char* ppu_vfs_root;                      // ppu_fs.cpp: the folder holding PS3_GAME (the disc copy the game reads)
// The other users of the one overlay layer (weak: a build without them has none). While one holds the layer the windows are not drawn
// (they come back with the next pulse once it is free) and the layer is not closed from here.
extern "C" __attribute__((weak)) int jsp_overlay_begin_rect(int x, int y, int w, int h);   /* toolkit patch "overlay rectangle edits": may be missing */
extern "C" __attribute__((weak)) void jsp_overlay_blit_premul(int x, int y, int w, int h, const uint8_t* rgba, int stride);   /* toolkit patch "overlay light": may be missing */
extern "C" __attribute__((weak)) unsigned jsp_overlay_gen(void);                           /* the same patch: the layer's edit count */
extern "C" __attribute__((weak)) int jsp_overlay_dim(int k);                               /* toolkit patch "overlay dim": may be missing */
extern "C" __attribute__((weak)) int jsp_port_menu_overlay_held(void);
extern "C" __attribute__((weak)) int jsp_net_overlay_held(void);
// GHOST EXTENSION POINT (GT0, feat_ghost_training.cpp; offline only like everything here). Absent (today): no Ghost category.
//   jsp_ghost_menu_rows()        rows of the Ghost category (0 = none), asked once when the menu model is built
//   jsp_ghost_menu_label(i)      row i's label (ASCII; drawn in SpFt)          jsp_ghost_menu_help(i)  its help line (or null)
//   jsp_ghost_menu_value(i)      row i's value text now (ASCII)                 jsp_ghost_menu_change(i, dir)  Left (-1) / Right, Cross (+1)
extern "C" __attribute__((weak)) int jsp_ghost_menu_rows(void);
extern "C" __attribute__((weak)) const char* jsp_ghost_menu_label(int row);
extern "C" __attribute__((weak)) const char* jsp_ghost_menu_help(int row);
extern "C" __attribute__((weak)) const char* jsp_ghost_menu_value(int row);
extern "C" __attribute__((weak)) void jsp_ghost_menu_change(int row, int dir);
// GT0 additions (feat_ghost_training.cpp): the model is built again when jsp_ghost_menu_gen() moves (a ghost match begins or ends, the list
// changes); rows can sit in more than one category; each row is a value, an action (Cross), a read-only line or locked; after a change or
// an action jsp_ghost_menu_go() may name one of the game's own pause rows to do (4 Re-select: a ghost match starts from Character Select);
// the help line is asked live (it can say the situation or the consent text); jsp_ghost_menu_closed() when the windows go.
extern "C" __attribute__((weak)) int jsp_ghost_menu_gen(void);
extern "C" __attribute__((weak)) int jsp_ghost_menu_remap(int old_row);   /* feat_ghost_training.cpp: where a Ghost row went when the model was built again, -1 gone */
extern "C" __attribute__((weak)) int jsp_ghost_menu_match(void);        // 1: this fight is a ghost match (a standard match)
extern "C" __attribute__((weak)) int jsp_ghost_menu_cats(void);         // categories of the ghost rows (0 or 1: one "Ghost")
extern "C" __attribute__((weak)) const char* jsp_ghost_menu_cat_name(int cat);
extern "C" __attribute__((weak)) int jsp_ghost_menu_cat(int row);
extern "C" __attribute__((weak)) int jsp_ghost_menu_kind(int row);      // 0 value, 1 action, 2 read-only, 3 locked
extern "C" __attribute__((weak)) int jsp_ghost_menu_go(void);
extern "C" __attribute__((weak)) void jsp_ghost_menu_closed(void);
extern "C" __attribute__((weak)) void jsp_ghost_menu_opened(int game_row);   // the windows came up: the game's pause list is back on this row
/* GT1 (feat_ghost_training.cpp): everything the ghost screens show; the "Fight <alias> (Level)" label is set when a ghost can be fought */
extern "C++" __attribute__((weak)) bool jsp_ghost_gt_panel2(jgt::Panel* p);
/* GHOST CREATIVE CONTROL (lane 5; GHOST_CREATIVE_CONTROL_DESIGN.md 10, 10A, L.5). The glue (lane 4, feat_ghost_training.cpp) owns one
 * jgw::Model (jsp_ghost_ui.h) and opens it from "My Ghost..."; while it is active (the Workshop is open, or a Why? card came from an
 * after-match Advice row) this menu draws the Workshop (jsp_train_skin.h GHOST WORKSHOP) and gives it the pad. Absent hooks: no Workshop.
 *   jsp_ghost_ws()            the Model (nullptr: none)
 *   jsp_ghost_menu_keys(row)  a ghost row's extra buttons (jgt::RowKeys: 1 Square, 2 Triangle, 4 Select); jsp_ghost_menu_change(row, dir)
 *                             then gets dir 3 Square, 4 Triangle, 5 Select (the jgw::Key numbers) besides -1 / +1 / +2 */
extern "C++" __attribute__((weak)) jgw::Model* jsp_ghost_ws(void);
extern "C" __attribute__((weak)) int jsp_ghost_menu_keys(int row);

static int envi_a(const char* k, int d) { const char* e = std::getenv(k); return e && *e ? std::atoi(e) : d; }
/* ---- the game's art: read once, kept for the process ---- */
static std::atomic<const jptskin::Set*> g_tm_set{ nullptr };
static std::atomic<int> g_tm_art{ 0 };   /* 0 not started, 1 reading, 2 every piece there, 3 not usable (the game's own pause menu is kept) */
extern "C" void jsp_train_art_start(void)
{
    int z = 0;
    if (!g_tm_art.compare_exchange_strong(z, 1)) return;
    std::string dir = ppu_vfs_root && *ppu_vfs_root ? ppu_vfs_root : ".";
    while (!dir.empty() && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();
    dir += "/PS3_GAME/USRDIR/data/PS3";
    std::thread([dir] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        const unsigned long long t0 = GetTickCount64();
        std::vector<std::string> log;
        jptskin::Set* s = nullptr;
        // a failure here (std::bad_alloc on an odd archive, anything thrown) must not end the game on this detached thread
        try {
            jpart::DirIo io(dir);
            s = new jptskin::Set();   /* kept for the process (read by the pad thread's draws and the menu pages' label) */
            s->art = new jpart::Art(jpart::load_art(io, log));
            s->extra = jptskin::load_extra(io, log);
            jptskin::load_words(io, s->words, log);
            /* STYLE A (lane menu-a): the Main Menu's screen parts and the two cut-out faces; optional (the two-window look stays without them) */
            if (envi_a("TRAIN_MENU_STYLE", 1) == 1) {
                jpart::MenuA* m = new jpart::MenuA(jpart::load_menu_a(io, log));
                s->menu = m;
                s->faces = new jlface::Faces(jlface::build_all(*m, s->art ? &s->art->font : nullptr));
                /* the faces hold their own letters: the source label pictures (about 6 MB) are not needed any more */
                std::vector<jpart::LabelSrc>().swap(m->chrome_off); std::vector<jpart::LabelSrc>().swap(m->chrome_on); std::vector<jpart::LabelSrc>().swap(m->gold);
                for (const jlface::Face* f : { &s->faces->off, &s->faces->on, &s->faces->gold }) for (const std::string& l : f->log) log.push_back("face: " + l);
                log.push_back("Style A: frame " + std::string(m->frame_ok() ? "yes" : "no") + "; " + s->faces->summary());
            }
        } catch (...) { log.push_back("art not read (error)"); }
        for (const std::string& l : log) std::printf("[trainmenu] art: %s\n", l.c_str());
        const bool ok = s && s->usable();
        std::printf("[trainmenu] game art: %s; %s; %zu words (%llu ms): %s\n", s && s->art ? s->art->summary().c_str() : "none",
                    s ? s->extra.summary().c_str() : "", s ? s->words.size() : (size_t)0, GetTickCount64() - t0,
                    ok ? "the Training menu draws in it" : "not every piece; the game's own pause menu is kept for Training");
        std::fflush(stdout);
        if (s) g_tm_set.store(s, std::memory_order_release);
        g_tm_art.store(ok ? 2 : 3, std::memory_order_release);
    }).detach();
}
/* the set when every piece is there, else null */
static const jptskin::Set* tm_set() { return g_tm_art.load(std::memory_order_acquire) == 2 ? g_tm_set.load(std::memory_order_acquire) : nullptr; }

/* The pictures the port adds to the main menu (feat_menu_pages.cpp), in the game's font: kind 0 / 1 a row label light / dark (300 x 43), 2 the
 * page title (512 x 64), 3 the help bar's watermark (1024 x 128); DXT5 bytes, null until the font is read. Made once per kind and text (the
 * language does not change in a run). */
extern "C" const uint8_t* jsp_train_menu_pic(int kind, const char* text_utf8)
{
    if (g_tm_art.load(std::memory_order_acquire) < 2 || !text_utf8 || kind < 0 || kind > 3) return nullptr;
    const jptskin::Set* s = g_tm_set.load(std::memory_order_acquire);
    if (!s || !s->art || !s->art->font.ok()) return nullptr;
    /* FIX (review): never destroyed (as PaintShared below): the main menu's pages may still ask for a picture while exit() runs */
    static std::mutex& mu = *new std::mutex; static std::vector<std::pair<std::string, std::vector<uint8_t>>>& made = *new std::vector<std::pair<std::string, std::vector<uint8_t>>>;
    const std::string key = std::to_string(kind) + '\x1f' + text_utf8;
    std::lock_guard<std::mutex> lk(mu);
    for (const auto& m : made) if (m.first == key) return m.second.data();
    static const int st[4] = { jptskin::LIGHT, jptskin::DARK, jptskin::TITLE, jptskin::MARK };
    const jptskin::StyleSpec sp = jptskin::style_spec(st[kind]);
    /* STYLE A: the game's own cut-out faces when they were read, else SpFt styled like them */
    std::vector<uint8_t> px = s->faces ? jptskin::face_rgba(*s->faces, text_utf8, st[kind]) : std::vector<uint8_t>();
    if (px.empty()) px = jptskin::styled_rgba(s->art->font, text_utf8, st[kind]);
    made.emplace_back(key, jptskin::dxt5_encode(px, sp.W, sp.H));
    std::printf("[trainmenu] menu picture %d \"%s\" drawn in the game's font\n", kind, text_utf8); std::fflush(stdout);
    return made.back().second.data();
}

/* The in-fight pieces of Training, put on the overlay layer by their owners inside a drawing they opened with jsp_overlay_begin(1280, 720):
 * the key line and the short messages (feat_training_opts.cpp) and the readout (jsp_game.cpp). Painted from the game's art when their text
 * changes, cached, blitted. 0 = not drawn (the art is not there: nothing is drawn rather than a stand-in). */
extern "C" __attribute__((weak)) int jsp_setting_gen(void);                             /* jsp_settings.cpp */
extern "C" __attribute__((weak)) int jsp_setting_get(const char* key, char* out, int n);
static void tm_blit(const jptskin::Pic& p) { if (!p.px.empty()) jsp_overlay_blit_rgba(p.x, p.y, p.w, p.h, p.px.data(), p.w * 4); }
extern "C" int jsp_train_keyline_blit(void)
{
    if (g_tm_art.load(std::memory_order_acquire) < 2) return 0;
    const jptskin::Set* s = g_tm_set.load(std::memory_order_acquire);
    if (!s || !jptskin::keys_ok(*s)) return 0;
    static std::mutex& mu = *new std::mutex; static jptskin::Pic& pic = *new jptskin::Pic; static int made = -2;   /* never destroyed (exit() under a blit) */
    std::lock_guard<std::mutex> lk(mu);
    /* the line takes the fight HUD's size (UI_SCALE, live: painted again when a setting changes) */
    const int gen = jsp_setting_gen ? jsp_setting_gen() : -1;
    if (made != gen) { char b[48]; const float hud = jsp_setting_get && jsp_setting_get("UI_SCALE", b, sizeof b) ? float(std::atof(b)) : 1.0f;
                       pic = jptskin::paint_keyline(*s, hud > 0.0f ? hud : 1.0f); made = gen; }
    tm_blit(pic);
    return 1;
}
extern "C" int jsp_train_toast_blit(const char* text)
{
    if (g_tm_art.load(std::memory_order_acquire) < 2 || !text) return 0;
    const jptskin::Set* s = g_tm_set.load(std::memory_order_acquire);
    if (!s || !jptskin::fight_ok(*s)) return 0;
    static std::mutex& mu = *new std::mutex; static jptskin::Pic& pic = *new jptskin::Pic; static std::string& key = *new std::string;   /* never destroyed (exit() under a blit) */
    std::lock_guard<std::mutex> lk(mu);
    if (key != text || pic.px.empty()) { pic = jptskin::paint_toast(*s, text); key = text; }
    tm_blit(pic);
    return 1;
}
extern "C" int jsp_train_readout_blit(const char* l1, const char* l2)
{
    if (g_tm_art.load(std::memory_order_acquire) < 2 || !l1 || !l2) return 0;
    const jptskin::Set* s = g_tm_set.load(std::memory_order_acquire);
    if (!s || !jptskin::fight_ok(*s)) return 0;
    static std::mutex& mu = *new std::mutex; static jptskin::Pic& pic = *new jptskin::Pic; static std::string& key = *new std::string;   /* never destroyed (exit() under a blit) */
    const std::string k = std::string(l1) + '\n' + l2;
    std::lock_guard<std::mutex> lk(mu);
    if (key != k || pic.px.empty()) { pic = jptskin::paint_readout(*s, l1, l2); key = k; }
    tm_blit(pic);
    return 1;
}

namespace {
int envi(const char* k, int d) { const char* e = std::getenv(k); return e && *e ? std::atoi(e) : d; }
/* REMASTER_MENUS=1: the "Remastered menus" switch (jsp_settings.h); read once, so a change applies at the next start */
bool remaster_on() { static const bool v = jps::remaster_menus_on(std::getenv("REMASTER_MENUS")); return v; }
bool enabled() { static const bool v = envi("TRAIN_MENU", 1) != 0 && remaster_on(); return v; }
bool logon() { static const bool v = envi("TRAIN_MENU_LOG", 0) == 1; return v; }
bool layer_free() { return !(jsp_port_menu_overlay_held && jsp_port_menu_overlay_held()) && !(jsp_net_overlay_held && jsp_net_overlay_held()); }

enum { B_SELECT = 0x0001, B_START = 0x0008, B_UP = 0x0010, B_RIGHT = 0x0020, B_DOWN = 0x0040, B_LEFT = 0x0080, B_CIRCLE = 0x2000, B_CROSS = 0x4000,
       B_L1 = 0x0400, B_R1 = 0x0800, B_TRIANGLE = 0x1000, B_SQUARE = 0x8000 };   /* the last four: the Ghost Workshop's added keys (design 10) */
using jptskin::Cat; using jptskin::Opt;
using jptskin::K_ONOFF; using jptskin::K_STARS; using jptskin::K_BEHAVIOR; using jptskin::K_ACTION; using jptskin::K_GHOST;
using jptskin::V_STARS; using jptskin::V_BEHAVIOR; using jptskin::V_STAMINA; using jptskin::V_COOLDOWN; using jptskin::V_BURST; using jptskin::V_TURBO; using jptskin::V_FREECAM;
using jptskin::V_GROUPCAM; using jptskin::V_HIDEHUD; using jptskin::V_RESET_START; using jptskin::V_RESET_CLOSE; using jptskin::V_CALL; using jptskin::V_SAVE;
using jptskin::V_RESET_SAVED; using jptskin::V_GHOST0;

/* the categories and rows (jsp_train_skin.h build_model: the same rows as before the re-skin); built once, after the art is there (the
 * game's own row names come from it). Only called while tm_set() is non-null. */
int g_cat = 0, g_focus = 0, g_row = 0, g_scroll = 0;   /* the cursor: category, 0 the list / 1 the rows, row, scroll (read by cats(), which keeps it on its row) */
const std::vector<Cat>& cats()
{
    static std::vector<Cat>& c = *new std::vector<Cat>;   /* never destroyed: the pad thread may still read it while exit() runs */
    static int built = -2;
    if (tswap_sync && tswap_on && tswap_on()) tswap_sync();   /* Quick Select's rows are this fight's fighters and Supports */
    const int gen = (jsp_ghost_menu_gen ? jsp_ghost_menu_gen() : -1) ^ (tswap_rows && tswap_on && tswap_on() ? (tswap_rows() >> 16) << 12 : 0);   /* GT0: built again when the ghost side changes; and when this fight's fields do */
    if (built == gen && !c.empty()) return c;
    built = gen;
    /* the cursor is on a row, not on a place: when the model is built again a row may have come or gone (Make my ghost, a ghost match), and the
     * same place would be another row, one that a Cross press could start. Note the row under the cursor, find it again below. */
    int old_kind = -1, old_id = -1;
    if (g_focus == 1 && !c.empty() && g_cat >= 0 && g_cat < (int)c.size() && g_row >= 0 && g_row < (int)c[(size_t)g_cat].opts.size()) {
        const Opt& oo = c[(size_t)g_cat].opts[(size_t)g_row]; old_kind = oo.kind; old_id = oo.id;
    }
    c = [] {
        jptskin::Flags f;
        f.opts = train_opt_on() != 0;   /* TRAIN_OPTS=0: the rows that feat_training_opts.cpp does are not shown (they would do nothing) */
        f.groupcam = jsp_tr_has_groupcam() != 0;
        f.turbo = turbo_there && turbo_there() != 0;
        f.ghost_rows = jsp_ghost_menu_rows ? jsp_ghost_menu_rows() : 0;   /* GHOST EXTENSION POINT */
        if (f.ghost_rows < 0 || f.ghost_rows > 32) f.ghost_rows = 0;
        for (int i = 0; i < f.ghost_rows; i++) {
            const char* l = jsp_ghost_menu_label ? jsp_ghost_menu_label(i) : nullptr; const char* h = jsp_ghost_menu_help ? jsp_ghost_menu_help(i) : nullptr;
            f.ghost_labels.push_back(l ? l : "Ghost"); f.ghost_help.push_back(h ? h : "");
            f.ghost_cat.push_back(jsp_ghost_menu_cat ? jsp_ghost_menu_cat(i) : 0);
        }
        const int nc = jsp_ghost_menu_cats ? jsp_ghost_menu_cats() : 0;
        for (int k = 0; k < nc && k < 8; k++) { const char* n = jsp_ghost_menu_cat_name ? jsp_ghost_menu_cat_name(k) : nullptr; f.ghost_cat_names.push_back(n ? n : "Ghost"); }
        f.ghost_match = f.ghost_rows > 0 && jsp_ghost_menu_match && jsp_ghost_menu_match() != 0;
        f.quick = tswap_on && tswap_on() && tswap_sync && tswap_value && tswap_text && tswap_start && tswap_rows;   /* Quick Select is in the build */
        if (f.quick) { const int r = tswap_rows(); f.quick_rows = unsigned(r) & 0x3Fu; f.quick_p2 = (r & 0x100) != 0; }
        f.merge_game = envi("TRAIN_MENU_MERGE", 1) != 0;   /* the game's own rows as one category with its rows in the right window */
        return jptskin::build_model(f, tm_set()); }();
    if (old_kind == K_GHOST) {   /* the Ghost page only: the other pages' rows are as they were */
        int id = old_id;
        { const int ni = jsp_ghost_menu_remap ? jsp_ghost_menu_remap(old_id - V_GHOST0) : -1; id = ni >= 0 ? V_GHOST0 + ni : -1; }
        bool found = false;
        for (size_t ci = 0; ci < c.size() && !found && id >= 0; ci++)
            for (size_t ri = 0; ri < c[ci].opts.size(); ri++)
                if (c[ci].opts[ri].kind == old_kind && c[ci].opts[ri].id == id) { g_cat = (int)ci; g_row = (int)ri; found = true; break; }
        if (!found) { g_focus = 0; g_row = 0; g_scroll = 0; if (g_cat >= (int)c.size()) g_cat = 0; }   /* the row is gone: back to the category list, never onto another row */
    }
    return c;
}

int value_of(int id)
{
    switch (id) {
    case V_STARS: return train_opt_value(0, -1);
    case V_BEHAVIOR: return train_opt_value(1, -1);
    case V_STAMINA: return jsp_tr_flag(0, -1);
    case V_COOLDOWN: return train_opt_value(2, -1) ? 1 : 0;   /* FIX (test15 report): the row is "Infinite Support": On = no cooldown */
    case V_BURST: return train_opt_value(3, -1);
    case V_TURBO: return train_opt_value(4, -1);
    case V_FREECAM: return jsp_tr_flag(1, -1);
    case V_HIDEHUD: return jsp_tr_flag(2, -1);
    case V_GROUPCAM: return jsp_tr_flag(3, -1);
    default: return 0;
    }
}
void change(const Opt& o, int dir)
{
    const int v = value_of(o.id);
    switch (o.id) {
    case V_STARS: train_opt_value(0, (v + (dir < 0 ? 5 : 1)) % 6); break;
    case V_BEHAVIOR: if (train_opt_value(0, -1) == 0) train_opt_value(1, (v + (dir < 0 ? 3 : 1)) % 4); break;
    case V_STAMINA: jsp_tr_flag(0, !v); break;
    case V_COOLDOWN: train_opt_value(2, !v); break;   /* Infinite Support On = the no-cooldown switch set */
    case V_BURST: train_opt_value(3, !v); break;
    case V_TURBO: train_opt_value(4, !v); break;
    case V_FREECAM: jsp_tr_flag(1, !v); break;
    case V_HIDEHUD: jsp_tr_flag(2, !v); break;
    case V_GROUPCAM: jsp_tr_flag(3, !v); break;
    default: if (o.kind == K_GHOST && jsp_ghost_menu_change) jsp_ghost_menu_change(o.id - V_GHOST0, dir); break;   /* GHOST EXTENSION POINT */
    }
}

/* ---- state ---- */
volatile bool g_shown = false;   /* our windows are up */
volatile bool g_cover = false;   /* the game's pause panel is not drawn (the render thread reads it in train_menu_hide): while our windows are
                                  * up and while the hidden selector is walked to a row */
uint16_t g_prev = 0xFFFF;
int g_hold_dir = 0, g_hold = 0;
/* a row of the game's own pause menu being done: walk to it, press Cross, then wait for the game to act */
int g_goal = 0, g_tries = 0; uint16_t g_btn = 0; unsigned long long g_until = 0, g_next = 0, g_sent = 0;
bool g_final = false;
int g_reset_after_close = 0;
/* 2 Players: the game's pause list answers only the pad that opened it. Whose Start came last is
 * noted; when the pause is Player 2's, the presses meant for the game go out on Player 2's pad too, and while one of
 * the game's own screens is up (its Yes / No box, the Skill Table) Player 1's presses are passed on to that pad. */
unsigned long long g_start_ms[2] = { 0, 0 };
uint16_t g_start_prev[2] = { 0, 0 };
int g_owner = 0;                     /* the pad that opened this pause (0 Player 1, 1 Player 2) */
bool g_owner_known = false;          /* taken when the pause came up, kept until it is over (the windows come and go meanwhile) */
bool g_skill_mirror = false;         /* the Skill Table was opened from a pause of Player 2's: until the list is back */
bool g_skill_away = false;           /* ... and the list has been away since (it stays up for some frames after the Cross) */
uint16_t g_p1_b = 0, g_p1_lx = 128, g_p1_ly = 128;   /* Player 1's pad as it was read this frame */
unsigned long long g_drawn_at = 0;   /* the last draw (the windows are put on the layer again every kReblitMs, in case another user took it) */
unsigned long long g_left_at = 0;   /* when the game left its pause list (our windows and the cover go a moment later) */
unsigned long long g_gone_since = 0;   /* since when the pause info has read "no pause" (a blink of one poll is not the end of the pause) */
bool g_asked = false;                  /* go() asked the game for one of its rows: its list leaves for real */
int g_asked_row = 0; unsigned long long g_asked_at = 0;   /* the last row go() asked the game for, and when */
bool g_reload_said = false;
const unsigned long long kReblitMs = 250;
jptskin::Resume g_resume;              /* FIX (g4): a re-show after a long blink keeps the focus window */
jptskin::AfterMatch g_after;           /* FIX (g15): the game's after-match list is not its pause list: no windows over it */
bool g_after_said = false;
/* THE GAME'S SKILL TABLE IN THE RIGHT WINDOW (the maintainer 2026-12-10: "when you hover over it, it shows the skill table at the right there, and
 * when you press X, you enter that menu and can scroll the skill table like normal"). On in Style A for a pause of Player 1's outside a
 * ghost match; TRAIN_SKILL_BOX=0: the game's table over the whole screen as before.
 * The table is the game's own screen: the menu asks the game for it (go(2)) when the selector has rested on the row for
 * TRAIN_SKILL_DWELL_MS (350), keeps its own list on the layer, and the render thread shrinks the table's draws into the panel's place
 * (train_menu_skill). Moving off the row presses Circle for the game (its list comes back, hidden as always). */
volatile int g_sk = 0;               /* 0 no; 1 looked at from the list; 2 in use (the pad is the game's, Circle and Start are ours); 3 being closed */
bool g_sk_away = false;              /* the game's list has left since the table was asked for */
bool g_sk_close = false;             /* when the list is back: close the menu */
bool g_sk_enter = false;             /* a Cross while the table was being closed: done on the row the selector is on when the list is back */
unsigned long long g_sk_left_at = 0, g_sk_close_at = 0, g_cat_since = 0;
volatile unsigned long long g_sk_seen = 0;   /* render thread: when the table's frame was last drawn */
uint16_t g_sk_mask = 0;              /* buttons held when the table was entered: not the game's until let go */
int g_sk_fail = 0;                   /* times the table did not come: after two, not asked for again in this pause */
/* THE MERGED CATEGORY (the maintainer 2026-12-10): the Skill table is a row of the right window. Cross asks the game for it; our window stays
 * until the table's first frame is drawn (g_sk_shown), so nothing empty shows in between; Circle closes the table and the window with its
 * rows is back. The "looked at" state (1) is not used there. */
bool g_sk_shown = false;             /* the table has been drawn since it was asked for (pad thread's note of g_sk_seen) */
bool g_force_cross = false;          /* a Cross pressed while the table was closing: done when the list is back */
/* THE GAME'S YES / NO BOX OVER THE RIGHT WINDOW (the maintainer 2026-12-10: "have the yes/no window show over the right window in the middle
 * of it without closing the whole menu"). Cross on Re-select character(s), Return to main menu (and Restart in a ghost match) asks the
 * game for that row as always; our windows and the cover stay, the render thread moves the game's own box over the right window
 * (train_menu_skill), and the pad is the game's while its box is up. No = the list is back and the windows are as they were; Yes = the
 * game leaves the fight and the windows go. TRAIN_YESNO_BOX=0: the menu makes way for the box as before. */
volatile int g_yn = 0;               /* 0 no; 1 the row is asked of the game; 2 its box is up; 3 Yes was pressed in it: our windows are gone, the box keeps its place */
int g_yn_row0 = 0, g_yn_row = 0;     /* the box's selected row when it came up (the game puts it on No) and now */
uint16_t g_yn_prev = 0;              /* the buttons of the last poll that went to the box */
uint16_t g_yn_mask = 0;              /* buttons held when the row was asked for: not the game's until let go */
unsigned long long g_yn_gone = 0;    /* since when the pause info has read "no pause" with the box up */
volatile unsigned long long g_yn_seen = 0;   /* render thread: when the box (with its words) was last drawn */
volatile float g_yn_fr[4] = { 0, 0, 0, 0 };  /* render thread: its frame (clip space) */
int g_yn_hole[4] = { 0, 0, 0, 0 };   /* pad thread: the place left clear on the layer for it (w 0: none) */
float g_yn_hole_at[2] = { 0, 0 };    /* pad thread: the frame's left and top (clip space) that place was made for */
/* The box is drawn only where the layer has room for it (the maintainer 2026-12-12: while it came in it showed under our window, and in
 * front only once it was all there). The room and the box come in the same picture: the pad thread puts the layer up whole and says
 * where the room goes (g_yn_show 1: g_yn_cut in layer pixels, for a frame whose left and top are g_yn_show_at); the render thread, at
 * the first piece of the box's next frame, clears that place itself and shows the box from that frame on (g_yn_show 2). Until then, and
 * whenever the frame is another one (the frames in which the pause list's frame turns into the box's and back), the box's draws are
 * hidden. A layer drawn again while the box shows gets its room at once. Closing goes the same way round (a test run: the layer
 * put up whole by the pad thread showed the box under the window for a picture): the pad thread only asks (g_yn_show 3) and waits with
 * its whole layer; the render thread, at the start of its next frame, fills the room from the pictures on the layer and hides the box
 * from that frame on (g_yn_show 0). No frame within 120 ms: the pad thread goes on by itself. g_yn_mu: the layer's whole drawing with
 * its say (pad thread) and the render thread's clearing and filling never cross. */
volatile int g_yn_show = 0; volatile float g_yn_show_at[2] = { 0, 0 }; volatile int g_yn_cut[4] = { 0, 0, 0, 0 };
std::mutex& g_yn_mu = *new std::mutex;   /* FIX (review): never destroyed (as PaintShared below): the render thread may still take it in a HUD draw while exit() runs */
unsigned long long g_yn_close_at = 0;   /* when the closing was asked (g_yn_show 3) */
volatile unsigned g_layer_gen = 0;   /* the layer's edit count after our last drawing */
unsigned long long g_yn_closing = 0; /* pad thread: when No was pressed in the box (the place is closed at once; 0: not) */
/* Yes in the box (the maintainer 2026-12-12: "the whole Training Menu would stay and fade like the Yes/No window does"): the game fades
 * the fight to black with its box still up (a test run: from about 250 ms after the press, a second long, then black until
 * the pause ends near 1.9 s). Our windows stay as they are, without the pad, and the layer's colour follows the game's fader
 * (jsp_overlay_dim), 16 steps to black. g_yn_fade: 0 not fading, else the layer's light now, 1..256 (pad thread). */
int g_yn_fade = 0; unsigned long long g_yn_fade_at = 0, g_yn_black_at = 0;
bool g_yn_quiet = false;             /* the pending box is Quick Select's (feat_training_swap.cpp answers it): it gets no room on the layer and is not
                                      * drawn; the windows stay and fade to black with the game after its Yes */
bool yn_fade_on() { static const bool v = envi("TRAIN_YESNO_FADE", 1) != 0; return v && jsp_overlay_dim; }
/* the game's screen fader: G2 = *(0x00953584), F = *(G2 + 0x58), its level at F + 4 (0 clear .. 1 black); -1: not readable */
float fader_level()
{
    const uint32_t g2 = vm_read32(0x00953584u);
    if (g2 < 0x10000u || g2 >= 0x30000000u) return -1.0f;
    const uint32_t f = vm_read32(g2 + 0x58);
    if (f < 0x10000u || f >= 0x30000000u) return -1.0f;
    const uint32_t u = vm_read32(f + 4); float v; std::memcpy(&v, &u, 4);
    return (v >= 0.0f && v <= 1.001f) ? v : -1.0f;
}
/* pad thread, every poll after Yes: the layer one step darker when the fader has gone that far */
void hide_windows(const char* why);
void yn_fade_tick(unsigned long long now)
{
    if (!g_yn_fade) return;
    float lv = fader_level();
    if (lv < 0.0f) lv = std::clamp(float((long long)(now - g_yn_fade_at) - 250) / 1000.0f, 0.0f, 1.0f);   /* no fader: by the clock */
    static float said = -1.0f;
    if (logon() && std::fabs(lv - said) >= 0.02f) { said = lv; std::printf("[trainmenu] after Yes: fader %.3f at +%llu ms (layer light %d)\n", lv, now - g_yn_fade_at, g_yn_fade); std::fflush(stdout); }
    const int want = std::max(0, 256 - int(lv * 16.0f + 0.5f) * 16);   /* 16 steps */
    /* black for 200 ms: the windows go now, unseen. Not at once: the picture shown is a frame or two behind the fader (a test run:
     * the fight at its last light without the windows); not later: the fader is on its way back, 0.967, before the
     * pause is over (a test run), and black windows would stand over the next screen coming in */
    if (g_yn_black_at && now - g_yn_black_at >= 200) { g_yn_black_at = 0; hide_windows("faded to black with the game"); return; }
    if (want >= g_yn_fade || !layer_free() || !jsp_overlay_active()) return;
    if (jsp_overlay_dim(want * 256 / g_yn_fade)) { g_yn_fade = std::max(want, 1); if (jsp_overlay_gen) g_layer_gen = jsp_overlay_gen(); }
    if (!want && !g_yn_black_at) g_yn_black_at = now;
}

/* ---- drawing: three pictures (left window, right window, guide strip) painted from the game's art when what they show changes, then put on
 * the overlay layer in the 1280 x 720 layout space (stretched to the output). A paint is about 20-30 ms on the desk (train_skin_test); a
 * re-blit of the cached pictures is a copy. ---- */
struct Cached { std::string key; jptskin::Pic pic; };
/* g_pl, g_pr, g_pg, g_ph and g_back / g_back_key (STYLE A: the back pictures) are the paint worker's caches: in PaintShared below */

/* STYLE A's pictures are painted at 1, 2 or 3 pixels per layout unit (1280 x 720), the one nearest the output's size: the words stay
 * sharp in a large window. TRAIN_MENU_SCALE=1..3 sets it; 0 (default) = from the output. */
int menu_scale()
{
    static const int forced = envi("TRAIN_MENU_SCALE", 0);
    if (forced >= 1 && forced <= 3) return forced;
    /* the back buffer's height: the layer's output size is the game's own 720 lines, drawn RES_SCALE times as large (the backend's rule:
     * 1 to 4); at 4 the pictures are painted at 3 and stretched by a third, which a window up to 2160 lines high does not show */
    int w = 0, h = 0; jsp_overlay_output_size(&w, &h);
    const char* e = std::getenv("RES_SCALE"); float rs = e ? float(std::atof(e)) : 1.0f;
    if (!(rs >= 1.0f)) rs = 1.0f;
    if (rs > 4.0f) rs = 4.0f;
    const float bh = std::max(float(h), 720.0f * rs);
    return bh <= 800.0f ? 1 : bh <= 1500.0f ? 2 : 3;
}

jptskin::View make_view(const jptskin::Set& S)
{
    const std::vector<Cat>& cs = cats();
    if (g_cat >= (int)cs.size()) g_cat = 0;
    const Cat& cat = cs[(size_t)g_cat];
    jptskin::View v;
    v.cat = g_cat; v.focus = g_focus;
    if (jsp_ghost_menu_match && jsp_ghost_menu_match()) v.ltitle = "Ghost Match";   /* GT0: a standard match against a ghost */
    for (const Cat& c : cs) { v.cats.push_back(c.name); v.cat_game.push_back(c.game_row ? 1 : 0); }
    v.rtitle = cat.name; v.about = cat.about;
    const int n = (int)cat.opts.size();
    if (n) {
        if (g_row >= n) g_row = n - 1;
        if (g_row < g_scroll) g_scroll = g_row;
        const int rr = jptskin::right_rows(S);
        if (g_row >= g_scroll + rr) g_scroll = g_row - rr + 1;
    }
    v.sel = g_row; v.scroll = g_scroll;
    const int stars = train_opt_value(0, -1);
    static const char* const beh[4] = { "Stand", "Guard", "Jump", "Attack" };
    for (const Opt& o : cat.opts) {
        jptskin::Row r; r.label = o.label; r.kind = o.kind;
        switch (o.kind) {
        case K_STARS: r.stars = value_of(o.id); break;
        case K_BEHAVIOR: r.locked = stars > 0; r.value = r.locked ? "Fights" : beh[value_of(o.id) & 3]; break;   /* a fighting CPU has no dummy behaviour */
        case K_ACTION: if (o.id == V_RESET_SAVED && !train_opt_saved()) { r.value = "Nothing saved"; r.dim_value = true; } break;
        case jptskin::K_GAME: r.kind = K_ACTION; break;   /* one of the game's own rows: Cross + "Confirm" */
        case jptskin::K_QUICK: {   /* Quick Select: a pick with the value arrows, or Apply Changes (Cross) */
            const int qi = o.id - jptskin::V_QS0;
            if (o.id == jptskin::V_QS_APPLY) r.kind = K_ACTION; else { r.kind = K_ONOFF; r.value = tswap_text(qi); r.shrink = true; }
            break; }
        case K_GHOST: {
            const int gi = o.id - V_GHOST0, gk = jsp_ghost_menu_kind ? jsp_ghost_menu_kind(gi) : 0;
            const char* t = jsp_ghost_menu_value ? jsp_ghost_menu_value(gi) : nullptr; r.value = t ? t : "";
            if (gk == 1) r.kind = K_ACTION;          /* Cross + the row's word */
            else if (gk == 2) r.noarrows = true;     /* a read-only line */
            else if (gk == 3) r.locked = true;       /* locked (2 Players, offline only, ...) */
            break; }
        default: r.value = value_of(o.id) ? "On" : "Off"; break;
        }
        v.rows.push_back(r);
    }
    /* STYLE A: purple strips and a gold "Ghost" title on the Ghost screens; the help bar shows the category's line on the left */
    bool ghost_cat = false; for (const Opt& o : cat.opts) ghost_cat = ghost_cat || o.kind == K_GHOST;
    const bool gm = jsp_ghost_menu_match && jsp_ghost_menu_match();
    v.comic = (ghost_cat || gm) ? 5 : 0;
    v.gold = gm ? "Ghost Match" : ghost_cat ? "Ghost" : "";
    /* the maintainer 2026-12-10: every screen of ours has its own strip colour and its name as the title, in the titles' colours (the game's
     * own rows keep the red strips); the pictures are painted for the output's size, not stretched from 720p */
    if (S.style_a()) {
        v.px = menu_scale();
        v.title_heavy = true;
        if (g_sk && cat.game_row == 2) { v.skill = g_sk == 2 ? 2 : 1; if (g_sk == 2) v.focus = 1; }   /* the game's Skill table in the panel's place */
        else if (g_sk == 2 && g_sk_shown && !cat.game_row) v.skill = 2;                               /* ... asked for from the merged category's row: once it is drawn */
        if (g_yn_hole[2] > 0) { for (int i = 0; i < 4; i++) v.hole[i] = g_yn_hole[i]; v.focus = 2; }   /* the game's Yes / No box over the right window: both windows wait */
        if (!gm) { v.gold = cat.name; if (!cat.game_row) v.comic = jptskin::a_comic_for(cat.name, ghost_cat); }
    }
    /* GT1 (jsp_ghost_gt_panel2): the ghost's style tags right of the Ghost panel's header; the one-card explainer (first time, on the
     * "Fight <alias>" row, where GT0 shows it) as three lines in the help bar */
    jgt::Panel gp; bool have_gp = false;
    if (ghost_cat && jsp_ghost_gt_panel2) { jsp_ghost_gt_panel2(&gp); have_gp = true; }
    if (have_gp && !gp.tags.empty()) v.tags = jgt::tags_text(gp.tags);
    const bool card = have_gp && gp.explainer_due && !gm && g_focus == 1 && g_row == 0 && n && cat.opts[0].kind == K_GHOST;
    if (g_focus == 0) v.help = cat.about;
    if (g_focus == 1 && n) {
        const Opt& so = cat.opts[(size_t)g_row];
        v.help = so.help;
        if (so.kind == K_GHOST && jsp_ghost_menu_help) { const char* h = jsp_ghost_menu_help(so.id - V_GHOST0); if (h) v.help = h; }   /* GT0: live */
        if (card && S.style_a()) v.help = std::string(jgt::kExplain[0]) + "\n" + jgt::kExplain[1] + "\n" + jgt::kExplain[2];   /* the card (it is marked seen by GT0) */
    }
    /* the game's guide strip: its glyphs and its words (Confirm, Back, Switch, Close menu) */
    const std::string confirm = S.word("BUT_000", "Confirm"), back = S.word("BUT_013", "Back"), sw = S.word("BUT_045", "Switch"), close = S.word("PAU_000", "Close menu");
    if (g_focus == 0) v.guide = { { jpart::PG_CROSS, -1, confirm }, { jpart::PG_CIRCLE, -1, close } };
    else if (n && (cat.opts[(size_t)g_row].kind == K_ACTION || cat.opts[(size_t)g_row].kind == jptskin::K_GAME || (cat.opts[(size_t)g_row].kind == jptskin::K_QUICK && cat.opts[(size_t)g_row].id == jptskin::V_QS_APPLY) || (cat.opts[(size_t)g_row].kind == K_GHOST && jsp_ghost_menu_kind && jsp_ghost_menu_kind(cat.opts[(size_t)g_row].id - V_GHOST0) == 1))) v.guide = { { jpart::PG_CROSS, -1, confirm }, { jpart::PG_CIRCLE, -1, back } };
    else v.guide = { { jpart::PG_LEFT, jpart::PG_RIGHT, sw }, { jpart::PG_CIRCLE, -1, back } };
    if (v.skill == 2) { v.guide = { { jpart::PG_CIRCLE, -1, back } }; v.help = "Up and Down scroll the list. L1 and R1 change the page."; }   /* the Skill table in use: Circle goes back to the list */
    if (g_focus == 1 && n && cat.opts[(size_t)g_row].kind == K_GHOST && jsp_ghost_menu_keys) v.extra_keys = jsp_ghost_menu_keys(cat.opts[(size_t)g_row].id - V_GHOST0);   /* creative control */
    return v;
}

/* GT1 (the owner's "3 presses or fewer" first flow, asked by gt0): the first pause of the session in a Training fight opens on the Ghost
 * category with its first row ("Fight <alias> (Level)") selected, when a ghost can be fought: Start, Cross, Cross on the game's Restart box.
 * Every later pause opens as before. TRAIN_MENU_GHOST_FIRST=0 turns it off. */
void first_open_ghost()
{
    static bool done = false;
    if (done || !jsp_tr_active()) return;
    done = true;
    if (envi("TRAIN_MENU_GHOST_FIRST", 1) == 0 || !jsp_ghost_gt_panel2 || (jsp_ghost_menu_match && jsp_ghost_menu_match())) return;
    jgt::Panel p; jsp_ghost_gt_panel2(&p);
    if (p.fight_label.empty()) return;   /* no ghost that can be fought */
    const std::vector<Cat>& cs = cats();
    for (size_t i = 0; i < cs.size(); i++) {
        if (cs[i].opts.empty() || cs[i].opts[0].kind != K_GHOST) continue;
        g_cat = (int)i; g_focus = 1; g_row = 0; g_scroll = 0;
        std::printf("[trainmenu] first pause: opens on the ghost row \"%s\"\n", p.fight_label.c_str()); std::fflush(stdout);
        return;
    }
}

/* FIX (review M2, in-game run "after" 2026-11-29: 16-47 ms per view change on the pad-read thread on a busy PC): the pictures are painted
 * on a worker thread. draw() builds the view (game hooks: pad thread), hands it over and blits the newest finished pictures; the pad
 * read never waits for a paint. The worker keeps the per-picture caches (g_pl ... above). */
struct Ready { std::vector<jptskin::Pic> back; jptskin::Pic l, r, h, g; bool a = false;
               std::shared_ptr<const jptskin::FrameA> fa; };   /* STYLE A: the frame as kept sprites (jsp_train_skin.h frame_a), g = the guide strip */
/* FIX (review S1): everything the detached worker touches lives in one object that is never destroyed : the port leaves through exit(), and the statics are torn down while a paint may still be running. */
struct PaintShared {
    Cached pl, pr, pg, ph;
    std::vector<jptskin::Pic> back; std::string back_key;
    jptskin::Sprites sprites; std::shared_ptr<const jptskin::FrameA> fa;   /* STYLE A: the worker's sprite store and its last frame */
    std::mutex mu; std::condition_variable cv;
    std::shared_ptr<const jptskin::View> pending;            /* the newest view to paint (older ones are skipped) */
    std::shared_ptr<const Ready> ready;                      /* the newest painted pictures */
    /* GHOST WORKSHOP: its own view and pictures (the same worker paints them) */
    std::shared_ptr<const struct WsReady> ws_ready; std::shared_ptr<const jptskin::WsView> ws_pending; unsigned long long ws_gen = 0;
    Cached wcard, wpanel, wsel, whelp, wguide, wtoast; std::vector<jptskin::Pic> wback; std::string wdlg_key;
    std::vector<jptskin::Pic> wdlg, wdlg_in; std::shared_ptr<const jptskin::WsSprites> wspr;
};
/* the Workshop's painted pictures; dialog: the card / setup step with its numbers counting up (6 frames, count 0..1), dialog_in: its
 * scale-in (4 frames); geom: where everything is */
struct WsReady { std::vector<jptskin::Pic> back; jptskin::Pic card, panel, sel, help, guide, toast; std::vector<jptskin::Pic> dialog, dialog_in; std::string dlg_key, toast_text;
                 jptskin::WsGeom geom; std::shared_ptr<const jptskin::WsSprites> spr; std::shared_ptr<const jptskin::WsView> view; };
PaintShared& g_ps = *new PaintShared;   // never freed (see above)
Cached &g_pl = g_ps.pl, &g_pr = g_ps.pr, &g_pg = g_ps.pg, &g_ph = g_ps.ph;
std::vector<jptskin::Pic>& g_back = g_ps.back; std::string& g_back_key = g_ps.back_key;
std::mutex& g_pmu = g_ps.mu; std::condition_variable& g_pcv = g_ps.cv;
std::shared_ptr<const jptskin::View>& g_pending = g_ps.pending;
std::shared_ptr<const Ready>& g_ready = g_ps.ready;
unsigned long long g_ready_gen = 0, g_blit_gen = 0, g_clear_gen = 0;
bool g_worker = false;

/* ---- GHOST WORKSHOP: the worker's half (paints; jsp_train_skin.h GHOST WORKSHOP) ---- */
/* the Training menu's guide strip in the Workshop's glyph numbers, plus a ghost row's extra buttons */
std::vector<jptskin::WsKey> guide_keys(const jptskin::View& v)
{
    std::vector<jptskin::WsKey> k;
    for (const jpskin::Guide& g : v.guide) {
        const int gl = g.glyph == jpart::PG_CROSS ? 0 : g.glyph == jpart::PG_CIRCLE ? 1 : (g.glyph == jpart::PG_UP || g.glyph == jpart::PG_DOWN) ? 2 : 3;
        if (gl == 1) {   /* the extra buttons before Back */
            if (v.extra_keys & jgt::kKeyTriangle) k.push_back({ 5, "Why?" });
            if (v.extra_keys & jgt::kKeySquare) k.push_back({ 4, "Use suggested" });
            if (v.extra_keys & jgt::kKeySelect) k.push_back({ 6, "Reset" });
        }
        k.push_back({ gl, g.s });
    }
    return k;
}
/* the dialog's frames: its numbers counting up, and its scale-in (from the first) */
constexpr int kDlgCount = 6, kDlgIn = 4;
void paint_ws(const jptskin::Set& S, const std::shared_ptr<const jptskin::WsView>& wv, unsigned long long cg)
{
    PaintShared& P = g_ps; const jptskin::WsView& v = *wv;
    LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
    if (!P.wspr) P.wspr = std::make_shared<const jptskin::WsSprites>(jptskin::ws_sprites(S));
    if (P.wback.empty()) P.wback = jptskin::paint_ws_back(S, v);
    { const std::string k = v.key_card(); if (k != P.wcard.key) { P.wcard.pic = jptskin::paint_ws_card(S, v); P.wcard.key = k; } }
    { const std::string k = v.key_panel(); if (k != P.wpanel.key) { P.wpanel.pic = jptskin::paint_ws_panel(S, v); P.wpanel.key = k; }
      if (k != P.wsel.key) { P.wsel.pic = jptskin::paint_ws_sel_row(S, v); P.wsel.key = k; } }   /* the selected row's words over the cursor sweep (lane 5b) */
    { const std::string k = v.help; if (k != P.whelp.key || P.whelp.pic.px.empty()) { P.whelp.pic = jptskin::paint_ws_help(S, v.help); P.whelp.key = k; } }
    { std::string k; for (const jptskin::WsKey& w : v.keys) k += std::to_string(w.glyph) + w.word + '\x1f';
      if (k != P.wguide.key) { P.wguide.pic = jptskin::paint_ws_guide(S, v.keys); P.wguide.key = k; } }
    { const std::string& k = v.toast; if (k != P.wtoast.key) { P.wtoast.pic = k.empty() ? jptskin::Pic() : jptskin::paint_ws_toast(S, k); P.wtoast.key = k; } }
    const bool dlg = v.screen == jgw::kScrWhy || v.screen == jgw::kScrProgress || v.screen == jgw::kScrSetup;
    { const std::string k = dlg ? v.key_dialog() : std::string();
      if (k != P.wdlg_key) {
          P.wdlg.clear(); P.wdlg_in.clear();
          if (dlg) {
              for (int i = 0; i < kDlgCount; i++) P.wdlg.push_back(jptskin::paint_ws_dialog(S, v, float(i) / float(kDlgCount - 1)));
              static const float sc[kDlgIn] = { 0.55f, 0.78f, 0.92f, 0.98f };
              if (!P.wdlg.empty() && !P.wdlg[0].px.empty()) for (float s : sc) P.wdlg_in.push_back(jptskin::scale_pic(P.wdlg[0], s));
          }
          P.wdlg_key = k; } }
    auto r = std::make_shared<WsReady>();
    r->back = P.wback; r->card = P.wcard.pic; r->panel = P.wpanel.pic; r->sel = P.wsel.pic; r->help = P.whelp.pic; r->guide = P.wguide.pic; r->toast = P.wtoast.pic; r->toast_text = v.toast;
    r->dialog = P.wdlg; r->dialog_in = P.wdlg_in; r->dlg_key = P.wdlg_key; r->geom = jptskin::ws_geom(S, v); r->spr = P.wspr; r->view = wv;
    QueryPerformanceCounter(&t1);
    { std::lock_guard<std::mutex> lk(g_pmu); if (cg == g_clear_gen) { P.ws_ready = r; P.ws_gen++; } }
    if (logon()) { std::printf("[trainmenu] workshop painted in %.1f ms (worker)\n", double(t1.QuadPart - t0.QuadPart) * 1000.0 / double(f.QuadPart)); std::fflush(stdout); }
}

/* the main menu's burning flame on the selected row (the maintainer 2026-12-10). TRAIN_MENU_FLAME=0: the still flame as before. Its pictures
 * change by a drawing of their rectangle alone, so the toolkit's layer must have jsp_overlay_begin_rect; without it the flame stands still. */
bool flame_on() { static const bool v = envi("TRAIN_MENU_FLAME", 1) != 0; return v; }
void paint_worker()
{
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        std::shared_ptr<const jptskin::View> pv; std::shared_ptr<const jptskin::WsView> wv; unsigned long long cg;
        { std::unique_lock<std::mutex> lk(g_pmu); g_pcv.wait(lk, [] { return g_pending != nullptr || g_ps.ws_pending != nullptr; });
          pv = g_pending; g_pending = nullptr; wv = g_ps.ws_pending; g_ps.ws_pending = nullptr; cg = g_clear_gen; }
        const jptskin::Set* S = tm_set();
        if (!S) continue;
        if (wv) paint_ws(*S, wv, cg);   /* GHOST WORKSHOP */
        if (!pv) continue;
        const jptskin::View& v = *pv;
        const bool a = S->style_a();
        LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
        std::shared_ptr<const jptskin::FrameA> fa;
        if (a) {   /* STYLE A: the frame as sprites (strips, title, help bar, list rows, the flame's pictures, panel); each is painted once */
            const int before = g_ps.sprites.painted;
            jptskin::FrameA F = jptskin::frame_a(*S, v, g_ps.sprites, flame_on());
            const bool same = g_ps.fa && jptskin::same_frame(*g_ps.fa, F);
            if (!same) g_ps.fa = std::make_shared<const jptskin::FrameA>(std::move(F));
            fa = g_ps.fa;
            if (logon() && g_ps.sprites.painted != before) { std::printf("[trainmenu] %d sprites painted (store %.0f MB, scale %d)\n", g_ps.sprites.painted - before, double(g_ps.sprites.bytes) / 1048576.0, v.px); std::fflush(stdout); }
        } else {
            { const std::string k = v.key_left(); if (k != g_pl.key) { g_pl.pic = jptskin::paint_left(*S, v); g_pl.key = k; } }
            { const std::string k = v.key_right(); if (k != g_pr.key) { g_pr.pic = jptskin::paint_right(*S, v); g_pr.key = k; } }
        }
        bool guide_new = false;
        { const std::string k = v.key_guide(); if (k != g_pg.key) {
            g_pg.pic = jptskin::Pic();
            if (a && v.extra_keys) g_pg.pic = jptskin::paint_ws_guide(*S, guide_keys(v));   /* a ghost row's Square / Triangle / Select (the Workshop's strip) */
            if (g_pg.pic.px.empty()) g_pg.pic = jptskin::paint_guide(*S, v);
            if (a && g_pg.pic.s != v.px) g_pg.pic = jptskin::repeat_pic(g_pg.pic, v.px);   /* the Workshop's strip is painted at 720p */
            g_pg.key = k; guide_new = true; } }
        QueryPerformanceCounter(&t1);
        {   /* the same pictures as the last time (the timed re-draw): nothing new to put on the layer */
            std::shared_ptr<const Ready> last; { std::lock_guard<std::mutex> lk(g_pmu); last = g_ready; }
            if (a && last && last->a && last->fa == fa && !guide_new) continue;
        }
        auto r = std::make_shared<Ready>();
        r->a = a; r->g = g_pg.pic; r->fa = fa;
        if (!a) { r->l = g_pl.pic; r->r = g_pr.pic; }
        { std::lock_guard<std::mutex> lk(g_pmu); if (cg == g_clear_gen) { g_ready = r; g_ready_gen++; } }   /* not for windows that went meanwhile */
        if (logon()) { std::printf("[trainmenu] painted in %.1f ms (worker)\n", double(t1.QuadPart - t0.QuadPart) * 1000.0 / double(f.QuadPart)); std::fflush(stdout); }
    }
}
/* STYLE A on the layer: the frame's sprites in order (the flame's picture `flame` and the panel selector's strength `sel` in their places),
 * then the guide strip. `part` 1: only the flame's rectangle is drawn again (jsp_overlay_begin_rect: the other sprites are cut to it), for
 * the flame's next picture; 2: only the selector's, for the next strength of its breath; 3: only `rect` (layer pixels; the caller holds
 * g_yn_mu): the Yes / No box's room filled again. */
/* the pictures of the layer's last whole drawing (g_yn_mu). FIX (review): never destroyed (as PaintShared above): the render thread
 * (yn_fill) may still blit them while exit() runs, and a destroyed one would free the pictures under that blit */
std::shared_ptr<const Ready>& g_layer_ready = *new std::shared_ptr<const Ready>;
bool compose_a(const std::shared_ptr<const Ready>& rp, int flame, int sel, int part, const int* rect = nullptr)
{
    const Ready& r = *rp; const jptskin::FrameA& F = *r.fa; const int K = F.px;
    std::unique_lock<std::mutex> yl(g_yn_mu, std::defer_lock);
    const bool want = F.hole[2] > 0 && F.hole[3] > 0 && jsp_overlay_begin_rect && F.hole[0] == g_yn_hole[0] && F.hole[1] == g_yn_hole[1] && F.hole[2] == g_yn_hole[2] && F.hole[3] == g_yn_hole[3];
    if (!part) {
        yl.lock();
        const int sh = g_yn_show;
        if (!want && (sh == 2 || sh == 3)) {   /* the box is on show in its room: the render thread closes it with its next frame (see g_yn_show) */
            const unsigned long long now = GetTickCount64();
            if (sh == 2) { g_yn_show = 3; g_yn_close_at = now; return false; }
            if (now - g_yn_close_at < 120) return false;
        }
    }
    if (part == 1) { if (!jsp_overlay_begin_rect || !jsp_overlay_begin_rect(F.flame_x * K, F.flame_y * K, jptskin::kAFlameW * K, jptskin::kAFlameH * K)) return false; }
    else if (part == 2) { if (!jsp_overlay_begin_rect || !jsp_overlay_begin_rect(F.sel_x * K, F.sel_y * K, (jptskin::kAPW - 36) * K, jptskin::kASelH * K)) return false; }
    else if (part == 3) { if (!rect || !jsp_overlay_begin_rect || !jsp_overlay_begin_rect(rect[0], rect[1], rect[2], rect[3])) return false; }
    else if (!jsp_overlay_begin(1280 * K, 720 * K)) return false;
    auto at = [K](const jptskin::Pic& p, int x, int y) {
        if (p.px.empty()) return;
        if (!p.light) { jsp_overlay_blit_rgba(x * K, y * K, p.w, p.h, p.px.data(), p.w * 4); return; }
        if (jsp_overlay_blit_premul) { jsp_overlay_blit_premul(x * K, y * K, p.w, p.h, p.px.data(), p.w * 4); return; }
        /* a toolkit without the light blit: the nearest plain picture (the light as its own cover) */
        static thread_local std::vector<uint8_t> t; t.resize(p.px.size());
        for (size_t i = 0; i + 3 < p.px.size(); i += 4) {
            const unsigned a = std::max(std::max(p.px[i], p.px[i + 1]), std::max(p.px[i + 2], p.px[i + 3]));
            for (int k = 0; k < 3; k++) t[i + k] = a ? uint8_t(p.px[i + k] * 255u / a) : 0;
            t[i + 3] = uint8_t(a);
        }
        jsp_overlay_blit_rgba(x * K, y * K, p.w, p.h, t.data(), p.w * 4);
    };
    for (size_t i = 0; i <= F.items.size(); i++) {
        if (int(i) == F.flame_at && !F.flames.empty()) at(*F.flames[size_t(flame) % F.flames.size()], F.flame_x, F.flame_y);
        if (int(i) == F.sel_at && !F.sels.empty()) at(*F.sels[size_t(sel) % F.sels.size()], F.sel_x, F.sel_y);
        if (i < F.items.size()) at(*F.items[i].pic, F.items[i].x, F.items[i].y);
    }
    at(r.g, r.g.x, r.g.y);
    jsp_overlay_end();
    /* the game's Yes / No box is under the layer: its place is cleared (see g_yn_show) */
    if (!part) {
        const int cut[4] = { F.hole[0] * K, F.hole[1] * K, F.hole[2] * K, F.hole[3] * K };
        g_layer_ready = rp;
        if (!want) g_yn_show = 0;   /* no room (or one made for a frame that is no longer the box's): no box */
        else if (g_yn_show == 2 && cut[0] == g_yn_cut[0] && cut[1] == g_yn_cut[1] && cut[2] == g_yn_cut[2] && cut[3] == g_yn_cut[3]) {
            if (jsp_overlay_begin_rect(cut[0], cut[1], cut[2], cut[3])) jsp_overlay_end(); else g_yn_show = 0;   /* the box is on show: its room stays */
        } else { for (int i = 0; i < 4; i++) g_yn_cut[i] = cut[i]; g_yn_show_at[0] = g_yn_hole_at[0]; g_yn_show_at[1] = g_yn_hole_at[1]; g_yn_show = 1; }
    }
    return true;
}
int flame_now(unsigned long long now, const jptskin::FrameA& F) { return F.flames.empty() ? 0 : int((now / jptskin::kAFlameMs) % F.flames.size()); }
/* the panel selector's breath (the maintainer 2026-12-12: as the Pause Menu's selector). TRAIN_MENU_BREATH=0: it stays at its full light. */
int sel_now(unsigned long long now) { static const bool on = envi("TRAIN_MENU_BREATH", 1) != 0; return on ? jptskin::a_sel_step(now) : jptskin::kASelN - 1; }
int g_flame_shown = -1, g_sel_shown = -1;   /* the flame's picture and the selector's strength on the layer */
/* the newest finished pictures on the overlay layer (pad thread) */
void blit_ready()
{
    std::shared_ptr<const Ready> r; unsigned long long gen;
    { std::lock_guard<std::mutex> lk(g_pmu); r = g_ready; gen = g_ready_gen; }
    if (!r || !layer_free()) return;
    const unsigned long long now = GetTickCount64();
    if (r->a && r->fa) {
        LARGE_INTEGER f, t0, t1; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0);
        const int fl = flame_now(now, *r->fa), se = sel_now(now);
        if (!compose_a(r, fl, se, 0)) return;
        g_flame_shown = fl; g_sel_shown = se;
        QueryPerformanceCounter(&t1);
        if (logon()) { static int said = 0; const double ms = double(t1.QuadPart - t0.QuadPart) * 1000.0 / double(f.QuadPart);
                       if (said < 40 || ms > 20.0) { said++; std::printf("[trainmenu] on the layer in %.1f ms (%zu sprites, scale %d)\n", ms, r->fa->items.size(), r->fa->px); std::fflush(stdout); } }
    } else {
        if (!jsp_overlay_begin(1280, 720)) return;
        auto blit = [](const jptskin::Pic& p) { if (!p.px.empty()) jsp_overlay_blit_rgba(p.x, p.y, p.w, p.h, p.px.data(), p.w * 4); };
        for (const jptskin::Pic* p : { &r->l, &r->r, &r->g }) blit(*p);
        jsp_overlay_end();
    }
    g_layer_gen = jsp_overlay_gen ? jsp_overlay_gen() : 0;
    g_blit_gen = gen; g_drawn_at = now;
}
/* between view changes (pad thread, every poll): the flame's next picture; and whether the layer still shows our last drawing (then the
 * timed re-draw has nothing to do: it is there for a layer another user drew on or closed) */
bool layer_ours() { return jsp_overlay_gen && jsp_overlay_active() && jsp_overlay_gen() == g_layer_gen; }
void flame_tick(unsigned long long now)
{
    std::shared_ptr<const Ready> r; { std::lock_guard<std::mutex> lk(g_pmu); r = g_ready; }
    if (!r || !r->a || !r->fa || !layer_free() || !layer_ours()) return;
    const int fl = flame_now(now, *r->fa), se = sel_now(now);
    if (!r->fa->flames.empty() && fl != g_flame_shown && compose_a(r, fl, g_sel_shown, 1)) { g_flame_shown = fl; g_layer_gen = jsp_overlay_gen(); }
    if (!r->fa->sels.empty() && se != g_sel_shown && layer_ours() && compose_a(r, g_flame_shown, se, 2)) { g_sel_shown = se; g_layer_gen = jsp_overlay_gen(); }
}
/* windows gone: nothing painted for them is shown again (the next pause waits for its own paint) */
void clear_ready() { { std::lock_guard<std::mutex> yl(g_yn_mu); g_layer_ready = nullptr; g_yn_show = 0; } std::lock_guard<std::mutex> lk(g_pmu); g_ready = nullptr; g_pending = nullptr; g_ps.ws_ready = nullptr; g_ps.ws_pending = nullptr; g_clear_gen++; }
void draw()
{
    const jptskin::Set* S = tm_set();
    if (!S) return;
    if (!layer_free()) { g_drawn_at = GetTickCount64(); return; }   /* another user has the layer: not drawn now, tried again with the next re-blit */
    auto v = std::make_shared<const jptskin::View>(make_view(*S));
    { std::lock_guard<std::mutex> lk(g_pmu);
      if (!g_worker) { g_worker = true; std::thread(paint_worker).detach(); }
      g_pending = v; }
    g_pcv.notify_one();
    /* what is ready now, unless the layer shows it already (the new view follows as soon as it is painted: train_menu_pad blits it on the
     * next poll) */
    bool fresh; { std::lock_guard<std::mutex> lk(g_pmu); fresh = g_ready_gen != g_blit_gen; }
    if (fresh || !layer_ours()) blit_ready();
}

/* the timed look at the live values while the layer still shows our drawing: the view goes to the worker, which publishes pictures only
 * when they differ from the ones on show */
void draw_view_only()
{
    const jptskin::Set* S = tm_set();
    if (!S || !layer_free()) return;
    auto v = std::make_shared<const jptskin::View>(make_view(*S));
    { std::lock_guard<std::mutex> lk(g_pmu);
      if (!g_worker) { g_worker = true; std::thread(paint_worker).detach(); }
      g_pending = v; }
    g_pcv.notify_one();
}
/* A Training fight began: the pictures of the menu's first page are painted now (the worker), so the first pause shows them at once.
 * For a large output the first paint takes a quarter of a second (a test run: 281 ms at scale 3). */
bool g_warm = false;
void warm_up()
{
    if (g_warm) return;
    const jptskin::Set* S = tm_set();
    if (!S || !S->style_a() || !jsp_tr_fight()) return;
    g_warm = true;
    draw_view_only();
}

void hide_windows(const char* why)
{
    if (jsp_ghost_menu_closed) jsp_ghost_menu_closed();   /* GT0: an unanswered consent question is a no */
    if (!g_shown) return;
    g_shown = false; clear_ready(); if (layer_free()) jsp_overlay_close();   /* another user's drawing is not ours to close (its begin() has replaced ours already) */
    if (logon()) { std::printf("[trainmenu] windows off (%s) at %llu\n", why, GetTickCount64()); std::fflush(stdout); }
}

/* put the game's hidden pause list on a row and press Cross there. The selector is written straight to the row
 * (walking there with Down presses took about a second); only if the game does not keep that, it is
 * walked with Down presses as before. */
void go(int game_row, const char* what)
{
    g_resume.until = 0;   /* a real leave: the next pause starts on the left */
    g_goal = game_row; g_final = false; g_asked = true; g_until = 0; g_next = GetTickCount64() + 40; g_sent = 0; g_tries = 0;
    g_asked_row = game_row; g_asked_at = GetTickCount64();
    if (game_row == 2 && g_owner == 1) { g_skill_mirror = true; g_skill_away = false; }   /* the Skill Table of a pause Player 2 opened */
    jsp_tr_pause_set_row(game_row);
    std::printf("[trainmenu] %s (the game's pause row %d) at %llu\n", what, game_row, GetTickCount64()); std::fflush(stdout);
}

/* ---- GHOST WORKSHOP: the pad thread's half (the view from the Model, the motion clock, the blits; design 10A.2) ----
 * Full pictures are painted on the worker only when what they show changes (10A.4); the motion is blits of those pictures and of the
 * sprites at moved positions or cut widths, every poll while something moves (at most one compose per 15 ms), so a frame costs a copy. */
constexpr double kFrame = 1000.0 / 60.0;   /* the design counts motion in 60 Hz frames */
inline double ease(double t) { t = t < 0 ? 0 : t > 1 ? 1 : t; return 1.0 - (1.0 - t) * (1.0 - t) * (1.0 - t); }   /* ease-out cubic */
inline double frames(unsigned long long now, unsigned long long at) { return now < at ? -1.0 : double(now - at) / kFrame; }
struct WsAnim {
    int gen = -1, toast_n = -1, setup_prev = 0; bool open = false, card_mode = false;
    std::shared_ptr<const jptskin::WsView> view;           /* the newest view built (the worker paints it) */
    unsigned long long open_at = 0, cursor_at = 0, dlg_at = 0, toast_at = 0, flip_at = 0, last_compose = 0;
    int cursor_row = -2; std::string dlg_seen, toast_seen;
    double meter_from = 0, meter_to = 0; unsigned long long meter_at = 0;
    struct Sl { double from = 0, to = 0; unsigned long long at = 0; int lit = 0; unsigned long long flash_at = 0, fire_at = 0; int flash_slot = -1; bool init = false, fired = false; } sl[jgh::kSliders];
    double bp_from[3] = {}, bp_to[3] = {}, be_from[3] = {}, be_to[3] = {}; unsigned long long bar_at = 0; std::string bar_sit;
};
WsAnim g_wa;
double eased(double from, double to, unsigned long long now, unsigned long long at, double nframes)
{
    const double t = frames(now, at);
    return t < 0 ? from : from + (to - from) * ease(t / nframes);
}
double meter_now(unsigned long long now) { return eased(g_wa.meter_from, g_wa.meter_to, now, g_wa.meter_at, g_wa.meter_from == 0 && g_wa.open_at == g_wa.meter_at ? 10.0 : 8.0); }
double slider_now(const WsAnim::Sl& s, unsigned long long now) { return eased(s.from, s.to, now, s.at, 8.0); }

/* the guide strip of the Workshop (design 10A.1): what the buttons do here */
std::vector<jptskin::WsKey> ws_keys(const jgw::Model& m)   /* the Model says which buttons work on this screen (host-tested) */
{
    std::vector<jptskin::WsKey> k;
    for (const jgw::Model::GuideKey& g : m.guide()) k.push_back({ g.glyph, g.word });
    return k;
}
/* the view from the Model (pad thread: the Model and the glue's Host are read here only) */
std::shared_ptr<const jptskin::WsView> ws_view(jgw::Model& m)
{
    auto v = std::make_shared<jptskin::WsView>();
    jgt::Panel p; if (jsp_ghost_gt_panel2) jsp_ghost_gt_panel2(&p);
    v->name = m.ghost_name(); v->tags = jgt::tags_text(p.tags); v->level = p.level; v->level_word = jgt::level_name(p.level);
    v->portrait = m.portrait(); v->costume = m.portrait_costume(); v->practice = !m.own(); v->still = m.still_you();
    for (int c = 0; c < m.cats(); c++) v->cats.push_back(m.cat_name(c));
    v->cat = m.sel_cat(); v->focus = m.focus(); v->rtitle = m.cat_name(m.sel_cat());
    const std::vector<int> rows = m.rows_of(m.sel_cat());
    for (int r : rows) {
        jptskin::WsRow w; w.label = m.label(r); w.value = m.value(r); w.kind = m.kind(r); w.type = m.row_type(r); w.sel = r == m.sel_row() && m.focus() == 1;
        w.keys = m.row_keys(r);
        const jgw::Model::Visual vi = m.visual(r);
        w.dim = vi.dim; w.step = vi.slider_step; w.sugg = vi.suggested; w.sugg_step = vi.suggested_step; w.floor_lo = vi.floor_lo; w.floor_hi = vi.floor_hi; w.meter = vi.meter;
        v->rows.push_back(w);
    }
    { int at = 0; for (size_t i = 0; i < rows.size(); i++) if (rows[i] == m.sel_row()) at = int(i);
      static int scroll = 0; v->show_bars = m.sel_cat() == jgw::kCatSimple; const int vis = jptskin::ws_visible_rows(*v);   /* 7 rows, or 5 with the bars */
      if (at < scroll) scroll = at; if (at >= scroll + vis) scroll = at - vis + 1; if (scroll > std::max(0, int(rows.size()) - vis)) scroll = std::max(0, int(rows.size()) - vis);
      v->scroll = scroll; }
    v->show_bars = m.sel_cat() == jgw::kCatSimple;
    if (v->show_bars) { const jgw::Model::Bars b = m.bars(); v->bars.ok = b.ok; v->bars.situation = b.situation; v->bars.n = b.n;
                        for (int i = 0; i < 3; i++) { v->bars.words[i] = jgw::bar_words(b, i); v->bars.plain[i] = b.plain[i]; v->bars.edited[i] = b.edited[i]; } }
    v->help = m.focus() == 0 ? std::string("Simple: style and three sliders. Suggested: tips from your own matches.") : m.help(m.sel_row());
    v->keys = ws_keys(m);
    v->screen = m.screen() == jgw::kScrProgress ? int(jgw::kScrWhy) : m.screen();   /* the rebuild progress card (screen 3) is drawn as the Why? card: m.card() in the dialog */
    if (v->screen == jgw::kScrWhy) { const jgw::Model::Card& c = m.card(); jptskin::WsCard& w = v->card;
        w.kind = c.kind; w.title = c.title; w.from = c.from; w.big_a = c.big_a; w.big_b = c.big_b; w.label_a = c.label_a; w.label_b = c.label_b;
        w.size_a = c.size_a; w.size_b = c.size_b; w.act1 = c.act1; w.act2 = c.act2; w.pa = c.pa; w.pb = c.pb; w.bars = c.bars; w.lines = c.lines; }
    if (v->screen == jgw::kScrSetup) { const jgw::Model::Setup s = m.setup(); jptskin::WsSetup& w = v->setup;
        w.step = s.step; w.steps = s.steps; w.title = s.title; w.body = s.body; w.body2 = s.body2; w.take = s.take; w.change = s.change; w.back = s.back; }
    v->toast = m.toast_text();
    return v;
}
/* what moved: start the motion of each piece that changed (called when the Model's gen moves) */
void ws_targets(const jgw::Model& m, const jptskin::WsView& v, unsigned long long now)
{
    WsAnim& a = g_wa;
    const bool opening = m.is_open() && !a.open;
    if (opening) { a.open_at = now; a.meter_from = 0; a.meter_to = v.still; a.meter_at = now; a.cursor_at = now; for (WsAnim::Sl& s : a.sl) s.init = false; a.bar_sit.clear(); }
    a.open = m.is_open();
    if (!opening && std::fabs(v.still - a.meter_to) > 1e-6) { a.meter_from = meter_now(now); a.meter_to = v.still; a.meter_at = now; }
    const int cr = v.focus == 1 ? m.sel_row() : -1;
    if (cr != a.cursor_row) { a.cursor_row = cr; a.cursor_at = now; }
    int stagger = 0;   /* "Use suggested / preset change: all sliders animate to their new steps one row after another (2 frames apart)" */
    for (const jptskin::WsRow& r : v.rows) {
        if (r.type != jgw::R_SLIDER) continue;
        int id = -1; for (int i = 0; i < m.rows() && id < 0; i++) if (m.row_type(i) == jgw::R_SLIDER && m.label(i) == r.label) id = m.row_slider(i);
        if (id < 0 || id >= jgh::kSliders) continue;
        WsAnim::Sl& s = a.sl[id];
        if (!s.init) { s.from = s.to = r.step; s.lit = r.step; s.at = now; s.init = true; s.fired = r.sugg && r.step == r.sugg_step; continue; }
        if (std::lround(s.to) != r.step) {
            s.from = slider_now(s, now); s.to = r.step; s.at = now + (unsigned long long)(stagger * 2 * kFrame); stagger++;
            s.fired = false;
        }
    }
    if (v.show_bars && v.bars.ok) {
        const bool same = v.bars.situation == a.bar_sit;
        for (int i = 0; i < 3; i++) {
            const double cp = same ? eased(a.bp_from[i], a.bp_to[i], now, a.bar_at, 8) : 0, ce = same ? eased(a.be_from[i], a.be_to[i], now, a.bar_at, 8) : 0;
            a.bp_from[i] = same ? cp : 0; a.be_from[i] = same ? ce : 0; a.bp_to[i] = v.bars.plain[i]; a.be_to[i] = v.bars.edited[i];
        }
        a.bar_at = now; a.bar_sit = v.bars.situation;   /* a new situation grows its bars from 0; a new edit eases them */
    }
    if (a.setup_prev > 0 && m.setup_step() == 0 && m.is_open()) a.flip_at = now;   /* the guided setup's last card reveals the ghost card */
    a.setup_prev = m.setup_step();
}
/* a picture cut to its first w columns (the overlay copies rows with the picture's own stride) */
void blit_cut(const jptskin::Pic& p, int x, int y, int w)
{
    if (p.px.empty() || w <= 0) return;
    jsp_overlay_blit_rgba(x, y, std::min(w, p.w), p.h, p.px.data(), p.w * 4);
}
void blit_at(const jptskin::Pic& p, int x, int y) { if (!p.px.empty()) jsp_overlay_blit_rgba(x, y, p.w, p.h, p.px.data(), p.w * 4); }
/* one frame; true while something still moves */
bool ws_compose(unsigned long long now)
{
    std::shared_ptr<const WsReady> rp; std::shared_ptr<const Ready> menu;
    { std::lock_guard<std::mutex> lk(g_pmu); rp = g_ps.ws_ready; menu = g_ready; }
    if (!rp || !rp->spr || !layer_free()) return rp == nullptr;   /* not painted yet: try again next poll */
    const WsReady& r = *rp; const jptskin::WsGeom& G = r.geom; const jptskin::WsSprites& sp = *r.spr; const jptskin::WsView& v = *r.view;
    WsAnim& a = g_wa;
    bool moving = false;
    /* the dialog and the toast start moving when their pictures are there */
    if (!r.dlg_key.empty() && r.dlg_key != a.dlg_seen) { a.dlg_seen = r.dlg_key; a.dlg_at = now; }
    if (r.dlg_key.empty()) a.dlg_seen.clear();
    if (!r.toast_text.empty() && r.toast_text != a.toast_seen && a.toast_at == 1) { a.toast_seen = r.toast_text; a.toast_at = now; }
    if (!jsp_overlay_begin(1280, 720)) return true;
    if (a.open) {
        const double fo = frames(now, a.open_at);
        const double strip = ease(fo / 8.0), slide = ease(fo / 6.0);
        moving |= fo < 10;
        for (const jptskin::Pic& p : r.back) blit_at(p, p.x, p.y + int((p.y < 360 ? -(p.y + p.h) : (720 - p.y)) * (1.0 - strip)));   /* comic strips slide in */
        /* the ghost card: slides from the left on open; flips (scale X 1 -> 0 -> 1) when the setup finished */
        const double ff = frames(now, a.flip_at);
        int cx = r.card.x - int((r.card.x + r.card.w) * (1.0 - slide));
        if (a.flip_at && ff >= 0 && ff < 10) { moving = true; const jptskin::Pic f = jptskin::scale_pic_x(r.card, float(std::fabs(std::cos(3.14159265 * ff / 10.0)))); blit_at(f, f.x, f.y); }
        else blit_at(r.card, cx, r.card.y);
        /* Original play: the meter fills from 0 when the Workshop opens, then eases to each new value */
        const double mv = meter_now(now); moving |= std::fabs(mv - a.meter_to) > 0.002;
        blit_at(sp.meter_track, G.meter.x + (cx - r.card.x), G.meter.y);
        blit_cut(sp.meter_fill, G.meter.x + (cx - r.card.x), G.meter.y, int(G.meter.w * std::clamp(mv, 0.0, 1.0) + 0.5));
        blit_at(r.panel, r.panel.x, r.panel.y);
        /* the cursor sweep grows left to right (6 frames) */
        for (size_t k = 0; k < G.row.size(); k++) {
            const int i = v.scroll + int(k);
            if (i >= int(v.rows.size())) break;
            const jptskin::WsRow& row = v.rows[size_t(i)];
            if (row.sel) { const double fc = frames(now, a.cursor_at); moving |= fc < 6; blit_cut(sp.cursor, G.row[k].x, G.row[k].y, int(G.row[k].w * ease(fc / 6.0) + 0.5));
                          blit_at(r.sel, r.sel.x, r.sel.y); }   /* its words again, over the sweep */
            /* a slider's chevrons: eased, one lit after another; a flash on the newest; a flame when it reaches the suggested step */
            if (row.type != jgw::R_SLIDER || k >= G.slot.size() || G.slot[k].size() < 7) continue;
            int id = -1; for (int s = 0; s < jgh::kSliders && id < 0; s++) if (g_wa.sl[s].init && jgw::slider_label(s) == row.label) id = s;
            WsAnim::Sl* s = id >= 0 ? &a.sl[id] : nullptr;
            const double shown = s ? slider_now(*s, now) : row.step;
            const int lit = int(std::lround(shown));
            if (s) {
                moving |= std::fabs(shown - s->to) > 0.01;
                if (lit != s->lit) { s->flash_slot = 3 + (std::abs(lit) > std::abs(s->lit) ? lit : s->lit); s->lit = lit; s->flash_at = now; }
                if (!s->fired && row.sugg && lit == row.sugg_step && std::fabs(shown - s->to) < 0.01 && s->to == row.sugg_step && row.sugg_step != 0) { s->fired = true; s->fire_at = now; }
            }
            for (int q = 0; q < 7; q++) {   /* lit / unlit per slot (lane 5b's rule), then the hollow suggested step over its slot */
                const jptskin::WsRect& R = G.slot[k][size_t(q)];
                blit_at(jptskin::ws_slot_lit(lit, q) ? sp.chev_on[q] : sp.chev_off[q], R.x, R.y);
            }
            if (row.sugg) { const int q = jptskin::ws_slot_of(row.sugg_step); if (!jptskin::ws_slot_lit(lit, q)) { const jptskin::WsRect& R = G.slot[k][size_t(q)]; blit_at(sp.chev_sugg[q], R.x, R.y); } }
            if (s && s->flash_slot >= 0 && s->flash_slot < 7) { const double fl = frames(now, s->flash_at); if (fl >= 0 && fl < 3) { moving = true; const jptskin::WsRect& R = G.slot[k][size_t(s->flash_slot)]; const jptskin::Pic& f = sp.flash[std::min(2, int(fl))]; blit_at(f, R.x + (R.w - f.w) / 2, R.y + (R.h - f.h) / 2); } }
            if (s && s->fire_at) { const double fl = frames(now, s->fire_at); if (fl >= 0 && fl < 6) { moving = true; const jptskin::WsRect& R = G.slot[k][size_t(jptskin::ws_slot_of(row.sugg_step))]; const jptskin::Pic& f = sp.fire[std::min(2, int(fl / 2))]; blit_at(f, R.x + (R.w - f.w) / 2, R.y + R.h - f.h); } }
        }
        /* "Preview": both fills are full-height sprites, so plain goes first and edited on top; they ease over 8 frames */
        if (v.show_bars && v.bars.ok) for (int i = 0; i < v.bars.n && i < 3; i++) {
            const jptskin::WsRect& B = G.bar[i];
            const double pp = eased(a.bp_from[i], a.bp_to[i], now, a.bar_at, 8), pe = eased(a.be_from[i], a.be_to[i], now, a.bar_at, 8);
            moving |= frames(now, a.bar_at) < 8;
            blit_at(sp.bar_track, B.x, B.y);
            blit_cut(sp.bar_plain, B.x, B.y, int(B.w * std::clamp(pp, 0.0, 1.0) + 0.5));
            blit_cut(sp.bar_edit, B.x, B.y, int(B.w * std::clamp(pe, 0.0, 1.0) + 0.5));
        }
        blit_at(r.help, r.help.x, r.help.y);
        blit_at(r.guide, r.guide.x, r.guide.y);
    } else if (menu) {   /* a Why? card from an after-match Advice row: the Training menu under it */
        if (menu->a) { for (const jptskin::Pic& p : menu->back) blit_at(p, p.x, p.y); blit_at(menu->h, menu->h.x, menu->h.y); }
        blit_at(menu->l, menu->l.x, menu->l.y); blit_at(menu->r, menu->r.x, menu->r.y);
        if (v.screen != 0) blit_at(r.guide, r.guide.x, r.guide.y); else blit_at(menu->g, menu->g.x, menu->g.y);
    }
    /* the dialog: scales in (the game's Free Battle box does, 6 frames), its two big numbers count up (10 frames) */
    if (v.screen != 0 && !r.dialog.empty()) {
        const double fd = frames(now, a.dlg_at);
        const int nin = int(r.dialog_in.size());
        if (fd >= 0 && fd < nin * 1.5 && nin) { const jptskin::Pic& p = r.dialog_in[size_t(std::min(nin - 1, int(fd / 1.5)))]; blit_at(p, p.x, p.y); moving = true; }
        else { const int ci = std::min(int(r.dialog.size()) - 1, int(std::max(0.0, fd - nin * 1.5) / 10.0 * double(r.dialog.size() - 1) + 0.5));
               const jptskin::Pic& p = r.dialog[size_t(ci)]; blit_at(p, p.x, p.y); moving |= ci < int(r.dialog.size()) - 1; }
    }
    /* the toast: slides down (4 frames), stays 2 s */
    if (!r.toast.px.empty() && a.toast_at > 1) {
        const double ft = frames(now, a.toast_at);
        if (ft >= 0 && ft * kFrame < 2000.0) { moving = true; blit_at(r.toast, r.toast.x, r.toast.y - int((r.toast.y + r.toast.h) * (1.0 - ease(ft / 4.0)))); }
    }
    jsp_overlay_end();
    a.last_compose = now; g_drawn_at = now;
    return moving;
}
/* the Model may be active: build its view when it changed, run the motion. Returns true when the Workshop owns the screen this poll. */
bool ws_poll(jgw::Model* m, unsigned long long now, bool force)
{
    const jptskin::Set* S = tm_set();
    if (!m || !S) return false;
    const int tn = m->toast_serial();
    if (tn != g_wa.toast_n) { const bool first = g_wa.toast_n < 0; g_wa.toast_n = tn; if (!first) { g_wa.toast_at = 1; g_wa.toast_seen.clear(); } }   /* 1: waiting for its picture */
    if (!m->active()) {
        if (g_wa.open || g_wa.card_mode) { g_wa.open = false; g_wa.card_mode = false; g_wa.gen = -1; force = true; }
        /* a toast from an after-match Advice row (Cross applied a ghost setting): shown over the menu */
        if (g_wa.toast_at == 1 || (g_wa.toast_at > 1 && frames(now, g_wa.toast_at) * kFrame < 2100.0)) {
            if (m->gen() != g_wa.gen) { g_wa.gen = m->gen(); g_wa.view = ws_view(*m); { std::lock_guard<std::mutex> lk(g_pmu); g_ps.ws_pending = g_wa.view; } g_pcv.notify_one(); }
            if (now - g_wa.last_compose >= 15) ws_compose(now);
            return true;
        }
        return false;
    }
    if (!jptskin::ws_ok(*S)) { std::printf("[trainmenu] Ghost Workshop: the game's Style A art is not all there; closed\n"); std::fflush(stdout); m->close(); return false; }
    g_wa.card_mode = !m->is_open();
    bool lost; { std::lock_guard<std::mutex> lk(g_pmu); lost = !g_ps.ws_ready && !g_ps.ws_pending; }   /* the windows went and came back: paint again */
    if (m->gen() != g_wa.gen || force || lost) {
        g_wa.gen = m->gen();
        g_wa.view = ws_view(*m);
        ws_targets(*m, *g_wa.view, now);
        { std::lock_guard<std::mutex> lk(g_pmu); if (!g_worker) { g_worker = true; std::thread(paint_worker).detach(); } g_ps.ws_pending = g_wa.view; }
        g_pcv.notify_one();
    }
    static bool moving = true; static unsigned long long seen_gen = 0;
    unsigned long long wg; { std::lock_guard<std::mutex> lk(g_pmu); wg = g_ps.ws_gen; }
    if (force || wg != seen_gen || (moving && now - g_wa.last_compose >= 15) || now - g_wa.last_compose >= kReblitMs) { seen_gen = wg; moving = ws_compose(now); }
    return true;
}
/* the pad: one press a poll, in the Workshop's own buttons (menu buttons, never the fight key config: design 10) */
jgw::Key ws_key(uint16_t pressed)
{
    static const struct { uint16_t b; jgw::Key k; } map[] = { { B_UP, jgw::kUp }, { B_DOWN, jgw::kDown }, { B_LEFT, jgw::kLeft }, { B_RIGHT, jgw::kRight },
        { B_CROSS, jgw::kCross }, { B_CIRCLE, jgw::kCircle }, { B_START, jgw::kStart }, { B_SQUARE, jgw::kSquare }, { B_TRIANGLE, jgw::kTriangle },
        { B_SELECT, jgw::kSelect }, { B_L1, jgw::kL1 }, { B_R1, jgw::kR1 } };
    for (const auto& e : map) if (pressed & e.b) return e.k;
    return jgw::Key(0);
}
}

/* 1: the two-window menu replaces the pause menu's Training settings row. 0 with the "Remastered menus" switch off (the default), in a
 * rollback run (the game's pause menu keeps its own Training settings row), with TRAIN_MENU=0, and when the player's disc copy did not give
 * every piece of the game's art (never a drawn stand-in). The rule is jps::train_menu_runs (host-tested). */
int train_menu_on(void)
{
    if (!remaster_on()) {
        static std::atomic<bool> said{ false };
        if (!said.exchange(true)) { std::printf("[trainmenu] Remastered menus off (REMASTER_MENUS=1 turns them on): the game's own Training pause menu\n"); std::fflush(stdout); }
        return 0;
    }
    if (!jps::train_menu_runs(true, enabled(), jsp_tr_session() != 0, 0)) return 0;
    jsp_train_art_start();
    return jps::train_menu_runs(true, true, false, g_tm_art.load(std::memory_order_acquire)) ? 1 : 0;
}

/* render thread: is this HUD draw the game's pause panel? (720p: x 432..848, y 192..528; the box is in -1..1, y up)
 * ASSUMPTION: the panel is told from other HUD draws only by that box, measured on screenshots at 1280 x 720. */
int train_menu_hide(const float* box)
{
    if (!g_cover) return 0;
    /* STYLE A (menu-a): the dark strip at y ~490 (x 445-835) that showed through the glass panels: a thin draw of the game's pause screen
     * whose quad reaches outside the box. The wide rule (TRAIN_MENU_HIDE_WIDE, default on) also hides thin draws centred in the box
     * (jsp_train_skin.h pause_hide). TRAIN_MENU_STRIP_LOG=1 logs (at most 60 per pause) every HUD draw over the panel's place that is
     * still drawn, so one run tells what is left. */
    static const bool wide = envi("TRAIN_MENU_HIDE_WIDE", 1) != 0, slog = envi("TRAIN_MENU_STRIP_LOG", 0) == 1;
    const int h = jptskin::pause_hide(box, wide);
    if (slog) {
        static int n = 0; static unsigned long long last = 0;
        const unsigned long long now = GetTickCount64();
        if (now - last > 3000) n = 0;   /* a new pause */
        last = now;
        if (n < 60 && (h == 2 || (!h && box[2] > -0.36f && box[0] < 0.36f && box[3] > -0.52f && box[1] < 0.52f))) {
            n++; std::printf("[trainmenu] strip: %s box x %.3f..%.3f y %.3f..%.3f\n", h == 2 ? "hidden by the wide rule" : "drawn", box[0], box[2], box[1], box[3]); std::fflush(stdout); }
    }
    return h ? 1 : 0;
}

/* ---- the game's Skill table in the right window ---- */
bool skill_box_on()
{
    static const bool on = envi("TRAIN_SKILL_BOX", 1) != 0;
    const jptskin::Set* S = tm_set();
    return on && S && S->style_a() && g_owner == 0 && g_sk_fail < 2 && !(jsp_ghost_menu_match && jsp_ghost_menu_match());
}
void skill_end(const char* why)
{
    if (g_sk && logon()) { std::printf("[trainmenu] the Skill table in the window: over (%s) at %llu\n", why, GetTickCount64()); std::fflush(stdout); }
    g_sk = 0; g_sk_away = false; g_sk_close = false; g_sk_enter = false; g_sk_left_at = 0; g_sk_close_at = 0; g_sk_mask = 0; g_cat_since = GetTickCount64();
    g_sk_shown = false;
}
void skill_begin(int state, uint16_t held, const char* what)
{
    g_sk_away = false; g_sk_close = false; g_sk_enter = false; g_sk_left_at = 0; g_sk_close_at = 0; g_sk_mask = held; g_sk_seen = 0;
    g_sk_shown = false;
    g_sk = state;
    go(2, what);
    draw();   /* the view without our panel */
}
void list_move(int d)
{
    if (g_focus == 1) {   /* the merged category: the selector is on a row of the right window */
        const std::vector<Cat>& cs = cats();
        const int m = g_cat < (int)cs.size() ? (int)cs[(size_t)g_cat].opts.size() : 0;
        if (m > 0) g_row = (g_row + m + d) % m;
        return;
    }
    const int n = (int)cats().size();
    if (n > 0) g_cat = (g_cat + n + d) % n;
    g_row = 0; g_scroll = 0; g_cat_since = GetTickCount64();
}
/* ---- the game's Yes / No box over the right window ---- */
bool yn_box_on()
{
    static const bool on = envi("TRAIN_YESNO_BOX", 1) != 0;
    const jptskin::Set* S = tm_set();
    return on && S && S->style_a() && g_owner == 0 && jsp_overlay_begin_rect;   /* the layer must be able to leave the box's place clear */
}
/* pad thread, every poll with a box pending: the place left clear follows what the render thread sees (the box with its words drawn in the
 * last 150 ms); a change is a new drawing */
void yn_tick(unsigned long long now)
{
    int h[4] = { 0, 0, 0, 0 }; float at[2] = { 0, 0 };
    const unsigned long long seen = g_yn_seen;
    /* No was pressed: the room is closed at once (the game plays its box out, unseen). Should the box still be there 600 ms later (a press
     * the game did not take), it is shown again. */
    static const unsigned long long back_ms = (unsigned long long)envi("TRAIN_YESNO_BACK_MS", 600);
    if (g_yn_closing && now - g_yn_closing >= back_ms) g_yn_closing = 0;
    if (g_yn == 2 && !g_yn_quiet && !g_yn_closing && seen && now - seen < 150) { const float fr[4] = { g_yn_fr[0], g_yn_fr[1], g_yn_fr[2], g_yn_fr[3] }; jptskin::yn_hole(fr, h); at[0] = fr[0]; at[1] = fr[3]; }
    if (h[0] == g_yn_hole[0] && h[1] == g_yn_hole[1] && h[2] == g_yn_hole[2] && h[3] == g_yn_hole[3]) return;
    for (int i = 0; i < 4; i++) g_yn_hole[i] = h[i];
    g_yn_hole_at[0] = at[0]; g_yn_hole_at[1] = at[1];
    draw();
}
void yn_end(const char* why)
{
    if (g_yn && logon()) { std::printf("[trainmenu] the Yes / No box over the window: over (%s) at %llu\n", why, GetTickCount64()); std::fflush(stdout); }
    const bool faded = g_yn_fade != 0 && g_yn_fade < 256;
    g_yn = 0; g_yn_mask = 0; g_yn_gone = 0; g_yn_seen = 0; g_yn_closing = 0; g_yn_fade = 0; g_yn_quiet = false;
    { std::lock_guard<std::mutex> yl(g_yn_mu); if (g_yn_show == 2) { g_yn_show = 3; g_yn_close_at = GetTickCount64(); } else if (g_yn_show == 1) g_yn_show = 0; }
    for (int i = 0; i < 4; i++) g_yn_hole[i] = 0;
    if (faded && g_shown) g_layer_gen = ~0u;   /* the layer is darkened: not ours as it is, so the next drawing puts it up whole again */
}
/* a view the worker has painted, the look at the live values, the flame's next picture (pad thread, a poll without a press) */
void upkeep(unsigned long long now)
{
    bool fresh; { std::lock_guard<std::mutex> lk(g_pmu); fresh = g_ready_gen != g_blit_gen; }
    if (fresh) blit_ready();
    else if (now - g_drawn_at >= kReblitMs) { if (layer_ours()) { g_drawn_at = now; draw_view_only(); } else draw(); }   /* live values are looked at again either way */
    else flame_tick(now);
}
/* render thread, for every HUD draw: the Skill table's draws come after the fight HUD's, from its frame's first piece (the only HUD draw
 * that reaches from the top of the window to far under the screen: y -1.978..0.867, at every step of its opening) to the end of the
 * HUD's frame; the next frame starts with the full-screen copy of the scene. Its own guide strip ("Back", y 628..667) is not drawn:
 * ours is on the layer. */
/* render thread, g_yn_mu held: the box's room on the layer is filled again from the pictures of the layer's last whole drawing; the box
 * is not shown from this frame on (a room without its box shows the fight through the window) */
void yn_fill(const char* why)
{
    if (g_yn == 3) { g_yn_show = 0; return; }   /* after Yes the layer is fading (or gone): the room stays, the picture under it is going black */
    const int cut[4] = { g_yn_cut[0], g_yn_cut[1], g_yn_cut[2], g_yn_cut[3] };
    bool ok = false;
    if (g_layer_ready && g_layer_ready->a && g_layer_ready->fa) { ok = compose_a(g_layer_ready, g_flame_shown, g_sel_shown, 3, cut); if (ok && jsp_overlay_gen) g_layer_gen = jsp_overlay_gen(); }
    g_yn_show = 0;
    if (logon()) { std::printf("[trainmenu] the Yes / No box: its room is filled with this frame (%s; %s), hidden from it on (%llu)\n", why, ok ? "done" : "no layer", GetTickCount64()); std::fflush(stdout); }
}
float train_menu_skill(const float* box, float* ax, float* ay)
{
    static bool in = false;
    /* the game's Yes / No box (g_yn): from its frame's first piece to the end of the HUD's frame every draw is moved over the right window.
     * Its frame is the first nine pieces; a frame with the box's words (34 draws for "Re-select your character?"; 20 and more count) is
     * noted for the pad thread, which makes room on the layer; until the layer has that room the box's draws are hidden, as are the two
     * or three frames in which the pause list's frame turns into the box's (frame pieces only, another corner). */
    static int yin = 0; static float yfr[4] = { 0, 0, 0, 0 };
    if (box[0] > -1.001f && box[0] < -0.999f && box[1] > -1.001f && box[1] < -0.999f && box[2] > 0.999f && box[2] < 1.001f && box[3] > 0.999f && box[3] < 1.001f) {
        if (yin >= 20) { for (int i = 0; i < 4; i++) g_yn_fr[i] = yfr[i]; g_yn_seen = GetTickCount64(); }
        /* the closing was asked, or no box was drawn since the full-screen draw before the last one (a frame may have two): the room is
         * filled with this frame, the box is not shown in it */
        static int yhad = 0; if (yin) yhad = 2; else if (yhad) yhad--;
        if (g_yn_show == 3 || (g_yn_show == 2 && !yhad)) { std::lock_guard<std::mutex> yl(g_yn_mu); if (g_yn_show == 3 || (g_yn_show == 2 && !yhad)) yn_fill(g_yn_show == 3 ? "asked" : "no box drawn"); }
        yin = 0; in = false; return 1.0f; }
    static bool yshow = false;
    const int yn = g_yn;
    if (yn || g_yn_show >= 2) {   /* also a box still on show after the pad thread's part is over (its room is closed with the next frame) */
        if (!yin && jptskin::yn_corner(box)) {
            yin = 1; for (int i = 0; i < 4; i++) yfr[i] = box[i];
            /* shown: the layer has room for a frame with this corner (made here, with the box's first frame over it), or our windows are
             * gone (Yes was pressed) */
            yshow = yn == 3 && !g_yn_quiet;   /* Quick Select's box is never shown */
            if (!yshow && g_yn_show) {
                std::lock_guard<std::mutex> yl(g_yn_mu);
                const int sh = g_yn_show;
                const bool same = std::fabs(box[0] - g_yn_show_at[0]) < 0.004f && std::fabs(box[3] - g_yn_show_at[1]) < 0.004f;
                /* the closing was asked since this frame began (the game draws its box after it has read the pad; a test run: a
                 * picture with the room and no box), or the frame is turning into the list's: not shown, so no room either */
                if (sh == 3 || (sh == 2 && !same)) yn_fill(sh == 3 ? "asked, at the box" : "the box's frame is another one");
                else if (sh && same) {
                    if (sh == 2) yshow = true;
                    else if (jsp_overlay_begin_rect && jsp_overlay_begin_rect(g_yn_cut[0], g_yn_cut[1], g_yn_cut[2], g_yn_cut[3])) {
                        jsp_overlay_end(); if (jsp_overlay_gen) g_layer_gen = jsp_overlay_gen();
                        g_yn_show = 2; yshow = true;
                        if (logon()) { std::printf("[trainmenu] the Yes / No box: its room is made with this frame, shown from it on (%llu)\n", GetTickCount64()); std::fflush(stdout); }
                    }
                }
            }
        }
        else if (yin) { if (yin < 9) { yfr[0] = std::min(yfr[0], box[0]); yfr[1] = std::min(yfr[1], box[1]); yfr[2] = std::max(yfr[2], box[2]); yfr[3] = std::max(yfr[3], box[3]); } yin++; }
        if (yin) {
            if (!yshow) { *ax = 8.0f; *ay = 8.0f; return 0.0001f; }
            *ax = jptskin::kAYnAX; *ay = jptskin::kAYnAY; return jptskin::kAYnS; }
    } else yin = 0;
    const int sk = g_sk;
    if (!sk) { in = false; return 1.0f; }
    if (!in && box[1] < -1.9f && box[1] > -2.05f && box[3] > 0.85f && box[3] < 0.885f) { in = true; g_sk_seen = GetTickCount64(); }
    if (!in) return 1.0f;
    if (sk == 3 || (box[3] < -0.70f && box[1] > -0.90f)) { *ax = 8.0f; *ay = 8.0f; return 0.0001f; }   /* being closed; its guide strip */
    *ax = jptskin::kASkillFX / 640.0f - 1.0f; *ay = 1.0f - jptskin::kASkillFY / 360.0f;
    return jptskin::kASkillS;
}
/* pad thread: Player 1's pad while the game's list is away and the table is (or is coming) up. 1 = the read is done. */
int skill_pad(unsigned long long now, uint16_t* b, uint16_t* lx, uint16_t* ly)
{
    const uint16_t raw = *b, rx = *lx, ry = *ly;
    uint16_t cur = raw;
    if (ry < 64) cur |= B_UP; else if (ry > 192) cur |= B_DOWN;
    if (rx < 64) cur |= B_LEFT; else if (rx > 192) cur |= B_RIGHT;
    *b = 0; *lx = 128; *ly = 128;
    if (g_goal) return 1;   /* a blink of the pause info while the hidden selector is walked: the Cross has not gone out yet */
    if (g_prev == 0xFFFF) g_prev = cur;
    const uint16_t pressed = (uint16_t)(cur & ~g_prev); g_prev = cur;
    if (!g_sk_away) { g_sk_away = true; g_sk_left_at = now; g_sent = 0;
        if (logon()) { std::printf("[trainmenu] the Skill table comes up in the right window (state %d) at %llu\n", (int)g_sk, now); std::fflush(stdout); } }
    /* the table is not drawn (the game did something else): the pad and the windows go the usual way */
    if (g_sk != 3 && now - g_sk_left_at > 1500 && now - g_sk_seen > 800) { g_sk_fail++; skill_end("the table is not drawn"); return 0; }
    if (g_sk == 2 && !g_sk_shown && g_sk_seen) { g_sk_shown = true; draw(); }   /* the table's first frame: our window makes way */
    if (g_sk == 1) {
        if (pressed & (B_UP | B_DOWN)) { list_move((pressed & B_UP) ? -1 : 1); g_sk = 3; draw(); }
        else if (pressed & (B_CIRCLE | B_START)) { g_sk = 3; g_sk_close = true; }
        else if (pressed & (B_CROSS | B_RIGHT)) { g_sk = 2; g_sk_mask = cur; draw(); }
    } else if (g_sk == 2) {
        g_sk_mask &= raw;
        if (pressed & B_CIRCLE) { if (g_focus == 1) { g_sk = 3; g_sk_shown = false; } else g_sk = 1; draw(); }   /* from a row of the right window: the table closes */
        else if (pressed & B_START) { g_sk = 3; g_sk_close = true; }
        else { *b = (uint16_t)(raw & ~(g_sk_mask | B_CIRCLE | B_START | B_SELECT)); *lx = rx; *ly = ry; }   /* the table is used as always */
    } else {
        if (pressed & (B_UP | B_DOWN)) { list_move((pressed & B_UP) ? -1 : 1); g_sk_enter = false; draw(); }
        else if (pressed & (B_CIRCLE | B_START)) g_sk_close = true;
        else if (pressed & B_CROSS) g_sk_enter = true;
    }
    if (g_sk == 3) {
        if (!g_sk_close_at) g_sk_close_at = now;
        /* Circle for the game until its list is back: 70 ms presses, 400 ms apart, not before its window has opened (it takes none then) */
        const unsigned long long t0 = g_sk_close_at > g_sk_left_at + 300 ? g_sk_close_at : g_sk_left_at + 300;
        if (now >= t0 && (now - t0) % 400 < 70) *b = B_CIRCLE;
        if (now - g_sk_close_at > 4000) { g_sk_fail++; skill_end("the list did not come back"); return 0; }
    }
    upkeep(now);
    return 1;
}

/* feat_training_swap.cpp: Quick Select has pressed Yes in the game's box (pad thread): the windows fade with the game from now on */
extern "C" void train_menu_quiet_yes(void)
{
    if (!g_yn || !g_yn_quiet || g_yn == 3) return;
    const unsigned long long now = GetTickCount64();
    g_yn = 3; g_yn_fade = 256; g_yn_fade_at = now; g_yn_black_at = 0;
    if (logon()) { std::printf("[trainmenu] Quick Select's Yes: the windows stay and fade with the game, from %llu\n", now); std::fflush(stdout); }
}
/* jsp_game.cpp game_pad_filter, before everything else of Training: 1 = the pad read is ours */
int train_menu_pad(uint32_t port, uint16_t* b, uint16_t* lx, uint16_t* ly)
{
    /* the menu off ("Remastered menus" off, the default, or TRAIN_MENU=0): the pad is the game's. The game's art is still read for the
     * Training key line, its messages and the readout (jsp_train_keyline_blit and the others above), which do not depend on the switch;
     * the main menu's first frame starts it too, unless the two-page Main Menu is off. */
    if (!enabled()) { if (jsp_tr_active() && !jsp_tr_session()) jsp_train_art_start(); return 0; }
    /* an online session or a re-run tick: the menu does nothing (it presses buttons for the game from the host's clock);
     * windows that are up go, the pad is the game's */
    if (jsp_tr_session()) { if (port == 0 && (g_shown || g_cover)) { hide_windows("an online session"); g_cover = false; g_goal = 0; g_sent = 0; g_owner = 0; g_owner_known = false; g_skill_mirror = false; } return 0; }
    /* the game's art not (yet) there: the pad is the game's and its own pause menu shows (with its Training settings row when the art
     * could not be read: train_menu_on 0). Read on a background thread from the main menu on; started here too (MENU_PAGES=0). */
    if (!tm_set()) { if (jsp_tr_active()) jsp_train_art_start(); return 0; }
    int depth = 0, row = 0;
    bool list_up = jsp_tr_active() && jsp_tr_pause_info(&depth, &row) && depth == 0;
    {   /* FIX (gt0 run g15): after the Results the list is the game's after-match list (View Replay on its row 3): left as the game's own */
        const bool fight = jsp_tr_fight() != 0;
        if (port == 0) g_after.tick(jsp_fight_end_state ? jsp_fight_end_state() : -1, fight);
        const bool after = list_up && g_after.list(fight);
        if (after) list_up = false;
        if (port == 0 && after != g_after_said) { g_after_said = after;
            if (after) { std::printf("[trainmenu] the game's after-match list is up: its own rows, no Training windows\n"); std::fflush(stdout); } }
    }
    const unsigned long long now = GetTickCount64();
    if (port < 2) {   /* whose Start came last, and Player 1's pad for the passing on */
        if ((*b & B_START) && !(g_start_prev[port] & B_START)) g_start_ms[port] = now;
        g_start_prev[port] = *b;
        if (port == 0) { g_p1_b = *b; g_p1_lx = *lx; g_p1_ly = *ly; }
    }
    if (g_skill_mirror && port == 0) {   /* over when the list is back after having been away, or after two minutes */
        static unsigned long long since = 0;
        if (!g_skill_away) since = now;
        if (!list_up) g_skill_away = true;
        else if (g_skill_away) { g_skill_mirror = false; g_skill_away = false; }
        if (g_skill_mirror && now - since > 120000) { g_skill_mirror = false; g_skill_away = false; }
    }
    if (!list_up) {
        if (port == 1 && g_owner == 1 && jsp_tr_active()) {
            /* one of the game's own screens of a pause that Player 2 opened: Player 1 answers it too */
            int d4 = 0, r4 = 0;
            if (g_skill_mirror || (jsp_tr_pause_info(&d4, &r4) && d4 >= 1)) {
                *b |= g_p1_b;
                if (g_p1_lx < 64 || g_p1_lx > 192) *lx = g_p1_lx;
                if (g_p1_ly < 64 || g_p1_ly > 192) *ly = g_p1_ly;
            }
        }
        if (port == 0) {
            if (!jsp_tr_active()) g_warm = false; else if (!g_shown && !g_cover) warm_up();
            if (g_sk) {   /* the game's Skill table in the right window: our windows stay, the pad is read here */
                if (!jsp_tr_active() || !g_shown) skill_end("Training is over");
                else if (skill_pad(now, b, lx, ly)) return 1;
            }
            if (g_yn) {   /* the game's Yes / No box over the right window: our windows stay, the pad is the game's */
                int dy = 0, ry = 0;
                if (!jsp_tr_active() || (!g_shown && g_yn != 3)) yn_end("Training is over");
                else if (jsp_tr_pause_info(&dy, &ry)) {
                    g_yn_gone = 0;
                    if (g_yn == 1) { g_yn = 2; g_goal = 0; g_sent = 0; g_yn_row0 = g_yn_row = ry; g_yn_prev = 0xFFFF;
                        if (logon()) { std::printf("[trainmenu] the Yes / No box is up over the right window (depth %d) at %llu\n", dy, now); std::fflush(stdout); } }
                    g_yn_mask &= *b; *b = (uint16_t)(*b & ~g_yn_mask);
                    if (g_yn == 3) yn_fade_tick(now);
                    if (g_yn == 2) {
                        if (ry != g_yn_row) { g_yn_row = ry; if (logon()) { std::printf("[trainmenu] the Yes / No box: row %d (it came up on %d)\n", ry, g_yn_row0); std::fflush(stdout); } }
                        /* Yes (Cross on the row the box did not come up on): the game fades the fight out with its box still up, for more than a
                         * second. Our windows stay and fade with it (yn_fade_tick; the box keeps its room). Without the layer's dim they go
                         * now, and the box keeps its place until the pause is over. A wrong guess costs little: with the list back the
                         * windows come up again. */
                        const bool cross = (*b & B_CROSS) && !(g_yn_prev & B_CROSS), circle = (*b & B_CIRCLE) && !(g_yn_prev & B_CIRCLE);
                        if (dy >= 1 && cross && ry != g_yn_row0 && !g_yn_quiet) {
                            g_yn = 3;
                            if (yn_fade_on() && g_yn_show == 2) { g_yn_fade = 256; g_yn_fade_at = now; g_yn_black_at = 0;
                                if (logon()) { std::printf("[trainmenu] Yes in the game's box: the windows stay and fade with it, from %llu\n", now); std::fflush(stdout); } }
                            else { for (int i = 0; i < 4; i++) g_yn_hole[i] = 0; hide_windows("Yes in the game's box"); }
                        } else {
                            /* No (Circle, or Cross on the row the box came up on): our window is whole again with the next drawing, and the box
                             * goes with it (the frames in which the game plays it out are not shown over the window) */
                            if (dy >= 1 && (circle || cross) && !g_yn_closing && g_yn_hole[2] > 0) { g_yn_closing = now;
                                { std::lock_guard<std::mutex> yl(g_yn_mu); if (g_yn_show == 2) { g_yn_show = 3; g_yn_close_at = now; } else if (g_yn_show == 1) g_yn_show = 0; }
                                if (logon()) { std::printf("[trainmenu] the Yes / No box: No pressed, the window is whole again at %llu\n", now); std::fflush(stdout); } }
                            yn_tick(now); upkeep(now);
                        }
                        g_yn_prev = *b;
                    }
                    return 0;   /* the box is answered as always */
                } else {   /* no pause: Yes (the game leaves the fight); a blink of one poll is not that */
                    if (!g_yn_gone) g_yn_gone = now;
                    if (now - g_yn_gone < 250) { *b = 0; *lx = 128; *ly = 128; if (g_yn != 3) { yn_tick(now); upkeep(now); } else yn_fade_tick(now); return 1; }
                    const bool faded = g_yn_fade != 0;
                    yn_end("Yes: the game goes on");
                    if (faded) hide_windows("the fight is left");
                }
            }
            /* The game plays its list out before its Yes / No box or the Skill table is up: for a few frames the old pause
             * list was drawn again. Our windows
             * and the cover stay for TRAIN_MENU_LEAVE_MS (default 280) after the list is left. */
            static const unsigned long long leave_ms = (unsigned long long)envi("TRAIN_MENU_LEAVE_MS", 280);
            if (g_shown || g_cover) {
                if (!g_left_at) { g_left_at = now;
                    if (logon()) { int d2 = -1, r2 = -1; const int up2 = jsp_tr_pause_info(&d2, &r2); std::printf("[trainmenu] the list is left (pause %d depth %d) at %llu\n", up2, d2, now); std::fflush(stdout); } }
                int d3 = 0, r3 = 0;
                const bool pause_gone = !jsp_tr_pause_info(&d3, &r3);   /* the Skill table (or the fight again): nothing of the list is drawn any more */
                /* FIX (GTUI in-game run 2026-11-29): with the windows up and no row asked of the game, the pause info can read "no pause" for
                 * one poll and then the list again. That blink took the windows down (the next poll put them up with the focus back on the
                 * left) and let that poll's press through to the hidden list (a Down moved it to "Skill table"; the next Circle closed the
                 * pause). Now "no pause" counts only when it lasts TRAIN_MENU_BLINK_MS (default 150) or when the menu asked the game for a
                 * row, and the presses of those polls stay ours. */
                /* FIX (gt0 run g4): on a loaded PC the blink outlasts 150 ms after almost every press; default 1000 ms now, and a re-show
                 * soon after keeps the focus window (g_resume, jsp_train_skin.h Resume) */
                static const unsigned long long blink_ms = (unsigned long long)envi("TRAIN_MENU_BLINK_MS", 1000);
                static const unsigned long long keep_ms = (unsigned long long)envi("TRAIN_MENU_KEEP_MS", 3000);
                if (!pause_gone) g_gone_since = 0; else if (!g_gone_since) g_gone_since = now;
                const bool gone = pause_gone && (g_asked || now - g_gone_since >= blink_ms);
                if (pause_gone && !gone && g_shown) { *b = 0; *lx = 128; *ly = 128; return 1; }   /* a blink: the windows stay, the press is not the game's */
                if (gone || (!pause_gone && now - g_left_at >= leave_ms)) {
                    if (g_shown) g_resume.lost(now, g_asked || g_goal || g_sent, g_focus, keep_ms);
                    hide_windows("the pause list is not up"); g_cover = false; g_left_at = 0; g_gone_since = 0; }
            }
            g_goal = 0; g_sent = 0; g_prev = 0xFFFF;
            { int d5 = 0, r5 = 0; if (!g_skill_mirror && !jsp_tr_pause_info(&d5, &r5)) { g_owner = 0; g_owner_known = false; } }   /* the fight goes on: no pause, nobody's */
            if (g_reset_after_close && !jsp_tr_pause_info(&depth, &row)) { train_opt_reset(g_reset_after_close); g_reset_after_close = 0; }
        }
        return 0;
    }
    g_left_at = 0; g_gone_since = 0;
    /* FIX (a test run): after a Yes in the game's Restart box (the Restart row of a ghost
     * match, or Start Ghost Match, which asks the game's Restart) the game's pause list reads as up again, on row 0, for about 1.1 s while
     * the match reloads, and our windows came back over the new match's start. A list on row 0 within 10 s of asking the game's Restart
     * (row 3) is that reload, not a pause: no windows, and the presses are not the game's. A pause opens on row 1, and after a No the
     * list comes back on the Restart row. The Restart row's own box (g_yn 3: the windows stayed and faded with the game) is answered
     * the same way: the box is over and the windows go, unseen at black (a test run). */
    if ((!g_shown || g_yn == 3) && row == 0 && g_asked_row == 3 && now - g_asked_at < 10000) {
        if (g_yn == 3) { yn_end("Yes: the match reloads"); hide_windows("the match reloads"); g_cover = false; }
        if (!g_reload_said) { g_reload_said = true; if (logon()) { std::printf("[trainmenu] the game's list on row 0 after its Restart: the match reloads, no windows (%llu)\n", now); std::fflush(stdout); } }
        *b = 0; *lx = 128; *ly = 128; return 1; }
    g_reload_said = false;
    if (port == 0 && !g_goal && !g_sent) g_asked = false;   /* the list is up and no row of the game's is pending */
    if (port != 0) {   /* the main pad drives the menu; what it sends to the game also goes out on Player 2's pad when the pause is Player 2's */
        *b = (port == 1 && g_owner == 1 && now < g_until) ? g_btn : (uint16_t)0; *lx = 128; *ly = 128; return 1; }
    uint16_t cur = *b;
    if (*ly < 64) cur |= B_UP; else if (*ly > 192) cur |= B_DOWN;
    if (*lx < 64) cur |= B_LEFT; else if (*lx > 192) cur |= B_RIGHT;
    *b = 0; *lx = 128; *ly = 128;

    if (g_sk && g_sk_away) {   /* the list is back from the Skill table in the window */
        const bool close = g_sk_close, enter = g_sk_enter;
        skill_end("the list is back");
        if (close) { go(1, "close"); hide_windows("closing"); return 1; }
        if (enter && g_focus == 0) {   /* the Cross of a moment ago, on the row the selector is on now */
            const std::vector<Cat>& c3 = cats();
            if (g_cat < (int)c3.size()) {
                const Cat& k3 = c3[(size_t)g_cat];
                if (k3.game_row == 2 && skill_box_on()) { skill_begin(2, cur, "Skill table (in the right window, in use)"); return 1; }
                if (k3.game_row) { go(k3.game_row, k3.name.c_str()); return 1; }
                g_focus = 1; g_row = 0; g_scroll = 0;
            }
        }
        else if (enter && g_focus == 1) g_force_cross = true;   /* ... on the row of the right window the selector is on now */
        draw();
    }
    if (g_yn) {   /* the list is up with a Yes / No pending: the row is on its way to the game, or its box was answered with No */
        if (g_yn == 3) yn_end("the list is back after all");   /* the windows come up again below */
        if (g_yn == 2) { yn_end("No: the list is back"); g_prev = cur; draw(); }
    }
    if (g_sk && (g_goal || g_sent)) {   /* the table is on its way: the presses of this moment are kept (a move off the row, a close) */
        if (g_prev != 0xFFFF) {
            const uint16_t pr = (uint16_t)(cur & ~g_prev); g_prev = cur;
            if (pr & (B_UP | B_DOWN)) { list_move((pr & B_UP) ? -1 : 1); g_sk = 3; g_sk_enter = false; draw(); }
            else if (pr & (B_CIRCLE | B_START)) { g_sk = 3; g_sk_close = true; }
            else if (g_sk == 1 && (pr & B_CROSS)) { g_sk = 2; g_sk_mask = cur; draw(); }
            else if (g_sk == 3 && (pr & B_CROSS)) g_sk_enter = true;
        }
        upkeep(now);
    }
    if (g_sent) {   /* the Cross went to the game: its screen comes (or the menu closes); after 1.5 s without either, ours again */
        if (now - g_sent < 1500) return 1;
        g_sent = 0;
        if (g_sk) { g_sk_fail++; skill_end("the game did not open its Skill table"); draw(); }
        if (g_yn) { yn_end("the game did not open its box"); draw(); }
    }
    if (g_goal) {   /* walking the hidden selector: 70 ms presses, 190 ms apart */
        if (now < g_until) { *b = g_btn; return 1; }
        /* after the Cross our windows and the cover stay as they are until the game has left its list (its Yes / No box
         * or the Skill table is up, or the menu has closed): the old pause menu showed for a moment in between */
        if (g_final) { g_goal = 0; g_final = false; g_sent = now; return 1; }
        if (now >= g_next) {
            if (row != g_goal && g_tries < 3) { g_tries++; jsp_tr_pause_set_row(g_goal); g_next = now + 40; return 1; }
            g_btn = row == g_goal ? (uint16_t)B_CROSS : (uint16_t)B_DOWN;
            g_final = row == g_goal;
            g_until = now + 70; g_next = now + 190; *b = g_btn;
        }
        return 1;
    }
    if (!g_shown) { if (jsp_ghost_menu_opened) jsp_ghost_menu_opened(row);   /* GT0: the game's No to a Restart asked by a ghost row */
        { static int shown_match = -1; const int gm = jsp_ghost_menu_match ? jsp_ghost_menu_match() : 0;   /* GT0: a ghost match began or ended: */
          if (gm != shown_match) { if (shown_match >= 0) { g_cat = 0; g_row = 0; g_scroll = 0; } shown_match = gm; } }   /* its first category */
        g_shown = true; g_cover = true; g_focus = g_resume.show(now); g_prev = 0xFFFF; g_cat_since = now; g_sk_fail = 0;
        first_open_ghost();   /* GT1: the first pause of the session in Training opens on the "Fight <alias>" row */
        clear_ready();        /* what warm_up had painted is for an earlier state: its sprites are kept, the view is painted from them */
        draw();
        if (!g_owner_known) { g_owner_known = true; g_owner = (g_start_ms[1] > g_start_ms[0] && now - g_start_ms[1] < 3000) ? 1 : 0; }
        if (g_owner == 1) { std::printf("[trainmenu] this pause was opened by Player 2's pad: the game's rows are answered on it\n"); std::fflush(stdout); }
        if (logon()) { std::printf("[trainmenu] windows on (pause row %d) at %llu\n", row, now); std::fflush(stdout); } }
    if (g_prev == 0xFFFF) { if (cur & (B_START | B_CROSS | B_CIRCLE)) return 1; g_prev = 0; }   /* the press that opened the pause menu is let go first */
    uint16_t pressed = (uint16_t)(cur & ~g_prev); g_prev = cur;
    if (g_force_cross) { g_force_cross = false; if (g_focus == 1) pressed |= B_CROSS; }
    const int dir = (cur & B_UP) ? 1 : (cur & B_DOWN) ? 2 : (cur & B_LEFT) ? 3 : (cur & B_RIGHT) ? 4 : 0;   /* a held direction repeats */
    if (dir && dir == g_hold_dir) { if (++g_hold > 24 && (g_hold % 8) == 0) pressed |= dir == 1 ? B_UP : dir == 2 ? B_DOWN : dir == 3 ? B_LEFT : B_RIGHT; }
    else { g_hold_dir = dir; g_hold = 0; }
    /* GHOST CREATIVE CONTROL: while the Model is active (the Workshop, or a Why? card from an Advice row) it has the pad and the screen */
    if (jgw::Model* ws = jsp_ghost_ws ? jsp_ghost_ws() : nullptr) {
        const bool was = ws->active();
        if (was && pressed) {
            if (const jgw::Key k = ws_key(pressed)) {
                ws->press(k);
                const int gr = jsp_ghost_menu_go ? jsp_ghost_menu_go() : 0;   /* a drill or a restart asked of the game (the glue's request) */
                if (gr >= 1 && gr <= 5) { g_wa = WsAnim(); go(gr, "Ghost Workshop"); hide_windows("the Ghost Workshop asked the game"); return 1; }
            }
            pressed = 0;
        }
        if (ws_poll(ws, now, false) && (was || !pressed)) return 1;   /* a toast over the menu: a press goes on to the menu (it then redraws) */
        if (was) { g_wa.gen = -1; draw(); return 1; }   /* the Workshop closed: the Ghost category again */
    }
    if (!pressed) {   /* a newly painted view (the worker), or the cached pictures again (another user may have had the layer) */
        if (!g_sk && g_focus == 0 && skill_box_on()) {   /* the selector rests on "Skill table": the game's table comes up in the right window */
            static const unsigned long long dwell = (unsigned long long)envi("TRAIN_SKILL_DWELL_MS", 350);
            const std::vector<Cat>& c2 = cats();
            if (g_cat < (int)c2.size() && c2[(size_t)g_cat].game_row == 2 && now - g_cat_since >= dwell) { skill_begin(1, 0, "Skill table (in the right window)"); return 1; }
        }
        upkeep(now);
        return 1; }   /* the cached pictures again (another user may have had the layer) */
    const std::vector<Cat>& cs = cats();
    if (g_cat >= (int)cs.size()) { g_cat = 0; g_row = 0; g_scroll = 0; }   /* GT0: the model can be built again (a ghost match began or ended) */
    const Cat& cat = cs[(size_t)g_cat];
    if (g_focus == 1 && g_row >= (int)cat.opts.size()) { g_focus = 0; g_row = 0; g_scroll = 0; }
    bool redraw = false;
    if (g_focus == 0) {
        if (pressed & (B_CIRCLE | B_START)) { go(1, "close"); hide_windows("closing"); return 1; }
        if (pressed & B_UP) { g_cat = (g_cat + (int)cs.size() - 1) % (int)cs.size(); g_row = 0; g_scroll = 0; g_cat_since = now; redraw = true; }
        else if (pressed & B_DOWN) { g_cat = (g_cat + 1) % (int)cs.size(); g_row = 0; g_scroll = 0; g_cat_since = now; redraw = true; }
        else if (pressed & (B_CROSS | B_RIGHT)) {
            if (cat.game_row == 2 && (pressed & B_CROSS) && !g_sk && skill_box_on()) { skill_begin(2, cur, "Skill table (in the right window, in use)"); return 1; }
            if (cat.game_row) { if (pressed & B_CROSS) { go(cat.game_row, cat.name.c_str()); return 1; } }
            else { g_focus = 1; g_row = 0; g_scroll = 0; redraw = true; }
        }
    } else {
        const int n = (int)cat.opts.size();
        const Opt& o = cat.opts[(size_t)g_row];
        if (pressed & B_START) { go(1, "close"); hide_windows("closing"); return 1; }
        if (pressed & B_CIRCLE) { g_focus = 0; redraw = true; }
        else if (pressed & B_UP) { g_row = (g_row + n - 1) % n; redraw = true; }
        else if (pressed & B_DOWN) { g_row = (g_row + 1) % n; redraw = true; }
        else if (o.kind == K_GHOST) {   /* GT0: value rows change, action rows act on Cross, read-only and locked rows do nothing */
            const int gi = o.id - V_GHOST0, gk = jsp_ghost_menu_kind ? jsp_ghost_menu_kind(gi) : 0;
            const bool act = gk == 1 ? (pressed & B_CROSS) != 0 : gk == 0 ? (pressed & (B_LEFT | B_RIGHT | B_CROSS)) != 0 : false;
            /* CREATIVE CONTROL: a row's extra buttons (Advice: Triangle Why?, Square the ghost part; Style: Square use suggested) */
            const int xk = jsp_ghost_menu_keys ? jsp_ghost_menu_keys(gi) : 0;
            const int xd = (pressed & B_TRIANGLE) && (xk & jgt::kKeyTriangle) ? jgw::kTriangle : (pressed & B_SQUARE) && (xk & jgt::kKeySquare) ? jgw::kSquare
                         : (pressed & B_SELECT) && (xk & jgt::kKeySelect) ? jgw::kSelect : 0;
            if (xd && !act) {
                change(o, xd); redraw = true;
                if (jgw::Model* ws = jsp_ghost_ws ? jsp_ghost_ws() : nullptr) if (ws_poll(ws, now, true)) return 1;   /* a Why? card or a toast */
            }
            if (act) {
                change(o, (pressed & B_LEFT) ? -1 : (pressed & B_CROSS) ? 2 : 1); redraw = true;   /* 2 = Cross */
                if (jgw::Model* ws = jsp_ghost_ws ? jsp_ghost_ws() : nullptr) if (ws->active()) { g_wa.gen = -1; ws_poll(ws, now, true); return 1; }   /* My Ghost... opened it */
                const int gr = jsp_ghost_menu_go ? jsp_ghost_menu_go() : 0;
                if (gr >= 1 && gr <= 5) { go(gr, o.label.c_str()); hide_windows("a ghost row asked the game"); return 1; }
            }
        }
        else if (o.kind == jptskin::K_GAME) {   /* one of the game's own rows, from the merged category */
            if (pressed & B_CROSS) {
                const int gr = o.id - jptskin::V_GAME0;
                if (gr == 2 && skill_box_on()) { skill_begin(2, cur, "Skill table (in the right window, from its row)"); return 1; }
                if (gr != 2 && yn_box_on()) { g_yn = 1; g_yn_mask = cur; g_yn_gone = 0; go(gr, o.label.c_str()); return 1; }   /* its Yes / No box comes over the right window */
                go(gr, o.label.c_str()); return 1;   /* the menu makes way for the game's screen, as before */
            }
        }
        else if (o.kind == jptskin::K_QUICK) {   /* Quick Select (feat_training_swap.cpp) */
            const int qi = o.id - jptskin::V_QS0;
            if (o.id == jptskin::V_QS_APPLY) {   /* Apply Changes: the game's Re-select row; that file answers the Yes / No box and sends the game to the VS screen */
                if (pressed & B_CROSS) {
                    tswap_start();
                    /* the windows stay; the game's box comes up unseen and is answered by that file, then everything fades to black with the game */
                    if (yn_box_on() && yn_fade_on()) { g_yn = 1; g_yn_quiet = true; g_yn_mask = cur; g_yn_gone = 0; go(4, "Quick Select: Re-select character(s)"); return 1; }
                    go(4, "Quick Select: Re-select character(s)"); hide_windows("Quick Select"); return 1;
                }
            }
            else if (pressed & (B_LEFT | B_RIGHT | B_CROSS)) { tswap_value(qi, (pressed & B_LEFT) ? -1 : 1); redraw = true; }
        }
        else if (o.kind == K_ACTION) {
            if (pressed & B_CROSS) {   /* a position reset: the menu closes and the fighters are placed as the fight goes on */
                if (o.id == V_RESET_SAVED && !train_opt_saved()) return 1;   /* nothing saved yet: the row says so */
                g_reset_after_close = o.id == V_RESET_START ? 1 : o.id == V_RESET_CLOSE ? 2 : o.id == V_CALL ? 3 : o.id == V_RESET_SAVED ? 4 : 5;
                go(1, o.label.c_str()); hide_windows("closing"); return 1;
            }
        }
        else if (pressed & (B_LEFT | B_RIGHT | B_CROSS)) { change(o, (pressed & B_LEFT) ? -1 : 1); redraw = true; }
    }
    if (redraw) draw();
    return 1;
}
#endif  // JSP_US_CODE
