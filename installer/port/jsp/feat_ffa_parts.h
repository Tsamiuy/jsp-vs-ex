#pragma once
#include <cstdint>

/* The game's KO bar has pictures for one, two and three parts. These make the ones for four and five from them. They are in
 * blocks of 4 x 4 points: `colour` bytes with a see-through edge, `glow` bytes for the flash, which is added. The split screen has the
 * same drawing smaller, as pictures of its own. */
struct PartsSize { uint32_t w, h, colour, glow; };
constexpr PartsSize kPartsWhole = { 416, 58, 24960, 12480 }, kPartsSplit = { 256, 46, 12288, 6144 };

/* the empty bar: from the game's empty bars of one and of two parts */
void ffa_parts_empty(const uint8_t* one, const uint8_t* two, int parts, uint8_t* out, const PartsSize& size);
/* `lit` filled parts, from the game's filled bar of one part */
void ffa_parts_fill(const uint8_t* one, int parts, int lit, uint8_t* out, const PartsSize& size);
/* the flash of the parts first to last (1 = the one next to the flame), from the game's flash of the second part of three */
void ffa_parts_glow(const uint8_t* middle, int parts, int first, int last, uint8_t* out, const PartsSize& size);
