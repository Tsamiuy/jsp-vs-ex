/* frame_replay.h -- loads a saved J-Stars frame (tools/save_frame.py) and feeds it to the draw engine. */
#pragma once
#include "ps3emu/ps3types.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { u32 words, methods, draws, clears, inline_words, blits, blits_skipped, flips, buffer, other; } fr_stats;
int  fr_guest_init(void);                         /* reserves the 4 GB guest space; 0 = ok */
int  fr_load(const char* dir, char* err, u32 errn);   /* 0 = ok: memory, tables, words, state */
void fr_seed(void);                               /* the frame-start state into the engine's register file */
void fr_run(fr_stats* st, u32 max_draws);         /* the whole frame; stops after max_draws BEGINs when not 0 */
const u32* fr_display(u32 id);                    /* offset, pitch, width, height, or NULL */
extern u8* vm_base;
#ifdef __cplusplus
}
#endif
