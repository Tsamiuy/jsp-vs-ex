/* frame_replay.h -- loads a saved frame of the game and feeds it to the draw engine. Test build only, see
 * rd_backend.cpp. A frame is a folder: words.bin (the command words), mem.bin and mem.idx (the 64 KB blocks of guest
 * memory it reads, and their addresses), state0.bin (rsx_state at its start), ea_table.bin, disp.bin
 * and disp_set.bin (tables of cellGcmSys.c). It holds the game's own data: never pass one on. */
#pragma once
#include "ps3emu/ps3types.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    u32 words, methods, draws, clears, inline_words, blits, blits_skipped, buffer, other;
} fr_stats;

int fr_load(const char* dir, char* err, u32 errn); /* 0 = ok: memory, tables, words, state */
void fr_seed(void); /* the frame-start state into the engine's register file */
void fr_run(fr_stats* st, u32 max_draws); /* the whole frame; stops after max_draws BEGINs when not 0 */
#ifdef __cplusplus
}
#endif
