// bms-nx — a BMS player for Nintendo Switch homebrew.
//
// Milestone 2: chart list, chart info, and a play screen that scrolls the
// notefield and plays every keysound (BGM and notes) on the audio clock.
// Pressing keys is not judged yet; that is milestone 3.
//
// Song folder is fixed: sdmc:/switch/bms-nx/BMS (desktop build: ./BMS or argv[1]).

#include <SDL2/SDL.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#endif

#include "audio.h"
#include "bms.h"
#include "font.h"
#include "wav.h"

namespace {

constexpr int kWidth = 1280;
constexpr int kHeight = 720;
constexpr int kRowHeight = 52;
constexpr int kLaneCount = bms::kLaneCount;  // 7 keys + scratch
constexpr int kLaneWidth = 78;
constexpr int kPlayfieldHeight = 560;
constexpr int kJudgeLineY = 640;
constexpr double kPixelsPerMs = 0.42;

#ifdef __SWITCH__
const char* kChartsRoot = "sdmc:/switch/bms-nx/BMS";
#else
const char* kChartsRoot = "BMS";
#endif

enum class Screen { List, Info, Play };

struct PlaySession {
    bms::Chart chart;
    std::vector<wav::Sample> sounds;  // indexed by #WAV id, empty when missing
    size_t cursor = 0;                // next note to trigger
    double zeroMs = 0.0;              // audio position mapped to chart time 0
    double nowMs = 0.0;
    std::string error;
};

struct App {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_GameController* pad = nullptr;

    std::vector<bms::Entry> entries;
    int cursor = 0;
    int scroll = 0;
    int lastButton = -1;

    Screen screen = Screen::List;
    bms::Chart chart;
    std::string infoError;
    PlaySession play;

    bool running = true;
};

void drawRect(SDL_Renderer* r, int x, int y, int w, int h, Uint8 cr, Uint8 cg, Uint8 cb,
              Uint8 ca = 255) {
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, cr, cg, cb, ca);
    SDL_Rect rect{x, y, w, h};
    SDL_RenderFillRect(r, &rect);
}

void drawHeader(App& app, const std::string& title) {
    drawRect(app.renderer, 0, 0, kWidth, 72, 16, 20, 32);
    font::drawText(app.renderer, 24, 20, 2, title, 120, 220, 255);
}

void drawFooter(App& app, const std::string& hint) {
    drawRect(app.renderer, 0, kHeight - 48, kWidth, 48, 16, 20, 32);
    font::drawText(app.renderer, 24, kHeight - 30, 1, hint, 150, 160, 190);
    const std::string status =
        std::string("FONT ") + font::statusText() + "  BTN:" + std::to_string(app.lastButton);
    font::drawText(app.renderer, kWidth - font::textWidth(status, 1) - 16, kHeight - 30, 1, status,
                   90, 110, 150);
}

// ---------------------------------------------------------------- list / info

void openChart(App& app) {
    app.chart = bms::Chart{};
    app.infoError.clear();
    if (app.entries.empty()) return;
    const bms::Entry& e = app.entries[static_cast<size_t>(app.cursor)];
    std::string err;
    if (!bms::parseFile(e.path, app.chart, err)) app.infoError = err.empty() ? "parse failed" : err;
    app.screen = Screen::Info;
}

void renderList(App& app) {
    SDL_SetRenderDrawColor(app.renderer, 8, 10, 18, 255);
    SDL_RenderClear(app.renderer);
    drawHeader(app, "BMS-NX  CHART LIST");

    const int visible = (kHeight - 72 - 48) / kRowHeight;
    if (app.cursor < app.scroll) app.scroll = app.cursor;
    if (app.cursor >= app.scroll + visible) app.scroll = app.cursor - visible + 1;

    if (app.entries.empty()) {
        font::drawText(app.renderer, 40, 130, 2, "NO CHARTS FOUND", 255, 120, 120);
        font::drawText(app.renderer, 40, 190, 1, std::string("PUT BMS FILES IN: ") + kChartsRoot, 170,
                       180, 210);
    }

    for (int i = 0; i < visible; i++) {
        const int index = app.scroll + i;
        if (index >= static_cast<int>(app.entries.size())) break;
        const bms::Entry& e = app.entries[static_cast<size_t>(index)];
        const int y = 90 + i * kRowHeight;
        if (index == app.cursor)
            drawRect(app.renderer, 8, y - 4, kWidth - 16, kRowHeight - 4, 40, 70, 120, 220);
        char number[16];
        std::snprintf(number, sizeof number, "%03d", index + 1);
        font::drawText(app.renderer, 16, y + 4, 1, number, 120, 140, 180);
        font::drawText(app.renderer, 96, y + 2, 2, e.title, 235, 240, 255);
        if (!e.artist.empty()) font::drawText(app.renderer, 96, y + 34, 1, e.artist, 150, 170, 200);
    }

    char counter[64];
    std::snprintf(counter, sizeof counter, "%d CHARTS", static_cast<int>(app.entries.size()));
    font::drawTextAligned(app.renderer, kWidth - 24, 36, 1, font::Align::Right, counter, 150, 200, 230);

    drawFooter(app, "UP/DOWN: MOVE   A: OPEN   PLUS: QUIT");
}

void renderInfo(App& app) {
    SDL_SetRenderDrawColor(app.renderer, 8, 10, 18, 255);
    SDL_RenderClear(app.renderer);
    drawHeader(app, "CHART INFO");

    int y = 100;
    const bms::Entry& e = app.entries[static_cast<size_t>(app.cursor)];
    auto line = [&](const std::string& label, const std::string& value, int size = 2) {
        font::drawText(app.renderer, 40, y + 8, 1, label, 130, 150, 190);
        font::drawText(app.renderer, 300, y, size, value, 235, 240, 255);
        y += 40;
    };

    line("TITLE", e.title, 2);
    line("ARTIST", e.artist.empty() ? std::string("-") : e.artist);
    line("FILE", e.path);

    if (!app.infoError.empty()) {
        y += 12;
        font::drawText(app.renderer, 40, y, 2, "ERROR:", 255, 120, 120);
        font::drawText(app.renderer, 40, y + 40, 1, app.infoError, 255, 160, 160);
    } else {
        char buf[128];
        std::snprintf(buf, sizeof buf, "%d", app.chart.scoredNoteCount);
        line("NOTES", buf);
        std::snprintf(buf, sizeof buf, "%d", static_cast<int>(app.chart.bpm + 0.5));
        line("BPM", buf);
        line("LENGTH", bms::formatTime(app.chart.lengthMs));
        std::snprintf(buf, sizeof buf, "PLAYLEVEL %d   RANK %d", app.chart.playLevel, app.chart.rank);
        line("LEVEL", buf);
        std::snprintf(buf, sizeof buf, "%d / %d", static_cast<int>(app.chart.usedWavs.size()),
                      static_cast<int>(app.chart.wavPaths.size() - 1));
        line("KEYSOUNDS", buf);
        y += 16;
        font::drawText(app.renderer, 40, y, 1, "A: PLAY   (AUTOPLAY, NO JUDGEMENT YET)", 150, 180,
                       210);
    }

    drawFooter(app, "A: PLAY   B: BACK   PLUS: QUIT");
}

// ---------------------------------------------------------------------- play

void stopPlay(App& app) {
    audio::stopAll();
    app.play = PlaySession{};
    app.screen = Screen::Info;
}

bool startPlay(App& app) {
    PlaySession s;
    s.chart = app.chart;
    const size_t wavCount = app.chart.wavPaths.size();
    s.sounds.resize(wavCount);

    int loaded = 0;
    int missing = 0;
    for (size_t id = 1; id < wavCount; id++) {
        const std::string& declared = app.chart.wavPaths[id];
        if (declared.empty()) continue;
        const std::string path = bms::resolveKeysound(app.chart, declared);
        if (path.empty()) {
            missing++;
            std::printf("play: keysound %zu (%s) not found\n", id, declared.c_str());
            continue;
        }
        std::string err;
        if (!wav::load(path, s.sounds[id], err)) {
            missing++;
            std::printf("play: keysound %zu (%s) failed: %s\n", id, path.c_str(), err.c_str());
            continue;
        }
        loaded++;
    }
    std::printf("play: %d keysounds loaded, %d missing\n", loaded, missing);

    // Channel census + note stats, written where the SD card can keep it.
    {
#ifdef __SWITCH__
        const char* logPath = "sdmc:/switch/bms-nx/last-chart.txt";
#else
        const char* logPath = "last-chart.txt";
#endif
        if (FILE* log = std::fopen(logPath, "w")) {
            std::fprintf(log, "title=%s\n", s.chart.title.c_str());
            std::fprintf(log, "notes=%d bgm=%d keysounds=%d/%d\n", s.chart.scoredNoteCount,
                         static_cast<int>(s.chart.notes.size()) - s.chart.scoredNoteCount, loaded,
                         static_cast<int>(s.chart.wavPaths.size() - 1));
            for (const auto& kv : s.chart.channelObjectCounts)
                std::fprintf(log, "channel %s objects=%d\n", kv.first.c_str(), kv.second);
            std::fclose(log);
        }
    }

    if (!audio::init()) {
        s.error = "audio device failed to open";
        app.play = std::move(s);
        app.screen = Screen::Play;
        return false;
    }
    audio::stopAll();
    s.zeroMs = audio::positionMs();
    app.play = std::move(s);
    app.screen = Screen::Play;
    return true;
}

void updatePlay(App& app) {
    PlaySession& p = app.play;
    if (!p.error.empty()) return;
    p.nowMs = audio::positionMs() - p.zeroMs;

    // Trigger every keysound whose time has arrived (BGM included).
    while (p.cursor < p.chart.notes.size() && p.chart.notes[p.cursor].timeMs <= p.nowMs) {
        const bms::Note& n = p.chart.notes[p.cursor];
        if (n.wav > 0 && static_cast<size_t>(n.wav) < p.sounds.size()) {
            const wav::Sample& sample = p.sounds[static_cast<size_t>(n.wav)];
            if (sample.frames > 0)
                audio::trigger(&sample, 1.0f, n.lane == bms::kLaneNone);
        }
        p.cursor++;
    }
}

// One 8 lane field (7 keys + scratch). `laneBase` is 0 for 1P, 8 for 2P.
void drawField(App& app, int left, int laneBase, double nowMs, double windowMs) {
    const int fieldWidth = 8 * kLaneWidth;
    drawRect(app.renderer, left - 6, 72, fieldWidth + 12, kPlayfieldHeight + 72, 14, 18, 28);
    for (int i = 0; i < 8; i++) {
        const int x = left + i * kLaneWidth;
        if (i == 0) drawRect(app.renderer, x, 72, kLaneWidth - 2, kJudgeLineY - 72, 24, 22, 44);
        else drawRect(app.renderer, x, 72, kLaneWidth - 2, kJudgeLineY - 72, 18, 22, 34);
        if (i > 0) drawRect(app.renderer, x - 1, 72, 1, kJudgeLineY - 72, 40, 50, 78, 160);
    }
    drawRect(app.renderer, left, kJudgeLineY, fieldWidth, 4, 255, 90, 120);

    PlaySession& p = app.play;
    for (const bms::Note& n : p.chart.notes) {
        if (n.lane < laneBase || n.lane >= laneBase + 8) continue;
        const double delta = n.timeMs - nowMs;
        if (delta > windowMs) break;  // notes are sorted by time
        if (delta < -200.0) continue;
        const int slot = n.lane - laneBase;
        const int x = left + slot * kLaneWidth + 6;
        const int y = kJudgeLineY - static_cast<int>(delta * kPixelsPerMs) - 10;
        if (y < 72 || y > kJudgeLineY + 8) continue;
        Uint8 r = 120, g = 200, b = 255;
        if (slot == 0) {
            r = 255;
            g = 140;
            b = 120;
        } else if (slot == 7) {
            r = 200;
            g = 220;
            b = 255;
        }
        drawRect(app.renderer, x, y, kLaneWidth - 14, 18, r, g, b);
    }
}

void renderPlay(App& app) {
    PlaySession& p = app.play;
    SDL_SetRenderDrawColor(app.renderer, 6, 8, 14, 255);
    SDL_RenderClear(app.renderer);

    bool doublePlay = false;
    for (const bms::Note& n : p.chart.notes)
        if (n.lane >= 8) {
            doublePlay = true;
            break;
        }

    const double windowMs = static_cast<double>(kJudgeLineY - 72) / kPixelsPerMs;
    if (!p.error.empty()) {
        font::drawText(app.renderer, 40, 200, 2, "PLAYBACK ERROR", 255, 120, 120);
        font::drawText(app.renderer, 40, 250, 1, p.error, 255, 170, 170);
    } else if (doublePlay) {
        // 7+7: 1P on the left half, 2P mirrored on the right.
        drawField(app, 8, 0, p.nowMs, windowMs);
        drawField(app, kWidth / 2 + 8, 8, p.nowMs, windowMs);
    } else {
        drawField(app, (kWidth - 8 * kLaneWidth) / 2, 0, p.nowMs, windowMs);
    }

    drawHeader(app, p.chart.title.empty() ? "PLAY" : p.chart.title);
    char hud[192];
    std::snprintf(hud, sizeof hud, "%s / %s   VOICES %d   DROPPED %d%s",
                  bms::formatTime(p.nowMs).c_str(), bms::formatTime(p.chart.lengthMs).c_str(),
                  audio::activeVoices(), audio::droppedTriggers(), doublePlay ? "   DP" : "");
    font::drawText(app.renderer, 24, 610, 1, hud, 150, 200, 230);
    drawFooter(app, "B/PLUS: STOP   (AUTOPLAY)");
}

// -------------------------------------------------------------------- input

void handleKey(App& app, SDL_Keycode key) {
    if (key == SDLK_ESCAPE) {
        if (app.screen == Screen::Play) stopPlay(app);
        else if (app.screen == Screen::Info) app.screen = Screen::List;
        else app.running = false;
        return;
    }
    if (app.screen == Screen::Play) return;
    if (app.screen == Screen::Info) {
        if (key == SDLK_RETURN || key == SDLK_SPACE) startPlay(app);
        else if (key == SDLK_b || key == SDLK_BACKSPACE) app.screen = Screen::List;
        return;
    }
    if (key == SDLK_UP) {
        if (!app.entries.empty())
            app.cursor = (app.cursor + static_cast<int>(app.entries.size()) - 1) %
                         static_cast<int>(app.entries.size());
    } else if (key == SDLK_DOWN) {
        if (!app.entries.empty())
            app.cursor = (app.cursor + 1) % static_cast<int>(app.entries.size());
    } else if (key == SDLK_RETURN || key == SDLK_SPACE) {
        openChart(app);
    } else if (key == SDLK_q) {
        app.running = false;
    }
}

void handlePadButton(App& app, Uint8 button) {
    app.lastButton = static_cast<int>(button);

    if (app.screen == Screen::Play) {
        if (button == SDL_CONTROLLER_BUTTON_B || button == SDL_CONTROLLER_BUTTON_START) stopPlay(app);
        return;
    }
    if (app.screen == Screen::Info) {
        if (button == SDL_CONTROLLER_BUTTON_A) startPlay(app);
        else if (button == SDL_CONTROLLER_BUTTON_B) app.screen = Screen::List;
        return;
    }
    if (button == SDL_CONTROLLER_BUTTON_DPAD_UP) {
        if (!app.entries.empty())
            app.cursor = (app.cursor + static_cast<int>(app.entries.size()) - 1) %
                         static_cast<int>(app.entries.size());
    } else if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) {
        if (!app.entries.empty())
            app.cursor = (app.cursor + 1) % static_cast<int>(app.entries.size());
    } else if (button == SDL_CONTROLLER_BUTTON_A || button == SDL_CONTROLLER_BUTTON_B) {
        // A opens the chart; B is accepted too because the label hint may not
        // apply on every SDL build.
        openChart(app);
    }
}

bool init(App& app, const std::string& root) {
#ifdef __SWITCH__
    // romfs:/ only exists after this call; without it the glyph atlas cannot be
    // opened and every character falls back to a placeholder box.
    romfsInit();
#endif
    // Nintendo controllers print A on the right and B at the bottom: map by
    // label, not by position.
    SDL_SetHint("SDL_GAMECONTROLLER_USE_BUTTON_LABELS", "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER | SDL_INIT_AUDIO) != 0) {
        std::printf("SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }
    app.window = SDL_CreateWindow("bms-nx", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, kWidth,
                                  kHeight, SDL_WINDOW_SHOWN);
    if (!app.window) {
        std::printf("SDL_CreateWindow failed: %s\n", SDL_GetError());
        return false;
    }
    app.renderer = SDL_CreateRenderer(app.window, -1, SDL_RENDERER_ACCELERATED);
    if (!app.renderer) app.renderer = SDL_CreateRenderer(app.window, -1, SDL_RENDERER_SOFTWARE);
    if (!app.renderer) {
        std::printf("SDL_CreateRenderer failed: %s\n", SDL_GetError());
        return false;
    }
    font::init(app.renderer);

    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (SDL_IsGameController(i)) {
            app.pad = SDL_GameControllerOpen(i);
            if (app.pad) break;
        }
    }

    bms::scanFolder(root, app.entries, 3);
    std::printf("bms-nx: %d charts under %s\n", static_cast<int>(app.entries.size()), root.c_str());
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    App app;
    const std::string root = (argc > 1) ? argv[1] : kChartsRoot;
    if (!init(app, root)) return 1;

    while (app.running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                case SDL_QUIT:
                    app.running = false;
                    break;
                case SDL_KEYDOWN:
                    handleKey(app, event.key.keysym.sym);
                    break;
                case SDL_CONTROLLERBUTTONDOWN:
                    handlePadButton(app, event.cbutton.button);
                    break;
                case SDL_CONTROLLERDEVICEADDED:
                    if (!app.pad) app.pad = SDL_GameControllerOpen(event.cdevice.which);
                    break;
                case SDL_CONTROLLERDEVICEREMOVED:
                    if (app.pad) {
                        SDL_GameControllerClose(app.pad);
                        app.pad = nullptr;
                    }
                    break;
                default:
                    break;
            }
        }

        switch (app.screen) {
            case Screen::List:
                renderList(app);
                break;
            case Screen::Info:
                renderInfo(app);
                break;
            case Screen::Play:
                updatePlay(app);
                renderPlay(app);
                break;
        }
        SDL_RenderPresent(app.renderer);
        SDL_Delay(8);
    }

    audio::shutdown();
    if (app.pad) SDL_GameControllerClose(app.pad);
    if (app.renderer) SDL_DestroyRenderer(app.renderer);
    if (app.window) SDL_DestroyWindow(app.window);
    SDL_Quit();
#ifdef __SWITCH__
    romfsExit();
#endif
    return 0;
}
