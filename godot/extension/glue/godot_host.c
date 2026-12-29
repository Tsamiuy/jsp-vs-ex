/* godot_host.c -- what is different when the port lives in a DLL inside Godot instead of being its own exe.
 *
 * 1. exit(): the port and the toolkit are compiled with -Dexit=jsp_host_exit. The guest's sys_process_exit and the host
 *    quit thread end there: the end is published, the log is flushed and the calling thread parks. Godot then quits by
 *    itself; the real exit() would end Godot in the middle of a frame.
 * 2. GetModuleHandle(NULL) / GetModuleFileNameA(NULL): the port means "my own image" (addresses in reports, files next
 *    to the exe). In the DLL that must be the DLL, not Godot.exe. The import pointers are defined here, so the linker
 *    does not take kernel32's for them. */
#include <windows.h>
#include <stdio.h>
#define FRAME_TIMES_IMPL
#include "frame_times.h"

volatile LONG g_jsp_host_ended = 0;
volatile LONG g_jsp_host_exit_code = 0;

/* The mip count of the texture that is being bound, for the port's texture hooks (rd/rd_post.h sets it). Weak: some
 * versions of the port source have this variable themselves. */
__attribute__((weak)) unsigned int g_tex_patch_mips = 1;

__attribute__((noreturn)) void jsp_host_exit(int code)
{
    if (!InterlockedExchange(&g_jsp_host_ended, 1)) {
        InterlockedExchange(&g_jsp_host_exit_code, code);
        printf("[godot] the game ended with exit code %d; its thread is parked, Godot goes on\n", code);
    }
    fflush(stdout);
    fflush(stderr);
    for (;;) Sleep(INFINITE);
}

static HMODULE self_module(void)
{
    static HMODULE m;
    if (!m)
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)&g_jsp_host_ended, &m);
    return m;
}

HMODULE jsp_host_module(void) { return self_module(); }

static HMODULE WINAPI host_GetModuleHandleW(LPCWSTR n)
{
    HMODULE m = NULL;
    if (!n) return self_module();
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, n, &m) ? m : NULL;
}

static HMODULE WINAPI host_GetModuleHandleA(LPCSTR n)
{
    HMODULE m = NULL;
    if (!n) return self_module();
    return GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, n, &m) ? m : NULL;
}

static DWORD WINAPI host_GetModuleFileNameA(HMODULE h, LPSTR buf, DWORD size)
{
    typedef DWORD(WINAPI * fn_t)(HMODULE, LPSTR, DWORD);
    static fn_t real;
    if (!real) real = (fn_t)(void*)GetProcAddress(host_GetModuleHandleW(L"kernel32.dll"), "GetModuleFileNameA");
    return real(h ? h : self_module(), buf, size);
}

void* __imp_GetModuleHandleW = (void*)host_GetModuleHandleW;
void* __imp_GetModuleHandleA = (void*)host_GetModuleHandleA;
void* __imp_GetModuleFileNameA = (void*)host_GetModuleFileNameA;
