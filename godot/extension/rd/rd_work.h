/* rd_work.h -- shader and pipeline making away from the threads that draw. Included by rd_backend.cpp only.
 * A job runs on one of several low-priority threads (work_threads); what it returns runs on Godot's main thread, in
 * work_take, at the start of the next rsx_godot_drain. Until a program is ready its draws are left out, as in the D3D12
 * backend.
 * RSX_RD_ASYNC=0: made in place instead, the picture waits for them. */
#pragma once
#include <functional>
typedef std::function<void()> Fn;

struct Work {
    SRWLOCK lock = SRWLOCK_INIT;
    CONDITION_VARIABLE more = CONDITION_VARIABLE_INIT;
    /* by order, lowest first: 0 = pipelines and HUD-only programs; then programs the game asks for, by the length of
     * their text (the full-screen steps without which nothing shows are among the short ones); last the known ones of
     * rd_warm.h */
    std::multimap<size_t, std::function<Fn()>> jobs;
    std::deque<Fn> done;
    double t_first = 0; /* when this round of work began, for the log */
    bool ready = false, quit = false; /* ready: the device is there (first drain), jobs may run */
    int busy = 0, want = 0;
    std::vector<HANDLE> threads, retired; /* a worker gives up its slot under the lock before it exits */
    u32 most = 0; /* the longest queue so far */
};

static Work* s_work;

static bool work_on()
{
    static const char* e = getenv("RSX_RD_ASYNC");
    return s_work && !(e && *e == '0');
}

static double now_ms();

static DWORD WINAPI work_main(LPVOID arg)
{
    Work& W = *s_work;
    const int me = (int)(intptr_t)arg;
    for (;;) {
        AcquireSRWLockExclusive(&W.lock);
        while (!W.quit && me < W.want && (!W.ready || W.jobs.empty()))
            SleepConditionVariableSRW(&W.more, &W.lock, INFINITE, 0);
        if (W.quit || me >= W.want) {
            if (!W.quit) {
                W.retired.push_back(W.threads[me]);
                W.threads[me] = nullptr;
            }
            ReleaseSRWLockExclusive(&W.lock);
            return 0;
        }
        std::function<Fn()> j = std::move(W.jobs.begin()->second);
        W.jobs.erase(W.jobs.begin());
        W.busy++;
        ReleaseSRWLockExclusive(&W.lock);
        Fn f = j();
        j = nullptr;
        AcquireSRWLockExclusive(&W.lock);
        W.busy--;
        if (f) W.done.push_back(std::move(f));
        if (!W.busy && W.jobs.empty() && W.t_first != 0) {
            const double t = now_ms() - W.t_first;
            W.t_first = 0;
            if (t > 100) logf("shaders: a round of work took %.0f ms", t);
        }
        ReleaseSRWLockExclusive(&W.lock);
    }
}

/* While somebody plays: half of the processor threads this program may use, 12 at most. While
 * nothing else runs (all): all but two. */
static int work_threads(bool all)
{
    DWORD_PTR mine = 0, all_of_pc;
    int c = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &mine, &all_of_pc))
        for (; mine; mine &= mine - 1) c++;
    if (!c) { /* more than 64 threads: Windows may give no mask then */
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        c = (int)si.dwNumberOfProcessors;
    }
    const int n = all ? c - 2 : c / 2 > 12 ? 12 : c / 2;
    return n < 1 ? 1 : n;
}

/* with the lock held */
static void work_size(int want)
{
    Work& W = *s_work;
    if (W.quit) return;
    for (auto it = W.retired.begin(); it != W.retired.end();) {
        if (WaitForSingleObject(*it, 0) == WAIT_OBJECT_0) {
            CloseHandle(*it);
            it = W.retired.erase(it);
        } else
            ++it;
    }
    W.want = want;
    if ((int)W.threads.size() < want) W.threads.resize(want, nullptr);
    for (int i = 0; i < want; i++) {
        if (W.threads[i]) continue;
        HANDLE h =
            CreateThread(nullptr, 8 << 20, work_main, (LPVOID)(intptr_t)i, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
        if (!h) break;
        SetThreadPriority(h, THREAD_PRIORITY_BELOW_NORMAL);
        SetThreadDescription(h, L"rd shaders");
        W.threads[i] = h;
    }
}

static void work_all(bool all)
{
    if (!s_work) return;
    AcquireSRWLockExclusive(&s_work->lock);
    work_size(work_threads(all));
    ReleaseSRWLockExclusive(&s_work->lock);
    WakeAllConditionVariable(&s_work->more);
}

static void work_add(size_t order, std::function<Fn()> j)
{
    Work& W = *s_work;
    AcquireSRWLockExclusive(&W.lock);
    if (W.quit) {
        ReleaseSRWLockExclusive(&W.lock);
        return;
    }
    if (!W.want) work_size(work_threads(false)); /* they sleep when there is nothing to make */
    W.jobs.emplace(order, std::move(j));
    if (W.t_first == 0) W.t_first = now_ms();
    if (W.jobs.size() > W.most) W.most = (u32)W.jobs.size();
    ReleaseSRWLockExclusive(&W.lock);
    WakeConditionVariable(&W.more);
}

/* Godot's main thread */
static void work_take()
{
    if (!s_work) return;
    Work& W = *s_work;
    std::deque<Fn> d;
    AcquireSRWLockExclusive(&W.lock);
    d.swap(W.done);
    const bool wake = !W.ready;
    W.ready = true;
    ReleaseSRWLockExclusive(&W.lock);
    if (wake) WakeAllConditionVariable(&W.more);
    for (Fn& f : d) f();
}

/* The device stays alive until every worker has left. The close timer runs on its own thread. */
static void work_close()
{
    if (!s_work) return;
    Work& W = *s_work;
    AcquireSRWLockExclusive(&W.lock);
    W.quit = true;
    std::vector<HANDLE> join;
    join.swap(W.threads);
    join.insert(join.end(), W.retired.begin(), W.retired.end());
    W.retired.clear();
    decltype(W.jobs) cancelled;
    cancelled.swap(W.jobs);
    ReleaseSRWLockExclusive(&W.lock);
    WakeAllConditionVariable(&W.more);
    for (HANDLE h : join) {
        if (!h) continue;
        WaitForSingleObject(h, INFINITE);
        CloseHandle(h);
    }
}
