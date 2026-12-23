#!/usr/bin/env python3
"""Host test of the game side of the split audio tick (toolkit patch 3014): audio_lock_wait, audio_lock_start, audio_cri_tick, cri_wait,
cri_cycle, cri_lock_start and end_on_audio_error are cut out of installer/port/jsp/jsp_net_game.cpp and built, with the toolkit's real audio_lock_tick.h
(the allowance state the patch adds to cellAudio.c) and a stand-in mixer, into one program. No game, no audio device.
Checks: the lock starts only after the mixer acknowledged it (and the previous lock's last block retired), within one 250 ms budget;
a tick is mixed in JSP_NET_CRI_PER_TICK parts with a server cycle after each, at the tick's time minus the rest of the tick;
a part the mixer does not finish, or one the lock refuses, stops further parts and cycles; re-runs are muted; the first tick and a
match without the audio lock keep one cycle; a sound server that does not park (or file threads that stay busy) ends the match and no
second grant is issued (a control runs the base's log-and-continue form and shows the grants collapsing); a failure tells the peer, aborts the session and ends the match, in that order.
    python3 installer/tools/audio_boundary_test.py TOOLKIT_DIR SCRATCH_DIR
A C++ compiler is needed (CXX or g++); the test is portable (no Windows)."""
import os
from pathlib import Path
import re
import subprocess
import sys


def function(source, name):
    # The selected definitions end with a brace in column zero.
    match = re.search(rf"^\w[^\n]*\b{name}\([^\n]*\)(?: +//[^\n]*)?\n\{{.*?^\}}", source, re.MULTILINE | re.DOTALL)
    if not match:
        raise ValueError(f"missing definition: {name}")
    return match.group()


PRELUDE = r'''
#include "audio_lock_tick.h"
#include "jsp_fs_idle.h"
#include <atomic>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#define UNUSED __attribute__((unused))

static volatile long long g_ps3_audio_lock_target = -1, g_ps3_audio_lock_done;
static volatile int g_ps3_audio_lock_mute, g_ps3_audio_lock_stretch_us;
static volatile int g_jsp_main_stage;
static AudioLockTick s_lock_tick = AUDIO_LOCK_TICK_INIT;
static constexpr uint64_t kTbPerTick = 100;
static uint64_t g_audio_waits, g_audio_timeouts;
static double g_audio_wait_ms;
static std::atomic<bool> g_cri_on{false};
static std::atomic<uint32_t> g_cri_go{0}, g_cri_ack{0};
static std::atomic<int> g_cri_parked{0};
static std::atomic<int64_t> g_cri_sub_tb{0};
static uint64_t g_cri_cycles, g_cri_timeouts, g_fs_waits, g_fs_timeouts;
static double g_cri_wait_ms, g_fs_wait_ms, g_fs_wait_max;
static void* g_cri_ev = nullptr;
static int (*g_ps3_usleep_hook)(void*, uint64_t);
#define FALSE 0
static int64_t now;
static bool mixer_runs = true, retire_during_wait;
static long long mix_limit = 1000000;
static int cycles, cancels, aborts, ends, polls;
static int64_t cycle_sub_tb[8];
static bool audio_enabled = true;
static const char* failure_text;
static int parts_per_tick = 2;

static struct {
    struct {
        void poll() { ++polls; }
        void abort(const char* why) { assert(cancels == 1 && ends == 0); ++aborts; failure_text = why; }
    } sess;
    uint32_t base = 1, done_now = 2;
    bool bench = false;
} g;

static int64_t qpc_now() { return now++; }
static double qpc_ms(int64_t start, int64_t end) { return (double)(end - start); }
static bool audio_lock_on() { return audio_enabled; }
static int cri_per_tick() { return parts_per_tick; }
static long long audio_blocks_at(uint32_t done) { return (long long)(done - g.base) * 25 / 4; }
static jfi::Stats g_fs_stats; static jfi::PassMark g_fs_pass; static uint64_t g_fs_lwc0[3]; static uint32_t g_fs_push0;
static jfi::Mode fs_mode_now{true, false};   // the default: exact test, middle file wait skipped (JSP_NET_FS_MID=0)
UNUSED static jfi::Mode fs_mode() { return fs_mode_now; }
UNUSED static void ps3_lwcond_totals(uint64_t* o) { o[0] = o[1] = o[2] = 0; }
UNUSED static unsigned ps3_spu_job_push_count() { return 0; }
UNUSED static int ps3_lwcond_wake_on() { return 0; }
static bool fs_ok = true, server_stalled = false, lock_on = true;
static int fs_calls;
UNUSED static bool fs_wait() { ++fs_calls; return fs_ok; }
UNUSED static void fs_find_threads() {}
UNUSED static bool cri_lock_on() { return lock_on; }
UNUSED static int cri_usleep_hook(void*, uint64_t) { return 0; }
UNUSED static void SetEvent(void*) {}
UNUSED static void* CreateEventW(void*, int, int, void*) { return (void*)1; }
UNUSED static int cri_parts() { return parts_per_tick; }
// The stand-in sound server: a grant that finds it parked runs one cycle at the clock g_cri_sub_tb gives it, then it parks again with the
// grant's count (as cri_usleep_hook does); a server that was not parked (a start) only parks. A stalled server does nothing.
static void service_server()
{
    if (server_stalled || !g_cri_on.load() || g_cri_go.load() == g_cri_ack.load()) return;
    if (g_cri_parked.load()) { if (cycles < 8) cycle_sub_tb[cycles] = g_cri_sub_tb.load(); ++cycles; }
    g_cri_ack.store(g_cri_go.load()); g_cri_parked.store(1);
}
static void send_failure_cancel() { ++cancels; }
static void end_with(const std::string& why) { assert(aborts == 1 && why == failure_text); ++ends; }

// The stand-in mixer: it acknowledges an allowance and mixes blocks up to mix_limit, as the mix thread does between its sleeps.
static void service_mixer()
{
    if (!mixer_runs || g_ps3_audio_lock_done >= mix_limit) return;
    while (audio_lock_tick_begin(&s_lock_tick, &g_ps3_audio_lock_target, &g_ps3_audio_lock_done, nullptr) != AUDIO_LOCK_IDLE) {
        audio_lock_tick_complete(&s_lock_tick, &g_ps3_audio_lock_target, &g_ps3_audio_lock_done);
        if (g_ps3_audio_lock_done >= mix_limit) break;
    }
}
static void Sleep(int)
{
    service_server();
    if (retire_during_wait) {
        audio_lock_tick_complete(&s_lock_tick, &g_ps3_audio_lock_target, &g_ps3_audio_lock_done);
        retire_during_wait = false;
    }
    service_mixer();
}
static int ps3_audio_lock_start()
{
    return audio_lock_tick_start(&s_lock_tick, &g_ps3_audio_lock_target, &g_ps3_audio_lock_done);
}
static int ps3_audio_lock_set_tick_target(long long blocks, long long end)
{
    if (!audio_lock_tick_publish(&s_lock_tick, &g_ps3_audio_lock_target, &g_ps3_audio_lock_done, blocks, end)) return 0;
    service_mixer();
    return 1;
}
static int ps3_audio_lock_idle()   // the queue part of the real function is not modelled
{
    const long long target = g_ps3_audio_lock_target;
    if (target < 0) return 1;
    if (__atomic_load_n(&s_lock_tick.awaiting_mixer, __ATOMIC_ACQUIRE)) return 0;
    return g_ps3_audio_lock_done >= target;
}
'''

# The base's cri_wait and cri_cycle (before patch 3014), kept as the control: a timeout is logged and the next grant follows.
LEGACY = r'''
static void legacy_cri_wait(uint32_t want, double budget_ms)
{
    const int64_t t0 = qpc_now();
    for (int spins = 0; !(g_cri_ack.load() == want && g_cri_parked.load()); spins++) {
        if (qpc_ms(t0, qpc_now()) > budget_ms) { if (g_cri_timeouts++ < 5) std::fprintf(stderr, "legacy: no cycle within %.0f ms\n", budget_ms); break; }
        if (spins > 50) { Sleep(0); if ((spins & 63) == 0) g.sess.poll(); }
    }
}
static void legacy_cri_cycle(int64_t sub_tb)
{
    if (!g_cri_on.load()) return;
    const uint32_t want = g_cri_go.load() + 1;
    g_cri_sub_tb.store(sub_tb);
    g_cri_go.store(want);
    legacy_cri_wait(want, 250.0);
}
'''

CASES = r'''
static void reset()
{
    audio_lock_tick_publish(&s_lock_tick, &g_ps3_audio_lock_target, &g_ps3_audio_lock_done, -1, -1);
    s_lock_tick.in_flight = 0;
    g_ps3_audio_lock_target = -1;
    g_ps3_audio_lock_done = 0;
    g_ps3_audio_lock_mute = 0;
    g_audio_timeouts = 0;
    now = 0;
    mixer_runs = true;
    retire_during_wait = false;
    mix_limit = 1000000;
    cycles = cancels = aborts = ends = fs_calls = 0;
    fs_ok = true; server_stalled = false; lock_on = true; fs_mode_now = jfi::Mode{true, false}; g_fs_stats = jfi::Stats{};
    g_cri_go = 0; g_cri_ack = 0; g_cri_parked = 1; g_cri_sub_tb = 0; g_cri_cycles = g_cri_timeouts = 0;   // the server sits parked at grant 0
    audio_enabled = true;
    parts_per_tick = 2;
    g.base = 1; g.done_now = 2; g.bench = false;
    g_cri_on = true;
}

int main()
{
    // The lock starts once the mixer acknowledged it.
    reset();
    assert(audio_lock_start() && g_ps3_audio_lock_target == 0 && g_ps3_audio_lock_done == 0 && g_audio_timeouts == 0);
    assert(ps3_audio_lock_idle());

    // A mixer that never acknowledges: the start fails inside its budget.
    reset();
    mixer_runs = false;
    assert(!audio_lock_start() && g_audio_timeouts == 1 && now >= 250 && now < 400 && !ps3_audio_lock_idle());

    // The previous lock's last block is still retiring: the start waits for it, in the same budget, and the retired count is not carried over.
    reset();
    assert(ps3_audio_lock_start());
    assert(audio_lock_tick_publish(&s_lock_tick, &g_ps3_audio_lock_target, &g_ps3_audio_lock_done, 1, 1));
    assert(audio_lock_tick_begin(&s_lock_tick, &g_ps3_audio_lock_target, &g_ps3_audio_lock_done, nullptr) != AUDIO_LOCK_IDLE);
    assert(ps3_audio_lock_set_tick_target(-1, -1));
    assert(!audio_lock_start() && g_audio_timeouts == 1 && now >= 250);
    now = 0;
    retire_during_wait = true;
    assert(audio_lock_start() && !retire_during_wait && g_ps3_audio_lock_done == 0 && g_ps3_audio_lock_target == 0);

    // A tick in two parts: the target and the tick's end together, a server cycle after each part, the first at the tick's time minus half of it.
    reset();
    assert(audio_lock_start());
    assert(!audio_cri_tick(false));
    assert(g_ps3_audio_lock_target == 6 && g_ps3_audio_lock_done == 6 && g_ps3_audio_lock_mute == 0);
    assert(cycles == 2 && cycle_sub_tb[0] == -50 && cycle_sub_tb[1] == 0);
    assert(fs_calls == 3 && g_fs_stats.mid_skipped == 1);   // the file wait right after the first of two cycles is skipped (the one before the second covers it)
    g.done_now = 3;   // the next tick: 6 -> 12 (6.25 blocks per tick rounds down at 12.5)
    assert(!audio_cri_tick(true));
    assert(g_ps3_audio_lock_target == 12 && g_ps3_audio_lock_done == 12 && g_ps3_audio_lock_mute == 1 && cycles == 4);

    // JSP_NET_FS_MID=1 (and the old test, which keeps it by default): all four file waits of a two-part tick run, none is counted as skipped. Control for the case above.
    reset();
    fs_mode_now = jfi::Mode{true, true};
    assert(audio_lock_start() && !audio_cri_tick(false) && cycles == 2 && fs_calls == 4 && g_fs_stats.mid_skipped == 0);
    // The skipped middle wait does not hide a failure: the wait before the second cycle still ends the match when the file threads stay busy.
    reset();
    assert(audio_lock_start());
    fs_ok = true;
    assert(!cri_cycle(-50, false) && fs_calls == 1 && g_fs_stats.mid_skipped == 1);
    fs_ok = false;
    const char* mid_why = cri_cycle(0, false);
    assert(mid_why && std::strstr(mid_why, "before the sound server cycle") && fs_calls == 2);

    // JSP_NET_CRI_PER_TICK=4 and =1.
    reset();
    parts_per_tick = 4;
    assert(audio_lock_start() && !audio_cri_tick(false) && cycles == 4);
    assert(cycle_sub_tb[0] == -75 && cycle_sub_tb[1] == -50 && cycle_sub_tb[2] == -25 && cycle_sub_tb[3] == 0 && g_ps3_audio_lock_done == 6);
    reset();
    parts_per_tick = 1;
    assert(audio_lock_start() && !audio_cri_tick(false) && cycles == 1 && cycle_sub_tb[0] == 0 && g_ps3_audio_lock_done == 6);

    // The first tick of a match has no blocks: one cycle at its time.
    reset();
    g.done_now = g.base;
    assert(audio_lock_start() && !audio_cri_tick(false) && cycles == 1 && cycle_sub_tb[0] == 0 && g_ps3_audio_lock_done == 0);

    // The mixer stops inside the first part, or inside the second: the session fails before another part or cycle.
    reset();
    assert(audio_lock_start());
    mix_limit = 2;
    const char* why = audio_cri_tick(false);
    assert(why && std::strstr(why, "audio block wait timed out") && cycles == 0 && g_ps3_audio_lock_target == 3 && g_audio_timeouts == 1);
    reset();
    assert(audio_lock_start());
    mix_limit = 5;
    why = audio_cri_tick(false);
    assert(why && std::strstr(why, "audio block wait timed out") && cycles == 1 && g_ps3_audio_lock_target == 6 && g_ps3_audio_lock_done == 5);

    // The lock refuses a part while an earlier explicit tick is incomplete.
    reset();
    assert(audio_lock_start());
    mixer_runs = false;
    assert(ps3_audio_lock_set_tick_target(6, 6));
    why = audio_cri_tick(false);
    assert(why && std::strstr(why, "incomplete audio allowance") && cycles == 0 && g_ps3_audio_lock_target == 6 && g_ps3_audio_lock_done == 0);

    // Without the audio lock there are no parts and no audio calls: one server cycle, as before.
    reset();
    audio_enabled = false;
    assert(audio_lock_start() && g_ps3_audio_lock_target == -1);
    assert(!audio_cri_tick(false) && cycles == 1 && g_ps3_audio_lock_target == -1);

    // The sound server does not come back from its cycle: the first part's cycle fails the tick, no second grant is issued, no further audio part is
    // published. Control: the base's cri_cycle (log and go on) lets the second part grant again, and the server then runs one cycle for two grants.
    reset();
    assert(audio_lock_start());
    server_stalled = true;
    why = audio_cri_tick(false);
    assert(why && std::strstr(why, "sound server wait timed out") && g_cri_go.load() == 1 && cycles == 0 && g_ps3_audio_lock_target == 3 && g_cri_timeouts == 1);
    server_stalled = false; service_server();
    assert(cycles == 1 && g_cri_go.load() == 1);   // the one grant is one cycle
    reset();
    assert(audio_lock_start());
    server_stalled = true;
    legacy_cri_cycle(-50); legacy_cri_cycle(0);   // the base: each times out, logs and returns
    assert(g_cri_go.load() == 2 && cycles == 0);
    server_stalled = false; service_server();
    assert(cycles == 1 && g_cri_go.load() == 2);   // two grants, one cycle: the determinism the lock exists for is lost without a sound

    // The server answers the first part but the file threads stay busy after its cycle (or before it): the tick fails; before it, no grant is issued.
    reset();
    assert(audio_lock_start());
    fs_ok = false;
    why = cri_cycle(0);
    assert(why && std::strstr(why, "before the sound server cycle") && g_cri_go.load() == 0 && cycles == 0);
    reset();
    fs_ok = false;
    why = audio_cri_tick(false);
    assert(why && g_cri_go.load() == 0);
    reset();
    why = cri_cycle(0);
    assert(!why && cycles == 1 && g_cri_go.load() == 1 && g_cri_cycles == 1);

    // The sound server lock starts only after the server was seen parked within 1.5 s.
    reset();
    g_cri_ack = 0xFFFFFFFFu; g_cri_parked = 0;
    why = cri_lock_start();
    assert(!why && g_cri_go.load() == 0 && g_cri_ack.load() == 0 && g_cri_parked.load() == 1 && cycles == 0);
    reset();
    server_stalled = true;
    why = cri_lock_start();
    assert(why && std::strstr(why, "sound server did not park") && now >= 1500);
    reset();
    lock_on = false;
    assert(!cri_lock_start());

    // A failure tells the peer first, then aborts the session, then ends the match.
    reset();
    end_on_audio_error("Rollback session ended: test");
    assert(cancels == 1 && aborts == 1 && ends == 1);

    std::puts("audio boundary: start handshake, split ticks, stalled and refused parts, stalled sound server and file threads, first tick, no audio lock and failure order passed");
    return 0;
}
'''


def main(toolkit, scratch):
    mixer = toolkit / "libs" / "audio"
    if not (mixer / "audio_lock_tick.h").is_file():
        sys.exit(f"no {mixer / 'audio_lock_tick.h'} (is patch 3014 applied?)")
    game = (Path(__file__).resolve().parents[1] / "port" / "jsp" / "jsp_net_game.cpp").read_text()
    functions = [function(game, name) for name in ("audio_lock_wait", "audio_lock_start", "cri_wait", "cri_cycle", "audio_cri_tick", "cri_lock_start", "end_on_audio_error")]
    scratch.mkdir(parents=True, exist_ok=True)
    source, exe = scratch / "audio_boundary.cpp", scratch / "audio_boundary"
    source.write_text("\n".join([PRELUDE, *functions, LEGACY, CASES]))
    subprocess.run([os.environ.get("CXX", "g++"), "-std=c++17", "-Wall", "-Wextra", "-Werror", "-pthread",
                    "-I", str(mixer), "-I", str(Path(__file__).resolve().parents[1] / "port" / "jsp"), str(source), "-o", str(exe)], check=True)
    subprocess.run([str(exe.resolve())], check=True, timeout=10)


if __name__ == "__main__":
    main(*(Path(arg) for arg in sys.argv[1:]))
