/* Offline tool: decompile one RSX fragment program (raw ucode file, as stored in a J-Stars $PSD block) to text.
 * Uses the port toolkit's rsx_fp_decompiler.c (HLSL output). Usage: fpdec FILE.bin > out.hlsl */
#include "open_input.h"
#include "rsx_fp_decompiler.h"

int main(int argc, char** argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: fpdec FILE\n");
        return 2;
    }
    FILE* f = input_file();
    if (!f) return 1;
    static u8 buf[65536];
    u32 n = (u32)fread(buf, 1, sizeof buf, f);
    fclose(f);
    char* out = (char*)malloc(RSX_FP_HLSL_BUFFER_SIZE);
    int r = rsx_fp_decompile(buf, n, RSX_FP_CTRL_AUTO, out, RSX_FP_HLSL_BUFFER_SIZE);
    if (r < 0) {
        fprintf(stderr, "decompile failed\n");
        return 1;
    }
    fputs(out, stdout);
    return 0;
}
