#pragma once
#include <cstdint>
/* Character Select with six fighters: the pictures of a partner's box (slanted left side) made into those of a box with straight sides, in place.
 * p: the picture, fmt: its format as the game set it. False = not one of the box's pictures, nothing changed. */
bool box_straight(uint8_t* p, uint32_t w, uint32_t h, uint32_t fmt);
