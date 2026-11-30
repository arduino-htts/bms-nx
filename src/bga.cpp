#include "bga.h"

#include <SDL2/SDL.h>

#include <algorithm>
#include <cstdio>

#include "../vendor/stb_image.h"

namespace bga {
namespace {

SDL_Texture* loadTexture(SDL_Renderer* renderer, const std::string& path) {
    int w = 0, h = 0, channels = 0;
    unsigned char* pixels = stbi_load(path.c_str(), &w, &h, &channels, 4);
    if (!pixels) return nullptr;
    SDL_Texture* tex =
        SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!tex) {
        stbi_image_free(pixels);
        return nullptr;
    }
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_UpdateTexture(tex, nullptr, pixels, w * 4);
    stbi_image_free(pixels);
    return tex;
}

std::string resolveImage(const bms::Chart& chart, const std::string& declared) {
    return bms::resolveKeysound(chart, declared);  // same case-insensitive lookup
}

SDL_Texture* textureFor(Player& player, int bmp) {
    if (!player.chart || bmp <= 0) return nullptr;
    if (bmp == player.currentBmp) return player.current;
    const size_t index = static_cast<size_t>(bmp);
    if (index >= player.chart->bmpPaths.size()) return nullptr;
    const std::string& declared = player.chart->bmpPaths[index];
    if (declared.empty()) return nullptr;
    const std::string path = resolveImage(*player.chart, declared);
    if (path.empty()) return nullptr;

    auto it = player.cache.find(path);
    if (it != player.cache.end()) {
        player.current = it->second;
        player.currentBmp = bmp;
        return player.current;
    }
    SDL_Texture* tex = loadTexture(player.renderer, path);
    if (!tex) return nullptr;
    player.cache.emplace(path, tex);
    player.current = tex;
    player.currentBmp = bmp;
    return tex;
}

}  // namespace

void init(Player& player, SDL_Renderer* renderer) {
    player = Player{};
    player.renderer = renderer;
}

void load(Player& player, const bms::Chart& chart) {
    shutdown(player);
    player.chart = &chart;
    player.cursor = 0;
    player.current = nullptr;
    player.currentBmp = -1;

    if (!chart.stageFile.empty()) {
        const std::string path = resolveImage(chart, chart.stageFile);
        if (!path.empty()) player.stage = loadTexture(player.renderer, path);
    }
    std::printf("bga: %d events, %d images defined, jacket %s\n",
                static_cast<int>(chart.bgaEvents.size()), static_cast<int>(chart.bmpPaths.size()),
                player.stage ? "loaded" : "missing");
}

void update(Player& player, double nowMs) {
    if (!player.chart) return;
    const auto& events = player.chart->bgaEvents;
    while (player.cursor < events.size() && events[player.cursor].timeMs <= nowMs) {
        const int bmp = events[player.cursor].bmp;
        player.cursor++;
        if (bmp > 0) textureFor(player, bmp);
    }
}

void draw(Player& player, int x, int y, int w, int h) {
    SDL_Texture* tex = player.current ? player.current : player.stage;
    if (!tex) return;
    int tw = 0, th = 0;
    SDL_QueryTexture(tex, nullptr, nullptr, &tw, &th);
    if (tw <= 0 || th <= 0) return;
    const double scale = std::min(static_cast<double>(w) / tw, static_cast<double>(h) / th);
    const int dw = static_cast<int>(tw * scale);
    const int dh = static_cast<int>(th * scale);
    SDL_Rect dst{x + (w - dw) / 2, y + (h - dh) / 2, dw, dh};
    SDL_RenderCopy(player.renderer, tex, nullptr, &dst);
}

void shutdown(Player& player) {
    for (auto& kv : player.cache)
        if (kv.second) SDL_DestroyTexture(kv.second);
    player.cache.clear();
    if (player.stage) {
        SDL_DestroyTexture(player.stage);
        player.stage = nullptr;
    }
    player.current = nullptr;
    player.currentBmp = -1;
    player.cursor = 0;
    player.chart = nullptr;
}

}  // namespace bga
