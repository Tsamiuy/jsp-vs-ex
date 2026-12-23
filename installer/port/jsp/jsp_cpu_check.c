/* The processor check at start (2026-11-28). The game is built for AVX2 + FMA processors (JSP_AVX2, CMakeLists.txt), so on
 * an older processor it would stop at the first such instruction without a word. This check runs first, as a TLS callback
 * (Windows calls it before the program's own start code, before any static constructor), and shows a plain message
 * instead. This file is compiled WITHOUT AVX / AVX2 / FMA (CMakeLists.txt), so the check itself runs on any x86-64.
 * JSP_CPU_CHECK_TEST=1 (test only): act as if AVX2 were missing, but write the message to stderr and exit with code 3
 * instead of showing the window. JSP_CPU_CHECK_LOG=1 (test only): the real check, but a missing AVX2 / FMA is written to
 * stderr with exit code 2 instead of the window (for a run under an emulator of an older processor). */
#ifdef _WIN32
#include <windows.h>
#include <stdio.h>

static void cpuid2(unsigned leaf, unsigned sub, unsigned r[4])
{
    unsigned a, b, c, d;
    __asm__ __volatile__("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(leaf), "c"(sub));
    r[0] = a; r[1] = b; r[2] = c; r[3] = d;
}

static int cpu_has_avx2_fma(void)
{
    unsigned r[4];
    cpuid2(0, 0, r);
    const unsigned max_leaf = r[0];
    if (max_leaf < 7) return 0;
    cpuid2(1, 0, r);
    const unsigned ecx1 = r[2];
    const int fma = (ecx1 >> 12) & 1, osxsave = (ecx1 >> 27) & 1, avx = (ecx1 >> 28) & 1;
    if (!fma || !osxsave || !avx) return 0;
    unsigned lo, hi;
    __asm__ __volatile__("xgetbv" : "=a"(lo), "=d"(hi) : "c"(0));
    if ((lo & 6u) != 6u) return 0;          /* Windows saves the SSE and AVX registers */
    cpuid2(7, 0, r);
    return (r[1] >> 5) & 1;                 /* AVX2 */
}

static void NTAPI jsp_cpu_check_cb(PVOID h, DWORD reason, PVOID r)
{
    (void)h; (void)r;
    if (reason != DLL_PROCESS_ATTACH) return;
    char t[4] = {0};
    const int test = GetEnvironmentVariableA("JSP_CPU_CHECK_TEST", t, sizeof t) > 0 && t[0] == '1';
    if (!test && cpu_has_avx2_fma()) return;
    static const wchar_t msg[] =
        L"This PC's processor does not support AVX2 and FMA, which this version of J-Stars Victory VS+ needs, "
        L"so the game cannot run on it.\n\n"
        L"Intel processors from 2013 on (4th generation Core and newer) and AMD processors from 2015 on have AVX2. "
        L"Some low-cost Intel processors (Pentium, Celeron, Atom) do not have it even when they are newer.";
    char q[4] = {0};
    const int log_only = GetEnvironmentVariableA("JSP_CPU_CHECK_LOG", q, sizeof q) > 0 && q[0] == '1';
    if (test || log_only) {   /* tests: the message to stderr, no window (an emulated old processor, or the forced path) */
        HANDLE e = GetStdHandle(STD_ERROR_HANDLE); DWORD w = 0;
        static const char m8t[] = "[cpu check] TEST: forced, as if AVX2 / FMA were missing: the AVX2 message, the game closes\n";
        static const char m8r[] = "[cpu check] this processor has no AVX2 / FMA: the AVX2 message, the game closes\n";
        if (e && e != INVALID_HANDLE_VALUE) { if (test) WriteFile(e, m8t, sizeof m8t - 1, &w, NULL); else WriteFile(e, m8r, sizeof m8r - 1, &w, NULL); }
        ExitProcess(test ? 3 : 2);
    }
    MessageBoxW(NULL, msg, L"J-Stars Victory VS+", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
    ExitProcess(1);
}

/* .CRT$XLB: before the C runtime's own TLS callbacks (.CRT$XLC / XLD) and the thread registry's (.CRT$XLF). */
extern const IMAGE_TLS_DIRECTORY _tls_used;
__attribute__((section(".CRT$XLB"), used)) const PIMAGE_TLS_CALLBACK jsp_cpu_check_callback = jsp_cpu_check_cb;
static const void* volatile s_keep_tls_dir_cpu __attribute__((used)) = &_tls_used;
#endif
