/* rd_work.h -- shader and pipeline making away from the threads that draw (2026-12-22). Included by rd_backend.cpp only.
 * A job runs on one of a few low-priority threads; what it returns runs on Godot's main thread at the start of the next drain().
 * Until a program is ready its draws are left out, as in the normal build (FP_ASYNC, VS_ASYNC). RSX_RD_ASYNC=0: as before, in place. */
#pragma once
#include <functional>
typedef std::function<void()> Fn;
struct Work {
    SRWLOCK lock = SRWLOCK_INIT; CONDITION_VARIABLE more = CONDITION_VARIABLE_INIT;
    std::multimap<size_t, std::function<Fn()>> jobs;      /* short programs first: the full-screen steps without which nothing shows are among them */
    std::deque<Fn> done; double t_first = 0; bool started = false, ready = false, quit = false; int busy = 0; u32 most = 0;
};
static Work* s_work;
static bool work_on() { static const char* e = getenv("RSX_RD_ASYNC"); return s_work && !(e && *e == '0'); }
static double now_ms();
static DWORD WINAPI work_main(LPVOID)
{
    Work& W = *s_work;
    for (;;) {
        AcquireSRWLockExclusive(&W.lock);
        while (!W.quit && (!W.ready || W.jobs.empty())) SleepConditionVariableSRW(&W.more, &W.lock, INFINITE, 0);
        if (W.quit) { ReleaseSRWLockExclusive(&W.lock); return 0; }
        std::function<Fn()> j = std::move(W.jobs.begin()->second); W.jobs.erase(W.jobs.begin()); W.busy++; ReleaseSRWLockExclusive(&W.lock);
        Fn f = j(); j = nullptr;
        AcquireSRWLockExclusive(&W.lock); W.busy--; if (f) W.done.push_back(std::move(f));
        if (!W.busy && W.jobs.empty() && W.t_first != 0) { const double t = now_ms() - W.t_first; W.t_first = 0; if (t > 100) logf("shaders: a round of work took %.0f ms", t); } ReleaseSRWLockExclusive(&W.lock);
    }
}
static double now_ms();
static void work_add(size_t order, std::function<Fn()> j)
{
    Work& W = *s_work; AcquireSRWLockExclusive(&W.lock);
    if (!W.started) {
        W.started = true; SYSTEM_INFO si; GetSystemInfo(&si); int n = (int)si.dwNumberOfProcessors / 2; n = n < 1 ? 1 : n > 12 ? 12 : n;     /* they sleep when there is nothing to make */
        for (int i = 0; i < n; i++) { HANDLE h = CreateThread(nullptr, 8 << 20, work_main, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr); if (h) { SetThreadPriority(h, THREAD_PRIORITY_BELOW_NORMAL); SetThreadDescription(h, L"rd shaders"); CloseHandle(h); } }
    }
    W.jobs.emplace(order, std::move(j)); if (W.t_first == 0) W.t_first = now_ms(); if (W.jobs.size() > W.most) W.most = (u32)W.jobs.size();
    ReleaseSRWLockExclusive(&W.lock); WakeConditionVariable(&W.more);
}
/* Godot's main thread */
static void work_take()
{
    if (!s_work) return; Work& W = *s_work; std::deque<Fn> d;
    AcquireSRWLockExclusive(&W.lock); d.swap(W.done); const bool wake = !W.ready; W.ready = true; ReleaseSRWLockExclusive(&W.lock);
    if (wake) WakeAllConditionVariable(&W.more);
    for (Fn& f : d) f();
}
static void work_close()     /* waits for the jobs that are running: they use the device */
{
    if (!s_work) return; Work& W = *s_work; AcquireSRWLockExclusive(&W.lock); W.quit = true; W.jobs.clear(); ReleaseSRWLockExclusive(&W.lock); WakeAllConditionVariable(&W.more);
    for (int i = 0; i < 2000; i++) { AcquireSRWLockShared(&W.lock); const int b = W.busy; ReleaseSRWLockShared(&W.lock); if (!b) return; Sleep(1); }
}
