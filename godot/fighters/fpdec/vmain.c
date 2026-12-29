/* Offline tool: decompile one RSX vertex program (raw ucode as stored in a J-Stars $VSD block, big-endian words)
 * to text with the port toolkit's rsx_vp_decompiler.c. Usage: vpdec FILE.bin [skip_bytes] */
#include "open_input.h"
#include "rsx_vp_decompiler.h"

int main(int argc, char** argv)
{
    if (argc < 2) return 2;
    FILE* f = input_file();
    if (!f) return 1;
    static u8 buf[65536];
    u32 n = (u32)fread(buf, 1, sizeof buf, f);
    fclose(f);
    u32 skip = argc > 2 ? (u32)strtoul(argv[2], 0, 0) : 0;
    if (skip > n) return 2;
    for (u32 i = skip; i + 3 < n; i += 4) {
        u8 t = buf[i];
        buf[i] = buf[i + 3];
        buf[i + 3] = t;
        t = buf[i + 1];
        buf[i + 1] = buf[i + 2];
        buf[i + 2] = t;
    }
    char* out = (char*)malloc(1 << 20);
    int r = rsx_vp_decompile(buf + skip, n - skip, out, 1 << 20);
    if (r < 0) {
        fprintf(stderr, "decompile failed\n");
        return 1;
    }
    fputs(out, stdout);
    return 0;
}
