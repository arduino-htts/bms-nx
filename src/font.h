// Bitmap-atlas text rendering.
//
// The glyphs are pre-rasterised from Noto Sans CJK by tools/gen_font_atlas.py
// into romfs/font16.bin (1 bit per pixel) plus a compiled-in codepoint index.
// Shipping an atlas instead of the font avoids bundling a 100 MB CFF collection
// and avoids needing a TrueType/CFF rasteriser on the console.
#pragma once

#include <string>

struct SDL_Renderer;

namespace font {

// Loads the atlas and uploads it as a texture. Returns false when the atlas is
// missing, in which case drawText falls back to a small built-in ASCII font.
bool init(SDL_Renderer* renderer);

enum class Align { Left, Center, Right };

// Draws UTF-8 text. `scale` multiplies the glyph cell (16 px at scale 1).
void drawText(SDL_Renderer* r, int x, int y, int scale, const std::string& text,
              unsigned char rr, unsigned char gg, unsigned char bb, unsigned char aa = 255);

// Same, but centred on `x` or right-aligned at `x`.
void drawTextAligned(SDL_Renderer* r, int x, int y, int scale, Align align, const std::string& text,
                     unsigned char rr, unsigned char gg, unsigned char bb, unsigned char aa = 255);

int textWidth(const std::string& text, int scale);

// Cell height in pixels at scale 1.
int lineHeight();

}  // namespace font
