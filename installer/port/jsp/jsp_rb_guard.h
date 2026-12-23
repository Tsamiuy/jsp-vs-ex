// jsp_rb_guard.h -- the pure rules behind three guards of jsp_net_game.cpp, host-tested (installer/tools/rb_guard_test.sh). No OS, runtime or game headers.
//
//   1. NULL-call loop (JSP_NET_NULLCALL_GUARD): a guest thread that makes kNullCallsPerTick NULL indirect calls between two tick boundaries is looping on garbage
//      (a job worker calling through a rewound job queue: the toolkit's guard returns from every such call, and the commit gate then waits its whole budget on a
//      worker that never parks). NcThread is one thread's counter (thread-local in the port); nc_count says when the count reaches the limit, once per epoch.
//      nc_kind also names "bad" targets (a small integer such as 0x0000000F, a misaligned address), skipped and counted the same way.
//      hook_plan: how the guard (re)installs itself in the shared indirect-call hook slot.
//   2. Desync first: when one batch of session events holds a Desync and a Disconnected (the PC that found the split leaves right after it), the Desync is handled
//      first, so the log names it.
//   3. Helper-thread register write-back: why one was skipped (the log line of every skip).
#pragma once
#include <algorithm>
#include <cstdint>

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
enum class RegSkip { None, NoSave, Ended, Moved };
// have_save: the ring holds the target tick's register save; the rest describe one thread saved there: its HLE marker kind and caller lr at the save, and now.
inline RegSkip regs_skip_kind(bool have_save, bool alive_now, uint32_t kind_was, uint32_t lr_was, uint32_t kind_now, uint32_t lr_now)
{
    if (!have_save) return RegSkip::NoSave;
    if (!alive_now) return RegSkip::Ended;
    if (kind_now != kind_was || lr_now != lr_was) return RegSkip::Moved;
    return RegSkip::None;
}
inline const char* regs_skip_name(RegSkip s)
{
    switch (s) {
    case RegSkip::NoSave: return "no save of that tick";
    case RegSkip::Ended: return "thread ended";
    case RegSkip::Moved: return "not parked in the same wait";
    default: return "written back";
    }
}

}  // namespace jrg
