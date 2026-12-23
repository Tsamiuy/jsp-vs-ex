// jsp_rb_guard.h -- the pure rules behind four guards of jsp_net_game.cpp, host-tested (installer/tools/rb_guard_test.sh). No OS, runtime or game headers.
//
//   1. NULL-call loop (JSP_NET_NULLCALL_GUARD): a guest thread that makes kNullCallsPerTick NULL indirect calls between two tick boundaries is looping on garbage
//      (a job worker calling through a rewound job queue: the toolkit's guard returns from every such call, and the commit gate then waits its whole budget on a
//      worker that never parks). NcThread is one thread's counter (thread-local in the port); nc_count says when the count reaches the limit, once per epoch.
//      nc_kind also names "bad" targets (a small integer such as 0x0000000F, a misaligned address), skipped and counted the same way.
//      hook_plan: how the guard (re)installs itself in the shared indirect-call hook slot.
//   2. Desync first: when one batch of session events holds a Desync and a Disconnected (the PC that found the split leaves right after it), the Desync is handled
//      first, so the log names it.
//   3. Helper-thread register save and write-back: why one was skipped (the log line of every skip), and the rules of the hold: a thread is saved or written back
//      only while suspended, in the same wait at the same stack depth.
//   4. Loader boundary wait (JSP_NET_LOADER_WAIT, on by default in a rollback match, compared between the PCs as TickMode::LoaderWait): the bounded wait for the file
//      loader thread at its idle site, in place (no frame without a tick), ended after loader_limit_ms (3 s at most, 1.5 s under the grace). The tick is never run or
//      saved with the loader busy. It is never skipped or switched off after some misses.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace jrg {

// ---- 1. NULL-call loop ------------------------------------------------------------------------------------------------------------------------------------------
constexpr uint32_t kNullCallsPerTick = 32;   // a healthy match makes none (NULL calls were seen only after a restore that went ahead with a helper thread mid-job)
struct NcThread { uint32_t epoch = 0xFFFFFFFFu, n = 0; };
// One NULL call by this thread during boundary epoch `epoch`. True exactly once per epoch: on the call that reaches `limit` (the caller raises its flag then).
inline bool nc_count(NcThread& t, uint32_t epoch, uint32_t limit = kNullCallsPerTick)
{
    if (t.epoch != epoch) { t.epoch = epoch; t.n = 0; }
    return ++t.n == limit;
}
// FIX (a crash to the desktop after a rollback replay): the sound library's file thread (CRI FS, lr 0x004D435C) looped on an indirect call to 0x0000000F, a small integer
// read from a broken object. That is not 0, so the counter above never saw it, and the toolkit's own stuck-loop guard (ppu_loader.cpp: 2000 calls in a row to one
// unresolved target) called exit(3): a crash to the desktop instead of a clean match end. nc_kind() sorts a target: Null (0), Bad (a target that can never be a
// PPU function entry, which the toolkit would only send to its unresolved / "stuck calling" path) or None (anything else: today's path, untouched).
// Bad = nonzero below the game's code segment (kCodeLow: game .text starts at 0x10000), or misaligned (no PPU entry is), except in the mapped data range
// [kDataLo, kDataHi), which the toolkit already turns into a no-op with r3 = 0 before its stuck counter (that answer must stay). 0x40000000 and above stays None
// (the HLE inject area holds registered sentinels). While a match runs the port skips a Bad call (r3 untouched, as the toolkit's unresolved path leaves it) and
// counts it like a NULL call, so the clean "NULL-call loop" end comes and the toolkit's exit(3) never can.
enum class NcKind { None, Null, Bad };
constexpr uint32_t kCodeLow = 0x10000u, kDataLo = 0x10000000u, kDataHi = 0x30000000u;
inline NcKind nc_kind(uint32_t t)
{
    if (t == 0) return NcKind::Null;
    if (t < kCodeLow) return NcKind::Bad;
    if ((t & 3u) && !(t >= kDataLo && t < kDataHi)) return NcKind::Bad;
    return NcKind::None;
}
// The hot-path prefilter (one compare and one test per indirect call): false for every aligned target at or above kCodeLow, so nc_kind() runs only on suspects.
inline bool nc_suspect(uint32_t t) { return t < kCodeLow || (t & 3u) != 0; }

// The indirect-call hook slot is shared (the game's own hook sets it first; a test hook may replace it). hook_plan(cur, ours): what the guard does when a match starts.
// cur == ours: nothing (the chain it already has stays). Otherwise install ours and chain from `cur` (null = no chain). Ours is never its own chain.
template<class F> struct HookPlan { bool install; F prev; };
template<class F> inline HookPlan<F> hook_plan(F cur, F ours)
{
    if (cur == ours) return HookPlan<F>{false, nullptr};
    return HookPlan<F>{true, cur};
}

// ---- 2. Desync first --------------------------------------------------------------------------------------------------------------------------------------------
// Moves the events `is_desync` names to the front, keeping the order inside both groups (a batch is handled front to back and ends at the first ending event).
template<class V, class F> void desync_first(V& events, F is_desync)
{
    std::stable_partition(events.begin(), events.end(), is_desync);
}

// ---- 3. Register write-back skips -------------------------------------------------------------------------------------------------------------------------------
enum class RegSkip { None, NoSave, Ended, Moved, NotHeld, Depth };
// have_save: the ring holds the target tick's register save; the rest describe one thread saved there: its HLE marker kind and caller lr at the save, and now.
inline RegSkip regs_skip_kind(bool have_save, bool alive_now, uint32_t kind_was, uint32_t lr_was, uint32_t kind_now, uint32_t lr_now)
{
    if (!have_save) return RegSkip::NoSave;
    if (!alive_now) return RegSkip::Ended;
    if (kind_now != kind_was || lr_now != lr_was) return RegSkip::Moved;
    return RegSkip::None;
}
// FIX (the sound library's helper threads; root cause of a game thread stuck calling 0x0000000F after a rollback): the toolkit's sys_lwcond_wait is a 1 ms poll, so
// a CRI thread "parked" in its wait runs guest code about 1000 times a second. The save and the write-back ran with the threads going, so a thread could leave
// its wait between the census and the copy: a write-back put the r31 of the wait (the CRI event) into the server loop (func_004D429C), which then called through
// the event's lwmutex owner word (tid 15 = 0x0000000F). Now both run with the saved threads suspended (held), and "the same wait" also needs the same guest
// stack pointer: the CRI wait function is called from 4 places, so the same call site (lr 0x004D3D4C) is reached at different stack depths (idle 0xD00F1EE0, a
// decompression wait 0x80 deeper), and r1 from the other depth would move the stack by a frame.
// held: the thread was suspended for the census and the copy; sp: its r1 at the save and now.
inline RegSkip regs_skip_kind(bool have_save, bool alive_now, bool held, uint32_t kind_was, uint32_t lr_was, uint64_t sp_was, uint32_t kind_now, uint32_t lr_now,
                              uint64_t sp_now)
{
    const RegSkip r = regs_skip_kind(have_save, alive_now, kind_was, lr_was, kind_now, lr_now);
    if (r != RegSkip::None) return r;
    if (!held) return RegSkip::NotHeld;
    if (sp_now != sp_was) return RegSkip::Depth;
    return RegSkip::None;
}
// A register save is taken only from a held thread in an HLE call (kind != 0) whose marker is reliable.
inline bool regs_save_ok(bool held, bool alive, uint32_t kind, bool unreliable) { return held && alive && kind != 0 && !unreliable; }
inline const char* regs_skip_name(RegSkip s)
{
    switch (s) {
    case RegSkip::NoSave: return "no save of that tick";
    case RegSkip::Ended: return "thread ended";
    case RegSkip::Moved: return "not parked in the same wait";
    case RegSkip::NotHeld: return "could not be suspended for the write-back";
    case RegSkip::Depth: return "parked at the same call site at another stack depth";
    default: return "written back";
    }
}

// ---- 4. Loader boundary wait ------------------------------------------------------------------------------------------------------------------------------------
constexpr uint32_t kLoaderIdleLr = 0x0052E658u;   // sp_file_server_load_thread's idle wait (where it sat at a clean save)
// A loader job that spans a tick boundary finishes on the PC's timing, so its result lands on different ticks on the two PCs (a desync at the camera, after "loader
// still busy" on both PCs). The boundary waits IN PLACE until the loader (and the sound library's file threads, in the same pass) is idle: a job taken in tick T is done
// before T + 1 runs, on every PC and in every re-run. There is never a frame without a tick because of the loader: a render-only frame flips and moves the game's vblank
// count, so a slow PC would drift from the other one. At the limit the match ends instead.
//
// What the limit must stay under (read from the code): the peer's disconnect timer is reset by ANY packet from an admitted address (gekkonet backend.cpp ParsePacket,
// `last_received_message`) and is checked in Poll (backend.cpp HandleTooFarBehindActors); this PC keeps polling during the wait (Sleep(1) + poll), and the keepalive
// thread's Poll sends the NetworkHealth packet every NET_CHECK_DELAY just as the game thread's does, so the peer's timer is reset by them. The timeout is the match's grace
// (GraceSeconds, 1 to 30, agreed by both PCs). The limit still stays 1.5 s under it, so a missed poll or a slow link leaves room. The frame clock's no-flip failure is 60 s
// (jsp_stall_rule.h kFailMs, jsp_stepper.cpp kAckFailMs): far away. The peer predicts at most max_prediction (8) ticks past this PC and then waits itself.
constexpr double kLoaderLimitCapMs = 3000.0;      // the longest the boundary waits for the loader
constexpr double kLoaderLimitFloorMs = 500.0;     // never shorter than this, whatever the grace
constexpr double kLoaderGraceMarginMs = 1500.0;   // kept under the grace by this much
inline double loader_limit_ms(double grace_ms)
{
    const double v = std::min(kLoaderLimitCapMs, grace_ms - kLoaderGraceMarginMs);
    return v < kLoaderLimitFloorMs ? kLoaderLimitFloorMs : v;
}
static_assert(kLoaderLimitCapMs < 60000.0 / 10, "far below the frame clock's no-flip failure");
// The limit is for the whole boundary: the time of the waits an earlier pass of the same hold already spent counts too, so a loader that is idle for one look and busy
// again cannot hold the match without an end; a series of short loads that adds up to less than the limit passes.
inline double barrier_waited_ms(double carried_ms, double elapsed_ms) { return carried_ms + elapsed_ms; }
// The file wait inside the barrier gets 500 ms, or what is left of the limit if that is less (at least 1 ms), so one call cannot run past the limit.
inline double fs_bound_ms(double waited_ms, double limit_ms)
{
    const double left = limit_ms - waited_ms;
    return left < 1.0 ? 1.0 : (left < 500.0 ? left : 500.0);
}
// The wait stops at once when the session already failed or the window is closing (nothing to keep in step any more). That is not a failure of the barrier.
inline bool loader_wait_stop(bool session_failed, bool quitting) { return session_failed || quitting; }
// One pass of the in-place wait. The loader is looked at, then the file threads and SPU jobs (fs_wait), then the loader once more: the tick runs only when the loader and
// the file threads were idle in the same pass (a loader job posted while fs_wait ran is seen by the last look). Go: all idle. Wait: not yet, try again. End: not idle after
// limit_ms in this wait (the match ends; the wait never goes on past the limit and never gives up into a frame). Stop: the session failed, the window is closing or the
// cancel key ended the match (the caller handles it; no tick runs).
enum class BarrierStep { Go, Wait, End, Stop };
inline BarrierStep barrier_step(bool loader_before, bool loader_after_fs, double waited_ms, double limit_ms, bool stopped)
{
    if (stopped) return BarrierStep::Stop;
    if (loader_before && loader_after_fs) return BarrierStep::Go;
    return waited_ms >= limit_ms ? BarrierStep::End : BarrierStep::Wait;
}
inline bool loader_idle(bool alive, uint32_t kind, uint32_t lr) { return !alive || (kind != 0 && lr == kLoaderIdleLr); }   // an ended loader waits for nothing
// The exact test. The idle loop (func at 0x0052E5xx) waits through the call at 0x0052E654, then reads its job word [r24 + 0x34] (r24 = its server
// object, callee-saved): nonzero = a job is posted and it runs it next. A loader in its wait with the word set is NOT idle (the old test passed it, and the job
// then ran during the next tick on the PC's timing). word_known = false (r24 not readable): the old test.
constexpr uint32_t kLoaderJobWord = 0x34u;
inline bool loader_idle_exact(bool alive, uint32_t kind, uint32_t lr, bool word_known, uint32_t word)
{
    if (!loader_idle(alive, kind, lr)) return false;
    return !alive || !word_known || word == 0;
}
// The loader's guest thread: looked up by name over the guest thread ids 1..64 (name_of(t) returns the thread's name, or nullptr if there is none). It is looked up
// again whenever the remembered id is gone or no longer has that name (a thread that ended and came back, or an id reused by another thread). 0 = not found.
template <class NameOf> inline uint32_t find_thread(NameOf name_of, const char* want)
{
    for (uint32_t t = 1; t < 65; t++) { const char* n = name_of(t); if (n && std::strcmp(n, want) == 0) return t; }
    return 0;
}
// Every thread whose name starts with `prefix` (the sound library's file threads: "CRI FS"), at most max, in id order; returns how many.
template <class NameOf> inline int find_threads_with_prefix(NameOf name_of, const char* prefix, uint32_t* out, int max)
{
    int n = 0; const size_t len = std::strlen(prefix);
    for (uint32_t t = 1; t < 65 && n < max; t++) { const char* nm = name_of(t); if (nm && std::strncmp(nm, prefix, len) == 0) out[n++] = t; }
    return n;
}
// The guest threads (bit t - 1) alive now that were not there at the last scan: a rescan finds a thread that came back next to the old ones.
inline uint64_t new_threads(uint64_t alive_now, uint64_t seen) { return alive_now & ~seen; }
inline bool thread_needs_lookup(uint32_t tid, const char* name_now, const char* want) { return tid == 0 || !name_now || std::strcmp(name_now, want) != 0; }
// The counters of the match (the end line).
struct LoaderGate {
    uint64_t waits = 0, failed = 0, stopped = 0, passes = 0, relooks = 0;
    double longest_ms = 0.0;
    void done(BarrierStep e, double waited_ms)
    {
        waits++;
        if (waited_ms > longest_ms) longest_ms = waited_ms;
        if (e == BarrierStep::End) failed++; else if (e == BarrierStep::Stop) stopped++;
    }
};

}  // namespace jrg
