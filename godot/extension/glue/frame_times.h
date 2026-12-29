/* frame_times.h -- one row for each picture, for measuring: off unless JSP_FRAME_TIMES names a file (.csv).
 *
 * Two sides, one thread each. "game": the game's side finished picture N. "godot": Godot's main thread took picture N.
 *   side,picture,at_ms,cpu_ms,wait_ms
 *   at_ms    time since the game was started inside Godot
 *   cpu_ms   game: processor time of the thread that ends the pictures, since its last picture (draw and live: reading the game's
 *            commands and recording them; bridge: handing the finished lists to the card). godot: time spent drawing picture N
 *            on Godot's main thread (draw and live), 0 for bridge
 *   wait_ms  game: time that thread stood still because Godot had not drawn the pictures before (draw and live)
 * A picture without a godot row was never shown. Rows are kept in memory and written at the end, so writing never costs a picture
 * time; a run that crashes leaves no file. runtime/frame_times.py reads it.
 * FRAME_TIMES_IMPL: defined in one C file only (godot_host.c). */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { FT_GAME, FT_GODOT, FT_SIDES };
void ft_begin(void);                                                         /* before the game's threads start */
void ft_row(int side, uint32_t picture, double cpu_ms, double wait_ms);      /* always from the same thread for one side; FT_GAME measures cpu_ms itself */
void ft_end(void);                                                           /* writes the file; rows after it are dropped */
#ifdef __cplusplus
}
#endif

#ifdef FRAME_TIMES_IMPL
#include <stdio.h>
#include <stdlib.h>
enum { FT_ROWS = 1 << 17 };                 /* over an hour at 30 pictures a second, half that at 60 */
typedef struct { uint32_t picture; float cpu, wait; double at; } ft_rec;
static struct { ft_rec* r[FT_SIDES]; volatile uint32_t n[FT_SIDES]; uint32_t lost[FT_SIDES]; volatile int on; double t0, cpu0; const char* path; } s_ft;

#ifdef _WIN32
#include <windows.h>
static double ft_now(void) { LARGE_INTEGER f, t; QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t); return (double)t.QuadPart * 1000.0 / (double)f.QuadPart; }
/* The thread's own clock steps in 15.6 ms on Windows, too coarse for one picture. It counts cycles exactly; how many make a millisecond is
 * measured against the clock since the start. */
static uint64_t s_ft_tsc0;
static double ft_cpu(void)
{
    ULONG64 c = 0; const double ms = ft_now() - s_ft.t0; const uint64_t d = __builtin_ia32_rdtsc() - s_ft_tsc0;
    if (!QueryThreadCycleTime(GetCurrentThread(), &c) || ms < 1.0 || !d) return 0.0;
    return (double)c / ((double)d / ms);
}
static void ft_cpu_begin(void) { s_ft_tsc0 = __builtin_ia32_rdtsc(); }
#else
#include <time.h>
static double ft_clock(clockid_t c) { struct timespec t; clock_gettime(c, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }
static double ft_now(void) { return ft_clock(CLOCK_MONOTONIC); }
static double ft_cpu(void) { return ft_clock(CLOCK_THREAD_CPUTIME_ID); }
static void ft_cpu_begin(void) {}
#endif

void ft_begin(void)
{
    s_ft.path = getenv("JSP_FRAME_TIMES");
    if (!s_ft.path || !*s_ft.path) return;
    for (int i = 0; i < FT_SIDES; i++) if (!(s_ft.r[i] = (ft_rec*)malloc(FT_ROWS * sizeof(ft_rec)))) { fprintf(stderr, "[times] no memory: off\n"); return; }
    s_ft.t0 = ft_now(); ft_cpu_begin(); s_ft.cpu0 = -1.0; __atomic_store_n(&s_ft.on, 1, __ATOMIC_RELEASE);
    fprintf(stderr, "[times] one row for each picture, written to %s at the end\n", s_ft.path);
}
void ft_row(int side, uint32_t picture, double cpu_ms, double wait_ms)
{
    if (!__atomic_load_n(&s_ft.on, __ATOMIC_ACQUIRE)) return;
    if (side == FT_GAME) { const double c = ft_cpu(); cpu_ms = s_ft.cpu0 < 0.0 || c < s_ft.cpu0 ? 0.0 : c - s_ft.cpu0; s_ft.cpu0 = c; }
    const uint32_t n = s_ft.n[side];
    if (n >= FT_ROWS) { s_ft.lost[side]++; return; }
    ft_rec* r = &s_ft.r[side][n];
    r->picture = picture; r->cpu = (float)cpu_ms; r->wait = (float)wait_ms; r->at = ft_now() - s_ft.t0;
    __atomic_store_n(&s_ft.n[side], n + 1, __ATOMIC_RELEASE);      /* ft_end reads only whole rows */
}
void ft_end(void)
{
    static const char* const name[FT_SIDES] = { "game", "godot" };
    if (!__atomic_exchange_n(&s_ft.on, 0, __ATOMIC_ACQ_REL)) return;
    FILE* f = fopen(s_ft.path, "w");
    if (!f) { fprintf(stderr, "[times] cannot write %s\n", s_ft.path); return; }
    fprintf(f, "side,picture,at_ms,cpu_ms,wait_ms\n");
    for (int i = 0; i < FT_SIDES; i++) {
        const uint32_t n = __atomic_load_n(&s_ft.n[i], __ATOMIC_ACQUIRE);
        for (uint32_t k = 0; k < n; k++) { const ft_rec* r = &s_ft.r[i][k]; fprintf(f, "%s,%u,%.3f,%.3f,%.3f\n", name[i], r->picture, r->at, r->cpu, r->wait); }
        if (s_ft.lost[i]) fprintf(stderr, "[times] %s: %u rows did not fit\n", name[i], s_ft.lost[i]);
    }
    const int bad = ferror(f); if (fclose(f) || bad) fprintf(stderr, "[times] %s is not whole (disk full?)\n", s_ft.path); else fprintf(stderr, "[times] written: %s\n", s_ft.path);
}
#endif
