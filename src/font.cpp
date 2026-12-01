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
bool g_outline = true;  // dark halo behind the glyphs, on by default
bool g_ready = false;
char g_status[64] = "MISSING";

constexpr int kCell = kFontCell;
constexpr int kCols = kFontColumns;
constexpr int kWidth = kFontColumns * kFontCell;
constexpr int kHeight = kFontRows * kFontCell;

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

bool readAtlas(std::vector<unsigned char>& bits, const char*& source) {
    static const char* kPaths[] = {"romfs:/font16.bin", "sdmc:/switch/bms-nx/font16.bin",
                                   "romfs/font16.bin", "./romfs/font16.bin"};
    for (const char* path : kPaths) {
        FILE* f = std::fopen(path, "rb");
        if (!f) continue;
        bits.assign(static_cast<size_t>(kFontAtlasBytes), 0);
        const size_t read = std::fread(bits.data(), 1, bits.size(), f);
        std::fclose(f);
        if (read == bits.size()) {
            source = path;
            return true;
        }
        std::printf("font: short read on %s (%zu of %d)\n", path, read, kFontAtlasBytes);
    }
    return false;
}

// Uploads the 1bpp atlas into `tex` in bands, so the temporary buffer stays
// around 0.5-1 MB instead of the whole texture.
void uploadBands(SDL_Texture* tex, const std::vector<unsigned char>& bits, bool alphaOnly) {
    constexpr int kBand = 128;
    // One byte holds eight bilevel pixels, or two 4 bit coverage values.
    const size_t stride = (kFontBpp == 1) ? static_cast<size_t>((kWidth + 7) / 8)
                                          : static_cast<size_t>((kWidth + 1) / 2);
    for (int y0 = 0; y0 < kHeight; y0 += kBand) {
        const int rows = std::min(kBand, kHeight - y0);
        SDL_Rect area{0, y0, kWidth, rows};
        if (alphaOnly) {
            std::vector<unsigned char> band(static_cast<size_t>(kWidth) * rows);
            for (int y = 0; y < rows; y++) {
                const unsigned char* row = bits.data() + static_cast<size_t>(y0 + y) * stride;
                unsigned char* dst = band.data() + static_cast<size_t>(y) * kWidth;
                for (int x = 0; x < kWidth; x++) {
                    if (kFontBpp == 1) {
                        const unsigned char byte = row[static_cast<size_t>(x) / 8];
                        dst[x] = (((byte >> (7 - (x % 8))) & 1u) != 0) ? 0xFF : 0x00;
                    } else {
                        const unsigned char byte = row[static_cast<size_t>(x) / 2];
                        const unsigned char level =
                            (x % 2 == 0) ? (byte >> 4) : (byte & 0x0F);
                        dst[x] = static_cast<unsigned char>(level * 17);
                    }
                }
            }
            SDL_UpdateTexture(tex, &area, band.data(), kWidth);
        } else {
            std::vector<uint32_t> band(static_cast<size_t>(kWidth) * rows);
            for (int y = 0; y < rows; y++) {
                const unsigned char* row = bits.data() + static_cast<size_t>(y0 + y) * stride;
                uint32_t* dst = band.data() + static_cast<size_t>(y) * kWidth;
                for (int x = 0; x < kWidth; x++) {
                    unsigned char level = 0;
                    if (kFontBpp == 1) {
                        const unsigned char byte = row[static_cast<size_t>(x) / 8];
                        level = (((byte >> (7 - (x % 8))) & 1u) != 0) ? 0xFF : 0x00;
                    } else {
                        const unsigned char byte = row[static_cast<size_t>(x) / 2];
                        const unsigned char nibble =
                            (x % 2 == 0) ? (byte >> 4) : (byte & 0x0F);
                        level = static_cast<unsigned char>(nibble * 17);
                    }
                    // White RGB, coverage in alpha: the draw path multiplies by a
                    // colour mod, and black RGB would swallow it entirely.
                    dst[x] = (static_cast<uint32_t>(level) << 24) | 0x00FFFFFFu;
                }
            }
            SDL_UpdateTexture(tex, &area, band.data(), kWidth * static_cast<int>(sizeof(uint32_t)));
        }
    }
}

}  // namespace

const char* statusText() { return g_status; }

void setOutline(bool enabled) { g_outline = enabled; }

bool init(SDL_Renderer* renderer) {
    std::vector<unsigned char> bits;
    const char* source = nullptr;
    if (!readAtlas(bits, source)) {
        std::snprintf(g_status, sizeof g_status, "ATLAS MISSING");
        std::printf("font: atlas not found\n");
        return false;
    }

    // SDL2 has no single-channel alpha texture format (that arrived in SDL3), so
    // the atlas goes up as ARGB8888. At 4096x2672 that is ~43 MB of VRAM, which
    // is why the README asks for a full-RAM launch.
    SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC,
                                         kWidth, kHeight);
    constexpr bool alphaOnly = false;
    if (!tex) {
        std::snprintf(g_status, sizeof g_status, "TEXTURE FAILED");
        std::printf("font: SDL_CreateTexture failed: %s\n", SDL_GetError());
        return false;
    }
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    // Linear filtering keeps the glyphs soft when they are drawn at scale 2 or 3
    // instead of turning every edge into a staircase.
#if SDL_VERSION_ATLEAST(2, 0, 12)
    SDL_SetTextureScaleMode(tex, SDL_ScaleModeLinear);
#endif
    uploadBands(tex, bits, alphaOnly);

    g_atlas = tex;
    g_ready = true;
    std::snprintf(g_status, sizeof g_status, "ATLAS %dx%d", kWidth, kHeight);
    std::printf("font: atlas %dx%d, %d glyphs from %s\n", kWidth, kHeight, kFontGlyphCount, source);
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
                SDL_Rect src{(slot % kCols) * kCell, (slot / kCols) * kCell, kCell, kCell};
                SDL_Rect dst{cx, y, advance, advance};
                // A thin dark outline keeps white text readable on top of the
                // artwork; drawn as four diagonal passes underneath the glyph.
                if (g_outline) {
                    SDL_SetTextureColorMod(g_atlas, 0, 0, 0);
                    SDL_SetTextureAlphaMod(g_atlas, static_cast<Uint8>(aa * 200 / 255));
                    const int d = std::max(1, scale / 2);
                    const int offsets[4][2] = {{-d, -d}, {d, -d}, {-d, d}, {d, d}};
                    for (const auto& off : offsets) {
                        SDL_Rect shadow{dst.x + off[0], dst.y + off[1], dst.w, dst.h};
                        SDL_RenderCopy(r, g_atlas, &src, &shadow);
                    }
                }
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
