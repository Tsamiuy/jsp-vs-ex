#pragma once
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>
#include <stdio.h>
#include <stdlib.h>

/* The tool is linked with the ordinary main entry. Read the original Windows argument. */
static FILE* input_file(void)
{
    typedef LPWSTR*(WINAPI * split_fn)(LPCWSTR, int*);
    HMODULE shell = LoadLibraryExW(L"shell32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    split_fn split = shell ? (split_fn)GetProcAddress(shell, "CommandLineToArgvW") : NULL;
    int count = 0;
    LPWSTR* args = split ? split(GetCommandLineW(), &count) : NULL;
    FILE* f = NULL;
    if (args && count >= 2) {
        DWORD size = GetFullPathNameW(args[1], 0, NULL, NULL);
        wchar_t* path = size ? malloc(((size_t)size + 8) * sizeof(wchar_t)) : NULL;
        DWORD n = path ? GetFullPathNameW(args[1], size, path + 8, NULL) : 0;
        if (n && n < size) {
            wchar_t* p = path + 8;
            for (DWORD i = 0; i < n; i++)
                if (p[i] == L'/') p[i] = L'\\';
            if (n >= 240 && wcsncmp(p, L"\\\\?\\", 4) && wcsncmp(p, L"\\\\.\\", 4)) {
                if (!wcsncmp(p, L"\\\\", 2)) {
                    p -= 6;
                    wmemcpy(p, L"\\\\?\\UNC\\", 8);
                } else {
                    p -= 4;
                    wmemcpy(p, L"\\\\?\\", 4);
                }
            }
            f = _wfopen(p, L"rb");
        }
        free(path);
    }
    if (args) LocalFree(args);
    if (shell) FreeLibrary(shell);
    if (!f) fprintf(stderr, "Cannot open shader input. Check the file and its path.\n");
    return f;
}
