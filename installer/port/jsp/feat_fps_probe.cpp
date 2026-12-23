/* The 60 FPS mode: the game makes 60 frames a second at its normal speed (offline only, off by default), and the
 * probes it was built with.
 *
 * FPS_60=1 (the setting "60 FPS") turns the mode on: jsp_fps60_env() below, called at the start of main(), puts the
 * mode's set of switches (kSet60) into the environment. Unset or 0: nothing in this file acts and the game runs at
 * its own 30. Never in an online session or a rollback run (enabled() and the checks in each function); a session
 * also refuses to start while the mode's switches are set (jsp_session_registry.h).
 *
 * For the US disc (BLUS31519): every address, call site and offset below is from that build.
 * ASSUMPTION list (found by measurement, not proven from the game's code alone):
 *   - the engine's frame rate at 0x0094B790 {float, int} is the only rate the game's systems read;
 *   - the lists of call sites that must still see 30 (kSet60's FPS_UNIT_SITES and the lists further down: hits,
 *     guided projectiles, effects, fades, camera, layout timelines, pad repeats, AI) are complete for what was
 *     compared at 30 and 60: the moves of all 39 playable fighters (hits and damage), the match clock, Free Battle
 *     1 vs 1 to 3 vs 3, Arcade's course screen and first battle, Victory Road from its map to the battle end. A
 *     move or a screen outside that set may still run at another speed or length;
 *   - J-Adventure's world map is kept at 30 (FPS_MAP30: its boat, ships and timers count frames); its towns and
 *     story scenes at 60 were not compared;
 *   - a frame end asked for 1 vblank may wait for the frame clock's present (FPS_FLIP_SYNC) for 100 ms at most.
 * Not covered: 2 Players split screen at 60 was not compared move by move; no other disc region.
 *
 * Outside Experiments builds only the switches of kSet60 are read (sw() below): every probe, log and test switch
 * named in this file keeps its default there.
 *
 * History: the first version was a set of measurements (what the game needs to run at a higher frame rate without
 * running faster); everything is off unless its switch is
 * set, and nothing runs in an online session or a rollback run.
 *
 * What the game does (lifted code):
 *   - The engine keeps a frame rate at 0x0094B790 {float, int}. Its value in the ELF is 60.0 / 60. The game's start-up
 *     (func_002FE540) calls SetFrameRate(30) once (func_0060B4FC through the thunk func_007180DC).
 *   - The main loop ends every frame with the display object's vtable +0x94 = func_0043F6F8(display, 2), which goes on to func_006507DC: wait for the last
 *     flip, flip, then wait until 2 vblanks have been counted.
 *
 * FPS_VBLANK_X=<x>  the port's 60 Hz clock runs x times faster: the game makes x times the frames and everything in it runs
 *                   x times faster ("unlocked"; main.cpp frame_clock through feat_fast_load.cpp jsp_vblank_speed)
 * FPS_RATE=<n>      the engine's frame rate is kept at n (written whenever it reads something else)
 * FPS_WAIT_N=<n>    the frame end waits n vblanks instead of the game's 2 (1 = one frame per 60 Hz tick)
 * FPS_LOG=1         one line a second: game frames, the N the game passed, the engine's rate, the timers that run (class
 *                   0x00886128: seconds counted per real second), fighter 0's speed over the ground and the pad
 */
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#ifdef _WIN32
#include <windows.h>
#include <tlhelp32.h>
#endif
#include "ppu_recomp.h"

#ifndef JSP_EXPERIMENTS
#define JSP_EXPERIMENTS 0
#endif

extern "C" int jsp_session_on(void);   // jsp_game.cpp: a rollback run, a running session or a re-run tick
extern "C" int jsp_tr_fighters(uint32_t* health, uint32_t* place, int* slot, int* team, int max);   // jsp_game.cpp

namespace {
/* What FPS_60=1 turns on. The first block is read in this file; the second by main.cpp's frame clock and by the
 * toolkit (job threads and event queues that do not sleep between their steps, only with 8 or more logical
 * processors; one condition variable per job guard; the SPU's MFC lookup cache). jsp_fps60_env() puts every line into
 * the environment at the start of main(); a value that is already there wins. */
struct Set60 { const char* k; const char* v; };
const Set60 kSet60[] = {
    { "FPS_RATE", "60" }, { "FPS_WAIT_N", "1" }, { "FPS_DYN", "1" },
    { "FPS_UNIT", "30" }, { "FPS_ADV_UNIT", "30" }, { "FPS_FX_STEP", "30" }, { "FPS_REGEN_UNIT", "30" }, { "FPS_AI_UNIT", "30" },
    { "FPS_UI_UNIT", "30" }, { "FPS_PAD_UNIT", "30" }, { "FPS_FADE_UNIT", "30" }, { "FPS_CAMANIM_UNIT", "30" },
    { "FPS_CAMTURN_UNIT", "30" }, { "FPS_END_UNIT", "30" }, { "FPS_HIT_UNIT", "30" },
    { "FPS_UNIT_SITES", "000948C4,00094928,0007DB28,00058470,000588D8,00043D1C,0004D014,0004D098,000A76B0,000B522C,00055C38,0004B7FC,0004FE48,00050BFC,0007EC44,000AFA50,000C0474,000C04CC" },
    /* read outside this file */
    { "LATE_FLIP", "0" }, { "FRAME_IDLE_MS", "1" }, { "EVQ_SUBMS_WAIT", "0" }, { "EVQ_SUBMS_WAIT_MINLP", "8" },
    { "SPURS_GUARD_CV", "1" }, { "SPU_MFC_LOOKUP_CACHE", "1" },
};
bool mode_key(const char* k) { for (const Set60& x : kSet60) if (!std::strcmp(x.k, k)) return true; return false; }
/* A switch's text. Outside Experiments builds only the mode's own switches are read: every probe, log and test
 * switch of this file keeps its default. */
const char* sw(const char* k)
{
#if !JSP_EXPERIMENTS
    if (!mode_key(k)) return nullptr;
#endif
    return std::getenv(k);
}
double envd(const char* k, double d) { const char* e = sw(k); return e && *e ? std::atof(e) : d; }
int envi(const char* k, int d) { const char* e = sw(k); return e && *e ? std::atoi(e) : d; }
/* read at first use, not at load: the run's switches reach the environment in main() */
double x_() { static const double v = envd("FPS_VBLANK_X", 1.0); return v; }
int rate_() { static const int v = envi("FPS_RATE", 0); return v; }
int waitn_() { static const int v = envi("FPS_WAIT_N", 0); return v; }
bool log_() { static const bool v = envi("FPS_LOG", 0) == 1; return v; }
#define kX x_()
#define kRate rate_()
#define kWaitN waitn_()
#define kLog log_()
/* May this file act at all? Never in an online session or a rollback run; outside Experiments builds only with the mode on. */
bool enabled() { static const bool on = JSP_EXPERIMENTS || rate_() > 0 || waitn_() > 0; return on && !jsp_session_on(); }
const uint32_t kRateAt = 0x0094B790u, kFrameEnd = 0x0043F6F8u, kTimerStart = 0x00491F98u, kTimerVt = 0x00886128u;
bool ok(uint32_t a) { return a >= 0x10000u && a < 0x60000000u; }
float rdf(uint32_t a) { const uint32_t v = vm_read32(a); float f; std::memcpy(&f, &v, 4); return f; }
void wrf(uint32_t a, float f) { uint32_t v; std::memcpy(&v, &f, 4); vm_write32(a, v); }
/* FPS_EVT_FROM=<motion> (303): the motion of fighter 0 from which the FPS_BULLET=2 and 3 lines start */
int evt_from() { static const int m = envi("FPS_EVT_FROM", 303); return m; }
double now_ms() { static LARGE_INTEGER f; if (!f.QuadPart) QueryPerformanceFrequency(&f); LARGE_INTEGER n; QueryPerformanceCounter(&n); return (double)n.QuadPart * 1000.0 / (double)f.QuadPart; }

uint32_t g_timers[48]; float g_tlast[48]; int g_nt = 0;
void timer_seen(uint32_t t)
{
    if (!ok(t)) return;
    for (int i = 0; i < g_nt; i++) if (g_timers[i] == t) return;
    if (g_nt < 48) { g_timers[g_nt] = t; g_tlast[g_nt] = -1.0f; g_nt++; }
}

void second_line(int frames, double span_ms, int game_n, uint16_t pad)
{
    char buf[900]; int n = 0;
    n += std::snprintf(buf + n, sizeof buf - n, "[fpsprobe] %.1f game frames/s (the game asked for %d vblanks, waited %d), engine rate %.1f / %d",
                       frames * 1000.0 / span_ms, game_n, kWaitN > 0 ? kWaitN : game_n, rdf(kRateAt), (int)vm_read32(kRateAt + 4));
    /* timers: seconds counted per real second (running ones only) */
    int shown = 0;
    for (int i = 0; i < g_nt && shown < 6; i++) {
        const uint32_t t = g_timers[i];
        if (vm_read32(t) != kTimerVt) { g_tlast[i] = -1.0f; continue; }
        const uint32_t st = vm_read32(t + 4); const float v = rdf(t + 8);
        if ((st == 1u || st == 2u) && g_tlast[i] >= 0.0f && v > g_tlast[i]) {
            n += std::snprintf(buf + n, sizeof buf - n, "%s timer %08X %.2f s (+%.3f per real s, step %.5f)", shown ? "," : ";", t, v,
                               (v - g_tlast[i]) * 1000.0 / span_ms, rdf(t + 0x10));
            shown++;
        }
        g_tlast[i] = (st == 1u || st == 2u) ? v : -1.0f;
    }
    /* fighter 0 over the ground */
    static float lx = 0.0f, lz = 0.0f; static bool have = false;
    uint32_t health[8], place[8]; int slot[8], team[8];
    if (jsp_tr_fighters(health, place, slot, team, 8) > 0 && ok(place[0])) {
        const float x = rdf(place[0]), z = rdf(place[0] + 8);
        if (have) n += std::snprintf(buf + n, sizeof buf - n, "; fighter 0 moved %.2f units per real s (pad %04X)", std::sqrt((x - lx) * (x - lx) + (z - lz) * (z - lz)) * 1000.0 / span_ms, pad);
        lx = x; lz = z; have = true;
    } else have = false;
    std::printf("%s\n", buf); std::fflush(stdout);
}
uint16_t g_pad = 0;
/* ---- FPS_DYN=1:
 * the engine's rate follows the real frame time. With FPS_RATE=60 a game frame is 1/60 s of game time however long it
 * took, so below 60 frames a second the game is in slow motion. With this switch every frame end measures the real time
 * since the last one and keeps the difference between real time and game time (the debt); the next frame's step is
 * 1/FPS_RATE + gain x debt, held between 1/FPS_RATE and 1/FPS_DYN_MIN (30), and the engine's rate (float and whole number)
 * is written as 1 / step. While the game keeps up the debt stays at 0 and the rate is exactly FPS_RATE (jitter around
 * 16.7 ms nets out); below FPS_DYN_MIN frames a second it is slow motion again. What reads the rate every frame follows by
 * itself; the probe's own corrections that used the rate once are changed to follow (timers, regen, layout timelines).
 *   FPS_DYN_MIN=<n>     the lowest rate (30)     FPS_DYN_GAIN=<percent>  how much of the debt one frame pays back (50)
 * Not in sessions. */
int dyn_() { static const int v = envi("FPS_DYN", 0); return v; }
bool dyn_on() { return dyn_() == 1 && kRate > 30 && !jsp_session_on(); }
float g_dyn_rate = 0.0f;          /* the rate of the frame being made; 0 = none yet */
double g_dyn_last = 0.0, g_dyn_debt = 0.0, g_dyn_ui_acc = 0.0;
bool g_dyn_ui_step = true;        /* the layout timelines step on this frame (FPS_UI_UNIT) */
void dyn_frame_end()
{
    static const double lo = 1000.0 / (double)kRate, hi = 1000.0 / (double)(envi("FPS_DYN_MIN", 30) > 0 ? envi("FPS_DYN_MIN", 30) : 30), gain = (double)envi("FPS_DYN_GAIN", 50) / 100.0;
    static unsigned n = 0, slow = 0; static double sum_dt = 0.0, sum_step = 0.0, t_line = 0.0;
    const double t = now_ms();
    if (n == 0) std::fprintf(stderr, "[fpsprobe] FPS_DYN: the engine's rate follows the real frame time, between %d and %d (gain %.2f)\n", (int)(1000.0 / hi + 0.5), kRate, gain);
    double step = lo;
    if (g_dyn_last > 0.0) {
        const double dt = t - g_dyn_last, used = g_dyn_rate > 1.0f ? 1000.0 / (double)g_dyn_rate : lo;
        g_dyn_debt += dt - used;
        const double cap = (hi - lo) / (gain > 0.01 ? gain : 0.01);
        if (g_dyn_debt > cap) g_dyn_debt = cap;          /* a hitch or less than the lowest rate: not paid back later */
        if (g_dyn_debt < -lo * 0.5) g_dyn_debt = -lo * 0.5;
        step = lo + g_dyn_debt * gain;
        if (step < lo) step = lo;
        if (step > hi) step = hi;
        sum_dt += dt; sum_step += used; if (used > lo * 1.02) slow++;
    }
    g_dyn_last = t; n++;
    g_dyn_rate = (float)(1000.0 / step);
    wrf(kRateAt, g_dyn_rate); vm_write32(kRateAt + 4, (uint32_t)(int)(g_dyn_rate + 0.5f));
    /* layout timelines: made for 30 steps a second */
    g_dyn_ui_acc += 30.0 * step / 1000.0;
    if (g_dyn_ui_acc >= 1.0) { g_dyn_ui_step = true; g_dyn_ui_acc -= 1.0; if (g_dyn_ui_acc > 1.0) g_dyn_ui_acc = 1.0; } else g_dyn_ui_step = false;
    if (t_line == 0.0) t_line = t;
    if (t - t_line >= 5000.0 && sum_dt > 0.0) {
        static int lines = 0;
        if (lines++ < 400) std::fprintf(stderr, "[fpsprobe] FPS_DYN: 5 s: real time %.0f ms, game time %.0f ms (%.1f %%), %u of the frames longer than 1/%d s, rate now %.1f, debt %.1f ms\n",
                                        sum_dt, sum_step, 100.0 * sum_step / sum_dt, slow, kRate, g_dyn_rate, g_dyn_debt);
        t_line = t; sum_dt = 0.0; sum_step = 0.0; slow = 0;
    }
}
}

/* jsp_game.cpp game_pad_filter (after the other features): the pad the game gets, for the log */
extern "C" void fps_probe_pad(uint32_t port, uint16_t b) { if (port == 0) g_pad = b; }
/* The setting "60 FPS" (FPS_60=1; main.cpp calls this first thing, before anything reads a switch): the mode's set
 * goes into the environment. A value that is already there wins (a test run's own switch). Returns 1 when the mode
 * was asked for. Not in a run for rollback play: that run keeps the game's own rate. */
extern "C" int jsp_fps60_env(void)
{
    const char* e = std::getenv("FPS_60");
    if (!(e && e[0] == '1')) return 0;
    { const char* r = std::getenv("JSP_ROLLBACK"); if (r && *r && r[0] != '0') { std::fprintf(stderr, "[fps60] FPS_60 is set, but this is a run for rollback play: the game keeps its own 30\n"); return 0; } }
    int set = 0;
    for (const Set60& x : kSet60) {
        const char* have = std::getenv(x.k);
        if (have && *have) continue;
#ifdef _WIN32
        _putenv_s(x.k, x.v);
#else
        setenv(x.k, x.v, 0);
#endif
        set++;
    }
    std::fprintf(stderr, "[fps60] 60 FPS mode on (FPS_60=1): %d of %d switches set, the others were given\n", set, (int)(sizeof kSet60 / sizeof kSet60[0]));
    return 1;
}

/* jsp_game.cpp training_icall: every indirect call of the game */
/* ---- FPS_SCAN=<motion>: which numbers of fighter 0 count per frame ----
 * Ten frames after fighter 0 starts that motion, the objects reachable from its health object (three pointers deep,
 * 0x300 bytes each) are copied at 12 frame ends in a row. Every word that went up or down by the same step each frame is
 * printed with its path, as a float or as a whole number. Run it at 30 and at 60: a step that halves at 60 is counted in
 * time, a step that stays the same is counted in frames (and so runs twice as fast at 60). */
extern "C" uint8_t* vm_base;
namespace {
int scan_() { static const int v = envi("FPS_SCAN", -1); return v; }
/* mapped(): is guest memory [ea, ea + n) there to read? The 60 FPS hooks ask this for the objects they are handed
 * (about 45 times a frame in a fight). It used to ask Windows with VirtualQuery, and that call is slow here: to answer
 * with the length of the stretch, Windows walks the pages of the game's large committed memory. Measured 2026-12-14
 * (runs fps154 to fps159): 10 to 13 % of the main thread's samples in a fight, also when only 6 questions a frame
 * were left. Now the page is read through ReadProcessMemory on our own process, which only touches the bytes asked
 * for and fails without an exception when they are not there, and one word per 4 KB page remembers the answer until
 * the frame end (g_map_epoch goes up there). Plain words shared by all threads.
 * FPS_MAP_MODE=0 = the old VirtualQuery way (for comparison); FPS_MAPLOG=1 = calls, questions and their time. */
uint32_t g_map_epoch = 1;
uint32_t* g_map_seen = nullptr;   /* 2 << 20 words (8 MB, untouched pages cost nothing), made at the first question: [page] = the
                                   * frame it was seen readable in, [(1 << 20) + page] = the frame it was seen NOT there in */
std::atomic<unsigned> g_map_asked{0}, g_map_calls{0}; std::atomic<long long> g_map_q{0};
bool mapped(uint32_t ea, uint32_t n)
{
    if (!vm_base) return false;
    if (!g_map_seen) {
        static std::atomic<int> making{0};
        if (making.exchange(1) == 0) {
            if (void* m = VirtualAlloc(nullptr, sizeof(uint32_t) << 21, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE)) g_map_seen = (uint32_t*)m;
            else making.store(0);
        }
    }
    static const bool maplog = envi("FPS_MAPLOG", 0) == 1; static const int mode = envi("FPS_MAP_MODE", 1);
    if (maplog) g_map_calls.fetch_add(1, std::memory_order_relaxed);
    uint32_t* const seen = g_map_seen;
    uint32_t* const gone = seen ? seen + (1u << 20) : nullptr;
    const uint32_t ep = g_map_epoch;
    const uint64_t end = (uint64_t)ea + (n ? n : 1u);
    if (end > 0x100000000ull) return false;
    for (uint64_t pg = ea >> 12; pg <= ((end - 1) >> 12); pg++) {
        if (seen && seen[pg] == ep) continue;
        if (gone && gone[pg] == ep) return false;
        LARGE_INTEGER q0, q1; if (maplog) { g_map_asked.fetch_add(1, std::memory_order_relaxed); QueryPerformanceCounter(&q0); }
        bool there;
        if (mode == 0) { MEMORY_BASIC_INFORMATION mi;
            there = VirtualQuery(vm_base + (pg << 12), &mi, sizeof mi) && mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)); }
        else { uint8_t one; SIZE_T got = 0;
            there = ReadProcessMemory(GetCurrentProcess(), vm_base + (pg << 12), &one, 1, &got) && got == 1; }
        if (maplog) { QueryPerformanceCounter(&q1); g_map_q.fetch_add(q1.QuadPart - q0.QuadPart, std::memory_order_relaxed); }
        if (seen) (there ? seen : gone)[pg] = ep;
        if (!there) return false;
    }
    return true;
}
enum { kScanObjs = 1500, kScanWords = 0xC0, kScanFrames = 12 };
struct ScanObj { uint32_t ea; int parent; uint16_t poff; uint8_t depth; };
ScanObj g_so[kScanObjs]; int g_nso = 0;
uint32_t* g_snap = nullptr;   /* [frame][object][word] */
unsigned long long g_scan_at = 0; int g_scan_n = -1;
void scan_path(int i, char* out, size_t n)
{
    int chain[8], c = 0;
    for (int k = i; k >= 0 && c < 8; k = g_so[k].parent) chain[c++] = k;
    size_t at = (size_t)std::snprintf(out, n, "health");
    for (int k = c - 2; k >= 0 && at < n - 12; k--) at += (size_t)std::snprintf(out + at, n - at, "+%X>", g_so[chain[k]].poff);
}
void scan_tick(uint32_t health, unsigned long long frame)
{
    if (!g_scan_at || frame < g_scan_at || g_scan_n >= kScanFrames) return;
    if (g_scan_n < 0) {   /* build the object list */
        g_nso = 0; g_so[g_nso++] = { health, -1, 0, 0 };
        for (int i = 0; i < g_nso; i++) {
            if (g_so[i].depth >= 3) continue;
            for (uint32_t w = 0; w < kScanWords && g_nso < kScanObjs; w++) {
                const uint32_t v = vm_read32(g_so[i].ea + w * 4);
                if (v < 0x00880000u || v >= 0x60000000u || (v & 3) || !mapped(v, kScanWords * 4)) continue;
                bool seen = false; for (int k = 0; k < g_nso; k++) if (v >= g_so[k].ea && v < g_so[k].ea + kScanWords * 4) { seen = true; break; }
                if (!seen) g_so[g_nso++] = { v, i, (uint16_t)(w * 4), (uint8_t)(g_so[i].depth + 1) };
            }
        }
        if (!g_snap) g_snap = (uint32_t*)std::malloc(sizeof(uint32_t) * kScanFrames * kScanObjs * kScanWords);
        g_scan_n = 0;
        std::printf("[fpsprobe] scan: %d objects from fighter 0's health object %08X, frame %llu\n", g_nso, health, frame);
    }
    for (int i = 0; i < g_nso; i++) for (uint32_t w = 0; w < kScanWords; w++) g_snap[((size_t)g_scan_n * kScanObjs + i) * kScanWords + w] = vm_read32(g_so[i].ea + w * 4);
    if (++g_scan_n < kScanFrames) return;
    int lines = 0;
    for (int i = 0; i < g_nso && lines < 400; i++) for (uint32_t w = 0; w < kScanWords && lines < 400; w++) {
        uint32_t v[kScanFrames]; for (int f = 0; f < kScanFrames; f++) v[f] = g_snap[((size_t)f * kScanObjs + i) * kScanWords + w];
        if (v[0] == v[1]) continue;
        const int32_t di = (int32_t)(v[1] - v[0]); bool as_int = di != 0 && di >= -64 && di <= 64;
        for (int f = 1; as_int && f + 1 < kScanFrames; f++) if ((int32_t)(v[f + 1] - v[f]) != di) as_int = false;
        float fl[kScanFrames]; std::memcpy(fl, v, sizeof fl);
        bool as_f = !as_int; const float d0 = fl[1] - fl[0];
        for (int f = 0; as_f && f < kScanFrames; f++) if (!std::isfinite(fl[f]) || std::fabs(fl[f]) > 1.0e7f) as_f = false;
        if (as_f && (std::fabs(d0) < 1.0e-4f || std::fabs(d0) > 1000.0f)) as_f = false;
        for (int f = 1; as_f && f + 1 < kScanFrames; f++) if (std::fabs((fl[f + 1] - fl[f]) - d0) > std::fabs(d0) * 0.02f) as_f = false;
        if (!as_int && !as_f) continue;
        char path[96]; scan_path(i, path, sizeof path);
        if (as_int) std::printf("[fpsprobe] scan: %s object %08X (class %08X) +0x%X whole number %d, step %d a frame\n", path, g_so[i].ea, vm_read32(g_so[i].ea), w * 4, (int)v[0], (int)di);
        else std::printf("[fpsprobe] scan: %s object %08X (class %08X) +0x%X float %.4f, step %.5f a frame\n", path, g_so[i].ea, vm_read32(g_so[i].ea), w * 4, fl[0], d0);
        lines++;
    }
    std::printf("[fpsprobe] scan: done, %d steady numbers\n", lines); std::fflush(stdout);
}
}
/* ---- FPS_WATCH=<hex,hex,...>: who writes a number ----
 * The path is the one a scan line shows: pointer offsets from fighter 0's health object, the last one is the field
 * ("8,60,18C,F4"). From the scan's start the word is read at every indirect call; when it has changed, the line names
 * the indirect call before and after the change (call site and target), so the writing code lies between the two. */
namespace {
uint32_t g_watch_ea = 0; uint32_t g_watch_last = 0; int g_watch_lines = 0; DWORD g_watch_tid = 0;   /* the thread of the frame end: only it reports */
/* FPS_WATCH_HW=1: a hardware write watch on the same word, on the frame-end thread. Each of the first hits prints the
 * guest's call chain at the moment of the write: the link register and the return addresses saved on the guest stack
 * (back chain at 0(r1), the caller's saved LR at 16 of the frame above). */
thread_local ppu_context* t_hw_ctx = nullptr;   /* this thread's guest registers, noted at its indirect calls */
bool g_hw_on = false; volatile LONG g_hw_hits = 0;
LONG CALLBACK hw_veh(EXCEPTION_POINTERS* x)
{
    if (x->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !(x->ContextRecord->Dr6 & 1)) return EXCEPTION_CONTINUE_SEARCH;
    x->ContextRecord->Dr6 = 0;
    const LONG hit = InterlockedIncrement(&g_hw_hits);
    /* FPS_WATCH_RW=1: reads count too (who uses the number); then only the first hit of each guest LR is printed */
    static const bool rw = envi("FPS_WATCH_RW", 0) == 1;
    static uint32_t seen_lr[32]; static int nseen = 0; bool fresh = true;
    if (rw) { uint32_t l = t_hw_ctx ? (uint32_t)t_hw_ctx->lr : 0u;
        if (t_hw_ctx && envi("FPS_WATCH_DEEP", 0) == 1) {   /* FPS_WATCH_DEEP=1: one line for each different call chain (4 levels), not for each LR */
            uint32_t sp = (uint32_t)t_hw_ctx->gpr[1];
            for (int i = 0; i < 4 && mapped(sp, 8); i++) { const uint32_t up = vm_read32(sp + 4); if (up <= sp || !mapped(up, 24)) break; l = l * 31u + vm_read32(up + 20); sp = up; } }
        for (int i = 0; i < nseen; i++) if (seen_lr[i] == l) fresh = false; if (fresh && nseen < 32) seen_lr[nseen++] = l; else fresh = false; }
    if (rw ? fresh : hit <= 8) {
        char buf[400]; int n = 0; buf[0] = 0;
        ppu_context* c = t_hw_ctx;
        if (c) {
            uint32_t sp = (uint32_t)c->gpr[1];
            for (int i = 0; i < 10 && mapped(sp, 8); i++) {
                const uint32_t up = vm_read32(sp + 4);   /* low word of the 64-bit back chain */
                if (up <= sp || !mapped(up, 24)) break;
                n += std::snprintf(buf + n, sizeof buf - n, " %08X", vm_read32(up + 20));
                sp = up;
            }
        }
        std::printf("[fpsprobe] hw watch: %08X written (now %08X) by thread %lu, host code at exe+%llX; guest LR %08X, saved return addresses up the stack:%s\n", g_watch_ea, rw ? 0u : vm_read32(g_watch_ea), GetCurrentThreadId(),
                    (unsigned long long)((uintptr_t)x->ContextRecord->Rip - (uintptr_t)GetModuleHandleW(nullptr)), c ? (uint32_t)c->lr : 0u, buf); std::fflush(stdout);
    }
    if (hit >= (rw ? 6000 : 8)) { x->ContextRecord->Dr7 &= ~(DWORD64)0x3; x->ContextRecord->ContextFlags |= CONTEXT_DEBUG_REGISTERS; }
    return EXCEPTION_CONTINUE_EXECUTION;
}
DWORD WINAPI hw_set(LPVOID)
{
    /* every thread of the game but this one */
    const DWORD pid = GetCurrentProcessId(), me = GetCurrentThreadId(); int n = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return 1;
    THREADENTRY32 te; te.dwSize = sizeof te;
    for (BOOL okk = Thread32First(snap, &te); okk; okk = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == me) continue;
        HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, te.th32ThreadID);
        if (!th) continue;
        if (SuspendThread(th) != (DWORD)-1) {
            CONTEXT c; std::memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
            if (GetThreadContext(th, &c)) {
                c.Dr0 = (DWORD64)(uintptr_t)(vm_base + g_watch_ea); c.Dr6 = 0;
                c.Dr7 = (c.Dr7 & ~(DWORD64)0x000F0003) | 0x1 | ((DWORD64)(envi("FPS_WATCH_RW", 0) == 1 ? 0x3 : 0x1) << 16) | ((DWORD64)0x3 << 18);   /* local 0, on write (or read and write), 4 bytes */
                c.ContextFlags = CONTEXT_DEBUG_REGISTERS; if (SetThreadContext(th, &c)) n++;
            }
            ResumeThread(th);
        }
        CloseHandle(th);
    }
    CloseHandle(snap);
    std::printf("[fpsprobe] hw watch: armed on %08X in %d threads\n", g_watch_ea, n); std::fflush(stdout);
    return 0;
}
void hw_arm(ppu_context*)
{
    if (envi("FPS_WATCH_HW", 0) != 1 || g_hw_on) return;
    g_hw_on = true; AddVectoredExceptionHandler(1, hw_veh);
    HANDLE h = CreateThread(nullptr, 0, hw_set, nullptr, 0, nullptr);
    if (h) { WaitForSingleObject(h, 3000); CloseHandle(h); }
}
void watch_arm(uint32_t health, ppu_context* ctx)
{
    const char* e = sw("FPS_WATCH"); if (!e || !*e || g_watch_ea) return;
    uint32_t off[8]; int n = 0;
    while (*e && n < 8) { char* end; off[n++] = (uint32_t)std::strtoul(e, &end, 16); if (end == e) return; e = *end ? end + 1 : end; }
    uint32_t at = health;
    { const char* b = sw("FPS_WATCH_BASE"); if (b && *b) at = (uint32_t)std::strtoul(b, nullptr, 16); }   /* FPS_WATCH_BASE=<hex>: the path starts at this fixed address, not at the health object */
    for (int i = 0; i + 1 < n; i++) { if (!mapped(at + off[i], 4)) return; at = vm_read32(at + off[i]); }
    if (n < 1 || !mapped(at + off[n - 1], 4)) return;
    g_watch_tid = GetCurrentThreadId();
    g_watch_ea = at + off[n - 1]; g_watch_last = vm_read32(g_watch_ea);
    std::printf("[fpsprobe] watch: the word at %08X (now %08X)\n", g_watch_ea, g_watch_last); std::fflush(stdout);
    hw_arm(ctx);
}
}
/* The memory probe's "watch <hexaddr>" command (feat_memscan_probe.cpp): the hardware write watch on any guest word,
 * outside a fight too. Needs FPS_WATCH_HW=1; FPS_WATCH=0 from the start gives the guest call chains. */
extern "C" void fps_watch_addr(uint32_t ea)
{
    if (g_watch_ea || !mapped(ea, 4)) { std::printf("[fpsprobe] watch: not set (%s)\n", g_watch_ea ? "one is set already" : "not mapped"); std::fflush(stdout); return; }
    g_watch_tid = 0; g_watch_ea = ea; g_watch_last = vm_read32(ea);
    std::printf("[fpsprobe] watch: the word at %08X (now %08X)\n", g_watch_ea, g_watch_last); std::fflush(stdout);
    hw_arm(nullptr);
}
namespace {
void watch_check(uint32_t target, uint64_t* gpr)
{
    static thread_local uint32_t ring[16][2]; static thread_local unsigned at = 0;
    const uint32_t site = (uint32_t)((ppu_context*)gpr)->lr;
    t_hw_ctx = (ppu_context*)gpr;
    static const bool rw_watch = envi("FPS_WATCH_RW", 0) == 1;   /* a read watch must not be tripped by this check's own read */
    if (g_watch_ea && !rw_watch && g_watch_lines < 6 && GetCurrentThreadId() == g_watch_tid) {
        const uint32_t v = vm_read32(g_watch_ea), was = g_watch_last;
        if (v != was && (uint32_t)InterlockedCompareExchange((volatile LONG*)&g_watch_last, (LONG)v, (LONG)was) == was) {
            float a, b; std::memcpy(&a, &was, 4); std::memcpy(&b, &v, 4);
            char buf[600]; int n = 0;
            for (unsigned q = 0; q < 16; q++) { const uint32_t* r = ring[(at + q) % 16]; n += std::snprintf(buf + n, sizeof buf - n, " %08X>%08X", r[0], r[1]); }
            std::printf("[fpsprobe] watch: %08X -> %08X (%.4f -> %.4f) seen at the indirect call at %08X to %08X (thread %lu); this thread's 16 indirect calls before it (site>target):%s\n",
                        was, v, a, b, site, target, GetCurrentThreadId(), buf); std::fflush(stdout);
            g_watch_lines++;
        }
    }
    ring[at % 16][0] = site; ring[at % 16][1] = target; at++;
}
}
namespace { unsigned long long g_slow_seen = ~0ull;   /* the game frame on which a 30-only scene's update ran (J-Adventure's map) */
unsigned long long g_frame_no_ai = 0; int g_cur_motion = -1; uint32_t g_motion_obj = 0; double g_last_motion_ms = 0.0; unsigned long long g_last_motion_frame = 0; }
namespace { uint32_t g_atk_comp[6]; int g_atk_n = 0; }
static bool atk_in_range() { static const int m = envi("FPS_ATK", -1); return m >= 0 && g_cur_motion >= m && g_cur_motion <= m + 6; }
/* jsp_game.cpp's indirect-call filter (2026-12-14): only calls to these targets reach the hook below, unless a mode or
 * a test switch asks for every call. A new "target == ..." in this file needs its address in this list
 * (tools\bench\icall_check.py checks). */
extern "C" __attribute__((weak)) void jsp_icall_watch(uint32_t target);
namespace { const uint32_t k_icall_watch[] = { 0x0001F758u, 0x00029E04u, 0x000B9FB8u, 0x000B4AC0u, 0x0043F6F8u /* kFrameEnd */, 0x00491F98u /* kTimerStart */ };
            const struct IcallReg { IcallReg() { if (jsp_icall_watch) for (uint32_t t : k_icall_watch) jsp_icall_watch(t); } } k_icall_reg; }
/* The rate words the hook below keeps at kRateAt (integer << 32 | the float's bits; float bits 0: only the integer is
 * kept; 0: nothing is kept). jsp_game.cpp compares the words in place at every indirect call and comes here when they
 * differ, so the rate is put back at the very next indirect call as before. */
unsigned long long fps_probe_icall_rate(void)
{
    if (kRate <= 0) return 0ull;
    if (dyn_on() && g_dyn_rate > 1.0f) { uint32_t fb; std::memcpy(&fb, &g_dyn_rate, 4); return ((unsigned long long)(uint32_t)(int)(g_dyn_rate + 0.5f) << 32) | fb; }
    return (unsigned long long)(uint32_t)kRate << 32;
}
/* 1: a probe of this file wants every indirect call (the watch's ring of calls, FPS_NODE). FPS_LOG does not: its
 * sightings are of the targets 0x00650000..0x00651000, which it adds to the list at the first call. */
int fps_probe_icall_any(void)
{
    static const bool env = [] { const char* w = sw("FPS_WATCH"); return envi("FPS_NODE", 0) == 1 || (w && *w) || envi("FPS_BULLET_WATCH", -1) >= 0 || envi("FPS_WATCH_END", -1) >= 0; }();
    return (env || g_watch_ea != 0) ? 1 : 0;
}
void fps_probe_icall(uint32_t target, uint64_t* gpr)
{
    if (!enabled()) return;
    if (g_watch_ea) watch_check(target, gpr);
    {   /* FPS_CHAINAT=<hex function>: the guest call chain and the arguments at the first 6 indirect calls to it, with
         * 12 words of the objects r3 and r4 point to. FPS_CHAINAT_FROM=<motion>: only while fighter 0 is in that motion
         * or a later one of the same press (from its start on); FPS_CHAINAT_N=<lines> (6), FPS_CHAINAT_W=<words> (80) */
        static uint32_t at = 0xFFFFFFFFu; static int n_at = 0;
        static const int at_from = envi("FPS_CHAINAT_FROM", -1), at_n = envi("FPS_CHAINAT_N", 6), at_w = envi("FPS_CHAINAT_W", 80); static bool at_go = false;
        if (at_from >= 0 && g_cur_motion == at_from) at_go = true;
        if (at == 0xFFFFFFFFu) { const char* e = sw("FPS_CHAINAT"); at = e && *e ? (uint32_t)std::strtoul(e, nullptr, 16) : 0u; if (at && jsp_icall_watch) jsp_icall_watch(at); }
        if (at && target == at && n_at < at_n && (at_from < 0 || at_go)) { n_at++;
            ppu_context* c = (ppu_context*)gpr; char buf[1400]; int n = 0; buf[0] = 0; uint32_t sp = (uint32_t)c->gpr[1];
            for (int i = 0; i < 14 && mapped(sp, 8); i++) { const uint32_t up = vm_read32(sp + 4); if (up <= sp || !mapped(up, 24)) break; n += std::snprintf(buf + n, sizeof buf - n, " %08X", vm_read32(up + 20)); sp = up; }
            for (int a = 3; a <= 4; a++) { const uint32_t o = (uint32_t)gpr[a]; n += std::snprintf(buf + n, sizeof buf - n, "; r%d %08X:", a, o);
                if (ok(o) && mapped(o, 0x140)) for (int k = 0; k < at_w && k < 80; k++) { const uint32_t v = vm_read32(o + 4 * k); if (v > 0x3A000000u && v < 0x48000000u) n += std::snprintf(buf + n, sizeof buf - n, " %.3f", rdf(o + 4 * k)); else n += std::snprintf(buf + n, sizeof buf - n, " %X", v); if (n > (int)sizeof buf - 40) break; } }
            std::printf("[fpsprobe] chainat %08X: frame %llu (%llu after fighter 0 started motion %d) LR %08X, r5 %08X r6 %08X, saved return addresses:%s\n", at, g_frame_no_ai, g_frame_no_ai - g_last_motion_frame, g_cur_motion, (uint32_t)c->lr, (uint32_t)gpr[5], (uint32_t)gpr[6], buf); std::fflush(stdout); }
    }
    {   /* FPS_NODE=1: who answers "motion ended" (condition type 1, func_000461C0: the virtual call at 0004620C) and the
         * indirect calls that follow it on this thread */
        static const int node_on = envi("FPS_NODE", 0);
        if (node_on == 1) {
            static thread_local int follow = 0; static uint32_t seen[8]; static int ns = 0; static int lines = 0;
            const uint32_t site = (uint32_t)((ppu_context*)gpr)->lr;
            if (site == 0x0004620Cu) {
                bool had = false; for (int i = 0; i < ns; i++) if (seen[i] == target) had = true;
                if (!had && ns < 8) { seen[ns++] = target; follow = 6;
                    std::printf("[fpsprobe] ended?: condition type 1 calls %08X on object %08X (class %08X)\n", target, (uint32_t)gpr[3], ok((uint32_t)gpr[3]) ? vm_read32((uint32_t)gpr[3]) : 0u); std::fflush(stdout); }
            } else if (follow > 0 && lines < 60) { follow--; lines++;
                std::printf("[fpsprobe] ended?:   then %08X>%08X (r3 %08X class %08X)\n", site, target, (uint32_t)gpr[3], ok((uint32_t)gpr[3]) ? vm_read32((uint32_t)gpr[3]) : 0u); std::fflush(stdout); }
        }
    }
    if (!kLog && !kRate && !kWaitN) return;
    if (jsp_session_on()) return;
    if (kLog) {   /* which calls come near the frame end (first sightings) */
        static bool first = true; if (first) { first = false; std::printf("[fpsprobe] log on: first indirect call seen, to %08X\n", target); std::fflush(stdout);
            if (jsp_icall_watch) for (uint32_t t = 0x00650000u; t < 0x00651000u; t += 4) jsp_icall_watch(t); }   /* the sightings below: that range joins the filter's list (the first call of a run comes here) */
        if (target >= 0x00650000u && target < 0x00651000u) { static uint32_t seen[16]; static int ns = 0; bool had = false;
            for (int i = 0; i < ns; i++) if (seen[i] == target) had = true;
            if (!had && ns < 16) { seen[ns++] = target; std::printf("[fpsprobe] indirect call to %08X (r3 %08X r4 %08X)\n", target, (uint32_t)gpr[3], (uint32_t)gpr[4]); std::fflush(stdout); } }
    }
    if (kRate > 0 && dyn_on() && g_dyn_rate > 1.0f) {   /* FPS_DYN: the rate of this frame */
        const int wi = (int)(g_dyn_rate + 0.5f);
        if ((int)vm_read32(kRateAt + 4) != wi || rdf(kRateAt) != g_dyn_rate) { wrf(kRateAt, g_dyn_rate); vm_write32(kRateAt + 4, (uint32_t)wi); }
    } else if (kRate > 0 && (int)vm_read32(kRateAt + 4) != kRate) {
        static int said = 0;
        if (said++ < 8) { std::printf("[fpsprobe] the engine's frame rate was %.1f / %d: set to %d (at an indirect call to %08X)\n", rdf(kRateAt), (int)vm_read32(kRateAt + 4), kRate, target); std::fflush(stdout); }
        wrf(kRateAt, (float)kRate); vm_write32(kRateAt + 4, (uint32_t)kRate);
    }
    if (kLog && target == kTimerStart) timer_seen((uint32_t)gpr[3]);
    static unsigned long long g_frame_no = 0;
    {   /* The CPU fighters' think delay: after a choice an AI unit waits table[AI level] game frames
         * (21 words at 0x00735780: 30 15 10 5 5 5 3 3 3 2 2 2 1 1 1 1 0 0 0 0 4) plus one, counted down in unit + 0x60
         * once per frame by func_0001F758, with no rate in it. FPS_AI_UNIT=<n>: the table is rewritten once so that the
         * wait lasts as long as at n frames a second ((value + 1) * rate / n - 1). FPS_AI=1: a line per choice. */
        static const int au = envi("FPS_AI_UNIT", 0), al = envi("FPS_AI", 0); static bool done = false;
        if (au > 0 && !done && target == 0x0001F758u) { const int rate = dyn_on() ? kRate : (int)vm_read32(kRateAt + 4);   /* FPS_DYN: the table is written once, for the full rate */
            static const uint32_t orig[21] = { 30, 15, 10, 5, 5, 5, 3, 3, 3, 2, 2, 2, 1, 1, 1, 1, 0, 0, 0, 0, 4 };
            if (rate > 1 && rate != au) { bool same = true; for (int i = 0; i < 21; i++) if (vm_read32(0x00735780u + 4 * i) != orig[i]) same = false;
                if (same) for (int i = 0; i < 21; i++) vm_write32(0x00735780u + 4 * i, (orig[i] + 1) * (uint32_t)rate / (uint32_t)au - 1);
                std::printf("[fpsprobe] ai: think delay table %s (rate %d, unit %d): level 0 now %u frames\n", same ? "rewritten" : "not as expected, left alone", rate, au, vm_read32(0x00735780u)); std::fflush(stdout);
                done = true; } }
        if (al == 1 && target == 0x0001F758u) { static uint32_t who[8]; static int32_t was[8]; static double at[8]; static unsigned long long atf[8]; static int n = 0, lines = 0; int k = -1;
            const uint32_t u = (uint32_t)gpr[3];
            for (int i = 0; i < n; i++) if (who[i] == u) k = i;
            if (k < 0 && n < 8) { k = n++; who[k] = u; was[k] = 0; at[k] = 0.0; atf[k] = 0; }
            if (k >= 0 && mapped(u, 0x64)) { const int32_t v = (int32_t)vm_read32(u + 0x60);
                if (v > was[k] && lines < 300) { const double t = now_ms(); lines++;
                    std::printf("[fpsprobe] ai: unit %d (%08X) chose, think delay %d frames; %.0f ms and %llu frames after its last choice\n", k, u, v, at[k] > 0.0 ? t - at[k] : 0.0, atf[k] ? g_frame_no_ai - atf[k] : 0ull); std::fflush(stdout);
                    at[k] = t; atf[k] = g_frame_no_ai; }
                was[k] = v; } }
    }
    {   /* FPS_BULLET=1: a projectile's own update, func_000B9FB8(bullet, n) (its body is lifted as func_000BA014) (virtual, once per bullet per game frame). For the
         * first bullets seen: the words of the first 0x240 bytes that changed since its last update, as floats, for 14
         * updates each, to find the place and the per-frame amounts. */
        static const int bl = envi("FPS_BULLET", 0);
        /* FPS_BULLET=4: a guided projectile's update, func_000B4AC0(bullet, n) (mode at bullet + 0x280: 0 = func_000B4228, 1 = func_000B3FB4; it flies to a place and, on arrival,
         * sets flag 0x1E on its unit: Luckyman's Circle). Per game frame from fighter 0's motion 302 on: its effect's
         * place, direction, speed and time, and the bullet's own time. */
        if (bl == 4 && target == 0x000B4AC0u) { static int gl = 0; static bool go4 = false; if (g_cur_motion == 302) go4 = true;
            const uint32_t b = (uint32_t)gpr[3];
            if (go4 && gl < 400 && ok(b) && mapped(b, 0x240)) { const uint32_t m = vm_read32(0x0095B1E0u); const uint32_t arr = ok(m) ? vm_read32(m) : 0u; const uint32_t fx = arr + vm_read32(b + 0x10) * 0x310u;
                if (ok(arr) && mapped(fx, 0x310) && (int32_t)vm_read32(b + 0x10) >= 0) { gl++;
                    std::printf("[fpsprobe] guided %08X frame %llu (motion %d): place %.3f %.3f %.3f flown %.3f | direction %.4f %.4f %.4f | speed %.4f | effect time %.3f x %.3f | bullet time %.4f | +18 %u +1C %u mode %u\n",
                                b, g_frame_no_ai, g_cur_motion, rdf(fx + 0x40), rdf(fx + 0x44), rdf(fx + 0x48), rdf(fx + 0x4C), rdf(fx + 0x60), rdf(fx + 0x64), rdf(fx + 0x68), rdf(fx + 0xC8), rdf(fx + 0x90), rdf(fx + 0x94), rdf(b + 0x80),
                                vm_read32(b + 0x18), vm_read32(b + 0x1C), vm_read32(b + 0x280)); std::fflush(stdout); } } }
        if (bl == 1 && target == 0x000B9FB8u) { static uint32_t who[4]; static uint32_t was[4][0x90]; static int seen[4]; static int n = 0; int k = -1;
            const uint32_t b = (uint32_t)gpr[3];
            for (int i = 0; i < n; i++) if (who[i] == b) k = i;
            if (k < 0 && n < 4 && ok(b) && mapped(b, 0x240)) { k = n++; who[k] = b; seen[k] = 0; for (int i = 0; i < 0x90; i++) was[k][i] = vm_read32(b + 4 * i);
                std::printf("[fpsprobe] bullet %d: object %08X class %08X (frame %llu)\n", k, b, vm_read32(b), g_frame_no_ai); std::fflush(stdout);
                /* FPS_BULLET_WATCH=<offset, decimal>: with FPS_WATCH_HW=1, the write watch goes on that word of the first bullet seen */
                { static const int bw = envi("FPS_BULLET_WATCH", -1); if (bw >= 0 && k == 0 && !g_watch_ea) { g_watch_tid = GetCurrentThreadId(); { uint32_t wb = b; if (envi("FPS_BULLET_WATCH_FX", 0) == 1) { const uint32_t m = vm_read32(0x0095B1E0u); const uint32_t arr = ok(m) ? vm_read32(m) : 0u; wb = arr + vm_read32(b + 0x10) * 0x310u; std::printf("[fpsprobe] bullet 0: effect %u, its object %08X\n", vm_read32(b + 0x10), wb); } g_watch_ea = wb + (uint32_t)bw; } g_watch_last = vm_read32(g_watch_ea);
                    std::printf("[fpsprobe] watch: the bullet word at %08X (now %08X)\n", g_watch_ea, g_watch_last); std::fflush(stdout); hw_arm((ppu_context*)gpr); } } }
            else if (k >= 0 && seen[k] < envi("FPS_BULLET_LINES", 14) && mapped(b, 0x240)) {   /* FPS_BULLET_LINES=<n>: more than 14 updates */ char buf[1400]; int m = 0, cnt = 0;
                for (int i = 0; i < 0x90; i++) { const uint32_t v = vm_read32(b + 4 * i);
                    if (v != was[k][i]) { float f0, f1; std::memcpy(&f0, &was[k][i], 4); std::memcpy(&f1, &v, 4); cnt++;
                        if (m < (int)sizeof buf - 60) { const float af = f1 < 0 ? -f1 : f1;
                            if ((af > 1e-4f && af < 1e6f) || v == 0) m += std::snprintf(buf + m, sizeof buf - m, " +%X:%.4f(%+.4f)", 4 * i, f1, f1 - f0);
                            else m += std::snprintf(buf + m, sizeof buf - m, " +%X:%08X", 4 * i, v); }
                        was[k][i] = v; } }
                if (cnt) { seen[k]++; std::printf("[fpsprobe] bullet %d frame %llu: %d words:%s\n", k, g_frame_no_ai, cnt, buf); std::fflush(stdout); }
                    /* the bullet's effect object (index at bullet + 0x10): its floats + 0x30 .. + 0x9C and the velocity at bullet + 0x1E0 */
                    if (k == 0 && cnt) { const uint32_t m = vm_read32(0x0095B1E0u); const uint32_t arr = ok(m) ? vm_read32(m) : 0u; const uint32_t fx = arr + vm_read32(b + 0x10) * 0x310u;
                        if (ok(arr) && mapped(fx, 0x310)) { char fb[900]; int fn = 0; for (int i = 0x30; i < 0xA0; i += 4) { if ((i & 15) == 0) fn += std::snprintf(fb + fn, sizeof fb - fn, " | +%X:", i); fn += std::snprintf(fb + fn, sizeof fb - fn, " %.3f", rdf(fx + i)); }
                            std::printf("[fpsprobe] bullet 0 effect %08X:%s | bullet +1E0: %.3f %.3f %.3f %.3f\n", fx, fb, rdf(b + 0x1E0), rdf(b + 0x1E4), rdf(b + 0x1E8), rdf(b + 0x1EC));
                            /* the effect's end: flags + 0xBC (1 = has a life countdown at + 0xC0, 0x10 = fading, countdown at + 0xC4), speed + 0xC8, object flags + 0x14 */
                            std::printf("[fpsprobe] bullet 0 fx end: flags %X life %.4f fade %.4f speed %.4f time %.4f x %.4f obj %X +20 %d\n", vm_read32(fx + 0xBC), rdf(fx + 0xC0), rdf(fx + 0xC4), rdf(fx + 0xC8), rdf(fx + 0x90), rdf(fx + 0x94), vm_read32(fx + 0x14), (int)vm_read32(fx + 0x20)); std::fflush(stdout); } } } }
    }
    if (kLog && target == 0x00029E04u) {   /* a motion starts: func_00029E04(motion object, motion, action). Fighter 0's are logged with the time */
        {   /* FPS_BULLET=2: every object's motion starts from fighter 0's motion 303 on, with the guest's call chain (a
             * fighter's helper object, such as the thing Luckyman calls, has its own motions and starts projectiles) */
            static const int bl2 = envi("FPS_BULLET", 0); static int ol = 0; static bool go2 = false;
            if (g_cur_motion == evt_from()) go2 = true;
            if (bl2 == 2 && go2 && ol < 80) { ol++;
                ppu_context* c = (ppu_context*)gpr; char buf[400]; int n = 0; buf[0] = 0; uint32_t sp = (uint32_t)c->gpr[1];
                for (int i = 0; i < 12 && mapped(sp, 8); i++) { const uint32_t up = vm_read32(sp + 4); if (up <= sp || !mapped(up, 24)) break; n += std::snprintf(buf + n, sizeof buf - n, " %08X", vm_read32(up + 20)); sp = up; }
                std::printf("[fpsprobe] motion start: object %08X motion %d action %d frame %llu; guest LR %08X, up the stack:%s\n", (uint32_t)gpr[3], (int)(int32_t)gpr[4], (int)(int32_t)gpr[5], g_frame_no, (uint32_t)c->lr, buf); std::fflush(stdout); }
        }
        uint32_t health[8], place[8]; int slot[8], team[8];
        if (jsp_tr_fighters(health, place, slot, team, 8) > 0 && ok(health[0]) && (uint32_t)gpr[3] == vm_read32(health[0] + 0x3C)) {
            static double last = 0.0; static unsigned long long lastf = 0; static int lines = 0;
            const double t = now_ms();
            static float px = 0.0f, pz = 0.0f; const float cx = ok(place[0]) ? rdf(place[0]) : 0.0f, cz = ok(place[0]) ? rdf(place[0] + 8) : 0.0f;   /* how far the fighter went during the last motion */
            if (lines++ < 400) { std::printf("[fpsprobe] fighter 0 motion %d action %d at %.0f ms, frame %llu (%.0f ms and %llu frames after the last; moved %.2f units in it)\n", (int)(int32_t)gpr[4], (int)(int32_t)gpr[5], t, g_frame_no,
                                             last > 0.0 ? t - last : 0.0, lastf ? g_frame_no - lastf : 0ull, std::sqrt((cx - px) * (cx - px) + (cz - pz) * (cz - pz))); std::fflush(stdout); }
            px = cx; pz = cz;
            last = t; lastf = g_frame_no;
            g_cur_motion = (int)(int32_t)gpr[4]; g_motion_obj = (uint32_t)gpr[3];
            g_last_motion_ms = t; g_last_motion_frame = g_frame_no;
            /* FPS_CHAIN=<motion>: the guest's call chain when fighter 0 starts that motion (who decided the change) */
            static const int chain_m = envi("FPS_CHAIN", -1); static int chain_n = 0;
            if (chain_m >= 0 && (int)(int32_t)gpr[4] == chain_m && chain_n++ < 4) {
                ppu_context* c = (ppu_context*)gpr; char buf[400]; int n = 0; buf[0] = 0; uint32_t sp = (uint32_t)c->gpr[1];
                for (int i = 0; i < 14 && mapped(sp, 8); i++) { const uint32_t up = vm_read32(sp + 4); if (up <= sp || !mapped(up, 24)) break; n += std::snprintf(buf + n, sizeof buf - n, " %08X", vm_read32(up + 20)); sp = up; }
                std::printf("[fpsprobe] chain: motion %d starts; guest LR %08X, saved return addresses up the stack:%s\n", chain_m, (uint32_t)c->lr, buf); std::fflush(stdout);
            }
        }
    }
    if (scan_() >= 0 && !g_scan_at && target == 0x00029E04u && (int)(int32_t)gpr[4] == scan_()) {
        uint32_t health[8], place[8]; int slot[8], team[8];
        if (jsp_tr_fighters(health, place, slot, team, 8) > 0 && ok(health[0]) && (uint32_t)gpr[3] == vm_read32(health[0] + 0x3C)) g_scan_at = g_frame_no + 10;
    }
    if (target != kFrameEnd) return;
    g_frame_no++;
    g_map_epoch++;   /* mapped(): a new frame, ask Windows again */
    { static const bool maplog = envi("FPS_MAPLOG", 0) == 1;
      if (maplog && (g_frame_no % 600) == 0) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); const unsigned asked = g_map_asked.exchange(0); const double ms = (double)g_map_q.exchange(0) * 1000.0 / (double)f.QuadPart;
          std::printf("[fpsprobe] mapped(): %u calls, %u questions to Windows in the last 600 frames, %.1f ms in them (%.1f us each)\n", g_map_calls.exchange(0), asked, ms, asked ? ms * 1000.0 / asked : 0.0); std::fflush(stdout); } }
    g_frame_no_ai = g_frame_no;
    if (dyn_on()) dyn_frame_end();
    {   /* FPS_MENU=1: the main menu's cursor row (the word at 0x00956550): a line per change with the time and the game
         * frames since the last one, to time a held direction's repeat. */
        static const int ml = envi("FPS_MENU", 0);
        if (ml == 1) { static uint32_t was = 0xFFFFFFFFu; static double at = 0.0; static unsigned long long atf = 0; static int lines = 0;
            const uint32_t v = vm_read32(0x00956550u);
            if (v != was && lines < 200) { const double t = now_ms(); lines++;
                std::printf("[fpsprobe] menu row %d -> %d (%.0f ms and %llu frames after the last change)\n", (int)was, (int)v, at > 0.0 ? t - at : 0.0, atf ? g_frame_no - atf : 0ull); std::fflush(stdout);
                was = v; at = t; atf = g_frame_no; } }
    }
    {   /* FPS_CAM=1: Player 1's camera (class 0x00874DF8, the first one after his health object; + 0x90 its position)
         * against his place, about ten lines a real second: how far behind and how high it sits, with the motion and
         * the time since that motion began, to compare how the camera follows at 30 and at 60. */
        static const int cm = envi("FPS_CAM", 0); static uint32_t cam = 0, of = 0, hp = 0, pl = 0; static double last = 0.0; static int lines = 0;
        if (cm == 1 && lines < 900) { uint32_t health[8], place[8]; int slot[8], team[8];
            /* Training's fighter list finds the place through the camera and loses it in a fast dash at 30: keep the last one */
            if (jsp_tr_fighters(health, place, slot, team, 8) > 0 && ok(health[0]) && ok(place[0])) { hp = health[0]; pl = place[0]; }
            health[0] = hp; place[0] = pl;
            if (hp && pl && mapped(hp, 4) && mapped(pl, 12)) {
                if (of != health[0]) { cam = 0; of = health[0];
                    for (uint32_t a = health[0]; a < health[0] + 0x10000u && mapped(a, 0x100); a += 4) if (vm_read32(a) == 0x00874DF8u) { cam = a; break; }
                    std::printf("[fpsprobe] cam: Player 1's camera object %08X (health object %08X)\n", cam, health[0]); std::fflush(stdout); }
                const double t = now_ms();
                if (cam && t - last >= 100.0) { last = t; lines++;
                    const float cx = rdf(cam + 0x90), cy = rdf(cam + 0x94), cz = rdf(cam + 0x98), fx = rdf(place[0]), fy = rdf(place[0] + 4), fz = rdf(place[0] + 8);
                    std::printf("[fpsprobe] cam: motion %d +%.0f ms: behind %.2f, above %.2f (camera %.2f %.2f %.2f, fighter %.2f %.2f %.2f)\n", g_cur_motion, t - g_last_motion_ms,
                                std::sqrt((cx - fx) * (cx - fx) + (cz - fz) * (cz - fz)), cy - fy, cx, cy, cz, fx, fy, fz); std::fflush(stdout); } } }
    }
    {   /* FPS_GAUGE=1: fighter 0's whole-number gauges on the health object (+0x90 health, +0x9C Stamina, +0xA0 Stamina limit,
         * +0x1A4 build-up): a line each time the change per game frame becomes another one, with how long the last one held. */
        static const int gg = envi("FPS_GAUGE", 0); static const uint32_t offs[4] = { 0x90, 0x9C, 0xA0, 0x1A4 };
        static int32_t was[4], step[4]; static unsigned long long since[4]; static double since_ms[4]; static bool have = false; static int lines = 0;
        if (gg == 1 && lines < 500) { uint32_t health[8], place[8]; int slot[8], team[8];
            if (jsp_tr_fighters(health, place, slot, team, 8) > 0 && ok(health[0]) && mapped(health[0], 0x1A8)) { const double t = now_ms();
                for (int k = 0; k < 4; k++) { const int32_t v = (int32_t)vm_read32(health[0] + offs[k]);
                    if (have) { const int32_t d = v - was[k];
                        if (d != step[k]) {
                            if (step[k] != 0) { std::printf("[fpsprobe] gauge +0x%X: %+d a frame for %llu frames and %.0f ms (%.0f a second), now %d\n", offs[k], step[k], g_frame_no - since[k], t - since_ms[k],
                                                            (t - since_ms[k]) > 1.0 ? (double)step[k] * (double)(g_frame_no - since[k]) * 1000.0 / (t - since_ms[k]) : 0.0, was[k]); lines++; }
                            step[k] = d; since[k] = g_frame_no; since_ms[k] = t; } }
                    was[k] = v; }
                have = true; std::fflush(stdout); } else have = false; }
    }
    {   /* FPS_FX_RATE=<n>: the effect manager's own rate, Q = *(0x0096CF90): Q+4 frames a second (30.0), Q+8 seconds a frame
         * (1/30). Written every frame as n and 1/n (n = 0: the engine's rate), to see whether the effects follow it. */
        static const int fr = envi("FPS_FX_RATE", -1); static int said = 0;
        if (fr >= 0) { const uint32_t q = vm_read32(0x0096CF90u); const float want = fr > 0 ? (float)fr : rdf(kRateAt);
            if (ok(q) && mapped(q, 12) && want > 1.0f && rdf(q + 4) != want) {
                if (said++ < 6) { std::printf("[fpsprobe] fx rate: Q %08X had %.3f / %.5f, set to %.3f / %.5f\n", q, rdf(q + 4), rdf(q + 8), want, 1.0f / want); std::fflush(stdout); }
                wrf(q + 4, want); wrf(q + 8, 1.0f / want); } }
    }
    {   /* FPS_REGEN_UNIT=<n>: the fixed amounts a fighter's health component adds once per game frame (func_00088A3C health,
         * func_0008A798 Stamina; each after a wait timer in seconds): health + 0xE0 health that comes back (20), + 0x104
         * Stamina that comes back (200), + 0x108 Stamina limit that comes back, + 0x10C Stamina drain while dashing (-100).
         * The game hands them on by tail calls (no function hook fits), so the stored amounts themselves are scaled by
         * n / rate, once per fighter and again when the game writes a new one. Whole numbers only: a test stand-in. */
        static const int ru = envi("FPS_REGEN_UNIT", 0); static const uint32_t ro[5] = { 0xE0, 0xE8, 0x104, 0x108, 0x10C };   /* + 0xE8: the amount func_0008A798 hands to func_00087658 every frame (a dash: Stamina 100 a frame) */
        static uint32_t who[8]; static int32_t scaled[8][5], orig[8][5]; static int said = 0;
        const int rate = (int)vm_read32(kRateAt + 4);
        if (ru > 0 && rate > 1 && (rate != ru || dyn_on())) { uint32_t health[8], place[8]; int slot[8], team[8];
            const int n = jsp_tr_fighters(health, place, slot, team, 8);
            for (int k = 0; k < n && k < 8; k++) { if (!ok(health[k]) || !mapped(health[k], 0x110)) continue;
                for (int q = 0; q < 5; q++) { const int32_t cur = (int32_t)vm_read32(health[k] + ro[q]);
                    if (who[k] == health[k] && cur == scaled[k][q]) { if (!dyn_on() || orig[k][q] * ru / rate == cur) continue; }   /* still what was written here (FPS_DYN: and still right for this frame's rate) */
                    else orig[k][q] = cur;                                                                                        /* the game wrote a new amount */
                    scaled[k][q] = (dyn_on() ? orig[k][q] : cur) * ru / rate; vm_write32(health[k] + ro[q], (uint32_t)scaled[k][q]);
                    if (cur != 0 && said++ < 80) { std::printf("[fpsprobe] regen: fighter %d's amount per frame at +0x%X %d -> %d (frame %llu)\n", k, ro[q], cur, scaled[k][q], g_frame_no); std::fflush(stdout); } }
                who[k] = health[k]; }
        }
    }
    {   /* FPS_FX=1: how long each game effect lives. The effect objects (0x310 bytes each) are an array at [*(0x0095B1E0)];
         * +0xBC flags (bit 0 set when it starts, func_003A0A9C), +0xC0 and +0xC4 floats written as rate x value. A line when
         * an object's flags go from set to 0: its life in ms and game frames, and +0xC0 / +0xC4 at the start. */
        static const int fx = envi("FPS_FX", 0); static double t0[96]; static unsigned long long f0[96]; static float c0[96], c4[96]; static uint32_t fl0[96]; static int lines = 0;
        if (fx == 1 && lines < 400) { const uint32_t m = vm_read32(0x0095B1E0u); const uint32_t arr = ok(m) ? vm_read32(m) : 0u;
            if (ok(arr)) { const double t = now_ms();
                for (int i = 0; i < 96; i++) { const uint32_t o = arr + i * 0x310u; if (!mapped(o, 0x310)) break;
                    const uint32_t fl = vm_read32(o + 0xBC);
                    if ((fl & 1u) && t0[i] == 0.0) { t0[i] = t; f0[i] = g_frame_no; c0[i] = rdf(o + 0xC0); c4[i] = rdf(o + 0xC4); fl0[i] = fl; }
                    else if (!(fl & 1u) && t0[i] != 0.0) {
                        std::printf("[fpsprobe] fx %d: lived %.0f ms and %llu frames (flags %X, +0xC0 %.3f, +0xC4 %.3f at the start; %.0f ms after fighter 0's motion %d)\n", i, t - t0[i], g_frame_no - f0[i], fl0[i], c0[i], c4[i], t0[i] - g_last_motion_ms, g_cur_motion);
                        lines++; t0[i] = 0.0; } }
                std::fflush(stdout); } }
    }
    {   /* FPS_HBOX=<motion>: for 40 frames after fighter 0 starts that motion, the words that change from frame to frame in
         * every hitbox object (list at *(0x00951958): count +4, entries of 0x24 bytes from +8, entry +0 = object of 0x810 bytes) */
        static const int hb = envi("FPS_HBOX", -1); static uint32_t snap[12][0x204]; static uint32_t snap_of[12]; static int lines = 0;
        if (hb >= 0 && g_cur_motion >= hb && g_cur_motion <= hb + envi("FPS_HBOX_SPAN", 0) && g_frame_no - g_last_motion_frame <= 40 && lines < 1500) {
            const uint32_t mgr = vm_read32(0x00951958u);
            if (ok(mgr) && mapped(mgr, 8 + 12 * 0x24)) { const int cnt = (int)vm_read32(mgr + 4);
                for (int i = 0; i < cnt && i < 12; i++) { const uint32_t o = vm_read32(mgr + 8 + i * 0x24); if (!ok(o) || !mapped(o, 0x810)) continue;
                    if (snap_of[i] != o) { snap_of[i] = o; for (int k = 0; k < 0x204; k++) snap[i][k] = vm_read32(o + 4 * k);
                        std::printf("[fpsprobe] hbox %d: object %08X class %08X kind %d, first look at frame %llu after motion %d\n", i, o, vm_read32(o), (int)vm_read32(o + 0x784), g_frame_no - g_last_motion_frame, g_cur_motion); lines++; continue; }
                    char buf[900]; int n = 0, ch = 0; buf[0] = 0;
                    for (int k = 0; k < 0x204; k++) { const uint32_t v = vm_read32(o + 4 * k); if (v == snap[i][k]) continue; ch++;
                        if (n < (int)sizeof buf - 60) { if (v > 0x38000000u && v < 0x4A000000u) n += std::snprintf(buf + n, sizeof buf - n, " +%X:%.4f", 4 * k, rdf(o + 4 * k)); else n += std::snprintf(buf + n, sizeof buf - n, " +%X:%X>%X", 4 * k, snap[i][k], v); }
                        snap[i][k] = v; }
                    if (ch) { std::printf("[fpsprobe] hbox %d motion %d frame %llu: %d words:%s\n", i, g_cur_motion, g_frame_no - g_last_motion_frame, ch, buf); lines++; } }
                std::fflush(stdout); }
        }
    }
    /* FPS_SLOT=<first motion>,<last motion>: the motion object's current slot (what "motion ended", condition type 1, reads
     * through func_0002897C / func_00029A10: object + 0x20C + index x 36, index at +0x29C; 100 and up are the model's own
     * list); the animation track behind it, 28 words, once a frame while fighter 0 plays a motion in that range.
     * FPS_WATCH_END=<motion>: a hardware write watch on the track's word at +0x38 (FPS_WATCH_OFF=<n> for another offset)
     * from the first frame end of that motion. */
    {
        static int lo = -2, hi = -2, wm = -2, lines = 0;
        if (lo == -2) { lo = hi = -1; const char* e = sw("FPS_SLOT"); if (e && *e) { lo = std::atoi(e); const char* c = std::strchr(e, ','); hi = c ? std::atoi(c + 1) : lo; } wm = envi("FPS_WATCH_END", -1); }
        if ((lo >= 0 || wm >= 0) && ok(g_motion_obj) && !jsp_session_on()) {
            const uint32_t idx = vm_read32(g_motion_obj + 0x29C); uint32_t slot = 0;
            if (idx < 100u) slot = g_motion_obj + 0x20C + idx * 36u;
            else { const uint32_t c = vm_read32(g_motion_obj + 0xC), m = ok(c) ? vm_read32(c + 0x70) : 0u; if (ok(m) && vm_read32(m + 4)) slot = m + 0x24 + (idx - 100u) * 36u; }
            /* "ended" (func_00071F28) = bit 0 of the word at track + 0x38, track = [[[slot] + 0x1C] + 0x18] */
            uint32_t trk = 0;
            if (ok(slot) && mapped(slot, 36)) { const uint32_t an = vm_read32(slot), pl = ok(an) && mapped(an, 0x20) ? vm_read32(an + 0x1C) : 0u; trk = ok(pl) && mapped(pl, 0x1C) ? vm_read32(pl + 0x18) : 0u; }
            if (ok(trk) && mapped(trk, 0x80)) {
                if (lo >= 0 && g_cur_motion >= lo && g_cur_motion <= hi && lines++ < 160) {
                    char buf[700]; int n = 0;
                    for (int k = 0; k < 28; k++) { const uint32_t v = vm_read32(trk + 4 * k); if (v > 0x3A000000u && v < 0x48000000u) n += std::snprintf(buf + n, sizeof buf - n, " %.4f", rdf(trk + 4 * k)); else n += std::snprintf(buf + n, sizeof buf - n, " %X", v); }
                    std::printf("[fpsprobe] track: frame %llu motion %d at %08X:%s\n", g_frame_no, g_cur_motion, trk, buf); std::fflush(stdout);
                }
                if (wm >= 0 && g_cur_motion == wm && !g_watch_ea) {
                    g_watch_tid = GetCurrentThreadId(); g_watch_ea = trk + envi("FPS_WATCH_OFF", 0x38); g_watch_last = vm_read32(g_watch_ea);
                    std::printf("[fpsprobe] watch: the track word at %08X (now %08X)\n", g_watch_ea, g_watch_last); std::fflush(stdout);
                    hw_arm((ppu_context*)gpr);
                }
            }
        }
    }
    if (g_scan_at) { uint32_t health[8], place[8]; int slot[8], team[8]; if (jsp_tr_fighters(health, place, slot, team, 8) > 0 && ok(health[0])) { scan_tick(health[0], g_frame_no); if (g_frame_no >= g_scan_at) { static const int wf = envi("FPS_WATCH_FIGHTER", 0); watch_arm(wf > 0 && wf < 8 && ok(health[wf]) ? health[wf] : health[0], (ppu_context*)gpr); } } }   /* FPS_WATCH_FIGHTER=<n>: the watch path starts at that fighter's health object */
    {   /* FPS_HLIST=1: the hit list (*(0x00951958): count at + 4, entries of 0x24 bytes from + 8, entry + 0 = the hitbox
         * object) is filled again every frame; a line whenever its count or its first objects change, with the time since
         * fighter 0's motion started: the frames in which an attack's hitbox is there. */
        static const int hl = envi("FPS_HLIST", 0); static int was_n = -1; static uint32_t was_o[6]; static int lines = 0;
        if (hl == 1 && lines < 1200) { const uint32_t mgr = vm_read32(0x00951958u);
            if (ok(mgr) && mapped(mgr, 8 + 6 * 0x24)) { const int cnt = (int)vm_read32(mgr + 4); uint32_t o[6] = { 0, 0, 0, 0, 0, 0 }; bool diff = cnt != was_n;
                for (int i = 0; i < 6 && i < cnt; i++) { o[i] = vm_read32(mgr + 8 + i * 0x24); if (o[i] != was_o[i]) diff = true; }
                if (diff) { std::printf("[fpsprobe] hit list: %d entries (%08X %08X %08X %08X %08X %08X) at frame %llu, %.0f ms and %llu frames after fighter 0 started motion %d\n", cnt, o[0], o[1], o[2], o[3], o[4], o[5], g_frame_no, now_ms() - g_last_motion_ms, g_frame_no - g_last_motion_frame, g_cur_motion); std::fflush(stdout); lines++; }
                was_n = cnt; for (int i = 0; i < 6; i++) was_o[i] = o[i]; } }
    }
    {   /* FPS_ATK: every hitbox of the attack components seen by fps_atk_enter, once a game frame */
        static int lines = 0;
        if (g_atk_n > 0 && lines < 600 && atk_in_range()) {
            for (int i = 0; i < g_atk_n; i++) { const uint32_t comp = g_atk_comp[i]; if (!ok(comp) || !mapped(comp, 0x20)) continue;
                uint32_t node = vm_read32(comp + 0x18); char buf[900]; int n = 0, cnt = 0; buf[0] = 0;
                for (int k = 0; k < 5 && ok(node) && mapped(node, 12); k++) { const uint32_t h = vm_read32(node + 8); if (!ok(h) || !mapped(h, 0x128)) break; cnt++;
                    n += std::snprintf(buf + n, sizeof buf - n, " | %08X active %d frames %d start %d %.4f/%.4f on %d %.4f/%.4f flags %X hitlist %X %X %X %X", h, (int)vm_read32(h + 0x34), (int)vm_read32(h + 0x30),
                                       (int)vm_read32(h + 4), rdf(h + 8), rdf(h + 0x14), (int)vm_read32(h + 0x1C), rdf(h + 0x20), rdf(h + 0x2C), vm_read32(h + 0xF0), vm_read32(h + 0x40), vm_read32(h + 0x44), vm_read32(h + 0x48), vm_read32(h + 0x4C));
                    node = vm_read32(node + 4); }
                lines++; std::printf("[fpsprobe] attack list %08X frame %llu (%llu after motion %d): %d%s\n", comp, g_frame_no, g_frame_no - g_last_motion_frame, g_cur_motion, cnt, buf); }
            std::fflush(stdout); }
    }
    if (kLog) {   /* every fighter's health (health object + 0x90, in 1/100): a line when it changes, with the time since fighter 0's last motion start (when a hit lands) */
        uint32_t health[8], place[8]; int slot[8], team[8]; static int32_t was[8]; static bool have = false; static int lines = 0;
        const int n = jsp_tr_fighters(health, place, slot, team, 8);
        if (n > 0) { const double t = now_ms();
            for (int k = 0; k < n && k < 8; k++) { if (!ok(health[k])) continue; const int32_t hp = (int32_t)vm_read32(health[k] + 0x90);
                static int ups = 0;   /* health coming back fills the log at 60: only the first 30 such lines */
                if (have && hp != was[k] && (hp < was[k] ? lines++ < 300 : ups++ < 30)) {
                    /* fighter 0's action frame counter: [[[health + 8] + 0x60] + 0x18C] + 0xF4 (= object + 0x704) */
                    float cnt = -1.0f; { uint32_t q = ok(health[0]) ? vm_read32(health[0] + 8) : 0u; q = ok(q) ? vm_read32(q + 0x60) : 0u; q = ok(q) ? vm_read32(q + 0x18C) : 0u; if (ok(q) && mapped(q + 0xF4, 4)) cnt = rdf(q + 0xF4); }
                    std::printf("[fpsprobe] fighter %d health %d -> %d at %.0f ms, frame %llu (%.0f ms and %llu frames after fighter 0 started motion %d; its action frame counter %.2f)\n", k, was[k], hp, t, g_frame_no, t - g_last_motion_ms, g_frame_no - g_last_motion_frame, g_cur_motion, cnt); std::fflush(stdout); }
                was[k] = hp; }
            have = true; } else have = false;
    }
    if (kLog) {   /* fighter 0 in the air: time off the ground and the highest point (a jump) */
        uint32_t health[8], place[8]; int slot[8], team[8];
        static float ground = 0.0f, top = 0.0f; static bool have = false, air = false; static double t_up = 0.0; static unsigned long long f_up = 0; static int still = 0;
        if (jsp_tr_fighters(health, place, slot, team, 8) > 0 && ok(place[0])) {
            const float y = rdf(place[0] + 4);
            if (!have) { have = true; ground = y; }
            if (!air) {
                if (y > ground + 0.05f) { air = true; t_up = now_ms(); f_up = g_frame_no; top = y; }
                else if (std::fabs(y - ground) < 0.001f) still++; else { still = 0; ground = y; }
            } else {
                if (y > top) top = y;
                if (y <= ground + 0.02f) { air = false; std::printf("[fpsprobe] fighter 0 was off the ground for %.0f ms (%llu frames), highest %.2f above it\n", now_ms() - t_up, g_frame_no - f_up, top - ground); std::fflush(stdout); }
            }
        } else have = false;
    }
    const int game_n = (int)(int32_t)gpr[4];
    if (kWaitN > 0 && game_n >= 1) {
        /* J-Adventure's world map is written for 30 frames a second (no rate in its code): its frames keep the game's
         * own 2 vblanks, and FPS_DYN takes the rate to 30 within a few frames (2026-12-19; FPS_MAP30=0 off) */
        static const int map30 = envi("FPS_MAP30", 1);
        const bool slow = map30 == 1 && kWaitN == 1 && game_n == 2 && dyn_on() && g_slow_seen + 1 == g_frame_no_ai;
        { static bool was = false; if (slow != was) { was = slow; std::fprintf(stderr, "[fpsprobe] 30-only scene (J-Adventure map): %s at frame %llu\n", slow ? "on, frames wait 2 vblanks" : "off", g_frame_no_ai); } }
        gpr[4] = (uint64_t)(slow ? 2 : kWaitN);
    }
    if (!kLog) return;
    static int frames = 0; static double t0 = 0.0;
    const double t = now_ms();
    if (t0 == 0.0) t0 = t;
    frames++;
    if (t - t0 >= 1000.0) { second_line(frames, t - t0, game_n, g_pad); frames = 0; t0 = t; }
}

/* feat_fast_load.cpp jsp_vblank_speed: how many times faster the 60 Hz clock runs (1 = normal) */
extern "C" double fps_probe_vblank_x(void) { return (kX > 1.0 && !jsp_session_on()) ? kX : 1.0; }

/* main.cpp frame_clock: how many vblanks one flip takes (the hold of an early flip, LATE_FLIP rule 2; the game's 2) */
extern "C" double fps_probe_gap(void) { return (kWaitN > 0 && !jsp_session_on()) ? (double)kWaitN : 2.0; }

/* ---- the engine's frame-rate getters, per call site (feat_fps_probe.hooks.json) ----
 * About 120 places in the game ask for the frame rate. Some make a step per frame from it (1 / rate: right at any rate),
 * others turn the game's data, written in frames at 30 a second, into seconds or back (frames = seconds x rate): those run
 * twice as fast at 60. The switches let a test answer those places with the data's rate:
 *   FPS_UNIT=<n>         the rate the data's frames are written for (30); 0 (default) = no per-site answers
 *   FPS_UNIT_INT=1       every place that asks for the whole-number rate gets FPS_UNIT ...
 *   FPS_REAL_SITES=<hex,hex,...>   ... but these return addresses get the real rate
 *   FPS_UNIT_SITES=<hex,hex,...>   places that ask for the float rate and get FPS_UNIT
 *   FPS_SITES_LOG=1      every 10 s: the places that asked since the last line, with their counts */
namespace {
int unit_() { static const int v = envi("FPS_UNIT", 0); return v; }
bool unit_int_() { static const bool v = envi("FPS_UNIT_INT", 0) == 1; return v; }
bool sites_log_() { static const bool v = envi("FPS_SITES_LOG", 0) == 1; return v; }
int site_list(const char* key, uint32_t* out, int max)
{
    int n = 0; const char* e = sw(key);
    while (e && *e && n < max) { char* end; const unsigned long v = std::strtoul(e, &end, 16); if (end == e) break; out[n++] = (uint32_t)v; e = *end ? end + 1 : end; }
    return n;
}
bool in_list(const char* key, uint32_t lr, uint32_t* store, int* count)
{
    if (*count < 0) *count = site_list(key, store, 64);
    for (int i = 0; i < *count; i++) if (store[i] == lr) return true;
    return false;
}
struct Site { uint32_t lr; unsigned n, last; };
Site g_sites[2][160]; int g_nsites[2] = { 0, 0 };
SRWLOCK g_site_lock = SRWLOCK_INIT;
void site_count(int which, uint32_t lr)
{
    AcquireSRWLockExclusive(&g_site_lock);
    int i = 0; for (; i < g_nsites[which]; i++) if (g_sites[which][i].lr == lr) break;
    if (i == g_nsites[which] && i < 160) { g_sites[which][i] = { lr, 0, 0 }; g_nsites[which]++; }
    if (i < 160) g_sites[which][i].n++;
    static double last = 0.0; const double t = now_ms();
    if (last == 0.0) last = t;
    if (t - last >= 10000.0) {
        last = t;
        for (int w = 0; w < 2; w++) {
            char buf[4000]; int n = std::snprintf(buf, sizeof buf, "[fpsprobe] sites, %s rate, calls in 10 s:", w ? "int" : "float");
            for (int k = 0; k < g_nsites[w] && n < (int)sizeof buf - 40; k++) { Site& s = g_sites[w][k];
                if (s.n != s.last) { n += std::snprintf(buf + n, sizeof buf - n, " %08X=%u", s.lr, s.n - s.last); s.last = s.n; } }
            std::printf("%s\n", buf);
        }
        std::fflush(stdout);
    }
    ReleaseSRWLockExclusive(&g_site_lock);
}
}
/* FPS_FLIP_SYNC (2026-12-14: flicker, a white scene, stalls and a device reset at 60 at 5K).
 * What the game does per frame (ring words and a 250 ms watch of put / get / label 0x10, runs fps113 and fps114):
 *   build the frame's command lists (two sets of buffers used in turn, IO offsets {0x00A11000, 0x00311000} and
 *   {0x00611000, 0x00011000}; frame j+2 is written over the set of frame j);
 *   frame end func_006507DC(display, N): wait until the last flip is done, reset the flip status, wait for N vblanks
 *   but only when N > 1;
 *   right after it returns: [SEMAPHORE_ACQUIRE label 0x10 == 0][CALL list a][CALL list b][FLIP] and the put flush
 *   (the label stays 0), then on to building the next frame over the set of the frame before.
 * So the game counts on the RSX being through with frame j-1 when it starts writing frame j+1. "Flip j-1 is done"
 * only says the walker reached the marker; the frame clock presents that frame after it (prepare reads the frame's
 * guest memory there), and that takes long when the GPU is the limit. With N = 2 the two vblanks come from the frame
 * clock's own thread, so they come after that present; with N = 1 nothing waits for it.
 * With this switch a frame end asked for 1 vblank returns only once the frame clock has served every flip the walker
 * has reached (main.cpp g_flip_served: presented, guest memory read, walked on to `put`), 100 ms at most; after 3
 * limits in a row no wait for 2 s. Not in sessions. On by itself with FPS_WAIT_N=1 (FPS_FLIP_SYNC=0 = off, for tests:
 * at 1 vblank without it the picture breaks as soon as a present takes longer than the game needs for a frame). */
extern "C" { extern volatile LONG g_flip_served; extern HANDLE g_flip_served_ev; unsigned cellGcm_flip_request_count(void); }
namespace {
int flipsync_() { static const int v = envi("FPS_FLIP_SYNC", kWaitN == 1 ? 1 : 0); return v; }   /* on with FPS_WAIT_N=1 unless FPS_FLIP_SYNC=0 */
int g_fs_n = 0;
}
extern "C" void fps_flipsync_enter(ppu_context* ctx) { g_fs_n = (int)(int32_t)ctx->gpr[4]; }
extern "C" void fps_flipsync_leave(ppu_context*)
{
#if JSP_EXPERIMENTS
    { static const int slow = envi("FPS_TEST_DELAY_MS", 0); if (slow > 0 && !jsp_session_on()) Sleep((DWORD)slow); }   /* test only: every frame end takes this much longer (a slow PC, to see what follows the real time and what follows the game's step) */
#endif
    if (flipsync_() != 1 || g_fs_n != 1 || jsp_session_on()) return;
    static unsigned n = 0, late = 0, row = 0, held = 0; static double sum = 0.0, worst = 0.0; static ULONGLONG skip_until = 0;
    if (n == 0) { std::fprintf(stderr, "[fpsprobe] FPS_FLIP_SYNC: a frame end with 1 vblank waits until the frame clock has presented and read every flip it has reached\n"); }
    n++;
    if (!(skip_until && GetTickCount64() < skip_until) && (int32_t)((uint32_t)g_flip_served - cellGcm_flip_request_count()) < 0) {
        const double t0 = now_ms();
        bool timed_out = false;
        while ((int32_t)((uint32_t)g_flip_served - cellGcm_flip_request_count()) < 0) {
            if (now_ms() - t0 >= 100.0) { timed_out = true; break; }
            if (g_flip_served_ev) WaitForSingleObject(g_flip_served_ev, 1); else Sleep(1);
        }
        const double w = now_ms() - t0;
        held++; sum += w; if (w > worst) worst = w;
        if (timed_out) { late++; if (++row >= 3) { row = 0; skip_until = GetTickCount64() + 2000; } } else row = 0;   /* nothing is being presented: do not hold every frame for 100 ms */
    }
    if ((n % 3600) == 0) { std::fprintf(stderr, "[fpsprobe] FPS_FLIP_SYNC: %u frame ends, the last 3600: %u waited, %.2f ms each on average (longest %.1f); %u gave up after 100 ms so far\n", n, held, held ? sum / held : 0.0, worst, late); sum = 0.0; worst = 0.0; held = 0; }
}
extern "C" void fps_rate_enter(ppu_context*) {}
extern "C" void fps_rate_f_leave(ppu_context* ctx)
{
    const uint32_t lr = (uint32_t)ctx->lr;
    if (sites_log_()) site_count(0, lr);
    if (lr == 0x00491E20u && dyn_on()) { ctx->fpr[1] = (double)kRate; return; }   /* FPS_DYN: a timer's step is made for the full rate */
    /* An effect's life: func_003A0A9C (effect start) stores seconds x rate at effect + 0xC0, and func_003A15E8 takes
     * step x play speed off it every game frame. With FPS_FX_STEP the step is unit / rate, so the life has to be in
     * units too, or it lasts rate / unit times as long (a beam's hit area is switched off when its effect's life ends:
     * Tsuna's far Circle hit a fifth time at 60). The fade after it (effect + 0xC4, sites 003A09F8 / 003A0A3C) loses the
     * play speed per frame without the step and keeps the real rate. On with FPS_FX_STEP; FPS_FXLIFE_FIX=0 turns it off. */
    if (lr == 0x003A0B28u) { static const int fxu = envi("FPS_FXLIFE_FIX", 1) != 0 ? envi("FPS_FX_STEP", 0) : 0; if (fxu > 0 && !jsp_session_on()) { ctx->fpr[1] = (double)fxu; return; } }
    if (unit_() <= 0 || jsp_session_on()) return;
    static uint32_t list[64]; static int n = -1;
    if (in_list("FPS_UNIT_SITES", lr, list, &n)) ctx->fpr[1] = (double)unit_();
}
/* ---- the match clock under FPS_DYN (2026-12-21) ----
 * The battle clock counts game frames: limit = seconds x rate (func_00100E98), one tick a frame (func_001012E8), shown
 * seconds = frames / rate (func_00100F80, func_001012E8). With FPS_DYN the rate word follows the real frame time, so a
 * slow frame showed a higher number and below the full rate the clock ran slow. These asks get the full rate, and the
 * tick below adds full rate / this frame's rate. FPS_CLOCK_FIX=0 turns both off. */
namespace {
int clockfix_() { static const int v = envi("FPS_CLOCK_FIX", 1); return v; }
bool clock_site(uint32_t lr) { switch (lr) { case 0x00100EC8u: case 0x00101184u: case 0x001011ACu: case 0x001011B8u: case 0x00101330u: case 0x00101360u: case 0x0010136Cu: return true; default: return false; } }
}
/* The tick: func_001012E8(clock, counters = clock + 0x2C) adds one to counters + 0 and + 4. It is reached by a jump, so
 * it takes no hook; the hook is on func_00100F80(clock), which works out the time left every frame. There, for every
 * tick since its last call, the part of a full-rate frame this frame is longer by is added (carried until it makes a
 * whole tick). */
extern "C" void fps_clock_tick_enter(ppu_context* ctx)
{
    static double acc = 0.0; static uint32_t last_obj = 0, last_n = 0; static int said = 0;
    if (!enabled() || !dyn_on() || clockfix_() == 0) return;
    const uint32_t o = (uint32_t)ctx->gpr[3];
    if (!ok(o)) return;
    const uint32_t t = o + 0x2Cu, n = vm_read32(t + 4);
    if (o != last_obj || n < last_n) { last_obj = o; last_n = n; acc = 0.0; return; }   /* another clock, or a new match */
    const uint32_t ticks = n - last_n; last_n = n;
    if (ticks == 0 || ticks > 4 || !(g_dyn_rate > 1.0f) || g_dyn_rate >= (float)kRate) return;
    acc += (double)ticks * ((double)kRate / (double)g_dyn_rate - 1.0);
    if (acc >= 1.0) { const uint32_t w = (uint32_t)acc; acc -= (double)w;
        vm_write32(t, vm_read32(t) + w); vm_write32(t + 4, n + w); last_n = n + w;
        if (said++ < 4) { std::fprintf(stderr, "[fpsprobe] FPS_CLOCK_FIX: the match clock takes %u more tick(s) on a frame of 1/%.1f s\n", w, g_dyn_rate); } }
}
extern "C" void fps_rate_i_leave(ppu_context* ctx)
{
    const uint32_t lr = (uint32_t)ctx->lr;
    if (sites_log_()) site_count(1, lr);
    if (clock_site(lr) && dyn_on() && clockfix_() != 0) { ctx->gpr[3] = (uint64_t)kRate; return; }   /* FPS_DYN: the match clock is made for the full rate */
    if (unit_() <= 0 || jsp_session_on()) return;
    static uint32_t real[64]; static int nr = -1; static uint32_t list[64]; static int n = -1;
    if (unit_int_() ? !in_list("FPS_REAL_SITES", lr, real, &nr) : in_list("FPS_UNIT_SITES", lr, list, &n)) ctx->gpr[3] = (uint64_t)unit_();
}

/* ---- the fighter's animation step (feat_fps_probe.hooks.json) ----
 * func_0004ABFC(fighter object, f1 = step) adds the step to the animation frame at +0x704. The caller passes the motion
 * speed (+0x75C), so the animation moves one data frame per game frame whatever the engine's frame rate is.
 *   FPS_ANIM_UNIT=<n>    the rate the animation data is made for (30): the step is multiplied by n / the engine's rate */
extern "C" void fps_noop_leave(ppu_context*) {}
/* FPS_BULLET=2: the motion's event time. func_00073910(events = motion component + 0x194, f1 = the motion's time now,
 * r5) collects the motion events between the time of the last frame (events + 0x428) and now (a projectile is started
 * by an event of kind 5, read by the projectile manager, func_0008F108). Lines from fighter 0's motion 303 on. */
extern "C" void fps_evt_enter(ppu_context* ctx)
{
    if (!enabled()) return;   /* a probe: Experiments builds, never in a session */
    static const int on = envi("FPS_BULLET", 0); static int lines = 0; static bool go = false;
    if (on != 2 || lines >= 3000) return;
    if (g_cur_motion == evt_from()) go = true;
    const uint32_t ev = (uint32_t)ctx->gpr[3];
    if (!go || !ok(ev) || !mapped(ev, 0x42C)) return;
    /* FPS_EVT_SELF=1: only fighter 0's own events object: the one whose time was restarted (-1) in the game frame in
     * which fighter 0's motion started */
    { static const int self = envi("FPS_EVT_SELF", 0); static uint32_t mine = 0;
      if (self == 1) { if (!mine && rdf(ev + 0x428) == -1.0f && g_frame_no_ai == g_last_motion_frame) mine = ev; if (ev != mine) return; } }
    lines++;
    std::printf("[fpsprobe] events %08X (motion object %08X) frame %llu, %llu frames after fighter 0 started motion %d: time %.3f -> %.3f, r5 %d\n",
                ev, g_motion_obj, g_frame_no_ai, g_frame_no_ai - g_last_motion_frame, g_cur_motion, rdf(ev + 0x428), (float)ctx->fpr[1], (int)(int32_t)ctx->gpr[5]);
    std::fflush(stdout);
}
/* FPS_BULLET=2: who restarts a motion's event time (func_00073968 and func_000730D8 write -1 to events + 0x428), with
 * the guest's call chain; from fighter 0's motion 303 on. */
extern "C" void fps_mreset_enter(ppu_context* ctx)
{
    if (!enabled()) return;   /* a probe: Experiments builds, never in a session */
    static const int on = envi("FPS_BULLET", 0); static int lines = 0; static bool go = false;
    if (on != 2 || lines >= 80) return;
    if (g_cur_motion == evt_from()) go = true;
    if (!go) return;
    lines++;
    char buf[400]; int n = 0; buf[0] = 0; uint32_t sp = (uint32_t)ctx->gpr[1];
    for (int i = 0; i < 14 && mapped(sp, 8); i++) { const uint32_t up = vm_read32(sp + 4); if (up <= sp || !mapped(up, 24)) break; n += std::snprintf(buf + n, sizeof buf - n, " %08X", vm_read32(up + 20)); sp = up; }
    std::printf("[fpsprobe] event time restart: events %08X r4 %d frame %llu; guest LR %08X, up the stack:%s\n", (uint32_t)ctx->gpr[3], (int)(int32_t)ctx->gpr[4], g_frame_no_ai, (uint32_t)ctx->lr, buf);
    std::fflush(stdout);
}
/* FPS_BULLET=3: who sets a unit's state flag. func_00720F74(health object, n) is the flag test (bit n of the bytes from
 * health + 0x64; func_00060924(unit, n) reaches it); the state machine's condition type 30 (func_00044B10) asks for
 * flag 0x1E. The first object asked for FPS_FLAG (default 30) after fighter 0's motion 303 gets the hardware write
 * watch on the word that holds the flag (FPS_WATCH_HW=1 needed); every ask prints a line (80 at most). */
extern "C" void fps_flag_enter(ppu_context* ctx)
{
    if (!enabled()) return;   /* a probe: Experiments builds, never in a session */
    static const int on = envi("FPS_BULLET", 0), want = envi("FPS_FLAG", 30); static int lines = 0; static bool go = false;
    if (on != 3) return;
    if (g_cur_motion == evt_from()) go = true;
    if ((int)(int32_t)ctx->gpr[4] != want) return;
    const uint32_t h = (uint32_t)ctx->gpr[3];
    if (!go || !ok(h) || !mapped(h, 0x80)) return;
    const uint32_t at = h + 0x64 + ((uint32_t)want >> 5) * 4;
    if (lines++ < 80) { std::printf("[fpsprobe] flag %d asked: health %08X word %08X frame %llu, %llu frames after fighter 0 started motion %d\n", want, h, vm_read32(at), g_frame_no_ai, g_frame_no_ai - g_last_motion_frame, g_cur_motion); std::fflush(stdout); }
    if (!g_watch_ea) {
        g_watch_tid = GetCurrentThreadId(); g_watch_ea = at; g_watch_last = vm_read32(at);
        std::printf("[fpsprobe] watch: the flag word at %08X (now %08X)\n", g_watch_ea, g_watch_last); std::fflush(stdout);
        hw_arm(ctx);
    }
}
/* FPS_BULLET=1: who starts a projectile. The projectiles are made once before the fight (constructors func_000B6AC0
 * and func_000B6C20, class 0x00876168) and reused; func_000B4184, 000B5F40, 000B6258 and 000B836C write a start
 * speed into one. The line gives the game frame, the time since fighter 0's last motion change and the guest's
 * call chain, to find what waits before a projectile appears. */
/* ---- FPS_BHOLD: a new projectile's first update waits (2026-12-18) ----
 * Every hand-over between two steps of a projectile takes one game frame: it is made (func_000B4184, LR 000BAA10) by a
 * motion event (r4 = 0; its update, virtual func_000B9FB8, sets it up in that same frame) or as another projectile's
 * child (r4 = the parent; set up one frame later), its hit area is listed a frame after the set-up, a contact restarts
 * it with its next row inside the update (LR 000B7118), and so on. At 60 each of these frames is half as long, so a
 * chain of them ends 40 to 90 ms sooner than at 30.
 * First try, taken out again: holding every second update after a start or a restart and giving the next one a whole
 * 30-step. It brought four of five moves closer and broke the fifth (Aizen's Circle, run fps255: 2 hits and 12000
 * instead of 6 and 20000): a projectile whose update is left out misses what the hit system tells it in that frame.
 * What is left is the part that cannot lose anything: a projectile that has not been set up yet is set up later.
 *   FPS_BHOLD_EV=<n>   frames a projectile made by a motion event waits for its set-up (default 0)
 *   FPS_BHOLD_CH=<n>   frames more a child waits (default 0)
 * Both are 0 unless set: off. Only while the engine's rate is at least 1.75 x the FPS_FX_STEP unit; FPS_BHOLD_LOG=1
 * a line per held update; off in an online session. */
namespace {
struct BHold { uint32_t b; unsigned long long first; };
BHold g_bh[48];
void bhold_start(uint32_t b, uint32_t r4, uint32_t lr)
{
    static const int ev = envi("FPS_BHOLD_EV", 0), ch = envi("FPS_BHOLD_CH", 0), unit = envi("FPS_FX_STEP", 0);
    if (lr != 0x000BAA10u || unit <= 0 || !ok(b) || jsp_session_on()) return;
    const int n = r4 == 0 ? ev : ch;
    int k = -1, old = 0;
    for (int i = 0; i < 48; i++) { if (g_bh[i].b == b) { k = i; break; } if (g_bh[i].first < g_bh[old].first) old = i; }
    if (n <= 0 || rdf(kRateAt) < 1.75f * (float)unit) { if (k >= 0) g_bh[k].b = 0; return; }
    if (k < 0) k = old;
    g_bh[k].b = b; g_bh[k].first = g_frame_no_ai + (unsigned long long)n + (r4 == 0 ? 0u : 1u);   /* the first frame its update runs in */
}
}
/* 1 = leave this indirect call out (jsp_game.cpp's hook asks after fps_probe_icall) */
int fps_probe_icall_skip(uint32_t target, uint64_t* gpr)
{
    if (target != 0x000B9FB8u) return 0;
    const uint32_t b = (uint32_t)gpr[3];
    for (int i = 0; i < 48; i++) if (g_bh[i].b == b) {
        static const int log = envi("FPS_BHOLD_LOG", 0); static int lines = 0;
        const unsigned long long f = g_frame_no_ai;
        if (f >= g_bh[i].first || f + 8 < g_bh[i].first || jsp_session_on()) { g_bh[i].b = 0; return 0; }
        if (log == 1 && lines < 400) { lines++; std::printf("[fpsprobe] bhold %08X frame %llu: waits for frame %llu\n", b, f, g_bh[i].first); std::fflush(stdout); }
        return 1;
    }
    return 0;
}
/* FPS_ATK=<motion> (probe, 2026-12-18): the attack component's collision setup func_0009483C(component, hitbox, data
 * record) while fighter 0 is in motion <motion> .. <motion> + 6: a line per setup (start delay s16 data + 2, active
 * time s8 data + 4), and each game frame the state of every hitbox in the component's list (component + 0x18 = first
 * node, node + 4 = next, node + 8 = hitbox): active + 0x34, frames + 0x30, start timer + 0 and active-time timer + 0x18
 * (state + 4, seconds + 8, limit + 0x14), flags + 0xF0, the words at + 0x40 (the list of who was hit). */
extern "C" void fps_atk_enter(ppu_context* ctx)
{
    if (!enabled()) return;   /* a probe: Experiments builds, never in a session */
    static int lines = 0;
    if (!atk_in_range() || lines >= 80) return;
    lines++;
    const uint32_t comp = (uint32_t)ctx->gpr[3], h = (uint32_t)ctx->gpr[4], d = (uint32_t)ctx->gpr[5];
    bool have = false; for (int i = 0; i < g_atk_n; i++) if (g_atk_comp[i] == comp) have = true;
    if (!have && g_atk_n < 6) g_atk_comp[g_atk_n++] = comp;
    char buf[400]; int n = 0; buf[0] = 0; uint32_t sp = (uint32_t)ctx->gpr[1];
    for (int i = 0; i < 12 && mapped(sp, 8); i++) { const uint32_t up = vm_read32(sp + 4); if (up <= sp || !mapped(up, 24)) break; n += std::snprintf(buf + n, sizeof buf - n, " %08X", vm_read32(up + 20)); sp = up; }
    int delay = 0, act = 0, kind = 0, a6 = 0, a8 = 0; uint32_t f9a = 0;
    if (mapped(d, 0xA0)) { const uint32_t w0 = vm_read32(d), w4 = vm_read32(d + 4), w8 = vm_read32(d + 8); delay = (int16_t)(w0 & 0xFFFFu); act = (int8_t)(w4 >> 24); kind = (int8_t)((w4 >> 16) & 0xFFu); a6 = (int16_t)(w4 & 0xFFFFu); a8 = (int16_t)(w8 >> 16); f9a = vm_read32(d + 0x98) & 0xFFFFu; }
    std::printf("[fpsprobe] attack setup: component %08X hitbox %08X data %08X (delay %d, active %d, kind %d, +6 %d, +8 %d, +9A %04X) frame %llu, %.0f ms and %llu frames after fighter 0 started motion %d; guest LR %08X, up the stack:%s\n",
                comp, h, d, delay, act, kind, a6, a8, f9a, g_frame_no_ai, now_ms() - g_last_motion_ms, g_frame_no_ai - g_last_motion_frame, g_cur_motion, (uint32_t)ctx->lr, buf);
    std::fflush(stdout);
}
/* FPS_ATK (2026-12-18), second part: the hit receiver / motion component's message handler func_0007DDB8(component,
 * message): message + 8 is the id. 0x1E brings a hit record (message + 0x14), kept at component + 0xF4 with + 0xF0 = 1;
 * id 3 is the per-frame update, which applies a waiting record (func_0007CF9C: reaction motion, message 0x1A to the
 * owner = attack setup) or, with + 0x894 set, asks for the next step. A line for every 0x1E, and for id 3 while a
 * record waits or + 0x894 is set; events object = component + 0x194. */
extern "C" void fps_react_enter(ppu_context* ctx)
{
    if (!enabled()) return;   /* a probe: Experiments builds, never in a session */
    static int lines = 0;
    if (!atk_in_range() || lines >= 500) return;
    const uint32_t comp = (uint32_t)ctx->gpr[3], msg = (uint32_t)ctx->gpr[4];
    if (!ok(comp) || !ok(msg) || !mapped(msg, 0x18) || !mapped(comp, 0x898)) return;
    const uint32_t id = vm_read32(msg + 8);
    if (id == 0x1Eu) {
        const uint32_t rec = vm_read32(msg + 0x14);
        char buf[400]; int n = 0; buf[0] = 0; uint32_t sp = (uint32_t)ctx->gpr[1];
        for (int i = 0; i < 12 && mapped(sp, 8); i++) { const uint32_t up = vm_read32(sp + 4); if (up <= sp || !mapped(up, 24)) break; n += std::snprintf(buf + n, sizeof buf - n, " %08X", vm_read32(up + 20)); sp = up; }
        char rb[200]; rb[0] = 0; if (ok(rec) && mapped(rec, 0x90)) std::snprintf(rb, sizeof rb, " record +0 %08X +4 %08X +8 %08X +C %08X +10 %08X +20 %08X +84 %08X +88 %08X", vm_read32(rec), vm_read32(rec + 4), vm_read32(rec + 8), vm_read32(rec + 0xC), vm_read32(rec + 0x10), vm_read32(rec + 0x20), vm_read32(rec + 0x84), vm_read32(rec + 0x88));
        lines++; std::printf("[fpsprobe] react: hit record for component %08X (events %08X) frame %llu (%llu after motion %d), to %08X, waiting %d;%s; guest LR %08X, up the stack:%s\n",
                             comp, comp + 0x194, g_frame_no_ai, g_frame_no_ai - g_last_motion_frame, g_cur_motion, vm_read32(msg + 0xC), (int)vm_read32(comp + 0xF0), rb, (uint32_t)ctx->lr, buf);
        std::fflush(stdout);
    } else if (id == 3u && (vm_read32(comp + 0xF0) != 0 || vm_read32(comp + 0x894) != 0)) {
        lines++; std::printf("[fpsprobe] react: update of component %08X (events %08X) frame %llu (%llu after motion %d): waiting %d, next-step flag %d, table %d, +884 %d, +880 %d, +87C %d\n",
                             comp, comp + 0x194, g_frame_no_ai, g_frame_no_ai - g_last_motion_frame, g_cur_motion, (int)vm_read32(comp + 0xF0), (int)vm_read32(comp + 0x894), (int)vm_read32(comp + 0x878), (int)vm_read32(comp + 0x884), (int)vm_read32(comp + 0x880), (int)vm_read32(comp + 0x87C));
        std::fflush(stdout);
    }
}
extern "C" void fps_bnew_enter(ppu_context* ctx)
{
    if (!enabled()) return;   /* a probe: Experiments builds, never in a session */
    bhold_start((uint32_t)ctx->gpr[3], (uint32_t)ctx->gpr[4], (uint32_t)ctx->lr);
    static const int on = envi("FPS_BULLET", 0); static int lines = 0;
    if (on < 1 || lines >= 60 || g_cur_motion < 0) return;   /* the pool is filled before the fight: not those */
    lines++;
    char buf[400]; int n = 0; buf[0] = 0; uint32_t sp = (uint32_t)ctx->gpr[1];
    for (int i = 0; i < 16 && mapped(sp, 8); i++) { const uint32_t up = vm_read32(sp + 4); if (up <= sp || !mapped(up, 24)) break; n += std::snprintf(buf + n, sizeof buf - n, " %08X", vm_read32(up + 20)); sp = up; }
    std::printf("[fpsprobe] projectile made: object %08X r4 %08X frame %llu, %.0f ms and %llu frames after fighter 0 started motion %d; guest LR %08X, up the stack:%s\n",
                (uint32_t)ctx->gpr[3], (uint32_t)ctx->gpr[4], g_frame_no_ai, now_ms() - g_last_motion_ms, g_frame_no_ai - g_last_motion_frame, g_cur_motion, (uint32_t)ctx->lr, buf);
    std::fflush(stdout);
}
extern "C" void fps_anim_enter(ppu_context* ctx)
{
    static const int unit = envi("FPS_ANIM_UNIT", 0);
    if (unit <= 0 || jsp_session_on()) return;
    const float rate = rdf(kRateAt);
    if (rate > 1.0f && rate != (float)unit) ctx->fpr[1] = ctx->fpr[1] * (double)unit / (double)rate;
}

/* FPS_NODE=1: the fighter state machine's motion node (class 0x00873CC8) picks its next state in its update, func_00042DE0
 * (node vtable +0x18): node +0x2C is a selector object whose vtable +0xC returns the index of the transition to take,
 * node +0xC is a timer (seconds at +0x14, step at +0x1C), node +0x34 the motion the node starts. One line for every pick. */
namespace { uint32_t g_node0 = 0; }   /* fighter 0's state machine node (owner 0), from fps_node_enter */
namespace { thread_local uint32_t t_node = 0;
/* The selector (class 0x00873CF8, vtable +0xC = func_00047218) walks the node's transitions; every condition of one goes
 * through func_000434D4(selector, type, node, index, data): handler = member function pointer at selector + 4 + type * 8.
 * A transition is taken when all its conditions answer non-zero. The last 24 answers are kept for the pick line. */
struct Cond { uint32_t type, fn, d[4]; uint32_t res; };
thread_local Cond t_cond[24]; thread_local unsigned t_ncond = 0; thread_local Cond t_cur;
}
extern "C" void fps_cond_enter(ppu_context* ctx)
{
    if (!enabled()) return;   /* a probe: Experiments builds, never in a session */
    static const int on = envi("FPS_NODE", 0); if (on != 1) return;
    const uint32_t sel = (uint32_t)ctx->gpr[3], type = (uint32_t)ctx->gpr[4], data = (uint32_t)ctx->gpr[7];
    Cond c{}; c.type = type;
    if (ok(sel) && type < 64) { const uint32_t opd = vm_read32(sel + 4 + type * 8); c.fn = ok(opd) ? vm_read32(opd) : opd; }
    if (ok(data)) { const uint32_t dp = vm_read32(data); if (ok(dp)) for (int k = 0; k < 4; k++) c.d[k] = vm_read32(dp + 4 * k); }
    t_cur = c;
}
extern "C" void fps_cond_leave(ppu_context* ctx)
{
    if (!enabled()) return;   /* a probe: Experiments builds, never in a session */
    static const int on = envi("FPS_NODE", 0); if (on != 1) return;
    t_cur.res = (uint32_t)ctx->gpr[3]; t_cond[t_ncond++ % 24] = t_cur;
}
namespace {
void cond_line()
{
    char buf[1200]; int n = 0; unsigned k = t_ncond, cnt = 0;
    while (k > 0 && cnt < 12 && t_cond[(k - 1) % 24].res != 0) { k--; cnt++; }   /* the trailing run of "yes" answers */
    for (unsigned q = k; q < t_ncond && n < (int)sizeof buf - 120; q++) { const Cond& c = t_cond[q % 24]; float f0, f1; std::memcpy(&f0, &c.d[0], 4); std::memcpy(&f1, &c.d[1], 4);
        n += std::snprintf(buf + n, sizeof buf - n, " [type %u fn %08X data %08X %08X %08X (%g %g)]", c.type, c.fn, c.d[0], c.d[1], c.d[2], f0, f1); }
    std::printf("[fpsprobe]   conditions of the pick:%s\n", n ? buf : " none recorded");
}
}
extern "C" void fps_node_enter(ppu_context* ctx) { t_node = (uint32_t)ctx->gpr[3]; if (ok(t_node) && vm_read32(t_node + 4) == 0u) g_node0 = t_node; }
extern "C" void fps_node_leave(ppu_context* ctx)
{
    static const int on = envi("FPS_NODE", 0);
    if (on != 1 || jsp_session_on()) return;
    const uint32_t ent = (uint32_t)ctx->gpr[3], n = t_node;
    static int cnt = 0;
    if (!ok(ent) || !ok(n) || cnt >= 600) return;
    cnt++;
    const uint32_t sel = vm_read32(n + 0x2C);
    std::printf("[fpsprobe] node %08X (motion %d, owner %08X) picks entry %08X -> state %u/%u: node time %.4f s, step %.4f, +8 %u, +0x20 %u, selector %08X class %08X, at %.0f ms\n",
                n, (int)vm_read32(n + 0x34), vm_read32(n + 0x4), ent, vm_read8(ent), vm_read8(ent + 1), rdf(n + 0x14), rdf(n + 0x1C),
                vm_read32(n + 0x8), vm_read32(n + 0x20), sel, ok(sel) ? vm_read32(sel) : 0u, now_ms());
    cond_line();
    std::fflush(stdout);
}

/* The fighter's animation step. func_00072300(fighter + 0x90, f1 = the fighter's time scale) runs once a game frame and
 * writes step = [+8] x scale into the engine's animation track (track + 0xC and + 0x4C), then advances the track
 * (func_00503BD4). [+8] is the motion's speed x 2 (func_000720F0: "speed + speed"): the tracks count in 1/60 s and the game
 * assumes 30 frames a second. At engine rate 60 that is twice too fast; "motion ended" (track + 0x38 bit 0) then comes
 * after the same number of frames, which is what ends an attack phase.
 *   FPS_TRACK_UNIT=<n>   the rate that "x 2" was written for (30): the scale is multiplied by n / the engine's rate */
/* FPS_FX_STEP=<n>: the game's effect objects (0x310 bytes each, array at [*(0x0095B1E0)]) are stepped once per game
 * frame by func_003A15E8(effect, step). The step is one number for all of them, kept at the array's base + 0x18AF0 and
 * set once per game frame by func_0039BB54(step) from func_0005A790, which hands it the game's time scale (1.0, less
 * in slow motion). It counts frames at 30 a second: an effect's time (+ 0x90) grows by speed (+ 0x94) x step, its
 * place (+ 0x40, the one before at + 0x50) moves by direction (+ 0x60) x speed (+ 0xC8) x step. A projectile flies
 * with its effect, so at 60 it flew twice as fast. Here the step is multiplied by n / rate. */
namespace { float g_fx_k_set = 1.0f, g_fx_k_used = 1.0f; thread_local uint32_t t_arc_out[4]; thread_local int t_arc_n = 0; }
extern "C" void fps_fxstep_enter(ppu_context* ctx)
{
    static const int unit = envi("FPS_FX_STEP", 0);
    g_fx_k_set = 1.0f;
    if (unit <= 0 || jsp_session_on()) return;
    const float rate = rdf(kRateAt);
    if (rate > 1.0f && rate != (float)unit) { ctx->fpr[1] = ctx->fpr[1] * (double)unit / (double)rate; g_fx_k_set = (float)unit / rate; }
}
/* A projectile that flies in an arc (its mp_param_eff_bullet row has a fall number at + 0x50) is steered once per game
 * frame by func_000B793C(bullet): it takes its effect's place now and place before (func_0039C29C copies the effect's
 * + 0x30..+ 0x8F to the stack), calls the difference "the speed", adds the fall to its y (fall x const x the bullet's
 * time / rate), and writes the length back as the effect's speed for the next step (bullet + 0x1C8) and the direction as
 * the effect's direction. The difference is speed x step, so with FPS_FX_STEP's smaller step the speed was multiplied
 * by 30 / rate every frame: at 60 it halved each frame and the projectile stopped in the air after the throw (Gintoki's
 * Circle; found 2026-12-15). Here the place before that func_000B793C gets is moved so that the difference is
 * what a whole step would have made: divided by the factor FPS_FX_STEP put on the step the effects last took
 * (func_003A2274 steps them all). On with FPS_FX_STEP; FPS_ARC_FIX=0 turns it off. */
extern "C" void fps_fxrun_enter(ppu_context*) { g_fx_k_used = g_fx_k_set; }
/* A hit pause and the state machine's clock. func_000C4900(node, f1 = this frame's seconds) is the state machine
 * node's update (virtual; class 0x00873CC8): while node + 0x30 is 0 it sets the step of the node's timer (node + 0xC,
 * func_00491CA8) to f1, ticks it (func_00491C00, return address 000C4964) and picks the next state (virtual + 0x18).
 * A hit pauses attacker and target (timer of frames / 30 s, 1 frame = 0.0333 s for most hits). In the frame after
 * the hit the node still gets its full seconds and only the motion stands; in every further frame of the pause the
 * node gets 0 seconds too. At 30 a 1-frame pause so never stops the node; at 60 the same 0.0333 s are two frames and
 * the node stood for one of them: 1 / 60 s per hit. A move that ends on the node's time (condition type 6) and hits
 * many times ran longer: Kusuo's R1 + Circle 3.43 s instead of 3.03 s, 27 hits instead of 24 (moves sweep
 * 2026-12-15). Here the first frame of each run of 0-second frames gets 1 / unit - 1 / rate seconds instead, so
 * the node stands as long as at 30. On with FPS_HIT_UNIT (its unit); FPS_NODE_FIX=0 turns it off.
 *   FPS_NODE_TICK=1   (probe) also prints the first calls' seconds and the guest's call chain for fighter 0's node */
extern "C" void fps_nodeup_enter(ppu_context* ctx)
{
    static const int unit = envi("FPS_NODE_FIX", 1) != 0 ? envi("FPS_HIT_UNIT", 0) : 0, probe = envi("FPS_NODE_TICK", 0);
    const uint32_t node = (uint32_t)ctx->gpr[3];
    if (probe == 1 && node == g_node0 && g_node0) { static int said = 0;
        if (said < 3) { said++; char buf[400]; int n = 0; buf[0] = 0; uint32_t sp = (uint32_t)ctx->gpr[1];
            for (int i = 0; i < 12 && mapped(sp, 8); i++) { const uint32_t up = vm_read32(sp + 4); if (up <= sp || !mapped(up, 24)) break; n += std::snprintf(buf + n, sizeof buf - n, " %08X", vm_read32(up + 20)); sp = up; }
            std::printf("[fpsprobe] node update: node %08X seconds %.4f, guest LR %08X, up the stack:%s\n", node, (float)ctx->fpr[1], (uint32_t)ctx->lr, buf); std::fflush(stdout); } }
    if (unit <= 0 || jsp_session_on() || !ok(node)) return;
    static struct { uint32_t node; bool zero; } tb[64]; static int nt = 0; static SRWLOCK lk = SRWLOCK_INIT;
    const bool zero = !(ctx->fpr[1] > 0.0);
    bool first = false;
    AcquireSRWLockExclusive(&lk);
    { int k = -1; for (int i = 0; i < nt; i++) if (tb[i].node == node) { k = i; break; }
      if (k < 0) { k = nt < 64 ? nt++ : (int)(node >> 4) % 64; tb[k].node = node; tb[k].zero = zero; }   /* a node first seen in a pause is left alone */
      else { first = zero && !tb[k].zero; tb[k].zero = zero; } }
    ReleaseSRWLockExclusive(&lk);
    if (!first) return;
    const float rate = rdf(kRateAt);
    if (!(rate > (float)unit)) return;
    ctx->fpr[1] = (double)(1.0f / (float)unit - 1.0f / rate);
}
/* A guided projectile (update func_000B4228: it flies a wobbling path to a place and, on arrival, sets flag 0x1E on
 * its unit; Luckyman's Circle waits for that flag before the real shot) does not fly with its effect's speed. Once
 * per game frame it reads its effect's place, adds 0.1 units along its direction and writes the place back with
 * func_0039BD14(effect index, place) (return address 000B48D4): a fixed step a game frame, so at 60 it arrived in
 * half the time (0.97 s, 30: 2.0 s) and the shot came 0.6 s early. Here the place handed over is moved back toward
 * the effect's place now, so that the step is unit / rate of what the game computed. On with FPS_FX_STEP (its unit);
 * FPS_GUIDED_FIX=0 turns it off; FPS_GUIDED_SITES=<hex,...> names other calling places of func_0039BD14 to treat the
 * same way (for tests). */
extern "C" void fps_guided_enter(ppu_context* ctx)
{
    static const int unit = envi("FPS_GUIDED_FIX", 1) != 0 ? envi("FPS_FX_STEP", 0) : 0;
    if (unit <= 0 || jsp_session_on()) return;
    const uint32_t lr = (uint32_t)ctx->lr;
    static const bool own = [] { const char* e = sw("FPS_GUIDED_SITES"); return e && *e; }();
    static uint32_t list[64]; static int n = -1;
    if (own ? !in_list("FPS_GUIDED_SITES", lr, list, &n) : lr != 0x000B48D4u) return;
    const float rate = rdf(kRateAt);
    if (!(rate > (float)unit)) return;
    const uint32_t vec = (uint32_t)ctx->gpr[4]; const int32_t idx = (int32_t)ctx->gpr[3];
    const uint32_t m = vm_read32(0x0095B1E0u); const uint32_t arr = ok(m) ? vm_read32(m) : 0u;
    if (idx < 0 || idx > 4096 || !ok(arr) || !ok(vec) || !mapped(vec, 16)) return;
    const uint32_t fx = arr + (uint32_t)idx * 0x310u;
    if (!mapped(fx, 0x310)) return;
    const float k = (float)unit / rate;
    for (int i = 0; i < 12; i += 4) { const float was = rdf(fx + 0x40 + i), to = rdf(vec + i); const float d = to - was;
        if (d > -4.0f && d < 4.0f) wrf(vec + i, was + d * k); }   /* a jump (a new start place) is left alone */
}
extern "C" void fps_arc_enter(ppu_context* ctx)
{
    static const bool on = envi("FPS_FX_STEP", 0) > 0 && envi("FPS_ARC_FIX", 1) != 0;
    const int at = t_arc_n++;
    if (at >= 4) return;
    t_arc_out[at] = 0;
    if (!on || (uint32_t)ctx->lr != 0x000B7AB0u || jsp_session_on()) return;
    const uint32_t out = (uint32_t)ctx->gpr[4];
    if (ok(out) && mapped(out, 0x60)) t_arc_out[at] = out;
}
extern "C" void fps_arc_leave(ppu_context*)
{
    /* only what fps_arc_enter stored is put back here; that half asks enabled() / jsp_session_on(), and a check here could skip a restore */
    if (t_arc_n <= 0) return;
    const int at = --t_arc_n;
    if (at >= 4 || !t_arc_out[at]) return;
    const float k = g_fx_k_used; const uint32_t o = t_arc_out[at];
    if (!(k > 0.01f) || k == 1.0f) return;
    for (int i = 0; i < 3; i++) {   /* + 0x10 place now, + 0x20 place before */
        const float now = rdf(o + 0x10 + 4 * i), was = rdf(o + 0x20 + 4 * i);
        if (std::isfinite(now) && std::isfinite(was)) wrf(o + 0x20 + 4 * i, now - (now - was) / k);
    }
}
/* FPS_CAM_UNIT=<n>: a fighter's camera (class 0x00874DF8, update func_0006FF10 -> func_0006F688) follows its goal
 * with func_00070EF8(camera, f1, f2): eye (+ 0x260) and look-at point (+ 0x270) move to their goals (+ 0x1F0,
 * + 0x200) by now += (goal - now) x (1 - f), f1 for x and z, f2 for y, once per game frame (f from the camera's
 * setting block at + 0x1C4: + 0x40 and + 0x44). No rate in it, so at 60 the camera closed in twice as fast (seen in
 * the Victory Burst scene, and as a camera sitting closer behind a running fighter). Here f becomes f ^ (n / rate):
 * two frames at 60 leave what one frame at 30 left. */
extern "C" void fps_camlerp_enter(ppu_context* ctx)
{
    static const int unit = envi("FPS_CAM_UNIT", 0);
    if (unit <= 0 || jsp_session_on()) return;
    const float rate = rdf(kRateAt);
    if (!(rate > 1.0f) || rate == (float)unit) return;
    const double e = (double)unit / (double)rate;
    for (int k = 1; k <= 2; k++) { const double f = ctx->fpr[k]; if (f > 0.0 && f < 1.0) ctx->fpr[k] = (double)(float)std::pow(f, e); }
}
/* FPS_CAMTURN_UNIT=<n>: the right stick turns a fighter's camera in func_0006E3A4(camera), once per game frame:
 * the turn angle (+ 0x214, radians, kept in -pi..pi) grows by [setting block + 0x2C] degrees x (stick x) ^ 3, the
 * height angle (+ 0x210) by 5 degrees x (stick y) ^ 3 (kept between the setting block's + 0x10 and + 0x14). No rate
 * in it, so at 60 the stick turned the camera twice as fast. Here the change one call made is multiplied by n / rate. */
namespace { thread_local uint32_t t_ct_cam[4]; thread_local float t_ct_yaw[4], t_ct_pitch[4]; thread_local int t_ct_n = 0; }
extern "C" void fps_camturn_enter(ppu_context* ctx)
{
    static const int unit = envi("FPS_CAMTURN_UNIT", 0);
    const int at = t_ct_n++;
    if (at >= 4) return;
    t_ct_cam[at] = 0;
    if (unit <= 0 || jsp_session_on()) return;
    const uint32_t cam = (uint32_t)ctx->gpr[3];
    if (!ok(cam) || !mapped(cam + 0x210, 8)) return;
    t_ct_cam[at] = cam; t_ct_pitch[at] = rdf(cam + 0x210); t_ct_yaw[at] = rdf(cam + 0x214);
}
extern "C" void fps_camturn_leave(ppu_context*)
{
    /* only what fps_camturn_enter stored is put back here; that half asks enabled() / jsp_session_on(), and a check here could skip a restore */
    static const int unit = envi("FPS_CAMTURN_UNIT", 0);
    if (t_ct_n <= 0) return;
    const int at = --t_ct_n;
    if (at >= 4 || !t_ct_cam[at]) return;
    const float rate = rdf(kRateAt);
    if (!(rate > 1.0f) || rate == (float)unit) return;
    const float k = (float)unit / rate, pi = 3.14159274f; const uint32_t cam = t_ct_cam[at];
    const float p0 = t_ct_pitch[at], p1 = rdf(cam + 0x210), y0 = t_ct_yaw[at], y1 = rdf(cam + 0x214);
    if (p1 != p0 && std::isfinite(p0) && std::isfinite(p1)) wrf(cam + 0x210, p0 + (p1 - p0) * k);
    if (y1 != y0 && std::isfinite(y0) && std::isfinite(y1)) {
        float d = y1 - y0; if (d > pi) d -= 2.0f * pi; else if (d < -pi) d += 2.0f * pi;   /* the short way round */
        float y = y0 + d * k; if (y >= pi) y -= 2.0f * pi; else if (y < -pi) y += 2.0f * pi;
        wrf(cam + 0x214, y);
    }
}
/* FPS_CAMANIM_UNIT=<n>: a scene's camera animation (the Victory Burst scene) is played by func_0049DE24(player,
 * ..., f1 = speed), called once per game frame from the camera code (func_0006919C, speed from func_00060204): the
 * player's time (+ 0x160) grows by speed x 1/30, the 1/30 a constant in the code, so at 60 the camera ran through its
 * path in half the time and then stood still until the scene's next cut. Here the speed is multiplied by n / rate. */
extern "C" void fps_camanim_enter(ppu_context* ctx)
{
    static const int unit = envi("FPS_CAMANIM_UNIT", 0);
    if (unit <= 0 || jsp_session_on()) return;
    const float rate = rdf(kRateAt);
    if (rate > 1.0f && rate != (float)unit) ctx->fpr[1] = ctx->fpr[1] * (double)unit / (double)rate;
}
/* FPS_FADE_UNIT=<n>, FPS_FADE=1 (log): the screen faders (game root + 0x50 / + 0x58 / + 0x60, stepped by
 * func_003121AC through the fader's vtable: [0] func_003120F4 to black, [1] func_00312150 from black) add
 * 1 / (time x 30) to the level (+ 4) per call, the time in seconds at + 8 (to black) and + 0xC (from black): the 30
 * is a constant, so at 60 every fade took half the time. A second pair of the same shape, func_003C00BC /
 * func_003C0118 (called from func_003C0CE0), is handled the same way. Here the time is multiplied by rate / n for
 * the call and put back after it. The log prints each finished fade: steps and milliseconds. */
namespace {
thread_local uint32_t t_fd_at[8]; thread_local uint32_t t_fd_old[8]; thread_local uint32_t t_fd_obj[8]; thread_local float t_fd_lv[8]; thread_local int t_fd_n = 0;
struct FadeLog { uint32_t obj; int steps; double t0; };
FadeLog g_fd_log[16];
void fade_enter(ppu_context* ctx, uint32_t off)
{
    static const int unit = envi("FPS_FADE_UNIT", 0);
    const int at = t_fd_n++;
    if (at >= 8) return;
    t_fd_at[at] = 0; t_fd_obj[at] = 0;
    const uint32_t f = (uint32_t)ctx->gpr[3];
    if (!ok(f)) return;
    t_fd_obj[at] = f; t_fd_lv[at] = rdf(f + 4);
    if (unit <= 0 || jsp_session_on()) return;
    const float rate = rdf(kRateAt), t = rdf(f + off);
    if (!(rate > 1.0f) || rate == (float)unit || !(t > 0.0f) || !(t < 1000.0f)) return;
    t_fd_at[at] = f + off; t_fd_old[at] = vm_read32(f + off);
    wrf(f + off, t * rate / (float)unit);
}
void fade_leave(const char* what, uint32_t off)
{
    /* only what fade_enter stored is put back here; that half asks enabled() / jsp_session_on(), and a check here could skip a restore */
    static const bool log = envi("FPS_FADE", 0) == 1;
    if (t_fd_n <= 0) return;
    const int at = --t_fd_n;
    if (at >= 8) return;
    if (t_fd_at[at]) { vm_write32(t_fd_at[at], t_fd_old[at]); t_fd_at[at] = 0; }
    const uint32_t f = t_fd_obj[at];
    if (!log || !f) return;
    const float lv = rdf(f + 4);
    if (lv == t_fd_lv[at]) return;
    FadeLog* e = nullptr;
    for (auto& x : g_fd_log) if (x.obj == f) { e = &x; break; }
    if (!e) for (auto& x : g_fd_log) if (!x.obj) { e = &x; x.obj = f; x.steps = 0; break; }
    if (!e) return;
    if (e->steps == 0) e->t0 = now_ms();
    ++e->steps;
    if (lv <= 0.0f || lv >= 1.0f) {
        static int n = 0;
        if (n++ < 200) { std::printf("[fpsprobe] fade %08X %s done: %d steps, %.0f ms (time %.2f s)\n", f, what, e->steps, now_ms() - e->t0 + 1000.0 / (double)rdf(kRateAt), rdf(f + off)); std::fflush(stdout); }
        e->steps = 0;
    }
}
}
extern "C" void fps_fade_in_enter(ppu_context* ctx) { fade_enter(ctx, 0x8); }
extern "C" void fps_fade_in_leave(ppu_context*) { fade_leave("to 1", 0x8); }
extern "C" void fps_fade_out_enter(ppu_context* ctx) { fade_enter(ctx, 0xC); }
extern "C" void fps_fade_out_leave(ppu_context*) { fade_leave("to 0", 0xC); }
/* FPS_UI_UNIT=<n>: the menus and the HUD are Flash-like layouts: each clip (root scene or sprite) has a timeline, and
 * func_0033607C(clip) runs once per layout calc (func_0032B2B0, once per game frame): clip + 0xEC flags (1 playing,
 * 4 active, 8 a jump is asked, 2 "jumped, do not step this frame"), + 0xF8 the frame to show, + 0xFC the frame shown.
 * It runs the commands of frame + 0xF8 and then adds 1 to it: one timeline frame per game frame, no rate in it, so
 * every menu animation ran twice as fast at 60. Here the timelines stand still on the game frames in between (n
 * steps a second): for those calls the flags' bits 1 and 4 are taken out, which makes the function return at once,
 * and put back when it has returned.
 * A clip the GAME has touched since its last timeline call is not held back (2026-12-14): a jump asked from outside
 * (bit 4: play from a label), a clip set playing, a new clip. At 30 the timeline call of the same game frame takes
 * that up; held back for a frame, the clip showed its old or its unprepared state meanwhile (the Victory Burst
 * cut-in's end: a plain yellow picture, then a black one). So the flags and the frame to show of every clip are kept
 * as its last call left them, and on a frame in between a clip is only held when both are still the same. A jump a
 * clip asks for from its own frame (a loop) is part of what its call left, so it waits for the next step frame as
 * it should. FPS_UI_JUMP=0: every clip waits, as before. */
namespace {
thread_local uint32_t t_ui_clip[16]; thread_local uint32_t t_ui_flags[16]; thread_local uint32_t t_ui_ran[16]; thread_local int t_ui_n = 0;
struct UiSeen { uint32_t clip, f8, fl; };
UiSeen g_ui_seen[65536];
inline uint32_t ui_slot(uint32_t clip) { return ((clip >> 4) * 2654435761u) >> 16; }
inline UiSeen* ui_find(uint32_t clip) { const uint32_t h = ui_slot(clip); for (uint32_t q = 0; q < 8; q++) { UiSeen* e = &g_ui_seen[(h + q) & 65535u]; if (e->clip == clip) return e; } return nullptr; }
inline void ui_note(uint32_t clip, uint32_t f8, uint32_t fl)
{
    const uint32_t h = ui_slot(clip); UiSeen* free_e = nullptr;
    for (uint32_t q = 0; q < 8; q++) { UiSeen* e = &g_ui_seen[(h + q) & 65535u]; if (e->clip == clip) { e->f8 = f8; e->fl = fl; return; } if (!e->clip && !free_e) free_e = e; }
    if (!free_e) free_e = &g_ui_seen[h & 65535u];
    free_e->clip = clip; free_e->f8 = f8; free_e->fl = fl;
}
}
/* FPS_UI_LOG=1 (probe): for 400 game frames after R3, every timeline call that is more than a plain step: a jump was
 * asked, the flags changed, or the frame to show went back or on by more than 1. Frame, S (a frame on which timelines
 * step) or B (in between), flags / frame to show before and after, frame shown. */
namespace {
int g_uil_left = 0, g_uil_lines = 0; unsigned long long g_uil_seen = ~0ull;
thread_local uint32_t t_uil_clip[16]; thread_local uint32_t t_uil_fl[16], t_uil_f8[16];
void uil_enter(int at, uint32_t clip, bool)
{
    if (at < 16) t_uil_clip[at] = 0;
    if (!enabled()) return;   /* a probe (FPS_UI_LOG) */
    if (g_uil_seen != g_frame_no_ai) { g_uil_seen = g_frame_no_ai; if (g_uil_left > 0) g_uil_left--; else if ((g_pad & 0x0004) && g_uil_lines == 0) { g_uil_left = 400; g_uil_lines = 1; std::fprintf(stderr, "[uilog] R3 at game frame %llu\n", g_frame_no_ai); } }
    if (g_uil_left <= 0 || at >= 16 || g_uil_lines > 30000 || !ok(clip)) return;
    t_uil_clip[at] = clip; t_uil_fl[at] = vm_read32(clip + 0xEC); t_uil_f8[at] = vm_read32(clip + 0xF8);
}
void uil_leave(int at)
{
    /* only what uil_enter stored is put back here; that half asks enabled() / jsp_session_on(), and a check here could skip a restore */
    if (at >= 16 || !t_uil_clip[at]) return;
    const uint32_t clip = t_uil_clip[at]; t_uil_clip[at] = 0;
    const uint32_t fa = t_uil_fl[at], sa = t_uil_f8[at], fl = vm_read32(clip + 0xEC), f8 = vm_read32(clip + 0xF8);
    if (!(fa & 4u) && fl == fa && (f8 == sa || f8 == sa + 1)) return;
    const unsigned long long f = g_frame_no_ai; const float rate = rdf(kRateAt); const unsigned long long r = (unsigned long long)(rate + 0.5f);
    const bool step = !(rate > 30.5f) || !r || ((f + 1) * 30ull / r != f * 30ull / r);
    g_uil_lines++;
    std::fprintf(stderr, "[uilog] %llu %c clip %08X data %08X flags %02X -> %02X show %u -> %u shown %u\n", f, step ? 'S' : 'B', clip, vm_read32(clip + 0xE4),
                 fa & 0xFF, fl & 0xFF, sa, f8, vm_read32(clip + 0xFC));
}
int uilog_() { static const int v = envi("FPS_UI_LOG", 0); return v; }
}
extern "C" void fps_ui_enter(ppu_context* ctx)
{
    static const int unit = envi("FPS_UI_UNIT", 0);
    if (t_ui_n < 16) { t_ui_clip[t_ui_n] = 0; t_ui_ran[t_ui_n] = 0; }
    const int at = t_ui_n++;
    if (uilog_()) uil_enter(at, (uint32_t)ctx->gpr[3], true);
    if (unit <= 0 || at >= 16 || jsp_session_on()) return;
    const float rate = rdf(kRateAt); const unsigned long long f = g_frame_no_ai;
    if (!(rate > 1.0f) || (rate <= (float)unit && !dyn_on())) return;
    const uint32_t clip = (uint32_t)ctx->gpr[3];
    if (!ok(clip)) return;   /* no mapped() here: a fight's HUD has thousands of clips, the check cost 6 ms a frame */
    const uint32_t fl = vm_read32(clip + 0xEC);
    if ((fl & 5u) == 0) return;   /* the function does nothing for this clip */
    static const int jump = envi("FPS_UI_JUMP", 1);
    const unsigned long long r = (unsigned long long)(rate + 0.5f);
    if (dyn_on() ? g_dyn_ui_step : ((f + 1) * (unsigned long long)unit / r != f * (unsigned long long)unit / r)) { if (jump) t_ui_ran[at] = clip; return; }   /* a frame on which the timelines step */
    if (jump) {
        const UiSeen* e = ui_find(clip);
        if (!e || e->f8 != vm_read32(clip + 0xF8) || e->fl != (fl & 0x1Fu)) { t_ui_ran[at] = clip; return; }   /* touched since its last call: not held */
    }
    t_ui_clip[at] = clip; t_ui_flags[at] = fl; vm_write32(clip + 0xEC, fl & ~5u);
}
extern "C" void fps_ui_leave(ppu_context*)
{
    /* only what fps_ui_enter stored is put back here; that half asks enabled() / jsp_session_on(), and a check here could skip a restore */
    if (t_ui_n <= 0) return;
    const int at = --t_ui_n;
    if (at < 16 && t_ui_clip[at]) {
        const uint32_t clip = t_ui_clip[at]; const uint32_t now = vm_read32(clip + 0xEC);
        vm_write32(clip + 0xEC, now | (t_ui_flags[at] & 5u));
        t_ui_clip[at] = 0;
    }
    if (at < 16 && t_ui_ran[at]) { const uint32_t clip = t_ui_ran[at]; t_ui_ran[at] = 0; ui_note(clip, vm_read32(clip + 0xF8), vm_read32(clip + 0xEC) & 0x1Fu); }
    if (uilog_()) uil_leave(at);
}
/* J-Adventure's world map: its player update, func_001ED244, once a frame while the map is up (see the frame end). */
extern "C" void fps_map_enter(ppu_context*) { g_slow_seen = g_frame_no_ai; }
/* Text the Arcade course screen moves by a fixed amount per game frame (2026-12-19, with FPS_UI_UNIT; FPS_TICKER_FIX=0
 * off): on the frames that are not 30-a-second steps the function still draws, and its wait count and position are put
 * back after it. Hint window func_00165140 (+0x1048 wait, +0x104C position), help line func_00164478 (+0x4C, +0x48). */
namespace {
struct TickHold { uint32_t obj, a, b; }; thread_local TickHold t_tick[2];
bool ui_hold_frame()
{
    static const int unit = envi("FPS_UI_UNIT", 0), on = envi("FPS_TICKER_FIX", 1);
    if (unit <= 0 || on != 1 || jsp_session_on()) return false;
    const float rate = rdf(kRateAt);
    if (!(rate > 1.0f) || (rate <= (float)unit && !dyn_on())) return false;
    if (dyn_on()) return !g_dyn_ui_step;
    const unsigned long long f = g_frame_no_ai, r = (unsigned long long)(rate + 0.5f);
    return (f + 1) * (unsigned long long)unit / r == f * (unsigned long long)unit / r;
}
void tick_enter(int id, uint32_t obj, uint32_t oa, uint32_t ob)
{
    t_tick[id].obj = 0;
    if (!enabled() || !ok(obj) || !ui_hold_frame()) return;
    t_tick[id].obj = obj; t_tick[id].a = vm_read32(obj + oa); t_tick[id].b = vm_read32(obj + ob);
}
void tick_leave(int id, uint32_t oa, uint32_t ob)
{
    /* only what tick_enter stored is put back here; that half asks enabled() / jsp_session_on(), and a check here could skip a restore */
    const uint32_t obj = t_tick[id].obj; if (!obj) return;
    t_tick[id].obj = 0; vm_write32(obj + oa, t_tick[id].a); vm_write32(obj + ob, t_tick[id].b);
}
}
extern "C" void fps_tick_hint_enter(ppu_context* ctx) { tick_enter(0, (uint32_t)ctx->gpr[3], 0x1048, 0x104C); }
extern "C" void fps_tick_hint_leave(ppu_context*) { tick_leave(0, 0x1048, 0x104C); }
extern "C" void fps_tick_help_enter(ppu_context* ctx) { tick_enter(1, (uint32_t)ctx->gpr[3], 0x4C, 0x48); }
extern "C" void fps_tick_help_leave(ppu_context*) { tick_leave(1, 0x4C, 0x48); }
/* FPS_PAD_UNIT=<n>: a held button's repeat. The pad object (made by func_0053AABC) counts game frames: + 0x60 the
 * delay before the first repeat (15), + 0x64 the frames between repeats (2), + 0x5C the countdown, + 0x30 / + 0x34 the
 * repeat words, + 0x80.. how long each of 25 buttons is held. func_00539AF0 and func_00539B54 make the repeat words
 * once per game frame. The constructor writes 15 and 2; the menus ran with 20 and 5 (set later). Whatever the game
 * has put there is written back x rate / n. */
extern "C" void fps_pad_enter(ppu_context* ctx)
{
    static const int unit = envi("FPS_PAD_UNIT", 0);
    if (unit <= 0 || jsp_session_on()) return;
    const float rate = dyn_on() ? (float)kRate : rdf(kRateAt); const uint32_t pad = (uint32_t)ctx->gpr[3];   /* FPS_DYN: written once, for the full rate */
    if (!(rate > 1.0f) || rate == (float)unit || !ok(pad)) return;
    static uint32_t who[16], wd[16], wr[16]; static int n = 0; int k = -1;
    for (int i = 0; i < n; i++) if (who[i] == pad) k = i;
    if (k < 0) { if (n >= 16) return; k = n++; who[k] = pad; wd[k] = 0xFFFFFFFFu; wr[k] = 0xFFFFFFFFu; }
    const uint32_t cd = vm_read32(pad + 0x60), cr = vm_read32(pad + 0x64);
    if (cd == wd[k] && cr == wr[k]) return;          /* still what was written here */
    if (cd == 0 || cd > 600u || cr == 0 || cr > 600u) return;
    static int said = 0;
    const uint32_t d = (uint32_t)((float)cd * rate / (float)unit + 0.5f), r = (uint32_t)((float)cr * rate / (float)unit + 0.5f);
    vm_write32(pad + 0x60, d); vm_write32(pad + 0x64, r); wd[k] = d; wr[k] = r;
    if (said++ < 8) { std::printf("[fpsprobe] pad %08X: repeat delay %u -> %u frames, repeat %u -> %u frames\n", pad, cd, d, cr, r); std::fflush(stdout); }
}
/* FPS_DYN: the timer class (vtable 0x00886128). func_00491C00(timer) adds the step (+ 0x10) to the seconds (+ 8) once per
 * game frame while the timer runs. The step is 1 / rate, made when the timer is reset (func_00491DEC, the rate asked at
 * 00491E20: answered with the full rate under FPS_DYN) or set by the owner. For the update the step is multiplied by
 * full rate / this frame's rate and put back after it, so a timer counts real seconds at any frame time. */
namespace { thread_local uint32_t t_tm = 0, t_tm_raw = 0; }
extern "C" void fps_timer_enter(ppu_context* ctx)
{
    t_tm = 0;
    if (!enabled()) return;
    {   /* FPS_NODE_TICK=1: every tick of fighter 0's node timer (node + 0xC) while fighter 0 is in the motion
         * FPS_EVT_FROM: game frame, state (1 runs, 2 paused), seconds, step, caller. A frame without a line = no tick. */
        static const int nt = envi("FPS_NODE_TICK", 0); static int lines = 0;
        if (nt == 1 && g_node0 && (uint32_t)ctx->gpr[3] == g_node0 + 0xCu && g_cur_motion == evt_from() && lines < 900) { const uint32_t tm = g_node0 + 0xCu; lines++;
            std::printf("[fpsprobe] node tick: frame %llu (%llu after the motion start) state %u time %.4f step %.4f, caller %08X\n", g_frame_no_ai, g_frame_no_ai - g_last_motion_frame, vm_read32(tm + 4), rdf(tm + 8), rdf(tm + 0x10), (uint32_t)ctx->lr); std::fflush(stdout); }
    }
    if (!dyn_on() || !(g_dyn_rate > 1.0f) || g_dyn_rate >= (float)kRate) return;
    const uint32_t t = (uint32_t)ctx->gpr[3];
    if (!ok(t)) return;
    t_tm = t; t_tm_raw = vm_read32(t + 0x10);
    float st; std::memcpy(&st, &t_tm_raw, 4);
    wrf(t + 0x10, st * (float)kRate / g_dyn_rate);
}
extern "C" void fps_timer_leave(ppu_context*) { if (t_tm) { vm_write32(t_tm + 0x10, t_tm_raw); t_tm = 0; } }
/* A timer is started with func_00491F98(timer, f1 = seconds): the limit goes to timer + 0x14 and it jumps on to
 * func_00491BE8(timer), which sets the state (+ 4) to 1; the hook is on that second part (the lifter gives no hook to a
 * function that ends in a jump), where the link register is still the caller of func_00491F98. The
 * game's hit timers are made from frames in its data (start delay, time between two hits of one attack, hit pause):
 * frames / 30 seconds with FPS_UNIT_SITES. A timer of N frames takes N ticks, and the game needs one more frame to act
 * on it, so at 30 the thing happens every N + 1 frames; at 60 it took 2N + 1 frames: half a 30-frame short each time.
 * A first hit came 17 ms early, and an attack that hits again and again hit more often (N = 0: every frame, so twice
 * as many hits and twice the damage; found with the moves sweep 2026-12-15).
 *   FPS_HIT_UNIT=<n>        (30) at the places of FPS_HIT_SITES the seconds get 0.75 x (1 / n - 1 / rate) more: one more
 *                           tick at 60, so the cycle is as long as at 30
 *   FPS_HIT_SITES=<hex,..>  the return addresses of the func_00491F98 calls that get it. Without it: 00055C64 only
 *                           (func_00055B88: how long an attack cannot hit the same target again). NOT 000948DC (an
 *                           attack's start delay, func_0009483C): first hits then come at the same ms as at 30, but
 *                           Luffy's R1 + Triangle rush missed its target (the hit came in the frame the motion ended).
 *                           NOT 0009493C (the attack's repeat time): two hits fell into one frame
 *   FPS_TSET_LOG=1          every caller of func_00491F98: calls and the smallest and largest seconds, as a list each
 *                           100 calls (to find the places) */
extern "C" void fps_tset_enter(ppu_context* ctx)
{
    static const int unit = envi("FPS_HIT_UNIT", 0), logit = envi("FPS_TSET_LOG", 0);
    const uint32_t lr = (uint32_t)ctx->lr, tm = (uint32_t)ctx->gpr[3];
    if (!ok(tm)) return;
    if (logit == 1) {
        static struct { uint32_t lr; unsigned n; float lo, hi; } tb[96]; static int nt = 0; static unsigned calls = 0; static SRWLOCK lk = SRWLOCK_INIT;
        AcquireSRWLockExclusive(&lk);
        const float s = rdf(tm + 0x14); int k = -1;
        for (int i = 0; i < nt; i++) if (tb[i].lr == lr) { k = i; break; }
        if (k < 0 && nt < 96) { k = nt++; tb[k].lr = lr; tb[k].n = 0; tb[k].lo = tb[k].hi = s; }
        if (k >= 0) { tb[k].n++; if (s < tb[k].lo) tb[k].lo = s; if (s > tb[k].hi) tb[k].hi = s; }
        if (++calls % 100 == 0) { char buf[4000]; int m = 0;
            for (int i = 0; i < nt && m < (int)sizeof buf - 60; i++) m += std::snprintf(buf + m, sizeof buf - m, " %08X:%u:%.4f-%.4f", tb[i].lr, tb[i].n, tb[i].lo, tb[i].hi);
            std::printf("[fpsprobe] timer starts after %u calls (caller:calls:seconds from-to):%s\n", calls, buf); std::fflush(stdout); }
        ReleaseSRWLockExclusive(&lk);
    }
    if (unit <= 0 || jsp_session_on()) return;
    static const bool own = [] { const char* e = sw("FPS_HIT_SITES"); return e && *e; }();
    static uint32_t list[64]; static int n = -1;
    if (own ? !in_list("FPS_HIT_SITES", lr, list, &n) : lr != 0x00055C64u) return;
    const float rate = rdf(kRateAt);
    if (!(rate > 1.0f) || rate <= (float)unit) return;
    wrf(tm + 0x14, rdf(tm + 0x14) + 0.75f * (1.0f / (float)unit - 1.0f / rate));
}
/* Health that drains: func_00088A3C (the health component's per-frame update, the one that also hands on the regen
 * amount) asks the fighter's condition object with func_00057DE8(condition, n) for n = 0, 1 and 5 (return addresses
 * 00088AE4, 00088B38, 00088B50); when one answers yes it sets the health to health - 300 (1 when 300 or less is left): a
 * fixed 300 a game frame written in the code, so twice the damage at 60 (found with the moves sweep 2026-12-15: 119
 * ticks instead of 60 in the same 2 s). When such a call answers yes, the health word (+ 0x90, the object is in r30)
 * gets 300 - 300 x unit / rate back first, so the game's own - 300 leaves the right amount; the part of a point that is
 * left over is carried to the next frame. On with FPS_REGEN_UNIT (the same per-frame amounts); FPS_DRAIN_FIX=0: off. */
namespace { thread_local int t_drain = 0; }
extern "C" void fps_drain_enter(ppu_context* ctx)
{
    if (!enabled()) { t_drain = 0; return; }
    const uint32_t lr = (uint32_t)ctx->lr;
    t_drain = (lr == 0x00088AE4u || lr == 0x00088B38u || lr == 0x00088B50u) ? 1 : 0;
}
extern "C" void fps_drain_leave(ppu_context* ctx)
{
    if (!t_drain) return;
    t_drain = 0;
    static const int unit = envi("FPS_REGEN_UNIT", 0) > 0 && envi("FPS_DRAIN_FIX", 1) != 0 ? envi("FPS_REGEN_UNIT", 0) : 0;
    if (unit <= 0 || (int32_t)ctx->gpr[3] == 0 || jsp_session_on()) return;
    const float rate = rdf(kRateAt);
    const uint32_t h = (uint32_t)ctx->gpr[30];
    if (!(rate > (float)unit) || !ok(h) || !mapped(h, 0x94)) return;
    static uint32_t who[8]; static float left[8]; static int said = 0;
    int k = -1;
    for (int i = 0; i < 8; i++) if (who[i] == h) { k = i; break; }
    if (k < 0) { for (int i = 0; i < 8; i++) if (!who[i]) { k = i; break; } if (k < 0) k = (int)(h >> 4) & 7; who[k] = h; left[k] = 0.0f; }
    const float want = 300.0f * (float)unit / rate + left[k];
    const int take = (int)want; left[k] = want - (float)take;
    const int32_t cur = (int32_t)vm_read32(h + 0x90);
    if (cur <= 300 || take >= 300 || take < 0) return;   /* the last points go as the game takes them */
    vm_write32(h + 0x90, (uint32_t)(cur + 300 - take));
    if (said++ < 4) { std::printf("[fpsprobe] drain: health %08X loses %d this frame, not 300 (rate %.1f)\n", h, take, rate); std::fflush(stdout); }
}
extern "C" void fps_track_enter(ppu_context* ctx)
{
    static const int unit = envi("FPS_TRACK_UNIT", 0);
    if (unit <= 0 || jsp_session_on()) return;
    const float rate = rdf(kRateAt);
    if (rate > 1.0f && rate != (float)unit) ctx->fpr[1] = ctx->fpr[1] * (double)unit / (double)rate;
}

/* Every animated model. func_00503BD4(player) advances the player's tracks (count at player + 4, 64 bytes each at
 * [player + 0x18], step at track + 0xC) by one update; seven places call it (fighters 00072350, others 000382BC, 0024F3C4,
 * 00252184, 003050CC, 00342470, 004FF808), each with its own way to set the step.
 *   FPS_ADV_LOG=1        every 10 s: per calling place the calls and the smallest / largest step of track 0
 *   FPS_ADV_UNIT=<n>     the steps are multiplied by n / the engine's rate for the advance and put back after it
 *                        (use instead of FPS_TRACK_UNIT). FPS_ADV_SKIP=<hex,hex,...>: calling places left alone
 *   FPS_END_UNIT=<n>     (with FPS_ADV_UNIT, 2026-12-15) the end of a once-played track is flagged as late as at n
 *                        frames a second. The advance (func_005039E8, mode 1 at track + 0x14) sets bit 0 of track + 0x38
 *                        at the first update with time >= length (clip + 0x1C) and holds the time there; the fighter's
 *                        state machine sees the flag one game frame later . At 30
 *                        the flag comes at the first multiple of the step s that reaches the length and is seen 1/30 s
 *                        later; at 60 with half steps it came up to half a step earlier and was seen 1/60 s later, so
 *                        every move was 17 to 33 ms short (Square combo 2.82 s against 2.97 s). Here the flag is taken
 *                        back until the time the track would have without the clamp reaches
 *                        s * ceil(length / s) + s * (1 - n / rate): one or two more updates at 60. The time stays at
 *                        the length meanwhile (the last pose, as at 30). FPS_END_AT=<hex,...>: only these calling
 *                        places (default: every place FPS_ADV_UNIT scales). FPS_END_LOG=1: a line per held end. */
namespace {
struct Adv { uint32_t lr; unsigned n; float lo, hi; };
Adv g_adv[24]; int g_nadv = 0; SRWLOCK g_adv_lock = SRWLOCK_INIT;
thread_local uint32_t t_adv_trk = 0; thread_local int t_adv_n = 0; thread_local uint32_t t_adv_save[16];
thread_local float t_adv_k = 1.0f; thread_local uint32_t t_adv_lr = 0;
struct EndHold { uint32_t trk; float tu; double at; };
EndHold g_end[64]; std::atomic<int> g_end_n{0}; SRWLOCK g_end_lock = SRWLOCK_INIT;
/* After the advance of one track whose step was scaled by k (s = the game's own step): take the end flag back while
 * the unclamped time is short of the unit rate's end. */
void end_hold(uint32_t trk, float s, float k, uint32_t lr)
{
    if (vm_read32(trk + 0x14) != 1u || !(vm_read32(trk + 0x38) & 1u) || !(s > 1e-4f)) return;
    const uint32_t clip = vm_read32(trk); if (!ok(clip) || !mapped(clip, 0x20)) return;
    const float len = rdf(clip + 0x1C), before = rdf(trk + 8);
    if (!(len > 0.0f) || !(rdf(trk + 4) >= len - 0.01f)) return;   /* the flag of the backward end (time 0): left alone */
    const bool fresh = before < len - 0.01f;
    if (!fresh && g_end_n.load(std::memory_order_relaxed) == 0) return;   /* sits at its end, nothing held: the usual case */
    const double now = now_ms(); float tu = 0.0f; bool hold = false;
    AcquireSRWLockExclusive(&g_end_lock);
    int at = -1, free_ = -1;
    for (int i = 0; i < 64; i++) { if (g_end[i].trk == trk) at = i; else if (g_end[i].trk == 0 || now - g_end[i].at > 500.0) { if (free_ < 0) free_ = i; } }
    if (fresh || (at >= 0 && now - g_end[at].at <= 500.0)) {
        tu = (fresh ? before : g_end[at].tu) + s * k;
        const float th = s * std::ceil(len / s - 1e-3f) + s * (1.0f - k);
        hold = tu < th - s * 0.02f;
        if (hold) { if (at < 0) at = free_; if (at >= 0) { if (g_end[at].trk == 0) g_end_n.fetch_add(1, std::memory_order_relaxed); g_end[at] = { trk, tu, now }; } else hold = false; }
        else if (at >= 0) { g_end[at].trk = 0; g_end_n.fetch_sub(1, std::memory_order_relaxed); }
    }
    else if (at >= 0) { g_end[at].trk = 0; g_end_n.fetch_sub(1, std::memory_order_relaxed); }   /* too old */
    ReleaseSRWLockExclusive(&g_end_lock);
    if (hold) vm_write32(trk + 0x38, vm_read32(trk + 0x38) & ~1u);
    static const int logon = envi("FPS_END_LOG", 0); static std::atomic<int> lines{0};
    if (logon == 1 && (hold || fresh || tu > 0.0f) && lines.fetch_add(1) < 400) { std::printf("[fpsprobe] end: track %08X (from %08X) length %.2f step %.3f x %.3f: time without the clamp %.3f, %s\n", trk, lr, len, s, k, tu, hold ? "flag held back" : "ended"); std::fflush(stdout); }
}
}
extern "C" void fps_adv_enter(ppu_context* ctx)
{
    static const int logon = envi("FPS_ADV_LOG", 0), unit = envi("FPS_ADV_UNIT", 0);
    t_adv_n = 0;
    if ((logon != 1 && unit <= 0) || jsp_session_on()) return;
    const uint32_t pl = (uint32_t)ctx->gpr[3], lr = (uint32_t)ctx->lr;
    if (!ok(pl) || !mapped(pl, 0x20)) return;
    const uint32_t cnt = vm_read32(pl + 4), trk = vm_read32(pl + 0x18);
    if (cnt == 0 || cnt > 16 || !ok(trk) || !mapped(trk, cnt * 64)) return;
    if (logon == 1) {
        const float st = rdf(trk + 0xC);
        AcquireSRWLockExclusive(&g_adv_lock);
        int i = 0; for (; i < g_nadv; i++) if (g_adv[i].lr == lr) break;
        if (i == g_nadv && i < 24) { g_adv[i] = { lr, 0, st, st }; g_nadv++; }
        if (i < 24) { g_adv[i].n++; if (st < g_adv[i].lo) g_adv[i].lo = st; if (st > g_adv[i].hi) g_adv[i].hi = st; }
        static double last = 0.0; const double t = now_ms(); if (last == 0.0) last = t;
        if (t - last >= 10000.0) { last = t; char buf[1500]; int n = 0;
            for (int k = 0; k < g_nadv && n < (int)sizeof buf - 80; k++) if (g_adv[k].n) { n += std::snprintf(buf + n, sizeof buf - n, " %08X=%u (step %.3f..%.3f)", g_adv[k].lr, g_adv[k].n, g_adv[k].lo, g_adv[k].hi); g_adv[k].n = 0; g_adv[k].lo = 1e9f; g_adv[k].hi = -1e9f; }
            std::printf("[fpsprobe] animation advances in 10 s, by calling place:%s\n", n ? buf : " none"); std::fflush(stdout); }
        ReleaseSRWLockExclusive(&g_adv_lock);
    }
    if (unit > 0) {
        static uint32_t skip[64]; static int ns = -1;
        const float rate = rdf(kRateAt);
        if (rate > 1.0f && rate != (float)unit && !in_list("FPS_ADV_SKIP", lr, skip, &ns)) {
            const float k = (float)unit / rate;
            t_adv_trk = trk; t_adv_n = (int)cnt; t_adv_k = k; t_adv_lr = lr;
            for (uint32_t i = 0; i < cnt; i++) { t_adv_save[i] = vm_read32(trk + i * 64 + 0xC); wrf(trk + i * 64 + 0xC, rdf(trk + i * 64 + 0xC) * k); }
        }
    }
}
extern "C" void fps_adv_leave(ppu_context*)
{
    /* only what fps_adv_enter stored is put back here; that half asks enabled() / jsp_session_on(), and a check here could skip a restore */
    if (t_adv_n > 0) {
        static const int eu = envi("FPS_END_UNIT", 0), au = envi("FPS_ADV_UNIT", 0); static uint32_t only[64]; static int no = -1;
        static const bool has_only = [] { const char* e = sw("FPS_END_AT"); return e && *e; }();
        if (eu > 0 && eu == au && t_adv_k < 0.999f && (!has_only || in_list("FPS_END_AT", t_adv_lr, only, &no)))
            for (int i = 0; i < t_adv_n; i++) { float s; std::memcpy(&s, &t_adv_save[i], 4); end_hold(t_adv_trk + (uint32_t)i * 64, s, t_adv_k, t_adv_lr); }
    }
    for (int i = 0; i < t_adv_n; i++) vm_write32(t_adv_trk + (uint32_t)i * 64 + 0xC, t_adv_save[i]);
    t_adv_n = 0;
}

/* FPS_CALLS=1 (test, 2026-12-14): which functions with a constant 30 / 60 run at all in the mode under test.
 * Calls per 10 s, printed while any of them runs; for 0025B9C0 also the time step it reads (object + 0xFC). */
static unsigned g_calls[8]; static float g_calls_dt = 0.0f;
static void calls_note(int k, ppu_context* ctx)
{
    static const int on = envi("FPS_CALLS", 0);
    if (!on) return;
    g_calls[k]++;
    if (k == 4) { const uint32_t o = (uint32_t)ctx->gpr[3]; if (ok(o)) g_calls_dt = rdf(o + 0xFC); }
    static double t0 = 0.0; const double t = now_ms();
    if (t0 == 0.0) t0 = t;
    if (t - t0 >= 10000.0) {
        std::printf("[fpsprobe] calls in %.1f s: 0012ABDC %u, 0023CC98 %u, 002403B8 %u, (0035CCA4 cannot be hooked: %u), 0025B9C0 %u (step %.5f), 0025D250 %u, 0025A7A0 %u\n", (t - t0) / 1000.0,
                    g_calls[0], g_calls[1], g_calls[2], g_calls[3], g_calls[4], g_calls_dt, g_calls[5], g_calls[6]); std::fflush(stdout);
        for (unsigned& c : g_calls) c = 0; t0 = t; }
}
extern "C" void fps_calls1_enter(ppu_context* ctx) { calls_note(1, ctx); }
extern "C" void fps_calls2_enter(ppu_context* ctx) { calls_note(2, ctx); }
extern "C" void fps_calls3_enter(ppu_context* ctx) { calls_note(3, ctx); }
extern "C" void fps_calls4_enter(ppu_context* ctx) { calls_note(4, ctx); }
extern "C" void fps_calls5_enter(ppu_context* ctx) { calls_note(5, ctx); }
extern "C" void fps_calls6_enter(ppu_context* ctx) { calls_note(6, ctx); }

/* The 60-step value change of func_0012ABDC, an object of the screens after a match (called once per game frame from the KO on; it also
 * calls the sound library). Three channels: busy flag 0 at object + 0x3AC + 4 i, step counter at + 0x3B8 + 4 i,
 * value = from x (1 - counter / 60) + to x counter / 60, one step per call, done early when the value is at its goal.
 * FPS_STEP60=1 prints each finished change with its real time. FPS_STEP60_UNIT=30: only unit / rate of the steps count, so a change
 * keeps its time at another rate (NOT TESTED: the test match had nothing to change, every change was done after 1 call).
 * Off in an online session. */
static thread_local uint32_t t_sf_obj = 0; static thread_local uint32_t t_sf_cnt[3];
extern "C" void fps_sndfade_enter(ppu_context* ctx)
{
    static const int log = envi("FPS_STEP60", 0), unit = envi("FPS_STEP60_UNIT", 0);
    calls_note(0, ctx);
    t_sf_obj = 0;
    if ((!log && unit <= 0) || jsp_session_on()) return;
    const uint32_t o = (uint32_t)ctx->gpr[3];
    if (!ok(o) || !mapped(o + 0x3AC, 0x20)) return;
    t_sf_obj = o;
    static double start[3]; static int steps[3]; static bool busy[3];
    for (int i = 0; i < 3; i++) {
        const bool b = vm_read32(o + 0x3AC + 4u * i) == 0; t_sf_cnt[i] = vm_read32(o + 0x3B8 + 4u * i);
        if (b && !busy[i]) { start[i] = now_ms(); steps[i] = 0; }
        if (b) steps[i]++;
        if (!b && busy[i] && log) { std::printf("[fpsprobe] 60-step change %d done: %d calls, %.0f ms\n", i, steps[i], now_ms() - start[i]); std::fflush(stdout); }
        busy[i] = b; }
}
extern "C" void fps_sndfade_leave(ppu_context*)
{
    /* only what fps_sndfade_enter stored is put back here; that half asks enabled() / jsp_session_on(), and a check here could skip a restore */
    static const int unit = envi("FPS_STEP60_UNIT", 0);
    const uint32_t o = t_sf_obj;
    if (unit <= 0 || !o) return;
    const float rate = rdf(kRateAt);
    if (!(rate > (float)unit)) return;
    static double acc[3];
    for (int i = 0; i < 3; i++) {
        if (vm_read32(o + 0x3AC + 4u * i) != 0 || vm_read32(o + 0x3B8 + 4u * i) != t_sf_cnt[i] + 1) continue;
        acc[i] += (double)unit / (double)rate;
        if (acc[i] >= 1.0) acc[i] -= 1.0; else vm_write32(o + 0x3B8 + 4u * i, t_sf_cnt[i]); }
}
