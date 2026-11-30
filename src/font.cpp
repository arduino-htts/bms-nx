#include "font.h"

#include <SDL2/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include "font_index.inc"

namespace font {
namespace {

SDL_Texture* g_atlas = nullptr;
bool g_ready = false;

constexpr int kCell = kFontCell;
constexpr int kCols = kFontColumns;

// Decodes one UTF-8 code point, advancing `i`. Invalid bytes yield U+FFFD.
uint32_t nextCodepoint(const std::string& s, size_t& i) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
        i += 1;
        return c;
    }
    int len = 0;
    uint32_t cp = 0;
    if ((c & 0xE0) == 0xC0) {
        len = 2;
        cp = c & 0x1Fu;
    } else if ((c & 0xF0) == 0xE0) {
        len = 3;
        cp = c & 0x0Fu;
    } else if ((c & 0xF8) == 0xF0) {
        len = 4;
        cp = c & 0x07u;
    } else {
        i += 1;
        return 0xFFFD;
    }
    if (i + static_cast<size_t>(len) > s.size()) {
        i += 1;
        return 0xFFFD;
    }
    for (int k = 1; k < len; k++) {
        const unsigned char cc = static_cast<unsigned char>(s[i + static_cast<size_t>(k)]);
        if ((cc & 0xC0) != 0x80) {
            i += 1;
            return 0xFFFD;
        }
        cp = (cp << 6) | (cc & 0x3Fu);
    }
    i += static_cast<size_t>(len);
    return cp;
}

// Binary search in the generated index: (codepoint << 16) | slot.
int findSlot(uint32_t cp) {
    const uint32_t key = cp << 16;
    int lo = 0;
    int hi = kFontGlyphCount - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        const uint32_t entry = kFontIndex[mid];
        const uint32_t entryKey = entry & 0xFFFF0000u;
        if (entryKey == key) return static_cast<int>(entry & 0xFFFFu);
        if (entryKey < key) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}

void glyphRect(int slot, SDL_Rect& src) {
    src.x = (slot % kCols) * kCell;
    src.y = (slot / kCols) * kCell;
    src.w = kCell;
    src.h = kCell;
}

// Last-resort box so missing glyphs are visible as a placeholder, not a gap.
void drawPlaceholder(SDL_Renderer* r, int x, int y, int scale, unsigned char rr, unsigned char gg,
                     unsigned char bb, unsigned char aa) {
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, rr, gg, bb, aa);
    const int size = kCell * scale;
    const int inset = scale;
    SDL_Rect hollow{x + inset, y + inset, size - 2 * inset, size - 2 * inset};
    if (hollow.w <= 0 || hollow.h <= 0) return;
    SDL_RenderDrawRect(r, &hollow);
}

}  // namespace

bool init(SDL_Renderer* renderer) {
    static const char* kPaths[] = {"romfs:/font16.bin", "romfs/font16.bin", "./romfs/font16.bin"};
    FILE* f = nullptr;
    for (const char* path : kPaths) {
        f = std::fopen(path, "rb");
        if (f) break;
    }
    if (!f) {
        std::printf("font: atlas not found, falling back to placeholders\n");
        return false;
    }
    std::vector<unsigned char> bits(static_cast<size_t>(kFontAtlasBytes));
    const size_t read = std::fread(bits.data(), 1, bits.size(), f);
    std::fclose(f);
    if (read != bits.size()) {
        std::printf("font: short read (%zu of %d)\n", read, kFontAtlasBytes);
        return false;
    }

    const int width = kCols * kCell;
    const int height = kFontRows * kCell;
    g_atlas = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, width,
                                height);
    if (!g_atlas) {
        std::printf("font: SDL_CreateTexture failed: %s\n", SDL_GetError());
        return false;
    }
    SDL_SetTextureBlendMode(g_atlas, SDL_BLENDMODE_BLEND);

    // Upload in bands so the temporary buffer stays ~1 MB instead of the whole
    // 43 MB texture. The atlas itself lives in VRAM.
    constexpr int kBand = 128;
    const size_t stride = static_cast<size_t>((width + 7) / 8);
    std::vector<uint32_t> band(static_cast<size_t>(width) * kBand);
    for (int y0 = 0; y0 < height; y0 += kBand) {
        const int rows = std::min(kBand, height - y0);
        for (int y = 0; y < rows; y++) {
            const unsigned char* row = bits.data() + static_cast<size_t>(y0 + y) * stride;
            uint32_t* dst = band.data() + static_cast<size_t>(y) * static_cast<size_t>(width);
            for (int x = 0; x < width; x++) {
                const unsigned char byte = row[static_cast<size_t>(x) / 8];
                const bool on = ((byte >> (7 - (x % 8))) & 1u) != 0;
                dst[x] = on ? 0xFFFFFFFFu : 0x00000000u;
            }
        }
        SDL_Rect area{0, y0, width, rows};
        SDL_UpdateTexture(g_atlas, &area, band.data(), width * static_cast<int>(sizeof(uint32_t)));
    }
    g_ready = true;
    std::printf("font: atlas %dx%d, %d glyphs\n", width, height, kFontGlyphCount);
    return true;
}

void drawTextAligned(SDL_Renderer* r, int x, int y, int scale, Align align, const std::string& text,
                     unsigned char rr, unsigned char gg, unsigned char bb, unsigned char aa) {
    if (align == Align::Center) x -= textWidth(text, scale) / 2;
    else if (align == Align::Right) x -= textWidth(text, scale);
    drawText(r, x, y, scale, text, rr, gg, bb, aa);
}

void drawText(SDL_Renderer* r, int x, int y, int scale, const std::string& text,
              unsigned char rr, unsigned char gg, unsigned char bb, unsigned char aa) {
    if (!r || scale <= 0) return;
    const int advance = kCell * scale;
    int cx = x;
    size_t i = 0;
    while (i < text.size()) {
        const uint32_t cp = nextCodepoint(text, i);
        if (cp == '\n') {
            cx = x;
            y += advance;
            continue;
        }
        bool drawn = false;
        if (g_ready) {
            const int slot = findSlot(cp);
            if (slot >= 0) {
                SDL_Rect src{};
                glyphRect(slot, src);
                SDL_Rect dst{cx, y, advance, advance};
                SDL_SetTextureColorMod(g_atlas, rr, gg, bb);
                SDL_SetTextureAlphaMod(g_atlas, aa);
                SDL_RenderCopy(r, g_atlas, &src, &dst);
                drawn = true;
            }
        }
        if (!drawn) drawPlaceholder(r, cx, y, scale, rr, gg, bb, aa);
        cx += advance;
    }
}

int textWidth(const std::string& text, int scale) {
    if (text.empty()) return 0;
    size_t i = 0;
    int count = 0;
    while (i < text.size()) {
        nextCodepoint(text, i);
        count++;
    }
    return count * kCell * scale;
}

int lineHeight() { return kCell; }

}  // namespace font


