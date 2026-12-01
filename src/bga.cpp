#include "bga.h"

#include <SDL2/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../vendor/pl_mpeg.h"
#include "../vendor/stb_image.h"

namespace bga {
namespace {

SDL_Texture* loadTexture(SDL_Renderer* renderer, const std::string& path) {
    int w = 0, h = 0, channels = 0;
    unsigned char* pixels = stbi_load(path.c_str(), &w, &h, &channels, 4);
    if (!pixels) return nullptr;
    SDL_Texture* tex =
        SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!tex) {
        stbi_image_free(pixels);
        return nullptr;
    }
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_UpdateTexture(tex, nullptr, pixels, w * 4);
    stbi_image_free(pixels);
    return tex;
}

// MPEG-2 carries a sequence extension start code right after the sequence
// header; pl_mpeg decodes MPEG-1 only, and feeding it MPEG-2 produces garbage on
// screen, so those files are rejected up front.
bool looksLikeMpeg2(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<unsigned char> buffer(262144);
    const size_t got = std::fread(buffer.data(), 1, buffer.size(), f);
    std::fclose(f);

    size_t seq = std::string::npos;
    for (size_t i = 0; i + 3 < got; i++) {
        if (buffer[i] == 0 && buffer[i + 1] == 0 && buffer[i + 2] == 1 && buffer[i + 3] == 0xB3) {
            seq = i;
            break;
        }
    }
    if (seq == std::string::npos) return false;
    const size_t limit = std::min(got, seq + 64);
    for (size_t i = seq + 4; i + 3 < limit; i++) {
        if (buffer[i] == 0 && buffer[i + 1] == 0 && buffer[i + 2] == 1 && buffer[i + 3] == 0xB5)
            return true;
    }
    return false;
}

bool isVideoPath(const std::string& path) {
    if (path.size() < 4) return false;
    std::string ext;
    for (size_t i = path.size() - 4; i < path.size(); i++)
        ext += static_cast<char>(std::tolower(static_cast<unsigned char>(path[i])));
    return ext == ".mpg" || ext == ".mpeg";
}

// Formats the console cannot decode: DivX/Xvid, WMV8, VC-1, H.264. The play
// screen falls back to the jacket, then to a bundled looping clip.
bool isUnsupportedVideo(const std::string& path) {
    std::string lowered;
    for (char c : path) lowered += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    auto endsWith = [](const std::string& value, const char* suffix) {
        const size_t n = std::strlen(suffix);
        return value.size() > n && value.compare(value.size() - n, n, suffix) == 0;
    };
    return endsWith(lowered, ".avi") || endsWith(lowered, ".wmv") || endsWith(lowered, ".mp4") ||
           endsWith(lowered, ".webm") || endsWith(lowered, ".mov") || endsWith(lowered, ".mkv") ||
           endsWith(lowered, ".divx");
}

// Resolves what a #BMP / #STAGEFILE line points at. The declaration is turned
// into a path here rather than through the keysound resolver: that one is audio
// oriented and gives up when the exact file is missing, which is precisely the
// case after a library has been converted (a chart says .bmp, the folder holds
// .png).
std::string resolveImage(const bms::Chart& chart, const std::string& declared) {
    if (declared.empty()) return std::string();

    std::string base = chart.dir;
    if (!base.empty() && base.back() != '/') base += '/';

    std::string wanted = declared;
    for (char& c : wanted)
        if (c == '\\') c = '/';
    while (!wanted.empty() && wanted.front() == '/') wanted.erase(wanted.begin());

    const std::string full = base + wanted;
    const size_t slash = full.find_last_of('/');
    const size_t dot = full.find_last_of('.');
    const bool hasExtension = dot != std::string::npos && (slash == std::string::npos || dot > slash);
    const std::string stem = hasExtension ? full.substr(0, dot) : full;

    auto exists = [](const std::string& file) {
        if (FILE* probe = std::fopen(file.c_str(), "rb")) {
            std::fclose(probe);
            return true;
        }
        return false;
    };
    auto lower = [](const std::string& value) {
        std::string out;
        for (char c : value) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    };
    auto endsWith = [](const std::string& value, const char* suffix) {
        const size_t n = std::strlen(suffix);
        return value.size() > n && value.compare(value.size() - n, n, suffix) == 0;
    };

    const std::string lowered = lower(full);

    // A playable video wins outright.
    if (exists(full) && isVideoPath(full)) return full;

    // Images: prefer the lighter format when it sits next to the declared one, so
    // a converted library (bmp -> png) is picked up without editing charts.
    static const char* kImages[] = {".png", ".PNG", ".jpg", ".JPG",
                                     ".jpeg", ".JPEG", ".bmp", ".BMP"};
    if (!hasExtension) {
        for (const char* ext : kImages)
            if (exists(full + ext)) return full + ext;
    } else {
        if (exists(full)) {
            const bool heavy = endsWith(lowered, ".bmp") || endsWith(lowered, ".tga") ||
                               endsWith(lowered, ".dds");
            if (heavy) {
                for (const char* ext : {".png", ".PNG", ".jpg", ".JPG", ".jpeg", ".JPEG"}) {
                    const std::string alternative = stem + ext;
                    if (exists(alternative)) return alternative;
                }
            }
            if (endsWith(lowered, ".png") || endsWith(lowered, ".jpg") ||
                endsWith(lowered, ".jpeg") || endsWith(lowered, ".bmp") ||
                endsWith(lowered, ".tga") || endsWith(lowered, ".dds") ||
                endsWith(lowered, ".gif"))
                return full;
        } else {
            // Declared file is gone: look for the same name in another format.
            for (const char* ext : kImages)
                if (exists(stem + ext)) return stem + ext;
        }
    }

    // Anything the console cannot decode is looked up as a converted .mpg with the
    // same name before the reference is dropped.
    for (const char* ext : {".mpg", ".MPG", ".mpeg", ".MPEG"}) {
        const std::string converted = stem + ext;
        if (exists(converted)) {
            std::printf("bga: using converted video %s\n", converted.c_str());
            return converted;
        }
    }
    std::printf("bga: no usable file for %s\n", full.c_str());
    return std::string();
}

void stopVideo(Player& player) {
    if (player.videoTexture) {
        SDL_DestroyTexture(player.videoTexture);
        player.videoTexture = nullptr;
    }
    if (player.videoPixels) {
        std::free(player.videoPixels);
        player.videoPixels = nullptr;
    }
    if (player.video) {
        if (player.videoMode == 2) plm_video_destroy(static_cast<plm_video_t*>(player.video));
        else plm_destroy(static_cast<plm_t*>(player.video));
        player.video = nullptr;
    }
    player.videoActive = false;
    player.videoMode = 0;
    player.videoPts = 0.0;
}

// Opens the file with whichever decoder can handle it. The bare video decoder is
// tried first because it copes with raw elementary streams *and* with program
// streams (it skips pack and PES headers), which covers the BMS files seen so far;
// the demuxer is the fallback for files whose first frames are not where the
// decoder expects them.
// A program stream wraps the video in pack and PES headers; the bare video
// decoder reads those bytes as picture data and produces garbage. Real libraries
// are full of them, so the container is detected up front instead of guessing
// from a failed decode.
bool looksLikeProgramStream(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<unsigned char> buffer(65536);
    const size_t got = std::fread(buffer.data(), 1, buffer.size(), f);
    std::fclose(f);

    for (size_t i = 0; i + 3 < got; i++) {
        if (buffer[i] != 0 || buffer[i + 1] != 0 || buffer[i + 2] != 1) continue;
        if (buffer[i + 3] == 0xBA) return true;  // pack header
        if (buffer[i + 3] == 0xB3) return false; // sequence header came first
    }
    return false;
}

bool startVideo(Player& player, const std::string& path, double startMs) {
    stopVideo(player);

    if (looksLikeMpeg2(path)) {
        std::printf("bga: %s is MPEG-2; only MPEG-1 is supported (re-export it)\n", path.c_str());
        return false;
    }

    auto finish = [&](void* handle, int mode, int w, int h) -> bool {
        SDL_Texture* tex = SDL_CreateTexture(player.renderer, SDL_PIXELFORMAT_RGBA32,
                                             SDL_TEXTUREACCESS_STREAMING, w, h);
        if (!tex) {
            if (mode == 2) plm_video_destroy(static_cast<plm_video_t*>(handle));
            else plm_destroy(static_cast<plm_t*>(handle));
            return false;
        }
        player.video = handle;
        player.videoMode = mode;
        player.videoTexture = tex;
        player.videoWidth = w;
        player.videoHeight = h;
        player.videoPixels =
            static_cast<unsigned char*>(std::malloc(static_cast<size_t>(w) * h * 4));
        player.videoStartMs = startMs;
        player.videoPts = 0.0;
        player.videoPath = path;
        player.videoActive = player.videoPixels != nullptr;
        std::printf("bga: video %s (%dx%d, %s)\n", path.c_str(), w, h,
                    mode == 2 ? "elementary" : "program stream");
        return player.videoActive;
    };

    // Program streams go straight to the demuxer: the bare decoder cannot skip
    // pack headers and would paint noise.
    const bool programStream = looksLikeProgramStream(path);

    // 1. Bare video decoder.
    if (!programStream) {
        if (plm_buffer_t* buffer = plm_buffer_create_with_filename(path.c_str())) {
        if (plm_video_t* video = plm_video_create_with_buffer(buffer, 1)) {
                const int w = plm_video_get_width(video);
                const int h = plm_video_get_height(video);
                if (w > 0 && h > 0) return finish(video, 2, w, h);
                plm_video_destroy(video);
            }
        }
    }

    // 2. Program stream demuxer.
    plm_t* plm = plm_create_with_filename(path.c_str());
    if (!plm) return false;
    if (!plm_has_headers(plm) || plm_get_num_video_streams(plm) == 0) {
        plm_destroy(plm);
        return false;
    }
    const int w = static_cast<int>(plm_get_width(plm));
    const int h = static_cast<int>(plm_get_height(plm));
    if (w <= 0 || h <= 0) {
        plm_destroy(plm);
        return false;
    }
    return finish(plm, 1, w, h);
}

// Decodes until the newest frame reaches the chart clock, then uploads it.
// The guard keeps a stalled video from spinning.
void pumpVideo(Player& player, double nowMs) {
    if (!player.videoActive || !player.video || !player.videoTexture) return;
    const double targetSeconds = (nowMs - player.videoStartMs) / 1000.0;

    // Catch-up is bounded in *time*, not frames: a heavy movie that has to be
    // decoded from the start of the song can otherwise block the frame loop for
    // tens of milliseconds, which is what made keysounds drift. Falling behind on
    // the picture is far less noticeable than a stalled chart clock.
    const Uint32 deadline = SDL_GetTicks() + 6;

    plm_frame_t* latest = nullptr;
    for (int guard = 0; guard < 240; guard++) {
        if (guard > 0 && SDL_GetTicks() >= deadline) break;
        plm_frame_t* frame = (player.videoMode == 2)
                                 ? plm_video_decode(static_cast<plm_video_t*>(player.video))
                                 : plm_decode_video(static_cast<plm_t*>(player.video));
        if (!frame) break;
        latest = frame;
        if (frame->time >= targetSeconds) break;
    }
    if (!latest) {
        if (player.videoLoop && !player.videoPath.empty()) {
            const std::string path = player.videoPath;
            startVideo(player, path, nowMs);
            player.videoLoop = true;
        }
        return;
    }
    // A stream may change resolution, and the frame width decides the row stride.
    // Writing with a stale stride both sheared the picture and ran past the buffer.
    if (static_cast<int>(latest->width) != player.videoWidth ||
        static_cast<int>(latest->height) != player.videoHeight) {
        SDL_DestroyTexture(player.videoTexture);
        std::free(player.videoPixels);
        player.videoWidth = static_cast<int>(latest->width);
        player.videoHeight = static_cast<int>(latest->height);
        player.videoTexture =
            SDL_CreateTexture(player.renderer, SDL_PIXELFORMAT_RGBA32,
                              SDL_TEXTUREACCESS_STREAMING, player.videoWidth, player.videoHeight);
        player.videoPixels = static_cast<unsigned char*>(
            std::malloc(static_cast<size_t>(player.videoWidth) * player.videoHeight * 4));
        if (!player.videoTexture || !player.videoPixels) {
            player.videoActive = false;
            return;
        }
        std::printf("bga: video resized to %dx%d\n", player.videoWidth, player.videoHeight);
    }

    player.videoPts = latest->time;
    plm_frame_to_rgba(latest, player.videoPixels, player.videoWidth * 4);
    SDL_UpdateTexture(player.videoTexture, nullptr, player.videoPixels, player.videoWidth * 4);
}

// When a movie starts and from which chart position, which is what a sync
// question comes down to.
void logVideoStart(const char* path, double chartMs, double startMs) {
    std::printf("bga: video %s start=%.0f chart=%.0f lag=%.0f\n", path, startMs, chartMs,
                chartMs - startMs);
}

SDL_Texture* textureFor(Player& player, int bmp, double nowMs) {
    if (!player.chart || bmp <= 0) return nullptr;
    const size_t index = static_cast<size_t>(bmp);
    if (index >= player.chart->bmpPaths.size()) return nullptr;
    const std::string& declared = player.chart->bmpPaths[index];
    if (declared.empty()) return nullptr;
    const std::string path = resolveImage(*player.chart, declared);
    if (path.empty()) return nullptr;

    if (isUnsupportedVideo(path)) {
        // Decoding is out of reach; use the jacket, otherwise a bundled clip.
        if (player.currentBmp != bmp) {
            player.currentBmp = bmp;
            if (player.stage) {
                player.current = player.stage;
                stopVideo(player);
            } else if (!player.videoActive || !player.videoLoop) {
                player.current = nullptr;
                if (!startVideo(player, "romfs:/bga/fallback.mpg", nowMs)) {
#ifdef __SWITCH__
                    std::printf("bga: no fallback clip (romfs:/bga/fallback.mpg)\n");
#endif
                } else {
                    player.videoLoop = true;
                }
            }
        }
        return player.current;
    }

    if (isVideoPath(path)) {
        if (player.currentBmp != bmp || !player.videoActive) {
            player.currentBmp = bmp;
            player.current = nullptr;
            // A chart's movie is authored against the song timeline, even when the
            // first event that selects it is a measure or two in: align it to the
            // chart clock instead of starting it from its own beginning, otherwise
            // everything after that point runs late.
            // Song alignment starts the decode at the offset into the song; event
            // alignment starts it where the event fired, shifted by the offset.
            const double startMs = (player.syncMode == 1) ? (nowMs - player.offsetMs)
                                                          : player.offsetMs;
            if (startVideo(player, path, startMs)) {
                logVideoStart(path.c_str(), nowMs, startMs);
            } else {
                std::printf("bga: cannot decode %s\n", path.c_str());
            }
        }
        return nullptr;  // drawn from videoTexture
    }

    stopVideo(player);
    if (player.currentBmp == bmp && player.current) return player.current;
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

void load(Player& player, const bms::Chart& chart, int syncMode, int offsetMs) {
    shutdown(player);
    player.syncMode = syncMode;
    player.offsetMs = offsetMs;
    player.chart = &chart;
    player.cursor = 0;
    player.current = nullptr;
    player.currentBmp = -1;

    // The player's own cover wins over #STAGEFILE, then the chart's jacket.
    bool haveStage = false;
    {
        const std::string cover = chart.dir + "/_bms_nx_cover.png";
        if (FILE* probe = std::fopen(cover.c_str(), "rb")) {
            std::fclose(probe);
            player.stage = loadTexture(player.renderer, cover);
            haveStage = player.stage != nullptr;
        }
    }
    if (!haveStage && !chart.stageFile.empty()) {
        const std::string path = resolveImage(chart, chart.stageFile);
        if (!path.empty() && !isVideoPath(path)) player.stage = loadTexture(player.renderer, path);
    }
    // Charts with no BGA at all still get something in the BGA area.
    if (chart.bgaEvents.empty() && player.stage == nullptr) {
        if (startVideo(player, "romfs:/bga/fallback.mpg", 0.0)) player.videoLoop = true;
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
        const double at = events[player.cursor].timeMs;
        player.cursor++;
        if (bmp > 0) textureFor(player, bmp, at);
    }
    pumpVideo(player, nowMs);
}

void ensureBackground(Player& player, double nowMs) {
    if (player.stage) {
        player.current = player.stage;
        player.videoActive = false;
        return;
    }
    if (!player.videoActive) {
        if (startVideo(player, "romfs:/bga/fallback.mpg", nowMs)) player.videoLoop = true;
    }
}

void tickVideo(Player& player, double nowMs) { pumpVideo(player, nowMs); }

void draw(Player& player, int x, int y, int w, int h) {
    SDL_Texture* tex = player.videoActive ? player.videoTexture : player.current;
    if (!tex) tex = player.stage;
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

void drawStageCover(Player& player, int x, int y, int w, int h) {
    if (!player.renderer || !player.stage) return;
    int tw = 0, th = 0;
    SDL_QueryTexture(player.stage, nullptr, nullptr, &tw, &th);
    if (tw <= 0 || th <= 0) return;
    // Cover: scale so the smaller axis fills, then centre the crop.
    const double scale = std::max(static_cast<double>(w) / tw, static_cast<double>(h) / th);
    const int dw = static_cast<int>(tw * scale);
    const int dh = static_cast<int>(th * scale);
    SDL_Rect dst{x + (w - dw) / 2, y + (h - dh) / 2, dw, dh};
    SDL_RenderCopy(player.renderer, player.stage, nullptr, &dst);
}

void drawCover(Player& player, int x, int y, int w, int h) {
    SDL_Texture* tex = player.videoActive ? player.videoTexture : player.current;
    if (!tex) tex = player.stage;
    if (!tex) return;
    int tw = 0, th = 0;
    SDL_QueryTexture(tex, nullptr, nullptr, &tw, &th);
    if (tw <= 0 || th <= 0) return;
    // Cover: the larger of the two ratios, so the frame overflows on one axis.
    const double scale = std::max(static_cast<double>(w) / tw, static_cast<double>(h) / th);
    const int dw = static_cast<int>(tw * scale);
    const int dh = static_cast<int>(th * scale);
    SDL_Rect dst{x + (w - dw) / 2, y + (h - dh) / 2, dw, dh};

    // Clip so the overflow cannot paint over anything outside the area.
    SDL_Rect clip{x, y, w, h};
    SDL_RenderSetClipRect(player.renderer, &clip);
    SDL_RenderCopy(player.renderer, tex, nullptr, &dst);
    SDL_RenderSetClipRect(player.renderer, nullptr);
}

bool showingStage(const Player& player) {
    return player.stage != nullptr && !player.videoActive && player.current == player.stage;
}

void shutdown(Player& player) {
    stopVideo(player);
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
