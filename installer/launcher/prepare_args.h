/* The arguments of `jsp-launcher.exe --prepare`, made safe for the Windows command-line rules before they go to firstrun.py.
 *
 * FIX: RecompLauncher (installer/recomplauncher.json) passes "--disc={input:game}" and "--eboot={input:eboot}", and a caller that
 * quotes a value as "VALUE" without escaping writes a drive root as "--disc=E:\". Under the Windows argv rules (CommandLineToArgvW, the
 * MSVC CRT and so Python on Windows) 2n+1 backslashes before a quote are n backslashes and a LITERAL quote, so the closing quote is
 * lost and the following arguments are swallowed into the value: firstrun.py then said that --disc and --eboot are required.
 *
 * A disc folder or an EBOOT.elf path can hold no quote character, so an odd run of backslashes right before a quote is never meant
 * as an escaped quote: it is a path's trailing backslash. Adding one backslash makes the run even, which parses as the path the caller
 * meant. An even run (a caller that already escaped correctly) and backslashes elsewhere are left as they are, so correct input is
 * unchanged. Pure C, no Windows headers: installer/tools/prepare_args_test.py compiles it on any host.
 */
#ifndef JSP_PREPARE_ARGS_H
#define JSP_PREPARE_ARGS_H

#include <stddef.h>

/* Writes the fixed copy of in to out (n bytes with the terminating 0). Returns 1, or 0 when out is too small (out is then ""). */
static int prepare_args_fix(const char *in, char *out, size_t n)
{
    size_t o = 0;
    const char *p = in;
    if (n == 0) return 0;
    while (*p) {
        if (*p == '\\') {
            const char *q = p;
            size_t run, rep, i;
            while (*q == '\\') q++;
            run = (size_t)(q - p);
            rep = (*q == '"' && (run & 1)) ? run + 1 : run;
            if (o + rep >= n) { out[0] = 0; return 0; }
            for (i = 0; i < rep; i++) out[o++] = '\\';
            p = q;
        } else {
            if (o + 1 >= n) { out[0] = 0; return 0; }
            out[o++] = *p++;
        }
    }
    out[o] = 0;
    return 1;
}

#endif
