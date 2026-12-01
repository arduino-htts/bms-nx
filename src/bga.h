// BGA playback and the pre-song jacket.
//
// Only the base layer (channel 04) is handled for now: the newest event at or
// before the current chart time decides which #BMP image is on screen. Images
// are decoded lazily with stb_image and cached, since a chart can reference
// hundreds of them.
#pragma once

#include <map>
#include <string>

#include "bms.h"

struct SDL_Renderer;
struct SDL_Texture;

namespace bga {

struct Player {
    SDL_Renderer* renderer = nullptr;
    const bms::Chart* chart = nullptr;
    std::map<std::string, SDL_Texture*> cache;
    SDL_Texture* stage = nullptr;  // #STAGEFILE jacket
    size_t cursor = 0;             // next event index
    SDL_Texture* current = nullptr;
    int currentBmp = -1;

    // MPEG-1 videos (#BMP pointing at a .mpg), decoded with pl_mpeg. `video`
    // stays a void* so the header does not have to include pl_mpeg.
    void* video = nullptr;
    SDL_Texture* videoTexture = nullptr;
    unsigned char* videoPixels = nullptr;
    int videoWidth = 0;
    int videoHeight = 0;
    double videoStartMs = 0.0;
    double videoPts = 0.0;
    bool videoActive = false;
    bool videoLoop = false;   // the bundled fallback clip loops
    std::string videoPath;    // needed to restart a looping clip at EOF
    // 0 = none, 1 = MPEG program stream (demuxer), 2 = raw elementary stream
    // (video decoder fed directly, which is how most BMS .mpg files are stored).
    int videoMode = 0;
    // How a movie is placed on the chart clock: 0 aligns it to the song start (the
    // usual case, since movies are authored against the song), 1 starts it from its
    // own beginning when its event fires. `offsetMs` shifts it either way.
    int syncMode = 1;
    int offsetMs = 0;
};

void init(Player& player, SDL_Renderer* renderer);
void load(Player& player, const bms::Chart& chart, int syncMode = 1, int offsetMs = 0);
void update(Player& player, double nowMs);
// Guarantees something to show while a chart is still loading: the jacket when
// present, otherwise the bundled clip on a loop.
void ensureBackground(Player& player, double nowMs);
// Advances only the video clock (no BGA events), for use while loading.
void tickVideo(Player& player, double nowMs);
// Draws the current image (or the jacket) fitted inside `area`, centred.
void draw(Player& player, int x, int y, int w, int h);
// Fills `area` completely: scaled to cover, cropped, centred.
void drawCover(Player& player, int x, int y, int w, int h);
// True when the jacket is what would be drawn (no video, no BGA image yet).
bool showingStage(const Player& player);
// Draws #STAGEFILE across the rectangle, cropped to fill. The loading screen uses
// this because the video clock has not started there yet.
void drawStageCover(Player& player, int x, int y, int w, int h);

void shutdown(Player& player);

}  // namespace bga
