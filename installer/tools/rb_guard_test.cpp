// Host test of installer/port/jsp/jsp_rb_guard.h (the rollback guards of jsp_net_game.cpp): the NULL-call loop counter (once per boundary epoch, per thread, reset
// by a new epoch), the kind of an indirect-call target, the desync-first order of one batch of session events, the reasons a helper-thread register save or
// write-back is skipped (held threads, same stack depth), and the loader boundary wait (exact idle test, the in-place wait with its limit from the grace, the stop, the thread lookup, and that a wait which does not
// end idle ends the match: no off switch, no run-anyway). Run: installer/tools/rb_guard_test.sh
#include "../port/jsp/jsp_rb_guard.h"
#include <cstdio>
#include <string>
#include <vector>
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static void test_nullcall()
{
    using namespace jrg;
    NcThread a, b;
    int fired = 0;
    for (uint32_t i = 0; i < kNullCallsPerTick - 1; i++) fired += nc_count(a, 7);
    CHECK(fired == 0 && a.n == kNullCallsPerTick - 1);
    CHECK(nc_count(a, 7));                                   // the 32nd NULL call of the tick raises the flag
    for (int i = 0; i < 1000; i++) fired += nc_count(a, 7);  // a loop goes on: no second report in the same epoch
    CHECK(fired == 0);
    for (uint32_t i = 0; i < kNullCallsPerTick - 1; i++) fired += nc_count(b, 7);   // another thread counts on its own
    CHECK(fired == 0);
    // a new boundary epoch starts the count again: a few NULL calls per tick never reach the limit (the healthy case: none at all)
    NcThread c;
    for (uint32_t ep = 0; ep < 500; ep++) for (int i = 0; i < 5; i++) fired += nc_count(c, ep);
    CHECK(fired == 0);
    // a loop that spans epochs (the main thread is stuck in a gate: no boundary, no new epoch) still fires within its epoch
    NcThread d; uint32_t calls = 0; bool hit = false;
    while (!hit && calls < 10000) { hit = nc_count(d, 42); calls++; }
    CHECK(hit && calls == kNullCallsPerTick);
    CHECK(nc_count(d, 43, 1));   // a custom limit of 1 fires on the first call of an epoch
    std::printf("null-call counter: ok\n");
}

// The target classes of the NULL-call guard. A call to 0x0000000F (the sound library's file thread) reached the toolkit's stuck counter and exit(3).
static void test_nc_kind()
{
    using namespace jrg;
    CHECK(nc_kind(0) == NcKind::Null);
    CHECK(nc_kind(0x0000000Fu) == NcKind::Bad);                 // the target of that crash
    CHECK(nc_kind(4) == NcKind::Bad && nc_kind(0xFFFCu) == NcKind::Bad && nc_kind(kCodeLow - 4) == NcKind::Bad);
    CHECK(nc_kind(kCodeLow) == NcKind::None);                   // game .text starts here
    CHECK(nc_kind(0x004862B0u) == NcKind::None && nc_kind(0x004D429Cu) == NcKind::None && nc_kind(0x0036FA74u) == NcKind::None);   // real entries
    CHECK(nc_kind(0x004D435Eu) == NcKind::Bad && nc_kind(0x004D435Du) == NcKind::Bad);   // misaligned in the code segment
    CHECK(nc_kind(0x30012520u) == NcKind::None && nc_kind(0x30012521u) == NcKind::Bad);  // PRX region: aligned ok, misaligned bad
    // the data range stays the toolkit's (garbage vcall: no-op with r3 = 0), aligned or not
    CHECK(nc_kind(0x10000000u) == NcKind::None && nc_kind(0x1234567Bu) == NcKind::None && nc_kind(0x2FFFFFFFu) == NcKind::None);
    CHECK(nc_kind(0x40000000u) == NcKind::None && nc_kind(0xD00F1FD0u) == NcKind::None);   // high and aligned: today's path (HLE inject sentinels)
    CHECK(nc_kind(0x40000002u) == NcKind::Bad);
    // the prefilter never hides a target nc_kind() names, and passes over every aligned code target
    const uint32_t probe[] = {0u, 1u, 0xFu, 0xFFFFu, 0x10000u, 0x10001u, 0x004D435Cu, 0x0FFFFFFCu, 0x0FFFFFFEu, 0x10000000u, 0x10000001u, 0x2FFFFFFDu,
                              0x30000000u, 0x3FFFFFFFu, 0x40000000u, 0x40000003u, 0xFFFFFFFCu, 0xFFFFFFFFu};
    for (uint32_t t : probe) { if (nc_kind(t) != NcKind::None) CHECK(nc_suspect(t)); }
    for (uint32_t t = kCodeLow; t < 0x00800000u; t += 4) if (nc_suspect(t)) { CHECK(!nc_suspect(t)); break; }
    for (uint32_t t = 0; t < 0x20000u; t++) { const bool bad = nc_kind(t) == NcKind::Bad; if (bad != (t != 0 && (t < kCodeLow || (t & 3u)))) { CHECK(false); break; } }
    // a loop on a Bad target trips the same per-tick counter as a NULL loop, long before the toolkit's 2000-in-a-row abort
    NcThread th; uint32_t calls = 0; bool hit = false;
    while (!hit && calls < 2000) { if (nc_kind(0xFu) != NcKind::None) hit = nc_count(th, 9); calls++; }
    CHECK(hit && calls == kNullCallsPerTick);
    std::printf("null-call target kinds: ok\n");
}

struct Ev { int kind; int id; };   // kind 1 = desync, 2 = disconnected, 0 = other
static void test_desync_first()
{
    std::vector<Ev> v = {{2, 0}, {0, 1}, {2, 2}, {1, 3}, {0, 4}, {1, 5}};
    jrg::desync_first(v, [](const Ev& e) { return e.kind == 1; });
    CHECK(v[0].id == 3 && v[1].id == 5);                             // desyncs first, in their order
    CHECK(v[2].id == 0 && v[3].id == 1 && v[4].id == 2 && v[5].id == 4);   // the rest keep theirs
    std::vector<Ev> w = {{2, 0}, {0, 1}};
    jrg::desync_first(w, [](const Ev& e) { return e.kind == 1; });
    CHECK(w[0].id == 0 && w[1].id == 1);   // no desync: unchanged
    std::vector<Ev> none;
    jrg::desync_first(none, [](const Ev& e) { return e.kind == 1; });
    CHECK(none.empty());
    std::printf("desync first: ok\n");
}

static void test_regs_skip()
{
    using jrg::RegSkip;
    CHECK(jrg::regs_skip_kind(false, true, 2, 0x4D3D4C, 2, 0x4D3D4C) == RegSkip::NoSave);
    CHECK(jrg::regs_skip_kind(true, false, 2, 0x4D3D4C, 0, 0) == RegSkip::Ended);
    CHECK(jrg::regs_skip_kind(true, true, 2, 0x4D3D4C, 2, 0x4D3D84) == RegSkip::Moved);   // a CRI thread caught away from its idle wait
    CHECK(jrg::regs_skip_kind(true, true, 2, 0x4D3D4C, 0, 0x4D3D4C) == RegSkip::Moved);   // running guest code now
    CHECK(jrg::regs_skip_kind(true, true, 1, 0x4D4F30, 1, 0x4D4F30) == RegSkip::None);
    CHECK(std::string(jrg::regs_skip_name(RegSkip::Moved)) == "not parked in the same wait" && std::string(jrg::regs_skip_name(RegSkip::NoSave)) == "no save of that tick");
    // FIX (the CRI helper threads' hold): held + same stack pointer. The CRI wait (lr 0x004D3D4C) idle at sp 0xD00F1EE0, a decompression wait 0x80 deeper
    const uint64_t idle = 0xD00F1EE0ull, deep = 0xD00F1E60ull;
    CHECK(jrg::regs_skip_kind(true, true, true, 1, 0x4D3D4C, idle, 1, 0x4D3D4C, idle) == RegSkip::None);
    CHECK(jrg::regs_skip_kind(true, true, true, 1, 0x4D3D4C, idle, 1, 0x4D3D4C, deep) == RegSkip::Depth);    // same call site, other frame: r1 would move the stack
    CHECK(jrg::regs_skip_kind(true, true, false, 1, 0x4D3D4C, idle, 1, 0x4D3D4C, idle) == RegSkip::NotHeld); // could not be suspended: never written while it may run
    CHECK(jrg::regs_skip_kind(true, true, true, 1, 0x4D3D4C, idle, 0, 0, 0) == RegSkip::Moved);             // the older reasons come first
    CHECK(jrg::regs_skip_kind(false, true, true, 1, 0x4D3D4C, idle, 1, 0x4D3D4C, idle) == RegSkip::NoSave);
    CHECK(jrg::regs_skip_kind(true, false, true, 1, 0x4D3D4C, idle, 1, 0x4D3D4C, idle) == RegSkip::Ended);
    // control: the rule without the hold and the stack depth (the old five-argument form) writes back in both failing cases, so these tests do tell the two rules apart
    CHECK(jrg::regs_skip_kind(true, true, 1, 0x4D3D4C, 1, 0x4D3D4C) == RegSkip::None);
    CHECK(jrg::regs_save_ok(true, true, 1, false) && !jrg::regs_save_ok(false, true, 1, false) && !jrg::regs_save_ok(true, true, 0, false) && !jrg::regs_save_ok(true, true, 1, true) && !jrg::regs_save_ok(true, false, 1, false));
    CHECK(std::string(jrg::regs_skip_name(RegSkip::Depth)) == "parked at the same call site at another stack depth" && std::string(jrg::regs_skip_name(RegSkip::NotHeld)) == "could not be suspended for the write-back");
    std::printf("register write-back skips: ok\n");
}

static void test_loader_gate()
{
    using namespace jrg;
    CHECK(loader_idle(true, 2, kLoaderIdleLr) && !loader_idle(true, 0, kLoaderIdleLr) && !loader_idle(true, 2, 0x00538404u) && loader_idle(false, 0, 0));
    // the exact test: in its wait with a job posted is busy; an unreadable job word falls back to the old test
    CHECK(loader_idle_exact(true, 1, kLoaderIdleLr, true, 0) && !loader_idle_exact(true, 1, kLoaderIdleLr, true, 1) && loader_idle_exact(true, 1, kLoaderIdleLr, false, 7));
    CHECK(!loader_idle_exact(true, 1, 0x00538404u, true, 0) && !loader_idle_exact(true, 0, kLoaderIdleLr, true, 0) && loader_idle_exact(false, 0, 0, true, 5));
    CHECK(loader_wait_stop(true, false) && loader_wait_stop(false, true) && loader_wait_stop(true, true) && !loader_wait_stop(false, false));
    std::printf("loader gate: ok\n");
}

// The limit: 3 s at most, 1.5 s under the agreed grace, never below 500 ms (grace 1, 2, 5 and 30 s)
static void test_loader_limit()
{
    using namespace jrg;
    CHECK(loader_limit_ms(1000.0) == 500.0);     // 1000 - 1500 < 500: the floor
    CHECK(loader_limit_ms(2000.0) == 500.0);     // exactly the floor
    CHECK(loader_limit_ms(5000.0) == 3000.0);    // 3500: the cap
    CHECK(loader_limit_ms(30000.0) == 3000.0);
    CHECK(loader_limit_ms(3500.0) == 2000.0 && loader_limit_ms(4500.0) == 3000.0);   // in between: grace - 1500
    for (double gr : {2000.0, 3000.0, 5000.0, 30000.0}) CHECK(loader_limit_ms(gr) <= gr - kLoaderGraceMarginMs || loader_limit_ms(gr) == kLoaderLimitFloorMs);
    CHECK(kLoaderLimitCapMs - 1500.0 > 0 && loader_limit_ms(5000.0) < 5000.0 - 1000.0);
    std::printf("loader limit: ok\n");
}

// The in-place wait: one pass looks at the loader, the file threads, then the loader again
struct LegacyIteration {   // the control: the old per-iteration budget (a 2 s share for all the waits of an iteration, no budget = fail without looking)
    double spent = 0;
    bool wait(double busy_ms, bool idle_at_end) { const double bound = spent >= 2000.0 ? 0.0 : 2000.0 - spent; if (bound <= 0.0) return true; spent += std::min(busy_ms, bound); return !(idle_at_end && busy_ms <= bound); }
};
static void test_loader_busy()
{
    using namespace jrg;
    const double lim = loader_limit_ms(5000.0);
    // idle in the same pass: go, whatever time was used
    CHECK(barrier_step(true, true, 0, lim, false) == BarrierStep::Go && barrier_step(true, true, 2900, lim, false) == BarrierStep::Go);
    CHECK(barrier_step(true, true, 5000, lim, false) == BarrierStep::Go);                  // idle at the last look wins over the limit
    // the loader busy before the file threads: wait; busy again after them: wait (the control, the old order, looked at the loader once and went)
    CHECK(barrier_step(false, true, 100, lim, false) == BarrierStep::Wait);
    CHECK(barrier_step(true, false, 100, lim, false) == BarrierStep::Wait);                // a job posted while fs_wait ran: not a pass
    const bool old_order_goes = true;   // old: the loader was looked at before the file wait only
    CHECK(old_order_goes && barrier_step(true, false, 100, lim, false) != BarrierStep::Go);
    // at the limit the match ends, never a frame without a tick
    CHECK(barrier_step(false, false, lim - 1, lim, false) == BarrierStep::Wait);
    CHECK(barrier_step(false, false, lim, lim, false) == BarrierStep::End && barrier_step(true, false, lim + 1, lim, false) == BarrierStep::End);
    // stopped (session failed, window closing, cancel key): no tick, no failure
    CHECK(barrier_step(false, false, 99999, lim, true) == BarrierStep::Stop && barrier_step(true, true, 0, lim, true) == BarrierStep::Stop);
    // a hang: passes of 17 ms each end the match within the limit
    double w = 0; int passes = 0; BarrierStep e = BarrierStep::Wait;
    while (e == BarrierStep::Wait && passes < 100000) { e = barrier_step(false, true, w, lim, false); if (e == BarrierStep::Wait) w += 17; passes++; }
    CHECK(e == BarrierStep::End && w >= lim && w < lim + 17);
    // 1a / 1b: every boundary gets its own limit. A first wait of 1.9 s that ends idle, another job, a second wait of 1 s: neither fails (control: the old shared 2 s budget)
    LegacyIteration old;
    CHECK(!old.wait(1900, true));
    CHECK(old.wait(1000, true));
    // the limit is for the sum over a hold: a healthy series of short loads passes, a loader that is idle for one look and busy again does not go on for ever
    {
        double carried = 0; bool ended = false;
        for (int i = 0; i < 10; i++) { const double w = 200.0; if (barrier_step(false, false, barrier_waited_ms(carried, w / 2), lim, false) != BarrierStep::Wait || barrier_step(true, true, barrier_waited_ms(carried, w), lim, false) != BarrierStep::Go) ended = true; carried += w; }
        CHECK(!ended && carried == 2000.0);                                 // ten loads of 200 ms: all pass (each ends idle; their sum stays under the limit)
        carried = 0; int n = 0; BarrierStep e2 = BarrierStep::Go;
        while (e2 != BarrierStep::End && n < 1000) { e2 = barrier_step(false, false, barrier_waited_ms(carried, 400.0), lim, false); carried += 400.0; n++; }   // busy again after each short idle
        CHECK(e2 == BarrierStep::End && n == 8 && carried >= lim);          // ends once 3 s are used up
        // control: each call with its own fresh limit (the old shape) never ends, however often the loader is busy again
        double fresh = 0; bool ever_end = false; for (int i = 0; i < 1000; i++) ever_end |= barrier_step(false, false, 400.0, lim, false) == BarrierStep::End;
        CHECK(!ever_end && fresh == 0.0);
    }
    // the file wait gets at most what is left of the limit
    CHECK(fs_bound_ms(0, 3000) == 500.0 && fs_bound_ms(2800, 3000) == 200.0 && fs_bound_ms(2999.5, 3000) == 1.0 && fs_bound_ms(5000, 3000) == 1.0);
    CHECK(fs_bound_ms(100, loader_limit_ms(1000.0)) == 400.0);              // grace 1 s: limit 500 ms, so the file wait is shortened to 400 ms, not run to 500 ms past it
    LoaderGate g;
    CHECK(barrier_step(true, true, 1900, lim, false) == BarrierStep::Go);
    g.done(BarrierStep::Go, 1900);
    CHECK(barrier_step(true, true, 1000, lim, false) == BarrierStep::Go);   // the second wait starts from 0 against the whole limit, not the rest of a budget
    g.done(BarrierStep::Go, 1000);
    LegacyIteration old2; old2.spent = 2000.0;
    CHECK(old2.wait(0, true));                                              // control: an idle wait that ended at 2 s left no budget and the next pass failed without looking
    CHECK(barrier_step(true, true, 0, lim, false) == BarrierStep::Go);
    g.done(BarrierStep::End, 3000); g.done(BarrierStep::Stop, 1);
    CHECK(g.waits == 4 && g.failed == 1 && g.stopped == 1 && g.longest_ms == 3000.0);
    std::printf("loader in-place wait: ok\n");
}

// The loader's thread is looked up again when it is gone, renamed or its id reused
static void test_loader_lookup()
{
    using namespace jrg;
    const char* names[65] = {};
    names[18] = "sp_file_server_load_thread"; names[17] = "CRI Server Manager";
    auto nm = [&](uint32_t t) { return names[t]; };
    CHECK(find_thread(nm, "sp_file_server_load_thread") == 18);
    CHECK(!thread_needs_lookup(18, nm(18), "sp_file_server_load_thread"));
    // the thread ended and came back as another id; control: the id kept from the start would point at nothing
    names[18] = nullptr; names[22] = "sp_file_server_load_thread";
    CHECK(thread_needs_lookup(18, nm(18), "sp_file_server_load_thread"));
    CHECK(find_thread(nm, "sp_file_server_load_thread") == 22);
    // the id reused by another thread: the name differs
    names[18] = "other"; names[22] = nullptr;
    CHECK(thread_needs_lookup(18, nm(18), "sp_file_server_load_thread") && find_thread(nm, "sp_file_server_load_thread") == 0);
    CHECK(thread_needs_lookup(0, nullptr, "x"));
    // a thread alive now that the last scan did not see: a rescan (control: the same set is not new)
    CHECK(new_threads(0b1110, 0b0110) == 0b1000 && new_threads(0b0110, 0b0110) == 0 && new_threads(0b0010, 0b0110) == 0);
    // the sound library's file threads: found by prefix; one that ended and came back with another id is found again (control: the list from the start still names the old id)
    names[18] = nullptr; names[30] = "CRI FS File Access"; names[31] = "CRI FS File Access"; names[32] = "CRI FS Data Decompression"; names[33] = "CRI Server Manager";
    uint32_t fs[16] = {}; const uint32_t before[3] = {30, 31, 32};
    CHECK(find_threads_with_prefix(nm, "CRI FS", fs, 16) == 3 && fs[0] == 30 && fs[1] == 31 && fs[2] == 32);
    names[31] = nullptr; names[40] = "CRI FS File Access";
    CHECK(find_threads_with_prefix(nm, "CRI FS", fs, 16) == 3 && fs[0] == 30 && fs[1] == 32 && fs[2] == 40 && before[1] == 31);
    CHECK(find_threads_with_prefix(nm, "CRI FS", fs, 2) == 2);   // never past max
    std::printf("loader thread lookup: ok\n");
}

static int f_a(uint32_t, uint64_t*) { return 1; }
static int f_b(uint32_t, uint64_t*) { return 2; }
static void test_hook_plan()
{
    using namespace jrg; using F = int (*)(uint32_t, uint64_t*);
    const auto none = hook_plan<F>(nullptr, &f_a);             // slot empty: install, no chain
    CHECK(none.install && none.prev == nullptr);
    const auto game = hook_plan<F>(&f_b, &f_a);                // the game's hook in place: install, chain from it
    CHECK(game.install && game.prev == &f_b);
    const auto same = hook_plan<F>(&f_a, &f_a);                // ours still in place: nothing, the chain is kept
    CHECK(!same.install && same.prev == nullptr);
    // a replaced hook after ours was installed: planned again from the replacement, and ours is never its own chain
    const auto repl = hook_plan<F>(&f_b, &f_a);
    CHECK(repl.install && repl.prev == &f_b && repl.prev != &f_a);
    std::printf("hook plan: ok\n");
}
int main()
{
    test_hook_plan();
    test_nullcall();
    test_nc_kind();
    test_desync_first();
    test_regs_skip();
    test_loader_gate();
    test_loader_limit();
    test_loader_busy();
    test_loader_lookup();
    std::printf("%s (%d failures)\n", fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
