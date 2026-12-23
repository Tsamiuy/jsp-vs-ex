#!/usr/bin/env python3
"""Checks installer/launcher/prepare_args.h, the fix for `jsp-launcher.exe --prepare --disc="E:\\"` (a quoted drive root).

Compiles the header with the host C compiler (CC, else cc / gcc / clang) into a small filter and runs it on command lines as a caller
writes them, then parses the result with the Windows argv rules (the model in quote_arg_test.py; on Windows also the real
CommandLineToArgvW). Every value must reach firstrun.py as meant: a drive root, a path ending in a backslash, a share root, plain paths,
and input that a caller already escaped correctly (left as it is). Negative controls: the unfixed command line must lose the arguments
for the trailing-backslash values, and the filter must refuse an output buffer that is too small. launcher.c must call the fix in
run_prepare and pass its result on.

    python prepare_args_test.py [SCRATCH_DIR]
"""
import importlib.util
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parents[1]
HEADER = ROOT / "installer" / "launcher" / "prepare_args.h"
LAUNCHER_C = ROOT / "installer" / "launcher" / "launcher.c"

spec = importlib.util.spec_from_file_location("quote_arg_test", HERE / "quote_arg_test.py")
qa = importlib.util.module_from_spec(spec)
spec.loader.exec_module(qa)

FILTER_C = r"""
#include <stdio.h>
#include <string.h>
#include "prepare_args.h"
/* one command line per input line; prints the fixed line, or "TOO SMALL" when the buffer of argv[1] bytes is too small */
int main(int argc, char **argv)
{
    char in[8192], out[8192];
    size_t n = argc > 1 ? (size_t)atoi(argv[1]) : sizeof out;
    while (fgets(in, sizeof in, stdin)) {
        in[strcspn(in, "\r\n")] = 0;
        if (prepare_args_fix(in, out, n)) printf("%s\n", out); else printf("TOO SMALL\n");
    }
    return 0;
}
"""

failures = []


def check(ok, what, detail=""):
    print(("ok   " if ok else "FAIL ") + what + (f"  {detail}" if detail and not ok else ""))
    if not ok:
        failures.append(what)


def compiler():
    for c in (os.environ.get("CC"), "cc", "gcc", "clang", "x86_64-w64-mingw32-gcc", "x86_64-w64-mingw32-clang"):
        if c and shutil.which(c):
            return shutil.which(c)
    return None


def win_parse(cmdline):
    """The real CommandLineToArgvW on Windows (the program name first, as the launcher writes it), else None."""
    if os.name != "nt":
        return None
    import ctypes
    from ctypes import wintypes
    f = ctypes.windll.shell32.CommandLineToArgvW
    f.argtypes = [wintypes.LPCWSTR, ctypes.POINTER(ctypes.c_int)]
    f.restype = ctypes.POINTER(wintypes.LPWSTR)
    n = ctypes.c_int()
    p = f('"python.exe" ' + cmdline, ctypes.byref(n))
    out = [p[i] for i in range(1, n.value)]
    ctypes.windll.kernel32.LocalFree(p)
    return out


def main(scratch=None):
    tmp = pathlib.Path(scratch) if scratch else pathlib.Path(tempfile.mkdtemp(prefix="prepare-args-"))
    tmp.mkdir(parents=True, exist_ok=True)
    cc = compiler()
    if not cc:
        print("FAIL no C compiler (set CC)")
        return 1
    src = tmp / "filter.c"
    src.write_text("#include <stdlib.h>\n" + FILTER_C)
    exe = tmp / ("filter.exe" if os.name == "nt" else "filter")
    r = subprocess.run([cc, "-std=c99", "-O1", "-Wall", "-Wextra", "-Werror", f"-I{HEADER.parent}", str(src), "-o", str(exe)],
                       capture_output=True, text=True)
    check(r.returncode == 0, "prepare_args.h compiles as C99 with -Wall -Wextra -Werror", r.stderr[-400:])
    if r.returncode:
        return 1

    def fix(lines, n=None):
        p = subprocess.run([str(exe)] + ([str(n)] if n else []), input="\n".join(lines) + "\n", capture_output=True, text=True)
        return p.stdout.splitlines()

    eboot = r"C:\Games\J-Stars\EBOOT.elf"
    values = [r"E:" + "\\", r"F:\RPCS3\dev_hdd0\game\BLUS31519" + "\\", r"\\nas\games" + "\\", r"D:\Disc Folder\BLUS31519",
              r"D:\Discs\BLES02136", "E:"]
    naive = [f'--disc="{v}" --eboot="{eboot}"' for v in values]
    want = [[f"--disc={v}", f"--eboot={eboot}"] for v in values]
    fixed = fix(naive)
    for v, line, w in zip(values, fixed, want):
        got = qa.argv_parse(line)
        check(got == w, f"naive quoting of {v!r}: both arguments reach firstrun.py as meant", f"{line!r} -> {got!r}")
        real = win_parse(line)
        if real is not None:
            check(real == w, f"CommandLineToArgvW agrees for {v!r}", f"{real!r}")
    # negative control: without the fix a trailing backslash swallows the next argument (the bug Kori found)
    for v, line in zip(values, naive):
        if v.endswith("\\") and (len(v) - len(v.rstrip("\\"))) % 2:
            check(qa.argv_parse(line) != [f"--disc={v}", f"--eboot={eboot}"], f"negative control: unfixed {v!r} loses an argument")
    # RecompLauncher's own form, the whole argument quoted: "--disc=E:\" "--eboot=..."
    rl = f'"--disc=E:\\" "--eboot={eboot}"'
    check(qa.argv_parse(fix([rl])[0]) == ["--disc=E:\\", f"--eboot={eboot}"], "whole-argument quoting of a drive root reaches firstrun.py")
    # correct input is unchanged: an even run before the quote, unquoted values, the opt-in flag
    good = ['"--disc=E:\\\\"', r"--disc=E:\ --eboot=C:\a.elf",
            r'"--disc=E:\\" --allow-unknown-eboot', "", "--allow-unknown-eboot"]
    check(fix(good) == good, "correctly escaped and unquoted input is left as it is", repr(fix(good)))
    check(fix(fix(naive)) == fixed, "the fix is idempotent (a second pass changes nothing)")
    # buffer bound: "E:\" needs 7 bytes after the fix (" E : \ \ " and the 0)
    check(fix(['"E:\\"'], 6) == ["TOO SMALL"] and fix(['"E:\\"'], 7) == ['"E:\\\\"'], "a buffer one byte short is refused, not overrun")
    c = LAUNCHER_C.read_text(encoding="utf-8")
    rp = c[c.index("static int run_prepare"):]
    rp = rp[:rp.index("\n}\n")]
    check('#include "prepare_args.h"' in c and "prepare_args_fix(args, fixed, sizeof fixed)" in rp
          and 'here, here, fixed);' in rp and 'here, here, args);' not in rp,
          "launcher.c run_prepare fixes the arguments and passes the fixed copy to firstrun.py")
    print(f"RESULT: {'FAIL (' + str(len(failures)) + ')' if failures else 'PASS'}")
    if not scratch:
        shutil.rmtree(tmp, ignore_errors=True)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else None))
