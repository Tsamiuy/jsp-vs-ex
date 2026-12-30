/* feat_ffa_table.h : the table of a finished Free For All match and its KO line (feat_ffa_table.cpp). nullptr = no font file. */
#pragma once
#include <cstdint>
#include <vector>

struct FfaPicture { int w = 0, h = 0; std::vector<uint8_t> px; };
struct FfaRow { const char* name; uint32_t rgba; int kos, falls, damage, bursts; bool winner; };

// Borrowed straight RGBA pixels. A subsequent cache eviction can replace them.
const FfaPicture* ffa_table(const FfaRow* rows, int n, const char* winner_name, uint32_t winner_rgba);
const FfaPicture* ffa_ko_line(const char* by, uint32_t by_rgba, const char* victim, uint32_t victim_rgba, bool out, float size);
