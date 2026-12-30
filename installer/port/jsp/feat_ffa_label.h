/* feat_ffa_label.h : the "WATCHING <name>" plate of Free For All (feat_ffa_label.cpp). */
#pragma once
#include <cstdint>
#include <vector>
struct FfaLabel { int w = 0, h = 0; std::vector<uint8_t> px; };          // straight alpha, 4 bytes a point
const FfaLabel* ffa_label(const char* name, uint32_t rgba, float size);  // size 1 = one player's screen; nullptr = no font file
const FfaLabel* ffa_switch_hint(float size);                             // L1 / R1 with the game's button pictures
