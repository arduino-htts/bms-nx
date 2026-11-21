// Minimal built-in 5x7 bitmap font so the NRO needs no SDL_ttf, no font file and
// no RomFS. Glyphs come from the classic 5x7 column-major table: one byte per
// column, bit 0 = top row.
#pragma once

#include <string>

struct SDL_Renderer;

namespace font {

constexpr int kGlyphWidth = 5;
constexpr int kGlyphHeight = 7;
constexpr int kSpacing = 1;

// Draws uppercase ASCII; anything unknown becomes '?'.
void drawText(SDL_Renderer* r, int x, int y, int scale, const std::string& text,
              unsigned char rr, unsigned char gg, unsigned char bb, unsigned char aa = 255);

int textWidth(const std::string& text, int scale);

}  // namespace font
