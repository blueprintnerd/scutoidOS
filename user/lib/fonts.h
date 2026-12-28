#pragma once
#include "scone.h"

// Turns the letters of a .ttf file into pixels, at any size. Programs normally
// just use gfx_text(); this is for drawing letters some other way.

struct Glyph {
    const uint8_t *alpha;       // width * height bytes: how much of each pixel is covered, 0 to 255
    int width, height;
    int x, y;                   // where its top left goes, from the pen position on the baseline
    int advance;                // how far to move the pen afterwards
};
// size is the letter size in pixels. Results are kept, so asking again is quick.
const Glyph *font_glyph(Font font, int size, char c);

// What gfx_font() was last told, to put it back afterwards.
struct FontState { Font font; int size; };
FontState gfx_font_now();

static inline double square_root(double x) { __asm__ ("sqrtsd %0, %0" : "+x"(x)); return x; }

// Mix two 0xRRGGBB colours: alpha 0 is all `under`, 255 is all `over`.
static inline uint32_t mix(uint32_t under, uint32_t over, uint32_t alpha) {
    alpha += alpha >> 7;        // so that 255 becomes exactly 256
    uint32_t rb = under & 0xFF00FF, g = under & 0x00FF00;
    rb += ((over & 0xFF00FF) - rb) * alpha >> 8;
    g += ((over & 0x00FF00) - g) * alpha >> 8;
    return (rb & 0xFF00FF) | (g & 0x00FF00);
}
