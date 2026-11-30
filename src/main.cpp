// bms-nx — a BMS player for Nintendo Switch homebrew.
//
// Milestone 1 (this file): boots, scans <exe dir>/BMS, lists charts, shows chart
// info. Audio playback and the falling-note playfield land in milestone 2.
//
// Song folder is fixed: sdmc:/switch/bms-nx/BMS (desktop build: ./BMS or argv[1]).

#include <SDL2/SDL.h>

#include <cstdio>
#include <string>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#endif

#include "bms.h"
#include "font.h"

namespace {

constexpr int kWidth = 1280;
constexpr int kHeight = 720;
constexpr int kRowHeight = 52;

#ifdef __SWITCH__
const char* kChartsRoot = "sdmc:/switch/bms-nx/BMS";
#else
const char* kChartsRoot = "BMS";
#endif

struct App {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_GameController* pad = nullptr;

    std::vector<bms::Entry> entries;
    int cursor = 0;
    int scroll = 0;

    bool showInfo = false;
    bms::Chart chart;
    std::string infoError;

    int lastButton = -1;  // last SDL controller button index, shown for diagnostics
    bool running = true;
};

void drawRect(SDL_Renderer* r, int x, int y, int w, int h, Uint8 cr, Uint8 cg, Uint8 cb, Uint8 ca = 255) {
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
    // Font state on screen: if the atlas failed to load everything renders as
    // hollow boxes, and this says why without needing a log.
    const std::string status = std::string("FONT ") + font::statusText();
    font::drawText(app.renderer, kWidth - font::textWidth(status, 1) - 16, kHeight - 30, 1, status,
                   90, 110, 150);
}

void openChart(App& app) {
    app.chart = bms::Chart{};
    app.infoError.clear();
    if (app.entries.empty()) return;
    const bms::Entry& e = app.entries[static_cast<size_t>(app.cursor)];
    std::string err;
    if (!bms::parseFile(e.path, app.chart, err)) {
        app.infoError = err.empty() ? "parse failed" : err;
    }
    app.showInfo = true;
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
        font::drawText(app.renderer, 40, 190, 1, std::string("PUT .BMS FILES IN: ") + kChartsRoot,
                       170, 180, 210);
    }

    for (int i = 0; i < visible; i++) {
        int index = app.scroll + i;
        if (index >= static_cast<int>(app.entries.size())) break;
        const bms::Entry& e = app.entries[static_cast<size_t>(index)];
        int y = 90 + i * kRowHeight;
        bool selected = (index == app.cursor);
        if (selected) drawRect(app.renderer, 8, y - 4, kWidth - 16, kRowHeight - 4, 40, 70, 120, 220);

        char number[16];
        std::snprintf(number, sizeof number, "%03d", index + 1);
        font::drawText(app.renderer, 16, y + 4, 1, number, 120, 140, 180);
        font::drawText(app.renderer, 96, y + 2, 2, e.title, 235, 240, 255);
        if (!e.artist.empty())
            font::drawText(app.renderer, 96, y + 34, 1, e.artist, 150, 170, 200);
    }

    char counter[64];
    std::snprintf(counter, sizeof counter, "%d CHARTS", static_cast<int>(app.entries.size()));
    font::drawText(app.renderer, kWidth - font::textWidth(counter, 1) - 24, 36, 1, counter, 150,
                   200, 230);

    char hint[96];
    std::snprintf(hint, sizeof hint, "UP/DOWN: MOVE   A: OPEN   PLUS: QUIT   BTN:%d",
                  app.lastButton);
    drawFooter(app, hint);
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
        y += 40;
        font::drawText(app.renderer, 40, y, 1, app.infoError, 255, 160, 160);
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
        font::drawText(app.renderer, 40, y, 1, "MILESTONE 2 ADDS THE PLAYFIELD AND AUDIO.",
                       150, 180, 210);
    }

    char hint[64];
    std::snprintf(hint, sizeof hint, "B: BACK   PLUS: QUIT   BTN:%d", app.lastButton);
    drawFooter(app, hint);
}

void handleKey(App& app, SDL_Keycode key) {
    if (key == SDLK_ESCAPE || key == SDLK_q) {
        app.running = false;
        return;
    }
    if (app.showInfo) {
        if (key == SDLK_ESCAPE || key == SDLK_BACKSPACE) app.showInfo = false;
        return;
    }
    if (key == SDLK_UP) {
        if (!app.entries.empty()) app.cursor = (app.cursor + static_cast<int>(app.entries.size()) - 1) %
                                              static_cast<int>(app.entries.size());
    } else if (key == SDLK_DOWN) {
        if (!app.entries.empty()) app.cursor = (app.cursor + 1) % static_cast<int>(app.entries.size());
    } else if (key == SDLK_RETURN || key == SDLK_SPACE) {
        openChart(app);
    }
}

void handlePadButton(App& app, Uint8 button) {
    app.lastButton = static_cast<int>(button);
    if (app.showInfo) {
        if (button == SDL_CONTROLLER_BUTTON_B) app.showInfo = false;
        if (button == SDL_CONTROLLER_BUTTON_A) app.showInfo = false;
        return;
    }
    switch (button) {
        case SDL_CONTROLLER_BUTTON_DPAD_UP:
            if (!app.entries.empty())
                app.cursor = (app.cursor + static_cast<int>(app.entries.size()) - 1) %
                             static_cast<int>(app.entries.size());
            break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
            if (!app.entries.empty())
                app.cursor = (app.cursor + 1) % static_cast<int>(app.entries.size());
            break;
        case SDL_CONTROLLER_BUTTON_A:
        case SDL_CONTROLLER_BUTTON_B:
            // The label hint above should make A the confirm button, but the
            // list screen has no other use for B, so accept it too: a wrong
            // mapping still lets the player open a chart.
            openChart(app);
            break;
        case SDL_CONTROLLER_BUTTON_START:
            break;
        default:
            break;
    }
}

bool init(App& app, const std::string& root) {
#ifdef __SWITCH__
    // romfs:/ only exists after this call; without it the glyph atlas cannot be
    // opened and every character falls back to a placeholder box.
    romfsInit();
#endif
    // Nintendo controllers print A on the right and B at the bottom, the
    // opposite of Xbox. Without this hint SDL maps by position, so pressing the
    // button labelled A arrives as SDL_CONTROLLER_BUTTON_B. Use the labels.
    SDL_SetHint("SDL_GAMECONTROLLER_USE_BUTTON_LABELS", "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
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
    std::string root = (argc > 1) ? argv[1] : kChartsRoot;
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

        if (app.showInfo) renderInfo(app);
        else renderList(app);
        SDL_RenderPresent(app.renderer);
        SDL_Delay(8);
    }

    if (app.pad) SDL_GameControllerClose(app.pad);
    if (app.renderer) SDL_DestroyRenderer(app.renderer);
    if (app.window) SDL_DestroyWindow(app.window);
    SDL_Quit();
#ifdef __SWITCH__
    romfsExit();
#endif
    return 0;
}
