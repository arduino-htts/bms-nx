// bms-nx — a BMS player for Nintendo Switch homebrew.
//
// Milestone 2: chart list, chart info, and a play screen that scrolls the
// notefield and plays every keysound (BGM and notes) on the audio clock.
// Pressing keys is not judged yet; that is milestone 3.
//
// Song folder is fixed: sdmc:/switch/bms-nx/BMS (desktop build: ./BMS or argv[1]).

#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdarg>
#include <cstring>
#include <random>
#include <cstdio>
#include <fstream>

#include <dirent.h>
#include <thread>
#include <mutex>
#include <atomic>
#include <list>
#include <sys/stat.h>
#include <string>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#endif

#include "audio.h"
#include "bga.h"
#include "bms.h"
#include "font.h"
#include "judge.h"
#include "keymap.h"
#include "skin.h"
#include "songdb.h"
#include "wav.h"

namespace {

constexpr int kWidth = 1280;
constexpr int kHeight = 720;
constexpr int kRowHeight = 64;
constexpr int kLaneCount = bms::kLaneCount;  // 7 keys + scratch
// Playfield proportions, from the layout sketch: the whole field is 384 px
// wide with a 72 px scratch column on the left and 7 key columns of ~44 px.
constexpr int kFieldWidth = 384;
constexpr int kScratchWidth = 72;
constexpr int kKeyWidth = 44;
constexpr int kFieldMargin = 20;  // distance from the screen edge
constexpr int kLaneWidth = 44;    // kept for the skin default
constexpr int kPlayfieldHeight = 550;
constexpr int kJudgeLineY = 550;
constexpr double kPixelsPerMs = 0.42;

#ifdef __SWITCH__
const char* kChartsRoot = "sdmc:/switch/bms-nx/BMS";
#else
const char* kChartsRoot = "BMS";
#endif

// Actions performed while the screen is black, so the switch itself is unseen.
enum PendingAction { kActionNone = 0, kActionOpenChart = 1, kActionBackToList = 2,
                     kActionReloadJacket = 3, kActionBeginLoad = 4 };

enum class Screen { List, Info, Play, Keys, Loading, Result, Scanning, Skins };

// SDL reports controller *events* by position but names them by the printed
// label, so a hardcoded index never matches the name shown to the player. The
// menu therefore looks its buttons up by name once the pad is open, which keeps
// the hint text and the actual behaviour identical by construction.
struct MenuButtons {
    Uint8 confirm = SDL_CONTROLLER_BUTTON_A;   // open a chart / start playing
    Uint8 back = SDL_CONTROLLER_BUTTON_B;      // go back
    Uint8 assist = SDL_CONTROLLER_BUTTON_X;    // assist line / autoplay
    Uint8 keyConfig = SDL_CONTROLLER_BUTTON_Y; // key config
};

MenuButtons g_menu;

// Declared early: the list and info screens clip their text with it.
std::string fitText(const std::string& text, int scale, int maxWidth);

std::string padName(Uint8 button) {
    const char* name =
        SDL_GameControllerGetStringForButton(static_cast<SDL_GameControllerButton>(button));
    if (!name) return "?";
    const std::string raw(name);
    // SDL names the Switch face buttons the opposite way round to the printed
    // legends, so flip them back before showing anything to the player.
    if (raw == "a") return "B";
    if (raw == "b") return "A";
    if (raw == "x") return "Y";
    if (raw == "y") return "X";
    std::string out = raw;
    for (char& c : out) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return out;
}


struct PlaySession {
    bms::Chart chart;
    std::vector<wav::Sample> sounds;  // indexed by #WAV id, empty when missing
    size_t cursor = 0;                // next BGM event to trigger
    double zeroMs = 0.0;              // audio position mapped to chart time 0
    double nowMs = 0.0;
    double wallMs = 0.0;   // audio clock without stop compensation
    std::string error;

    // Judgement state
    std::vector<std::vector<size_t>> laneNotes;  // note indices per lane, time sorted
    std::vector<size_t> laneCursor;              // first unjudged note per lane
    std::vector<unsigned char> judged;
    // A press plays the note's key sound immediately, whatever the timing; the
    // note itself stays around purely for judging.
    std::vector<unsigned char> soundPlayed;
    bool autoplay = false;
    int combo = 0;
    int maxCombo = 0;
    int exScore = 0;
    double exScoreF = 0.0;  // exact value, so a halved run does not round away
    bool failed = false;   // the gauge emptied during the run
    float gauge = 100.0f;  // 0..100, drawn in the left column of the panel
    // Lanes the chart itself uses: 6 = 5 key + scratch, 8 = 7 key, 16 = DP.
    int laneCount = 8;
    int counts[5] = {0, 0, 0, 0, 0};
    std::string lastJudge;
    double lastJudgeMs = -1.0e9;
    double laneHitMs[bms::kLaneCount] = {0};      // beam: follows the button
    double laneBurstMs[bms::kLaneCount] = {0};    // explosion: follows a hit
    bool laneHeld[bms::kLaneCount] = {false};
    int laneLastWav[bms::kLaneCount] = {0};  // replayed when a lane is pressed empty

    // Lanes that play themselves, and lanes whose notes are not drawn at all.
    bool laneAuto[bms::kLaneCount] = {false};
    bool laneHidden[bms::kLaneCount] = {false};
    int autoOverlay = 0;  // 1 "AUTO PLAY" band, 2 "AUTO" down the scratch lane
    double loggedMs = 0.0;  // last heartbeat
    int autoHits = 0;       // notes judged automatically
    int autoSounds = 0;   // keysounds started by those judgements

    // Integrated scroll: distance travelled is the integral of the speed factor,
    // so a SC change bends the note spacing without touching the timing.
    std::vector<double> scrollTimes;
    std::vector<double> scrollCum;      // travel up to each change
    std::vector<double> scrollFactors;  // factor in force from that change

    // #STOP: the chart clock freezes for a while at each of these points.
    std::vector<std::pair<double, double>> stopWindows;  // {wall start, duration}
    double stopOffsetMs = 0.0;                           // total frozen so far
    // Where each lane was drawn this frame, so effects can be painted on top.
    int laneScreenX[bms::kLaneCount] = {0};
    int laneScreenW[bms::kLaneCount] = {0};
    int laneJudgeY = 0;
    // Switch triggers are digital and some firmware never reports the release,
    // so axis holds expire unless they are refreshed.
    bool laneHeldByAxis[bms::kLaneCount] = {false};
    double laneAxisAt[bms::kLaneCount] = {0.0};
};

struct App {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_GameController* pad = nullptr;

    std::vector<bms::Song> songs;
    int songCursor = 0;   // selected song folder
    int chartCursor = 0;  // selected chart inside that folder
    int scroll = 0;

    // Play options chosen on the detail screen.
    int speedIdx = 2;    // 1.0 .. 3.0
    int randomMode = 0;  // 0 off, 1 mirror, 2 random
    // 0 LIFE (the ez2 style bar), 1 NORMAL (the LR2/IIDX groove bar, pass at 80%
    // when the song ends, red above 80% and blue below), 2 OFF (never fails,
    // never scores). The judgement windows come from the chart's #RANK instead.
    int gaugeMode = 0;
    bool bgaEnabled = true;  // R3 turns the BGA off, leaving the jacket
    // Effects, cycled on the detail screen: 0 OFF, 1 MIRROR, 2 RANDOM,
    // 3 S-RANDOM, 4 FAD1, 5 FAD2, 6 FADE.
    int lastButton = -1;

    Screen screen = Screen::List;
    keymap::Map keys = keymap::defaults();
    skin::Skin skin;
    std::string skinDir;
    std::string skinFile;              // remembers which skin is active
    std::vector<std::string> skinNames;
    int skinCursor = 0;
    bga::Player bgaPlayer;
    bga::Player menuBga;            // fallback clip behind the song list
    SDL_Texture* jacket = nullptr;      // stagefile of the highlighted song
    SDL_Texture* jacketPrev = nullptr;  // the one it is replacing, during a cross-fade
    double jacketFadeStart = 0.0;
    std::string jacketPath;
    int jacketSong = -1;   // which song the jacket was loaded for
    double listScroll = 0.0;        // animated scroll position, in rows
    double chartScroll = 0.0;       // same, for the difficulty list

    // Parsed once per folder so the difficulty screen can show every chart's
    // level, name and artist without re-reading files every frame.
    struct ChartRow {
        std::string title;
        std::string suffix;   // "[SP HYPER]"
        std::string artist;
        std::string diffName; // HYPER
        int level = 0;
        int lanes = 0;        // 5, 7 or 9
        int difficulty = 0;   // 1 BEGINNER .. 5 INSANE, 0 when unset
    };
    std::vector<ChartRow> folderRows;
    std::string folderRowsFor;

    // Startup library scan.
    std::string cachePath;
    std::vector<songdb::Entry> cache;
    std::vector<songdb::Score> scores;

    // Skin sound cues.
    wav::Sample cursorSnd;
    wav::Sample clearSnd;
    wav::Sample failSnd;
    wav::Sample gameoverSnd;
    bool clearLoop = false;
    bool failLoop = false;
    double cueEndMs = 0.0;      // end of a looping clear/fail cue
    int lastCursorSound = -1;   // last row that played the cursor click
    bool cueLooping = false;
    wav::Sample* cueSample = nullptr;  // which cue is repeating
    std::string scorePath;
    std::vector<songdb::Entry> stale;      // charts whose file changed
    std::vector<bms::Entry> foundCharts;   // everything the walk found
    size_t scanIndex = 0;
    int scanRemoved = 0;

    // Loading a song is spread over frames so the progress bar can move.
    struct Loader {
        bms::Chart chart;
        std::vector<wav::Sample> sounds;
        std::vector<size_t> queue;
        size_t cursor = 0;
        bool finished = false;  // the session was built; stop stepping
        int fromCache = 0;      // keysounds served from memory
        // Charts often point several #WAV ids at the same file; decoding it once
        // and copying the sample is much cheaper than reading it again.
        std::map<std::string, size_t> decoded;
        size_t failed = 0;
        double startedMs = 0.0;
        int laneCount = 8;
        std::string error;
    } loader;
    bool preAutoplay = false;  // chosen before a run starts
    bool assistLine = true;    // EZ2 assist line (the note_glow texture)
    // 0 off, 1 AUTO (everything plays itself), 2 A-SCR (scratch only),
    // 3 7to5 (a seven key chart on the five key interface), 4 5ONLY (7to5 plus
    // the scratch playing itself).
    int autoMode = 0;
    int fieldPos = 1;          // 0 left, 1 center, 2 right (ignored by a skin)
    std::string keymapPath;
    int keyCursor = 0;      // selected lane in the key config screen
    int listenLane = -1;    // lane waiting for a key press
    bool listenButton = false;  // waiting for a controller button instead
    bool listenAxis = false;    // waiting for a stick direction
    bms::Chart chart;
    std::string infoError;

    // Screen transition: two shutters close over the screen, the pending action
    // happens behind them, optionally with a banner, then they open again.
    struct Transition {
        enum class Phase { None, In, Hold, Out };
        Phase phase = Phase::None;
        double phaseStart = 0.0;
        int targetScreen = -1;   // -1 leaves the current screen alone
        int banner = 0;          // 0 none, 1 clear, 2 fail, 3 new record
        int kind = 0;            // 1 = shutter, 2 = fade through black
        int action = 0;          // what to do while the screen is covered
    } transition;

    // The play session is cleared before the screen leaves, so the renderer has
    // to know not to touch it in the meantime.
    bool playValid = false;

    // Result screen payload.
    struct Result {
        std::string title;
        int exScore = 0;
    double exScoreF = 0.0;  // exact value, so a halved run does not round away
        int counts[5] = {0, 0, 0, 0, 0};
        int maxCombo = 0;
        double accuracy = 0.0;
        bool failed = false;
        std::string artist;
        std::string diffName;
        int level = 0;
        int difficulty = 0;
        int rank = 2;   // #RANK the chart declared
        int gauge = 0;  // bar the run used
    } result;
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

// Menu artwork behind a screen, dimmed so text stays readable.
void drawMenuBackground(App& app, SDL_Texture* texture, unsigned char dim) {
    if (!app.skin.loaded || !texture) return;
    skin::draw(app.renderer, texture, skin::Rect{0, 0, kWidth, kHeight});
    if (dim > 0) drawRect(app.renderer, 0, 0, kWidth, kHeight, 0, 0, 0, dim);
}

void drawHeader(App& app, const std::string& title) {
    drawRect(app.renderer, 0, 0, kWidth, 72, 16, 20, 32);
    font::drawText(app.renderer, 24, 20, 2, title, 120, 220, 255);
}

void drawFooter(App& app, const std::string& hint) {
    drawRect(app.renderer, 0, kHeight - 48, kWidth, 48, 16, 20, 32);
    // The hint used to collide with the debug status on the right; the status is
    // gone now (the font atlas is long proven) and the hint is clipped to fit.
    font::drawText(app.renderer, 24, kHeight - 30, 1, hint, 150, 160, 190);
}

// ---------------------------------------------------------------- list / info

const bms::Song* currentSong(const App& app) {
    if (app.songs.empty()) return nullptr;
    const size_t i = static_cast<size_t>(app.songCursor);
    return i < app.songs.size() ? &app.songs[i] : nullptr;
}

const bms::Entry* currentEntry(const App& app) {
    const bms::Song* song = currentSong(app);
    if (!song || song->charts.empty()) return nullptr;
    const size_t i = static_cast<size_t>(app.chartCursor);
    return i < song->charts.size() ? &song->charts[i] : nullptr;
}

double speedFactor(const App& app) {
    static const double kSpeeds[] = {1.0, 1.5, 2.0, 2.5, 3.0};
    const int idx = (app.speedIdx < 0) ? 0 : (app.speedIdx > 4 ? 4 : app.speedIdx);
    return kSpeeds[idx];
}

const char* effectName(int mode) {
    switch (mode) {
        case 1: return "MIRROR";
        case 2: return "RANDOM";
        case 3: return "S-RANDOM";
        case 4: return "FAD1";
        case 5: return "FAD2";
        case 6: return "FADE";
        case 7: return "FOG1";
        case 8: return "FOG2";
        case 9: return "FOG3";
        default: return "OFF";
    }
}

const char* effectShortName(int mode) {
    switch (mode) {
        case 1: return "MIR";
        case 2: return "RAN";
        case 3: return "SRAN";
        case 4: return "FAD1";
        case 5: return "FAD2";
        case 6: return "FADE";
        case 7: return "FOG1";
        case 8: return "FOG2";
        case 9: return "FOG3";
        default: return "OFF";
    }
}

// 0 LIFE (ez2 style), 1 NORMAL (LR2/IIDX groove bar), 2 OFF (never fails).
const char* gaugeName(int mode) {
    switch (mode) {
        case 1: return "NORMAL";
        case 2: return "OFF";
        default: return "LIFE";
    }
}

void gaugeColorOf(int mode, Uint8& r, Uint8& g, Uint8& b) {
    if (mode == 1) {
        r = 0x00; g = 0xED; b = 0xF6;  // #00EDF6
    } else if (mode == 2) {
        r = 0x70; g = 0x70; b = 0x70;  // #707070
    } else {
        r = 0x00; g = 0xEC; b = 0xBD;  // #00ECBD
    }
}

// Green through blue to red as the chart's #RANK gets stricter.
void judgeColorOf(int rank, Uint8& r, Uint8& g, Uint8& b) {
    if (rank >= 3) {
        r = 0x4C; g = 0xE0; b = 0x6A;
    } else if (rank <= 1) {
        r = 0xF2; g = 0x4B; b = 0x4B;
    } else {
        r = 0x4B; g = 0x9B; b = 0xF2;
    }
}

void openChart(App& app) {
    app.chart = bms::Chart{};
    app.infoError.clear();
    const bms::Entry* entry = currentEntry(app);
    if (!entry) return;
    const bms::Entry& e = *entry;
    std::string err;
    if (!bms::parseFile(e.path, app.chart, err)) app.infoError = err.empty() ? "parse failed" : err;
    app.screen = Screen::Info;
}

// ------------------------------------------------------------------- key config

std::string keyName(int scancode) {
    if (scancode == keymap::kNoKey) return "-";
    const char* n = SDL_GetScancodeName(static_cast<SDL_Scancode>(scancode));
    return (n && *n) ? std::string(n) : std::string("?");
}

// Trigger axes (SDL reports ZL/ZR as axes, not buttons) and stick directions.
std::string axisName(int axis, int dir) {
    const char* arrow = (dir < 0) ? "-" : "+";
    switch (axis) {
        case 4: return "ZR";  // trigger right
        case 5: return "ZL";  // trigger left
        case 0: return std::string("LS") + arrow;  // left stick X
        case 1: return std::string("LS") + (dir < 0 ? "^" : "v");
        case 2: return std::string("RS") + arrow;
        case 3: return std::string("RS") + (dir < 0 ? "^" : "v");
        default: return "A" + std::to_string(axis) + arrow;
    }
}

std::string buttonName(int button) {
    if (button < 0) return "-";
    const char* n = SDL_GameControllerGetStringForButton(static_cast<SDL_GameControllerButton>(button));
    return (n && *n) ? std::string(n) : std::string("?");
}

void saveKeymap(App& app) {
    std::string err;
    if (!keymap::save(app.keymapPath, app.keys, err)) std::printf("keymap: %s\n", err.c_str());
}

void renderKeys(App& app) {
    const keymap::Set& set = keymap::activeSet(app.keys);
    const int layout = keymap::layoutOf(app.keys);
    SDL_SetRenderDrawColor(app.renderer, 8, 10, 18, 255);
    SDL_RenderClear(app.renderer);
    drawHeader(app, "KEY CONFIG");

    font::drawText(app.renderer, 40, 88, 1, "LANE", 130, 150, 190);
    font::drawText(app.renderer, 200, 88, 1, "KEYBOARD", 130, 150, 190);
    font::drawText(app.renderer, 560, 88, 1, "CONTROLLER", 130, 150, 190);
    font::drawText(app.renderer, 760, 88, 1, "STICK", 130, 150, 190);
    font::drawText(app.renderer, 900, 88, 1, std::string("LAYOUT ") + std::to_string(layout) + "K",
                   130, 150, 190);

    int rows = keymap::kLanes;
    if (layout == 5) rows = 6;        // scratch + 5 keys
    else if (layout == 7) rows = 8;   // scratch + 7 keys
    else if (layout == 9) rows = 10;  // scratch + 9 keys
    for (int i = 0; i < rows; i++) {
        const int y = 116 + i * 30;
        if (i == app.keyCursor) drawRect(app.renderer, 8, y - 4, kWidth - 16, 28, 40, 70, 120, 220);
        const std::string label =
            (i == 0) ? "1P SCRATCH" : (i == 8) ? "2P SCRATCH"
                     : (i < 8) ? ("1P KEY " + std::to_string(i)) : ("2P KEY " + std::to_string(i - 8));
        font::drawText(app.renderer, 40, y, 1, label, 220, 230, 250);
        const bool listeningKey = (app.listenLane == i && !app.listenButton && !app.listenAxis);
        const bool listeningBtn = (app.listenLane == i && app.listenButton);
        const bool listeningAxis = (app.listenLane == i && app.listenAxis);

        std::string keys;
        for (int j = 0; j < set.keyCount[i]; j++) {
            if (!keys.empty()) keys += " ";
            keys += keyName(set.keys[i][j]);
        }
        std::string buttons;
        for (int j = 0; j < set.buttonCount[i]; j++) {
            if (!buttons.empty()) buttons += " ";
            buttons += buttonName(keymap::displayButton(app.keys, set.buttons[i][j]));
        }
        std::string axes;
        for (int j = 0; j < set.axisCount[i]; j++) {
            if (!axes.empty()) axes += " ";
            axes += axisName(set.axes[i][j], set.axisDirs[i][j]);
        }
        if (keys.empty()) keys = "-";
        if (buttons.empty()) buttons = "-";
        if (axes.empty()) axes = "-";

        font::drawText(app.renderer, 200, y, 1,
                       listeningKey ? std::string("<PRESS A KEY>") : keys,
                       listeningKey ? 255 : 200, listeningKey ? 220 : 220,
                       listeningKey ? 120 : 240);
        font::drawText(app.renderer, 520, y, 1,
                       listeningBtn ? std::string("<PRESS A BUTTON>") : buttons,
                       listeningBtn ? 255 : 200, listeningBtn ? 220 : 220,
                       listeningBtn ? 120 : 240);
        font::drawText(app.renderer, 760, y, 1, listeningAxis ? std::string("<MOVE A STICK>") : axes,
                       listeningAxis ? 255 : 190, listeningAxis ? 220 : 190,
                       listeningAxis ? 120 : 220);
    }

    font::drawText(app.renderer, 40, 620, 1,
                   std::string("PAD ORDER: ") + (app.keys.padLabels ? "LABELS (A ON RIGHT)"
                                                                   : "POSITIONAL (BOTTOM FIRST)"),
                   200, 210, 240);
    drawFooter(app,
               "A: Order   B: Keyboard   X: Controller   Y: Clear   +: Save   L: Layout");
}

// Loads the jacket of whichever song is highlighted; parses one chart and only
// when the selection actually moves.
double nowMs();

void beginLoad(App& app);

void updateListArtwork(App& app) {
    // Parsing a chart to find #STAGEFILE is not free, so only do it when the
    // selection actually moves; doing it per frame was why this screen felt
    // heavier than the detail screen.
    if (app.jacketSong == app.songCursor) return;
    app.jacketSong = app.songCursor;

    const bms::Song* song = currentSong(app);
    std::string wanted;
    if (song) {
        // A cover the player dropped into the folder always wins.
        const std::string cover = song->folder + "/_bms_nx_cover.png";
        if (FILE* probe = std::fopen(cover.c_str(), "rb")) {
            std::fclose(probe);
            wanted = cover;
        }
    }
    if (wanted.empty() && song && !song->charts.empty()) {
        std::string err;
        bms::Chart probe;
        if (bms::parseFile(song->charts.front().path, probe, err) && !probe.stageFile.empty())
            wanted = bms::resolveKeysound(probe, probe.stageFile);
    }
    if (wanted == app.jacketPath) return;

    // Keep the outgoing artwork for a moment so the two can cross-fade; the song
    // list blends between jackets instead of cutting or going through black.
    if (app.jacketPrev) {
        SDL_DestroyTexture(app.jacketPrev);
        app.jacketPrev = nullptr;
    }
    app.jacketPrev = app.jacket;
    app.jacket = nullptr;
    app.jacketFadeStart = nowMs();

    app.jacketPath = wanted;
    if (!wanted.empty()) app.jacket = skin::loadImage(app.renderer, wanted);
}

// Re-reads a slice of the changed charts per frame so the progress bar moves.
void stepScan(App& app) {
    constexpr size_t kPerFrame = 8;
    const Uint32 deadline = SDL_GetTicks() + 10;
    while (app.scanIndex < app.stale.size()) {
        songdb::Entry& entry = app.stale[app.scanIndex];
        songdb::probe(entry.path, entry);
        app.scanIndex++;
        if ((app.scanIndex % kPerFrame) == 0 && SDL_GetTicks() >= deadline) break;
    }
    if (app.scanIndex < app.stale.size()) return;

    // Merge: keep cached rows whose file still exists, replace/add the stale ones.
    std::map<std::string, const songdb::Entry*> fresh;
    for (const songdb::Entry& e : app.stale) fresh[e.path] = &e;

    std::vector<songdb::Entry> merged;
    std::map<std::string, bool> seen;
    for (const bms::Entry& f : app.foundCharts) {
        const auto it = fresh.find(f.path);
        if (it != fresh.end()) {
            merged.push_back(*it->second);
        } else {
            for (const songdb::Entry& e : app.cache) {
                if (e.path == f.path) {
                    merged.push_back(e);
                    break;
                }
            }
        }
        seen[f.path] = true;
    }
    (void)seen;

    app.cache.swap(merged);
    songdb::save(app.cachePath, app.cache);

    std::vector<bms::Entry> charts;
    charts.reserve(app.cache.size());
    for (const songdb::Entry& e : app.cache) {
        if (e.lanes == 0) continue;
        bms::Entry entry;
        entry.path = e.path;
        entry.title = e.title;
        entry.artist = e.artist;
        charts.push_back(std::move(entry));
    }
    bms::groupSongs(std::move(charts), app.songs);
    std::printf("bms-nx: %d songs after the scan (cache saved)\n",
                static_cast<int>(app.songs.size()));
    app.screen = Screen::List;
}

void renderScanning(App& app) {
    SDL_SetRenderDrawColor(app.renderer, 6, 8, 14, 255);
    SDL_RenderClear(app.renderer);
    if (app.skin.loaded && app.skin.defBg)
        skin::draw(app.renderer, app.skin.defBg, skin::Rect{0, 0, kWidth, kHeight});

    font::drawText(app.renderer, 40, kHeight / 2 - 60, 2, "SCANNING LIBRARY", 235, 240, 255);

    const size_t total = app.stale.empty() ? 1 : app.stale.size();
    const double progress =
        static_cast<double>(app.scanIndex) / static_cast<double>(total);
    constexpr int kBarH = 10;
    const int barY = kHeight - kBarH;
    drawRect(app.renderer, 0, barY, kWidth, kBarH, 24, 28, 40);
    drawRect(app.renderer, 0, barY, static_cast<int>(kWidth * progress), kBarH, 120, 200, 255);

    char line[96];
    std::snprintf(line, sizeof line, "%d / %d", static_cast<int>(app.scanIndex),
                  static_cast<int>(app.stale.size()));
    font::drawText(app.renderer, 40, kHeight / 2 - 10, 1, line, 150, 190, 220);
}

// Version of the bundled skin. Bump this whenever romfs/skins/default changes;
// the SD copy is replaced when the numbers differ.
// Appends to a log next to the NRO as well as stdout: on the console stdout goes
// nowhere unless nxlink is attached, which makes audio problems invisible.
void logLine(const char* fmt, ...) {
    char buffer[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof buffer, fmt, args);
    va_end(args);
    std::printf("%s\n", buffer);
#ifdef __SWITCH__
    const char* path = "sdmc:/switch/bms-nx/bms-nx.log";
#else
    const char* path = "bms-nx.log";
#endif
    if (FILE* f = std::fopen(path, "a")) {
        std::fprintf(f, "%s\n", buffer);
        std::fclose(f);
    }
}

constexpr const char* kSkinVersion = "26";

// Copies the bundled skin to the SD card before anything reads it, otherwise the
// first launch after a skin update loads the previous copy (and its sound paths,
// which is why the menu music would be missing exactly once).
void syncBundledSkin() {
#ifndef __SWITCH__
    return;  // the bundled copy only exists on the console
#else
    // The bundled skin is refreshed whenever its version changes, not just on the
    // first run: otherwise a fixed asset never reaches an SD card that already
    // holds the old copy.
    const std::string target = "sdmc:/switch/bms-nx/skins/default/";
    const char* version = kSkinVersion;
    bool needsCopy = false;
    if (FILE* probe = std::fopen((target + "skin.ini").c_str(), "rb")) {
        std::fclose(probe);
        std::ifstream versionFile(target + "version.txt");
        std::string have;
        std::getline(versionFile, have);
        while (!have.empty() && (have.back() == '\r' || have.back() == ' ')) have.pop_back();
        needsCopy = (have != version);
    } else {
        needsCopy = true;
    }

    if (needsCopy) {
        mkdir("sdmc:/switch/bms-nx/skins", 0777);
        mkdir(target.c_str(), 0777);
        int copied = 0;
        if (DIR* dir = opendir("romfs:/skins/default")) {
            while (struct dirent* entry = readdir(dir)) {
                const std::string name = entry->d_name;
                if (name == "." || name == "..") continue;
                const std::string from = "romfs:/skins/default/" + name;
                struct stat info{};
                if (stat(from.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) continue;
                FILE* src = std::fopen(from.c_str(), "rb");
                if (!src) continue;
                FILE* dst = std::fopen((target + name).c_str(), "wb");
                if (dst) {
                    char buffer[4096];
                    size_t n = 0;
                    while ((n = std::fread(buffer, 1, sizeof buffer, src)) > 0)
                        std::fwrite(buffer, 1, n, dst);
                    std::fclose(dst);
                    copied++;
                }
                std::fclose(src);
            }
            closedir(dir);
        }
        if (FILE* vf = std::fopen((target + "version.txt").c_str(), "wb")) {
            std::fprintf(vf, "%s\n", version);
            std::fclose(vf);
        }
        std::printf("skin: copied %d bundled files to the SD card (version %s)\n", copied, version);
    }
#endif
}

// Every directory under the skin root is a candidate skin.
void refreshSkinNames(App& app) {
    app.skinNames.clear();
    DIR* dir = opendir(app.skinDir.c_str());
    if (!dir) return;
    while (dirent* entry = readdir(dir)) {
        const std::string name = entry->d_name;
        if (name.empty() || name[0] == '.') continue;
        const std::string path = app.skinDir + name + "/skin.ini";
        if (FILE* f = std::fopen(path.c_str(), "rb")) {
            std::fclose(f);
            app.skinNames.push_back(name);
        }
    }
    closedir(dir);
    std::sort(app.skinNames.begin(), app.skinNames.end());
}

// Applies the highlighted skin and remembers it for the next launch.
bool applySkin(App& app, const std::string& name) {
    std::string err;
    skin::unload(app.skin);
    if (!skin::load(app.renderer, app.skinDir + name, app.skin, err)) {
        std::printf("skin: %s\n", err.c_str());
        return false;
    }
    std::ofstream out(app.skinFile, std::ios::trunc);
    if (out) out << name << "\n";
    std::printf("skin: switched to %s\n", name.c_str());
    return true;
}

void renderSkins(App& app) {
    SDL_SetRenderDrawColor(app.renderer, 8, 10, 18, 255);
    SDL_RenderClear(app.renderer);
    if (app.skin.loaded && app.skin.defBg)
        skin::draw(app.renderer, app.skin.defBg, skin::Rect{0, 0, kWidth, kHeight});
    drawHeader(app, "SKIN SELECT");

    constexpr int kRowH = 46;
    const int visible = (kHeight - 140) / kRowH;
    if (app.skinCursor < app.scroll) app.scroll = app.skinCursor;
    if (app.skinCursor >= app.scroll + visible) app.scroll = app.skinCursor - visible + 1;

    for (int i = 0; i < visible; i++) {
        const int index = app.scroll + i;
        if (index >= static_cast<int>(app.skinNames.size())) break;
        const int y = 110 + i * kRowH;
        const bool selected = (index == app.skinCursor);
        if (selected) drawRect(app.renderer, 60, y - 6, kWidth - 120, kRowH - 8, 40, 70, 120, 220);
        font::drawText(app.renderer, 80, y, 2, fitText(app.skinNames[static_cast<size_t>(index)], 2,
                                                       kWidth - 160),
                       selected ? 255 : 170, selected ? 255 : 180, 255);
    }

    drawFooter(app, "UP/DOWN: CHOOSE   " + padName(g_menu.confirm) + ": APPLY   " +
                       padName(g_menu.back) + ": BACK");
}

constexpr double kGateInMs = 320.0;
constexpr double kGateHoldMs = 700.0;
constexpr double kGateOutMs = 320.0;
constexpr double kBlackMs = 180.0;

double nowMs() { return static_cast<double>(SDL_GetTicks()); }

// Shutters with a banner: the end of a song, and leaving the result screen.
void startShutter(App& app, int targetScreen, int banner) {
    App::Transition& t = app.transition;
    t.kind = 1;
    t.phase = App::Transition::Phase::Out;
    t.phaseStart = nowMs();
    t.targetScreen = targetScreen;
    t.banner = banner;
    t.action = kActionNone;
}

// Fade out to black, perform the change, fade back in. This is the transition
// for every ordinary screen change, including swapping the song artwork.
void startBlackFade(App& app, int targetScreen, int action) {
    App::Transition& t = app.transition;
    t.kind = 2;
    t.phase = App::Transition::Phase::Out;
    t.phaseStart = nowMs();
    t.targetScreen = targetScreen;
    t.banner = 0;
    t.action = action;
}

// Fade in from black without a fade out first (used when play begins).
void fadeIn(App& app) {
    App::Transition& t = app.transition;
    t.kind = 2;
    t.phase = App::Transition::Phase::In;
    t.phaseStart = nowMs();
    t.targetScreen = -1;
    t.banner = 0;
    t.action = kActionNone;
}

double gateProgress(const App& app) {
    const App::Transition& t = app.transition;
    const double age = nowMs() - t.phaseStart;
    switch (t.phase) {
        case App::Transition::Phase::Out:
            return std::min(1.0, age / kGateOutMs);  // closing
        case App::Transition::Phase::In:
            return 1.0 - std::min(1.0, age / kGateOutMs);
        case App::Transition::Phase::Hold:
            return 1.0;
        default:
            return 0.0;
    }
}

// 1 = fully black.
double blackProgress(const App& app) {
    const App::Transition& t = app.transition;
    const double age = nowMs() - t.phaseStart;
    switch (t.phase) {
        case App::Transition::Phase::Out:
            return std::min(1.0, age / kBlackMs);
        case App::Transition::Phase::In:
            return 1.0 - std::min(1.0, age / kBlackMs);
        default:
            return 0.0;
    }
}

void applyPending(App& app) {
    App::Transition& t = app.transition;
    if (t.targetScreen >= 0) app.screen = static_cast<Screen>(t.targetScreen);
    switch (t.action) {
        case kActionOpenChart: openChart(app); break;
        case kActionBackToList: app.screen = Screen::List; break;
        case kActionReloadJacket: app.jacketSong = -1; break;  // reload at black
        case kActionBeginLoad: beginLoad(app); break;
        default: break;
    }
    t.action = kActionNone;
    t.targetScreen = -1;
}

void updateTransition(App& app) {
    App::Transition& t = app.transition;
    if (t.phase == App::Transition::Phase::None) return;
    const double age = nowMs() - t.phaseStart;

    if (t.kind == 2) {  // black fade
        if (t.phase == App::Transition::Phase::Out && age >= kBlackMs) {
            applyPending(app);
            t.phase = App::Transition::Phase::In;
            t.phaseStart = nowMs();
        } else if (t.phase == App::Transition::Phase::In && age >= kBlackMs) {
            t.phase = App::Transition::Phase::None;
        }
        return;
    }

    // Shutters.
    if (t.phase == App::Transition::Phase::Out && age >= kGateOutMs) {
        applyPending(app);
        t.phase = (t.banner != 0) ? App::Transition::Phase::Hold : App::Transition::Phase::In;
        t.phaseStart = nowMs();
        return;
    }
    if (t.phase == App::Transition::Phase::Hold && age >= kGateHoldMs) {
        t.phase = App::Transition::Phase::In;
        t.phaseStart = nowMs();
        return;
    }
    if (t.phase == App::Transition::Phase::In && age >= kGateInMs) {
        t.phase = App::Transition::Phase::None;
        t.banner = 0;
    }
}

void renderTransition(App& app) {
    App::Transition& t = app.transition;
    if (t.phase == App::Transition::Phase::None) return;

    if (t.kind == 2) {
        const Uint8 alpha = static_cast<Uint8>(255.0 * blackProgress(app));
        if (alpha > 0) drawRect(app.renderer, 0, 0, kWidth, kHeight, 0, 0, 0, alpha);
        return;
    }

    const double closed = gateProgress(app);  // 1 = shut
    const int offset = static_cast<int>((1.0 - closed) * kHeight);

    if (app.skin.loaded && app.skin.gateTop)
        skin::draw(app.renderer, app.skin.gateTop, skin::Rect{0, -offset, kWidth, kHeight});
    if (app.skin.loaded && app.skin.gateBottom)
        skin::draw(app.renderer, app.skin.gateBottom, skin::Rect{0, offset, kWidth, kHeight});
    if (!app.skin.loaded || !app.skin.gateTop) {
        drawRect(app.renderer, 0, -offset, kWidth, kHeight, 8, 10, 18);
        drawRect(app.renderer, 0, offset, kWidth, kHeight, 8, 10, 18);
    }

    if (t.banner != 0 && t.phase == App::Transition::Phase::Hold) {
        SDL_Texture* banner = nullptr;
        if (app.skin.loaded) {
            banner = (t.banner == 1) ? app.skin.clearText
                                      : (t.banner == 2 ? app.skin.failText : app.skin.recordText);
        }
        if (banner) {
            const double age = nowMs() - t.phaseStart;
            const double fadeInK = std::min(1.0, age / 180.0);
            const double fadeOutK = std::min(1.0, std::max(0.0, (kGateHoldMs - age) / 180.0));
            const Uint8 alpha = static_cast<Uint8>(255.0 * std::min(fadeInK, fadeOutK));
            int tw = 0, th = 0;
            SDL_QueryTexture(banner, nullptr, nullptr, &tw, &th);
            if (tw > 0 && th > 0)
                skin::draw(app.renderer, banner,
                           skin::Rect{(kWidth - tw) / 2, (kHeight - th) / 2, tw, th}, 255, 255, 255,
                           alpha);
        }
    }
}

double sampleMs(const wav::Sample& sample) {
    return sample.frames > 0 ? 1000.0 * static_cast<double>(sample.frames) / 44100.0 : 0.0;
}


void playCue(App& app, wav::Sample& sample, bool loop) {
    app.cueSample = &sample;
    app.cueLooping = loop && sampleMs(sample) > 0.0;
    app.cueEndMs = app.cueLooping ? nowMs() + sampleMs(sample) : 0.0;
    if (sampleMs(sample) <= 0.0) return;
    audio::trigger(&sample, 1.0f, true);
}


void updateCue(App& app) {
    if (!app.cueLooping || app.cueSample == nullptr || app.cueEndMs <= 0.0) return;
    if (nowMs() < app.cueEndMs) return;
    // Restart the very same cue, not whichever one happens to exist.
    if (sampleMs(*app.cueSample) <= 0.0) {
        app.cueLooping = false;
        return;
    }
    audio::trigger(app.cueSample, 1.0f, true);
    app.cueEndMs = nowMs() + sampleMs(*app.cueSample);
}


void drawScrollBar(App& app, int cursor, int total) {
    if (!app.skin.loaded || total <= 1) return;
    const int x = app.skin.scrollX;
    const int y = app.skin.scrollY;
    const int w = app.skin.scrollW;
    const int h = app.skin.scrollH;
    if (w <= 0 || h <= 0) return;

    drawRect(app.renderer, x, y, w, h, 255, 255, 255, 34);
    const int thumbH = std::max(24, h * std::max(1, total / 8) / std::max(1, total));
    const double ratio = (total > 1) ? static_cast<double>(cursor) / (total - 1) : 0.0;
    const int thumbY = y + static_cast<int>((h - thumbH) * ratio);
    drawRect(app.renderer, x, thumbY, w, thumbH, 120, 200, 255, 210);
}



void renderList(App& app) {
    SDL_SetRenderDrawColor(app.renderer, 0, 0, 0, 255);
    SDL_RenderClear(app.renderer);

    // 1. static skin backdrop, or the clip when the skin has none.
    if (app.skin.loaded && app.skin.defBg)
        skin::draw(app.renderer, app.skin.defBg, skin::Rect{0, 0, kWidth, kHeight});
    else
        bga::drawCover(app.menuBga, 0, 0, kWidth, kHeight);

    // 2. the highlighted song's jacket, full screen, cross-fading when the
    // selection moves: the old artwork stays underneath while the new one fades
    // in over it.
    constexpr double kJacketFadeMs = 160.0;
    if (app.jacketPrev) {
        const double age = nowMs() - app.jacketFadeStart;
        if (age >= kJacketFadeMs) {
            SDL_DestroyTexture(app.jacketPrev);
            app.jacketPrev = nullptr;
        } else {
            skin::draw(app.renderer, app.jacketPrev, skin::Rect{0, 0, kWidth, kHeight});
        }
    }
    if (app.jacket) {
        Uint8 alpha = 255;
        if (app.jacketPrev) {
            const double k = std::min(1.0, (nowMs() - app.jacketFadeStart) / kJacketFadeMs);
            alpha = static_cast<Uint8>(255.0 * k);
        }
        skin::draw(app.renderer, app.jacket, skin::Rect{0, 0, kWidth, kHeight}, 255, 255, 255,
                   alpha);
    }

    // 3. list panel artwork.
    if (app.skin.loaded && app.skin.selectSong)
        skin::draw(app.renderer, app.skin.selectSong, skin::Rect{0, 0, kWidth, kHeight});

    // 4. song names, scrolling toward the centred row one line at a time.
    constexpr int kListX = 772;
    constexpr int kRowH = 52;
    constexpr int kCenterY = 300;  // the highlighted row sits on the banner
    const double target = static_cast<double>(app.songCursor);
    app.listScroll += (target - app.listScroll) * 0.18;

    const int count = static_cast<int>(app.songs.size());
    const int first = static_cast<int>(app.listScroll) - 6;
    for (int i = first; i <= static_cast<int>(app.listScroll) + 6; i++) {
        if (i < 0 || i >= count) continue;
        const int y = kCenterY + static_cast<int>((i - app.listScroll) * kRowH);
        if (y < -kRowH || y > kHeight) continue;
        const bms::Song& song = app.songs[static_cast<size_t>(i)];
        if (i == app.songCursor) continue;  // the selected row is the banner block
        font::drawText(app.renderer, kListX, y, 1, fitText(song.title, 1, 470), 225, 230, 240);
    }

    const bms::Song* song = currentSong(app);
    if (song) {
        font::drawText(app.renderer, kListX, kCenterY - 18, 1, fitText(song->title, 1, 470), 255,
                       255, 255);
        if (!song->artist.empty())
            font::drawText(app.renderer, kListX, kCenterY + 14, 1, fitText(song->artist, 1, 470),
                           200, 210, 230);
    }

    drawScrollBar(app, app.songCursor, count);

    // 6. frame artwork on top; it already carries the button hints.
    if (app.skin.loaded && app.skin.selectFrame)
        skin::draw(app.renderer, app.skin.selectFrame, skin::Rect{0, 0, kWidth, kHeight});

    if (!app.skin.loaded || !app.skin.selectFrame) {
        char counter[64];
        std::snprintf(counter, sizeof counter, "%d SONGS", count);
        font::drawTextAligned(app.renderer, kWidth - 24, 24, 1, font::Align::Right, counter, 150, 200,
                              230);
        drawFooter(app, "UP/DOWN: MOVE   " + padName(g_menu.confirm) + ": OPEN   PLUS: QUIT");
    }

    if (app.songs.empty()) {
        font::drawText(app.renderer, 40, 300, 2, "NO SONGS FOUND", 255, 120, 120);
        font::drawText(app.renderer, 40, 350, 1, std::string("PUT BMS FILES IN: ") + kChartsRoot, 170,
                       180, 210);
    }
}

const char* difficultyName(int difficulty) {
    switch (difficulty) {
        case 1: return "BEGINNER";
        case 2: return "NORMAL";
        case 3: return "HYPER";
        case 4: return "ANOTHER";
        case 5: return "INSANE";
        default: return "";
    }
}

// Level digits are tinted by the chart's difficulty, as in the sketch.
void difficultyColor(int difficulty, Uint8& r, Uint8& g, Uint8& b) {
    switch (difficulty) {
        case 1: r = 120; g = 235; b = 130; return;   // beginner green
        case 2: r = 120; g = 190; b = 255; return;   // normal blue
        case 3: r = 255; g = 225; b = 130; return;   // hyper yellow
        case 4: r = 255; g = 130; b = 120; return;   // another red
        case 5: r = 200; g = 150; b = 255; return;   // insane purple
        default: r = 235; g = 240; b = 255; return;  // unmarked
    }
}

// Re-parses the selected folder when it changes.
void refreshFolderRows(App& app) {
    const bms::Song* song = currentSong(app);
    if (!song) {
        app.folderRows.clear();
        app.folderRowsFor.clear();
        return;
    }
    if (app.folderRowsFor == song->folder) return;
    app.folderRowsFor = song->folder;
    app.folderRows.clear();

    for (const bms::Entry& entry : song->charts) {
        App::ChartRow row;
        row.title = entry.title;
        row.artist = entry.artist;
        bms::Chart chart;
        std::string err;
        if (bms::parseFile(entry.path, chart, err)) {
            if (row.artist.empty()) row.artist = chart.artist;
            row.level = chart.playLevel;
            row.difficulty = chart.difficulty;
            int maxLane = 0;
            for (const bms::Note& n : chart.notes)
                if (n.lane > maxLane) maxLane = n.lane;
            row.lanes = (maxLane <= 5) ? 5 : (maxLane == 9 ? 9 : 7);
        }
        // The difficulty suffix is whatever follows the song's common title.
        if (song->title.size() < row.title.size() &&
            row.title.compare(0, song->title.size(), song->title) == 0) {
            row.suffix = row.title.substr(song->title.size());
            while (!row.suffix.empty() && (row.suffix.front() == ' ' || row.suffix.front() == '-'))
                row.suffix.erase(row.suffix.begin());
        }
        row.diffName = difficultyName(row.difficulty);
        app.folderRows.push_back(std::move(row));
    }
}

// Difficulty list: the same layers as the song list, with the values printed
// inside the boxes that the artwork already draws.
// AAA..F, using the usual LR2 cut-offs on the EX percentage.
int rankFor(double accuracy) {
    if (accuracy >= 88.89) return 0;
    if (accuracy >= 77.78) return 1;
    if (accuracy >= 66.67) return 2;
    if (accuracy >= 55.56) return 3;
    if (accuracy >= 44.44) return 4;
    if (accuracy >= 33.33) return 5;
    if (accuracy >= 22.22) return 6;
    return 7;
}

// Only the modes that mean something for the highlighted chart are offered.
// Seven key charts can use every one; five key charts have a scratch to automate
// but nothing to convert; nine key (pop'n) charts use no scratch at all, so only
// a fully automatic run makes sense there.
int maxAutoModeFor(const App& app) {
    int lanes = 7;
    if (app.chartCursor >= 0 && app.chartCursor < static_cast<int>(app.folderRows.size()))
        lanes = app.folderRows[static_cast<size_t>(app.chartCursor)].lanes;
    if (lanes == 7) return 4;   // OFF, AUTO, A-SCR, 7to5, 5ONLY
    if (lanes == 5) return 2;   // OFF, AUTO, A-SCR
    return 1;                   // nine keys: only AUTO
}

void cycleAutoMode(App& app) {
    const int limit = maxAutoModeFor(app);
    for (int step = 0; step < 8; step++) {
        app.autoMode = (app.autoMode + 1) % 5;
        if (app.autoMode <= limit) return;
    }
    app.autoMode = 0;
}

// Called when the chart selection changes, so a mode that no longer applies is
// dropped instead of silently carrying over.
void clampAutoMode(App& app) {
    if (app.autoMode > maxAutoModeFor(app)) app.autoMode = 0;
}

void renderInfo(App& app) {
    SDL_SetRenderDrawColor(app.renderer, 0, 0, 0, 255);
    SDL_RenderClear(app.renderer);

    // 1. static backdrop
    if (app.skin.loaded && app.skin.defBg)
        skin::draw(app.renderer, app.skin.defBg, skin::Rect{0, 0, kWidth, kHeight});
    else
        bga::drawCover(app.menuBga, 0, 0, kWidth, kHeight);

    // 2. the song's jacket
    if (app.jacket)
        skin::draw(app.renderer, app.jacket, skin::Rect{0, 0, kWidth, kHeight}, 255, 255, 255, 210);

    // 3. panel overlay (gradient + the five option boxes)
    if (app.skin.loaded && app.skin.decide)
        skin::draw(app.renderer, app.skin.decide, skin::Rect{0, 0, kWidth, kHeight});
    else if (app.skin.loaded && app.skin.selectSong)
        skin::draw(app.renderer, app.skin.selectSong, skin::Rect{0, 0, kWidth, kHeight});

    // 4. chart rows, scrolling toward the centre line
    constexpr int kRowX = 790;
    constexpr int kRowStep = 104;
    constexpr int kCenterY = 300;

    refreshFolderRows(app);
    const int rows = static_cast<int>(app.folderRows.size());
    app.chartScroll += (static_cast<double>(app.chartCursor) - app.chartScroll) * 0.20;

    for (int i = -4; i <= 4; i++) {
        const int index = static_cast<int>(app.chartScroll) + i;
        if (index < 0 || index >= rows) continue;
        const App::ChartRow& row = app.folderRows[static_cast<size_t>(index)];
        const int y = kCenterY + static_cast<int>((index - app.chartScroll) * kRowStep);
        if (y < 60 || y > kHeight - 40) continue;

        const bool selected = (index == app.chartCursor);
        const Uint8 r = selected ? 245 : 110;
        const Uint8 g = selected ? 248 : 118;
        const Uint8 b = selected ? 255 : 135;

        font::drawText(app.renderer, kRowX, y - 20, 1, fitText(row.title, 1, 450), r, g, b);

        std::string second;
        if (!row.suffix.empty()) second += "[" + row.suffix + "]";
        if (!row.artist.empty()) second += (second.empty() ? "" : " - ") + row.artist;
        if (!row.diffName.empty()) second += (second.empty() ? "" : " - ") + row.diffName;
        if (row.level > 0) second += " Lv." + std::to_string(row.level);
        font::drawText(app.renderer, kRowX, y + 4, 1, fitText(second, 1, 450), r, g, b);
    }

    // 5. option values, placed inside the artwork's boxes
    struct Slot {
        int cx;
        std::string text;
        Uint8 r, g, b;
    };
    char speedText[16];
    std::snprintf(speedText, sizeof speedText, "%.1f", speedFactor(app));

    int level = 0;
    int difficulty = 0;
    if (app.chartCursor >= 0 && app.chartCursor < static_cast<int>(app.folderRows.size())) {
        const App::ChartRow& row = app.folderRows[static_cast<size_t>(app.chartCursor)];
        level = row.level;
        difficulty = row.difficulty;
    }
    Uint8 lr = 235, lg = 240, lb = 255;
    difficultyColor(difficulty, lr, lg, lb);

    const char* autoText = "OFF";
    if (app.autoMode == 1) autoText = "AUTO";
    else if (app.autoMode == 2) autoText = "A-SCR";
    else if (app.autoMode == 3) autoText = "7to5";
    else if (app.autoMode == 4) autoText = "5ONLY";

    const char* effect = effectShortName(app.randomMode);
    const char* gauge = gaugeName(app.gaugeMode);
    Uint8 gaugeR = 0;
    Uint8 gaugeG = 0;
    Uint8 gaugeB = 0;
    gaugeColorOf(app.gaugeMode, gaugeR, gaugeG, gaugeB);

    const Slot slots[5] = {
        {66, speedText, 235, 240, 255},
        {173, autoText, 235, 240, 255},
        {282, effect, 235, 240, 255},
        {389, gauge, gaugeR, gaugeG, gaugeB},
        {496, std::to_string(level), lr, lg, lb},
    };
    for (int i = 0; i < 5; i++) {
        const Slot& slot = slots[i];
        // The fifth box shows the difficulty name instead of a caption; the level
        // number still goes in the box body.
        if (i == 4 && app.skin.loaded) {
            const int nameIndex = (difficulty >= 1 && difficulty <= 5) ? difficulty - 1 : 5;
            if (SDL_Texture* tex = app.skin.levelName[nameIndex]) {
                int tw = 0, th = 0;
                SDL_QueryTexture(tex, nullptr, nullptr, &tw, &th);
                if (tw > 0 && th > 0)
                    skin::draw(app.renderer, tex,
                               skin::Rect{slot.cx - tw / 2, 612, tw, th});
            }
        }
        font::drawTextAligned(app.renderer, slot.cx, 648, 1, font::Align::Center, slot.text,
                              slot.r, slot.g, slot.b);
    }

    // 6. best result for this chart, in the empty left half (hidden until played)
    if (const bms::Entry* entry = currentEntry(app)) {
        if (const songdb::Score* best = songdb::bestFor(app.scores, entry->path)) {
            const int rank = rankFor(best->accuracy);
            if (app.skin.loaded && app.skin.rankGlyph[rank]) {
                int tw = 0, th = 0;
                SDL_QueryTexture(app.skin.rankGlyph[rank], nullptr, nullptr, &tw, &th);
                if (tw > 0 && th > 0) {
                    const int h = 230;
                    const int w = static_cast<int>(static_cast<double>(tw) * h / th);
                    skin::draw(app.renderer, app.skin.rankGlyph[rank], skin::Rect{80, 205, w, h});
                }
            }
            char high[64];
            std::snprintf(high, sizeof high, "HIGHSCORE : %d", best->exScore);
            font::drawText(app.renderer, 80, 452, 1, high, 235, 240, 255);
        }
    }

    // Key mode badge, right of the option boxes.
    if (app.skin.loaded) {
        int badge = 1;  // 7KEY
        if (app.chartCursor >= 0 && app.chartCursor < static_cast<int>(app.folderRows.size())) {
            const int lanes = app.folderRows[static_cast<size_t>(app.chartCursor)].lanes;
            badge = (lanes == 5) ? 0 : (lanes == 9 ? 2 : 1);
        }
        if (SDL_Texture* tex = app.skin.modeBadge[badge]) {
            int tw = 0, th = 0;
            SDL_QueryTexture(tex, nullptr, nullptr, &tw, &th);
            if (tw > 0 && th > 0) skin::draw(app.renderer, tex, skin::Rect{562, 586, tw, th});
        }
    }

    drawScrollBar(app, app.chartCursor, static_cast<int>(app.folderRows.size()));

    // 7. frame on top
    // The skin's own plates announce the BGA state on the list and on the detail
    // page; they are exactly the size of the screen.
    if (app.skin.loaded && (app.skin.bgaOn || app.skin.bgaOff))
        skin::draw(app.renderer, app.bgaEnabled ? app.skin.bgaOn : app.skin.bgaOff,
                   skin::Rect{0, 0, kWidth, kHeight});

    if (app.skin.loaded && app.skin.selectFrame)
        skin::draw(app.renderer, app.skin.selectFrame, skin::Rect{0, 0, kWidth, kHeight});
    else
        drawFooter(app, "UP/DOWN: CHART   LEFT/RIGHT: SPEED   " + padName(g_menu.confirm) +
                           ": PLAY   " + padName(g_menu.back) + ": BACK");
}

void renderResult(App& app) {
    SDL_SetRenderDrawColor(app.renderer, 0, 0, 0, 255);
    SDL_RenderClear(app.renderer);

    const skin::Skin& sk = app.skin;
    SDL_Texture* backdrop = app.result.failed ? sk.resultFail : sk.resultClear;
    if (sk.loaded && backdrop) {
        skin::draw(app.renderer, backdrop, skin::Rect{0, 0, kWidth, kHeight});
    } else if (sk.loaded && sk.resultBg) {
        skin::draw(app.renderer, sk.resultBg, skin::Rect{0, 0, kWidth, kHeight});
    }

    // The artwork already prints the judgement names and the SCORE label, so the
    // game only fills in the song line, the score digits and the rank.
    font::drawText(app.renderer, 30, 232, 2, fitText(app.result.title, 2, kWidth - 80), 240, 245,
                   255);
    std::string sub;
    if (!app.result.diffName.empty()) sub += "[" + app.result.diffName + "]";
    if (!app.result.artist.empty()) sub += (sub.empty() ? "" : " - ") + app.result.artist;
    if (!sub.empty())
        font::drawText(app.renderer, 30, 300, 1, fitText(sub, 1, kWidth - 80), 235, 240, 255);

    // The artwork prints the judgement names; the counts are ours to fill in.
    int judgeY = 352;
    for (int i = 0; i < 5; i++) {
        char count[24];
        std::snprintf(count, sizeof count, "%d", app.result.counts[i]);
        font::drawText(app.renderer, 300, judgeY + 4, 2, count, 240, 245, 255);
        judgeY += 48;
    }

    char score[32];
    std::snprintf(score, sizeof score, "%d", app.result.exScore);
    font::drawText(app.renderer, 300, 664, 2, score, 240, 245, 255);

    // What the run was judged with: the chart's strictness in its own colour, then
    // the bar in use. The score itself is the same arithmetic in every mode.
    {
        Uint8 jr = 0, jg = 0, jb = 0;
        judgeColorOf(app.result.rank, jr, jg, jb);
        Uint8 gr = 0, gg = 0, gb = 0;
        gaugeColorOf(app.result.gauge, gr, gg, gb);
        const int left = 300 + font::textWidth(score, 2) + 24;
        font::drawText(app.renderer, left, 668, 1, judge::rankName(app.result.rank), jr, jg, jb);
        const int w = font::textWidth(judge::rankName(app.result.rank), 1);
        font::drawText(app.renderer, left + w + 14, 668, 1, gaugeName(app.result.gauge), gr, gg, gb);
    }

    const int rank = rankFor(app.result.accuracy);
    if (sk.loaded && sk.rankGlyph[rank]) {
        // Native aspect: each glyph is drawn at its own width.
        int tw = 0, th = 0;
        SDL_QueryTexture(sk.rankGlyph[rank], nullptr, nullptr, &tw, &th);
        if (tw > 0 && th > 0) {
            const int h = 170;
            const int w = static_cast<int>(static_cast<double>(tw) * h / th);
            skin::draw(app.renderer, sk.rankGlyph[rank],
                       skin::Rect{kWidth - w - 40, 430, w, h});
        }
    } else if (sk.loaded && sk.resultRank) {
        constexpr float kAspect[8] = {0.1214f, 0.1019f, 0.0616f, 0.0472f,
                                      0.0585f, 0.0572f, 0.0447f, 0.0428f};
        const int h = 170;
        const int w = static_cast<int>(h * kAspect[rank]);
        skin::drawRank(app.renderer, sk.resultRank, rank, skin::Rect{kWidth - w - 40, 430, w, h});
    }

    if (!sk.loaded || !sk.selectFrame)
        drawFooter(app, padName(g_menu.confirm) + "/" + padName(g_menu.back) + ": BACK TO LIST");
}

// ---------------------------------------------------------------------- play



// The song's own artwork, used as the backdrop when the BGA is switched off.
// V on a keyboard, R3 on the pad: the BGA can be switched off mid-song, which
// leaves the jacket behind the notes.
void toggleBga(App& app) {
    app.bgaEnabled = !app.bgaEnabled;
    logLine("play: BGA %s", app.bgaEnabled ? "on" : "off");
}

void drawPlayJacket(App& app) {
    SDL_Texture* art = app.jacket ? app.jacket : app.jacketPrev;
    if (art) {
        int w = 0;
        int h = 0;
        SDL_QueryTexture(art, nullptr, nullptr, &w, &h);
        if (w > 0 && h > 0) {
            const double scale = std::max(static_cast<double>(kWidth) / w,
                                          static_cast<double>(kHeight) / h);
            const int dw = static_cast<int>(w * scale);
            const int dh = static_cast<int>(h * scale);
            skin::draw(app.renderer, art,
                       skin::Rect{(kWidth - dw) / 2, (kHeight - dh) / 2, dw, dh});
            return;
        }
    }
    drawRect(app.renderer, 0, 0, kWidth, kHeight, 8, 10, 16);
}

judge::Windows g_windows;

int laneForKey(App& app, int scancode) { return keymap::laneForScancode(app.keys, scancode); }

int laneForButton(App& app, Uint8 button) {
    return keymap::laneForButton(app.keys, static_cast<int>(button));
}

void playCue(App& app, wav::Sample& sample, bool loop);

void stopPlay(App& app) {
    audio::stopAll();
    bga::shutdown(app.bgaPlayer);
    app.play = PlaySession{};
    app.playValid = false;

    // Quitting early only plays the gameover sting; the failure jingle is for a
    // run that actually ran out of gauge.
    if (app.gameoverSnd.frames > 0) audio::trigger(&app.gameoverSnd, 1.0f, false);

    startShutter(app, static_cast<int>(Screen::List), 2);
}

std::string fitText(const std::string& text, int scale, int maxWidth);

// A chart's key mode comes from the lanes its notes use, not from the keymap.
int lanesForChart(const bms::Chart& chart) {
    int maxLane = 0;
    for (const bms::Note& n : chart.notes)
        if (n.lane > maxLane) maxLane = n.lane;
    if (maxLane <= 5) return 6;    // scratch + 5 keys
    if (maxLane <= 7) return 8;    // scratch + 7 keys
    if (maxLane == 9) return 10;   // nine keys (pop'n style), no scratch used
    return 16;                     // double play
}

// Prepares the loading screen: the jacket (or the bundled clip) goes up first,
// then stepLoad() decodes a few keysounds per frame.
// Decoded keysounds are kept between songs: a library reuses the same samples
// across charts, and reading plus decoding them again was the bulk of the load
// time (tens of seconds on a slow card). Copies are cheap next to an SD read.
namespace {

struct SampleCache {
    std::map<std::string, wav::Sample> items;
    std::list<std::string> order;  // oldest first
    size_t bytes = 0;
    // The player asks to be launched in full-memory mode, so the cache can be
    // generous: a warm library then loads a song almost instantly.
    size_t budget = 512u * 1024u * 1024u;
    std::mutex mutex;

    bool get(const std::string& path, wav::Sample& out) {
        std::lock_guard<std::mutex> lock(mutex);
        const auto it = items.find(path);
        if (it == items.end()) return false;
        out = it->second;
        order.remove(path);
        order.push_back(path);
        return true;
    }

    void put(const std::string& path, const wav::Sample& sample) {
        std::lock_guard<std::mutex> lock(mutex);
        const size_t size = sample.pcm.size() * sizeof(int16_t);
        if (size > budget / 4) return;  // a single huge sample is not worth caching
        const auto inserted = items.emplace(path, sample);
        if (!inserted.second) return;
        order.push_back(path);
        bytes += size;

        while (bytes > budget && !order.empty()) {
            const std::string oldest = order.front();
            order.pop_front();
            const auto it = items.find(oldest);
            if (it == items.end()) continue;
            bytes -= it->second.pcm.size() * sizeof(int16_t);
            items.erase(it);
        }
    }
};

SampleCache g_sampleCache;

// Decoding keysounds is a mix of card reads and Vorbis work, so a couple of
// workers overlap the two and finish a song several times sooner. The loader is
// indexed by #WAV id, so each worker only ever writes its own slot.
struct DecodePool {
    std::vector<std::thread> threads;
    std::atomic<size_t> next{0};
    std::atomic<int> done{0};
    std::atomic<int> failed{0};
    std::atomic<int> hits{0};
    std::atomic<bool> stop{false};
    bool running = false;
    std::mutex mutex;                      // guards `decoded`
    std::map<std::string, size_t> decoded;

    void join() {
        for (std::thread& worker : threads)
            if (worker.joinable()) worker.join();
        threads.clear();
        running = false;
    }
};

DecodePool g_pool;

// Pulls #WAV ids off the queue until it is empty, decodes the file, and drops the
// result into the slot for that id. Every worker writes a different slot, so no
// locking is needed for the samples themselves.
void decodeWorker(App* appp) {
    App::Loader& l = appp->loader;
    for (;;) {
        if (g_pool.stop.load()) return;
        const size_t ticket = g_pool.next.fetch_add(1);
        if (ticket >= l.queue.size()) return;
        const size_t id = l.queue[ticket];
        const std::string& declared = l.chart.wavPaths[id];

        wav::Sample sample;
        bool loaded = false;
        const std::string path = bms::resolveKeysound(l.chart, declared);
        if (!path.empty()) {
            std::lock_guard<std::mutex> lock(g_pool.mutex);
            const auto seen = g_pool.decoded.find(path);
            if (seen != g_pool.decoded.end()) {
                const size_t other = seen->second;
                if (other < l.sounds.size() && !l.sounds[other].pcm.empty()) {
                    sample = l.sounds[other];
                    loaded = true;
                    g_pool.hits.fetch_add(1);
                }
            }
        }
        if (!loaded && !path.empty()) {
            if (g_sampleCache.get(path, sample)) {
                loaded = true;
                g_pool.hits.fetch_add(1);
            } else {
                std::string error;
                loaded = wav::load(path, sample, error);
            }
        }

        if (loaded) {
            l.sounds[id] = sample;
            if (!path.empty()) {
                {
                    std::lock_guard<std::mutex> lock(g_pool.mutex);
                    g_pool.decoded.emplace(path, id);
                }
                g_sampleCache.put(path, sample);
            }
            g_pool.done.fetch_add(1);
        } else {
            g_pool.failed.fetch_add(1);
            g_pool.done.fetch_add(1);
        }
    }
}





}  // namespace

void beginLoad(App& app) {
    App::Loader& l = app.loader;
    l.chart = app.chart;
    l.sounds.assign(l.chart.wavPaths.size(), wav::Sample{});
    l.queue.clear();
    for (size_t id = 1; id < l.chart.wavPaths.size(); id++)
        if (!l.chart.wavPaths[id].empty()) l.queue.push_back(id);
    l.cursor = 0;
    l.failed = 0;
    l.decoded.clear();  // indices refer to this song's sounds, not the last one's
    l.error.clear();
    l.finished = false;
    l.startedMs = static_cast<double>(SDL_GetTicks());
    l.laneCount = lanesForChart(l.chart);
    // Bindings follow the chart's mode, so a 5 key chart uses the 5 key set.
    keymap::setLayout(app.keys, l.laneCount == 6 ? 5 : (l.laneCount == 10 ? 9 : 7));

    bga::load(app.bgaPlayer, l.chart, app.skin.bgaSyncMode, app.skin.bgaOffsetMs);
    // No video here: the loading screen shows a static image only. The looped
    // fallback clip is reserved for charts that have no BGA at all.
    app.screen = Screen::Loading;

    // Two workers: one can be waiting on the card while the other decodes.
    g_pool.join();
    g_pool.next.store(0);
    g_pool.done.store(0);
    g_pool.failed.store(0);
    g_pool.hits.store(0);
    g_pool.stop.store(false);
    g_pool.decoded.clear();
    g_pool.running = true;
    constexpr int kDecodeWorkers = 2;
    for (int i = 0; i < kDecodeWorkers; i++)
        g_pool.threads.emplace_back(decodeWorker, &app);
}

// Plus during loading aborts it and goes back to the chart list.
void cancelLoad(App& app) {
    g_pool.stop.store(true);
    g_pool.join();
    bga::shutdown(app.bgaPlayer);
    audio::stopAll();
    app.loader = App::Loader{};
    app.screen = Screen::List;
}

// Decodes keysounds until the frame budget is gone, then reports progress.
void stepLoad(App& app) {
    if (app.loader.finished) return;
    App::Loader& l = app.loader;

    // The workers own the decoding; this function only watches them and, once
    // they are finished, builds the session.
    if (g_pool.running) {
        l.cursor = static_cast<size_t>(g_pool.done.load());
        if (g_pool.done.load() < static_cast<int>(l.queue.size())) return;
        g_pool.join();
        l.failed = static_cast<size_t>(g_pool.failed.load());
        l.fromCache = g_pool.hits.load();
    }

    // Done: hand the decoded samples to a play session.
    PlaySession s;
    // LIFE holds a full bar; the groove bar starts low and has to be earned.
    s.gauge = (app.gaugeMode == 1) ? 22.0f : 100.0f;
    s.chart = std::move(l.chart);

    // Lane randomisation happens before the per-lane index is built, otherwise
    // judgement would still look at the old lanes while the notes render in the
    // new ones (presses were missing every note).
    if (app.randomMode >= 1 && app.randomMode <= 3) {
        // Only the keys the chart actually has may be used: a 5 key chart has
        // five key lanes, so randomising into 6/7 would place notes where
        // nothing is drawn or played.
        const int keys = l.laneCount - 1;
        std::mt19937 rng(std::random_device{}());
        if (app.randomMode == 1) {  // mirror
            for (bms::Note& n : s.chart.notes) {
                const int side = n.lane & ~7;
                const int slot = n.lane - side;
                if (slot >= 1 && slot <= keys) n.lane = side + (keys + 1 - slot);
            }
        } else if (app.randomMode == 2) {  // random: one permutation per side
            for (int side = 0; side < bms::kLaneCount; side += 8) {
                std::vector<int> order;
                for (int k = 1; k <= keys; k++) order.push_back(k);
                std::shuffle(order.begin(), order.end(), rng);
                int map[8] = {0};
                for (int k = 0; k < keys; k++) map[1 + k] = side + order[static_cast<size_t>(k)];
                for (bms::Note& n : s.chart.notes) {
                    if (n.lane >= side + 1 && n.lane <= side + keys) {
                        const int slot = n.lane - side;
                        n.lane = map[slot];
                    }
                }
            }
        } else if (app.randomMode == 3) {  // S-random: each note moves on its own
            std::uniform_int_distribution<int> pick(1, keys);
            for (bms::Note& n : s.chart.notes) {
                const int side = n.lane & ~7;
                const int slot = n.lane - side;
                if (slot >= 1 && slot <= keys) n.lane = side + pick(rng);
            }
        }
    }
    s.sounds = std::move(l.sounds);
    s.laneNotes.assign(bms::kLaneCount, {});
    s.laneCursor.assign(bms::kLaneCount, 0);
    s.judged.assign(s.chart.notes.size(), 0);
    s.soundPlayed.assign(s.chart.notes.size(), 0);

    // Stops are turned into wall-clock windows so the freezing can be applied
    // frame by frame without touching the chart data.
    {
        double accumulated = 0.0;
        for (const bms::Chart::StopEvent& stop : s.chart.stops) {
            s.stopWindows.emplace_back(stop.timeMs + accumulated, stop.durationMs);
            accumulated += stop.durationMs;
        }
    }

    // Build the cumulative speed curve once; playback only evaluates it.
    {
        double cum = 0.0;
        double last = 0.0;
        double factor = 1.0;
        for (const bms::Chart::ScrollChange& change : s.chart.scrollChanges) {
            cum += (change.timeMs - last) * factor;
            last = change.timeMs;
            factor = change.factor;
            s.scrollTimes.push_back(last);
            s.scrollCum.push_back(cum);
            s.scrollFactors.push_back(factor);
        }
    }
    for (size_t i = 0; i < s.chart.notes.size(); i++) {
        const int lane = s.chart.notes[i].lane;
        if (lane >= 0 && lane < bms::kLaneCount) s.laneNotes[static_cast<size_t>(lane)].push_back(i);
    }
    s.autoplay = app.preAutoplay;
    s.laneCount = l.laneCount;

    // AUTO modes decide which lanes play themselves, and which of those are not
    // even drawn because the interface has no room for them.
    if (app.autoMode == 1) {
        for (int lane = 0; lane < bms::kLaneCount; lane++) s.laneAuto[lane] = true;
        s.autoOverlay = 1;
    } else if (app.autoMode == 2 && (s.laneCount == 6 || s.laneCount == 8)) {
        s.laneAuto[0] = true;
        s.laneHidden[0] = true;
        if (s.laneCount >= 16) {
            s.laneAuto[8] = true;
            s.laneHidden[8] = true;
        }
        s.autoOverlay = 2;
    } else if (app.autoMode == 4 && s.laneCount == 8) {
        // 7to5 with the scratch playing itself: the sixth and seventh keys are
        // automated and the scratch joins them, leaving five keys to the player.
        if (s.laneCount == 8) {
            s.laneAuto[6] = true;
            s.laneAuto[7] = true;
            s.laneHidden[6] = true;
            s.laneHidden[7] = true;
            s.laneCount = 6;
            keymap::setLayout(app.keys, 5);
        }
        s.laneAuto[0] = true;
        s.laneHidden[0] = true;
        s.autoOverlay = 2;
    } else if (app.autoMode == 3 && s.laneCount == 8) {
        // Seven key chart on the five key interface: the sixth and seventh keys
        // are played for the player and shown nowhere.
        s.laneAuto[6] = true;
        s.laneAuto[7] = true;
        s.laneHidden[6] = true;
        s.laneHidden[7] = true;
        s.laneCount = 6;
        // The bindings follow the interface, not the chart: five keys must use
        // the five key set even though the chart is a seven key one.
        keymap::setLayout(app.keys, 5);
    }

    {
        int bgm = 0;
        int laneNotes[16] = {0};
        for (const bms::Note& note : s.chart.notes) {
            if (note.lane < 0) bgm++;
            else if (note.lane < 16) laneNotes[note.lane]++;
        }
        logLine("play: notes=%d bgm=%d lanes=%d/%d/%d/%d/%d/%d/%d/%d/%d auto=%d laneCount=%d",
                static_cast<int>(s.chart.notes.size()), bgm, laneNotes[0], laneNotes[1],
                laneNotes[2], laneNotes[3], laneNotes[4], laneNotes[5], laneNotes[6],
                laneNotes[7], laneNotes[8], app.autoMode, s.laneCount);
    }
    logLine("play: %d keysounds loaded, %d failed, %d unique files, %d from cache, %.1f ms",
            static_cast<int>(l.queue.size() - l.failed), static_cast<int>(l.failed),
            static_cast<int>(g_pool.decoded.size()), l.fromCache,
            static_cast<double>(SDL_GetTicks()) - l.startedMs);

    if (!audio::init()) {
        s.error = "audio device failed to open";
    } else {
        audio::stopAll();
        s.zeroMs = audio::positionMs();
    }
    app.play = std::move(s);
    app.playValid = true;
    app.loader.finished = true;
    bga::load(app.bgaPlayer, app.play.chart, app.skin.bgaSyncMode,  // BGA clock
              app.skin.bgaOffsetMs);
    startBlackFade(app, static_cast<int>(Screen::Play), kActionNone);
}

void renderLoading(App& app) {
    App::Loader& l = app.loader;
    SDL_SetRenderDrawColor(app.renderer, 0, 0, 0, 255);
    SDL_RenderClear(app.renderer);

    // The same artwork the song list is showing: it is already loaded and always
    // matches the song the player just picked.
    if (app.jacket) {
        skin::draw(app.renderer, app.jacket, skin::Rect{0, 0, kWidth, kHeight});
    } else if (app.skin.loaded && app.skin.defBg) {
        skin::draw(app.renderer, app.skin.defBg, skin::Rect{0, 0, kWidth, kHeight});
    }

    const int finished = g_pool.running ? g_pool.done.load() : static_cast<int>(l.cursor);
    const double progress =
        l.queue.empty() ? 1.0 : static_cast<double>(finished) / static_cast<double>(l.queue.size());

    // Progress bar along the very bottom.
    constexpr int kBarH = 10;
    const int barY = kHeight - kBarH;
    drawRect(app.renderer, 0, barY, kWidth, kBarH, 24, 28, 40);
    drawRect(app.renderer, 0, barY, static_cast<int>(kWidth * progress), kBarH, 120, 200, 255);

    // Percentage in the bottom right corner, above the bar.
    char percent[16];
    std::snprintf(percent, sizeof percent, "%d%%", static_cast<int>(progress * 100.0 + 0.5));
    font::drawTextAligned(app.renderer, kWidth - 24, kHeight - 56, 2, font::Align::Right, percent,
                          235, 240, 255);

    const std::string title = fitText(l.chart.title.empty() ? std::string("LOADING")
                                                            : l.chart.title,
                                      2, kWidth - 200);
    font::drawText(app.renderer, 32, kHeight - 96, 2, title, 235, 240, 255);
}

// `scored` is false for lanes that play themselves: they still light up and
// sound, but they add nothing to the score, the combo or the gauge.
void applyJudge(App& app, size_t noteIndex, judge::Result r, bool playSound, bool scored = true) {
    PlaySession& p = app.play;
    if (noteIndex >= p.judged.size() || p.judged[noteIndex]) return;
    p.judged[noteIndex] = 1;

    if (!scored) {
        const int lane = p.chart.notes[noteIndex].lane;
        if (lane >= 0 && lane < bms::kLaneCount) {
            if (r != judge::Result::Poor) p.laneBurstMs[lane] = p.nowMs;
        }
        const bms::Note& note = p.chart.notes[noteIndex];
        if (noteIndex < p.soundPlayed.size()) p.soundPlayed[noteIndex] = 1;
        p.autoHits++;
        if (note.wav > 0 && static_cast<size_t>(note.wav) < p.sounds.size()) {
            const wav::Sample& sample = p.sounds[static_cast<size_t>(note.wav)];
            if (sample.frames > 0) {
                audio::trigger(&sample, 1.0f, false, note.wav);
                p.autoSounds++;
            }
        }
        return;
    }

    p.counts[static_cast<int>(r)]++;
    // The score never changes: the strictness and the bar are labels on top of the
    // same arithmetic, never a multiplier.
    p.exScoreF += static_cast<double>(judge::exScore(r));
    p.exScore = static_cast<int>(std::lround(p.exScoreF));
    if (judge::breaksCombo(r)) p.combo = 0;
    else {
        p.combo++;
        if (p.combo > p.maxCombo) p.maxCombo = p.combo;
    }
    // OFF mode plays forever but scores nothing.
    if (app.gaugeMode == 2) {
        p.lastJudge = judge::name(r);
        p.lastJudgeMs = p.nowMs;
        p.counts[static_cast<int>(r)]++;
        return;
    }

    // LIFE holds a full bar and only breaks when it is empty; NORMAL starts low,
    // climbs with every clean hit and passes only if it is at 80% at the end.
    const bool groove = (app.gaugeMode == 1);
    switch (r) {
        case judge::Result::Perfect: p.gauge += groove ? 0.16f : 0.10f; break;
        case judge::Result::Great: p.gauge += groove ? 0.08f : 0.04f; break;
        case judge::Result::Good: break;
        case judge::Result::Bad: p.gauge -= groove ? 1.00f : 0.50f; break;
        default: p.gauge -= groove ? 3.00f : 2.00f; break;
    }
    if (p.gauge > 100.0f) p.gauge = 100.0f;
    if (p.gauge < 0.0f) p.gauge = 0.0f;
    if (p.gauge <= 0.0f) p.failed = true;

    p.lastJudge = judge::name(r);
    p.lastJudgeMs = p.nowMs;
    const int lane = p.chart.notes[noteIndex].lane;
    if (lane >= 0 && lane < bms::kLaneCount) {
        // A miss produces no burst; the beam is driven by the buttons instead.
        // The burst follows the judgement, not the sound: since the key sound is
    // played by the press itself, gating this on `playSound` silenced every
    // explosion in the game.
    if (r != judge::Result::Poor) p.laneBurstMs[lane] = p.nowMs;
    }

    const bms::Note& n = p.chart.notes[noteIndex];
    if (noteIndex < p.soundPlayed.size()) p.soundPlayed[noteIndex] = 1;
    if (playSound && n.wav > 0 && static_cast<size_t>(n.wav) < p.sounds.size()) {
        const wav::Sample& sample = p.sounds[static_cast<size_t>(n.wav)];
        if (sample.frames > 0) audio::trigger(&sample, 1.0f, false);
    }
}

// A key press checks only the next unjudged note in its lane.
void pressLane(App& app, int lane) {
    PlaySession& p = app.play;
    if (!p.error.empty() || p.autoplay) return;
    if (lane < 0 || lane >= bms::kLaneCount) return;
    if (p.laneAuto[lane]) return;  // this lane plays itself
    auto& list = p.laneNotes[static_cast<size_t>(lane)];
    size_t& cursor = p.laneCursor[static_cast<size_t>(lane)];
    while (cursor < list.size() && p.judged[list[cursor]]) cursor++;

    if (cursor >= list.size()) {
        // Nothing left to judge in this lane: still give the player the sound of
        // the last key the lane used, so an "empty" press is not silent.
        const int wavId = p.laneLastWav[lane];
        if (wavId > 0 && static_cast<size_t>(wavId) < p.sounds.size()) {
            const wav::Sample& sample = p.sounds[static_cast<size_t>(wavId)];
            if (sample.frames > 0) audio::trigger(&sample, 1.0f, false, wavId);
        }
        return;
    }

    const size_t index = list[cursor];
    const double delta = p.nowMs - p.chart.notes[index].timeMs;  // + is late

    // The key sound belongs entirely to the press: every press sounds the current
    // key, as many times as the player presses, whether the timing is perfect or
    // nowhere near. A miss therefore also produces the sound it actually played.
    {
        const bms::Note& n = p.chart.notes[index];
        if (n.wav > 0 && static_cast<size_t>(n.wav) < p.sounds.size()) {
            const wav::Sample& sample = p.sounds[static_cast<size_t>(n.wav)];
            if (sample.frames > 0) audio::trigger(&sample, 1.0f, false, n.wav);
            p.laneLastWav[lane] = n.wav;
        }
    }

    // The chart declares its strictness in #RANK; the player never overrides it.
    const judge::Windows windows = judge::windowsForRank(app.chart.rank);
    if (delta < -windows.bad) return;  // too early to count as a hit
    const judge::Result r = judge::classify(delta, windows);
    if (r == judge::Result::Poor) return;
    applyJudge(app, index, r, false);
}

// Called when the chart runs out: stops everything and leaves the play screen.
void finishPlay(App& app) {
    PlaySession& p = app.play;
    const int total = p.chart.scoredNoteCount > 0 ? p.chart.scoredNoteCount : 1;

    app.result.title = p.chart.title;
    app.result.artist = p.chart.artist;
    app.result.difficulty = p.chart.difficulty;
    app.result.level = p.chart.playLevel;
    app.result.diffName = difficultyName(p.chart.difficulty);
    app.result.exScore = p.exScore;
    for (int i = 0; i < 5; i++) app.result.counts[i] = p.counts[i];
    app.result.maxCombo = p.maxCombo;
    app.result.accuracy = 100.0 * static_cast<double>(p.exScore) / (2.0 * static_cast<double>(total));
    if (app.result.accuracy > 100.0) app.result.accuracy = 100.0;
    app.result.rank = p.chart.rank;
    app.result.gauge = app.gaugeMode;
    app.result.failed = p.failed;
    // The groove bar only passes at 80% or better when the song is over.
    if (app.gaugeMode == 1 && p.gauge < 80.0f) app.result.failed = true;

    // Persist the best result for this chart (OFF mode never records one).
    bool improved = false;
    if (app.gaugeMode != 2 && app.autoMode == 0) {
        const std::string& path = p.chart.path;
        songdb::Score* existing = nullptr;
        for (songdb::Score& s : app.scores)
            if (s.path == path) existing = &s;

        const double acc = 100.0 * static_cast<double>(p.exScore) /
                           (2.0 * (p.chart.scoredNoteCount > 0 ? p.chart.scoredNoteCount : 1));
        if (!existing) {
            songdb::Score fresh;
            fresh.path = path;
            fresh.exScore = p.exScore;
            for (int i = 0; i < 5; i++) fresh.counts[i] = p.counts[i];
            fresh.maxCombo = p.maxCombo;
            fresh.accuracy = acc;
            app.scores.push_back(fresh);
            improved = true;
        } else if (p.exScore > existing->exScore) {
            existing->exScore = p.exScore;
            for (int i = 0; i < 5; i++) existing->counts[i] = p.counts[i];
            existing->maxCombo = p.maxCombo;
            existing->accuracy = acc;
            improved = true;
        }
        songdb::saveScores(app.scorePath, app.scores);
    }

    logLine("play: auto hits=%d sounds=%d notes=%d soundsLoaded=%d audio=%s", p.autoHits,
            p.autoSounds, static_cast<int>(p.chart.notes.size()),
            static_cast<int>(p.sounds.size()), audio::positionMs() >= 0.0 ? "on" : "off");
    std::printf("play: finished  score=%d  pg=%d gr=%d gd=%d bd=%d pr=%d\n", p.exScore,
                p.counts[0], p.counts[1], p.counts[2], p.counts[3], p.counts[4]);
    audio::stopAll();
    bga::shutdown(app.bgaPlayer);
    app.play = PlaySession{};
    app.playValid = false;

    // The result screen appears behind the shutters, with the matching banner.
    int banner = 1;  // clear
    if (app.result.failed) banner = 2;
    else if (improved) banner = 3;  // new record outranks a plain clear

    // The skin decides which cue plays; failing gets the gameover sting too.
    if (app.result.failed) {
        playCue(app, app.failSnd, app.failLoop);
        if (app.gameoverSnd.frames > 0) audio::trigger(&app.gameoverSnd, 1.0f, false);
    } else {
        playCue(app, app.clearSnd, app.clearLoop);
    }
    startShutter(app, static_cast<int>(Screen::Result), banner);
}

void updatePlay(App& app) {
    if (!app.playValid) return;
    PlaySession& p = app.play;
    if (!p.error.empty()) return;
    {
        const double wall = audio::positionMs() - p.zeroMs;
        double frozen = 0.0;
        for (const auto& window : p.stopWindows)
            if (wall >= window.first) frozen += window.second;
        p.stopOffsetMs = frozen;
        p.nowMs = wall - frozen;
        p.wallMs = wall;
    }

    // Running out of gauge ends the song immediately.
    if (p.failed) {
        finishPlay(app);
        return;
    }

    // Two seconds of tail after the last measure, then back to the list.
    if (p.nowMs > p.chart.lengthMs + 2000.0) {
        finishPlay(app);
        return;
    }
    // A movie is authored against real time: #STOP freezes the chart and SCROLL
    // changes the note spacing, but neither may speed up, slow down or pause the
    // picture. The BGA always follows the audio clock, never the chart clock.
    if (app.bgaEnabled) bga::update(app.bgaPlayer, p.wallMs);

    // Every few seconds, say whether audio is actually being produced.
    if (p.nowMs > p.loggedMs + 3000.0) {
        p.loggedMs = p.nowMs;
        logLine("play: t=%.0f autoHits=%d autoSounds=%d triggers=%lu voices=%d",
                p.nowMs, p.autoHits, p.autoSounds,
                static_cast<unsigned long>(audio::triggerCount()), audio::activeVoices());
    }

    // BGM always plays by itself; note keysounds sound on hit (or by autoplay).
    while (p.cursor < p.chart.notes.size() && p.chart.notes[p.cursor].timeMs <= p.nowMs) {
        const bms::Note& n = p.chart.notes[p.cursor];
        if (n.lane == bms::kLaneNone && n.wav > 0 &&
            static_cast<size_t>(n.wav) < p.sounds.size()) {
            const wav::Sample& sample = p.sounds[static_cast<size_t>(n.wav)];
            if (sample.frames > 0) audio::trigger(&sample, 1.0f, true);
        }
        p.cursor++;
    }

    // Axis holds time out so a trigger cannot stay lit after release.
    for (int lane = 0; lane < bms::kLaneCount; lane++) {
        if (p.laneHeldByAxis[lane] && p.nowMs - p.laneAxisAt[lane] > 200.0) {
            p.laneHeld[lane] = false;
            p.laneHeldByAxis[lane] = false;
        }
    }

    for (int lane = 0; lane < bms::kLaneCount; lane++) {
        auto& list = p.laneNotes[static_cast<size_t>(lane)];
        size_t& cursor = p.laneCursor[static_cast<size_t>(lane)];
        while (cursor < list.size()) {
            const size_t index = list[cursor];
            const bms::Note& n = p.chart.notes[index];
            const bool automatic = p.autoplay || p.laneAuto[lane];
            // Automatic lanes sound the key a touch early, so the frame the
            // judgement happens on does not push the note audibly late. Manual
            // lanes still wait for the miss window to close.
            const double badWindow = judge::windowsForRank(p.chart.rank).bad;
            const double fireAt = automatic ? n.timeMs - 8.0 : n.timeMs + badWindow;
            if (p.nowMs < fireAt) break;
            if (p.judged[index]) {
                cursor++;
                continue;
            }
            if (automatic) {
                // Sound it through the same call a press uses, then judge without
                // a second trigger. Sharing the code path removes any chance of
                // the automatic run behaving differently from a manual one.
                const bms::Note& note = p.chart.notes[index];
                if (note.wav > 0 && static_cast<size_t>(note.wav) < p.sounds.size()) {
                    const wav::Sample& sample = p.sounds[static_cast<size_t>(note.wav)];
                    if (sample.frames > 0) audio::trigger(&sample, 1.0f, false, note.wav);
                    p.laneLastWav[lane] = note.wav;
                }
                applyJudge(app, index, judge::Result::Perfect, false, !p.laneAuto[lane]);
            }
            else applyJudge(app, index, judge::Result::Poor, false);
            cursor++;
        }
    }
}

// The sketch leaves a narrow column on the left of the panel for the gauge, and
// the lanes are scaled to whatever width remains, so a 5 key chart gets wider
// lanes instead of empty space.
constexpr int kGaugeWidth = 16;

int laneCountOf(const App& app);

int keyColumnsOf(const App& app) { return laneCountOf(app) - 1; }

int keyWidthOf(const App& app, int fieldWidth) {
    const int keys = keyColumnsOf(app);
    if (keys <= 0) return kKeyWidth;
    const int available = fieldWidth - kGaugeWidth - kScratchWidth;
    return available > 0 ? available / keys : kKeyWidth;
}

int laneOffset(int slot, int keyWidth) {
    if (slot <= 0) return 0;
    return kScratchWidth + (slot - 1) * keyWidth;
}

int laneWidthOf(int slot) { return (slot <= 0) ? kScratchWidth : kKeyWidth; }

// How many lanes the play screen shows, which follows the key layout: a 5 key
// chart has one scratch and five keys, not seven.
int laneCountOf(const App& app) {
    if (app.screen == Screen::Play || app.screen == Screen::Loading)
        return app.play.laneCount > 0 ? app.play.laneCount : 8;
    switch (keymap::layoutOf(app.keys)) {
        case 5: return 6;
        case 10: return 10;
        case 14: return 16;
        default: return 8;
    }
}

int keyCountOf(const App& app) { return laneCountOf(app) - 1; }

// One 8 lane field (scratch + 7 keys). `laneBase` is 0 for 1P, 8 for 2P.
// Distance along the lane, in milliseconds of travel at the base speed. Notes are
// placed by this integral rather than by the raw time difference, which is what
// makes an SC change bend the spacing without moving anything in time.
double scrollTimeAt(const PlaySession& p, double timeMs) {
    if (p.scrollTimes.empty()) return timeMs;

    size_t lo = 0;
    size_t hi = p.scrollTimes.size();
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        if (p.scrollTimes[mid] <= timeMs) lo = mid + 1;
        else hi = mid;
    }

    double cum = 0.0;
    double last = 0.0;
    double factor = 1.0;
    if (lo > 0) {
        cum = p.scrollCum[lo - 1];
        last = p.scrollTimes[lo - 1];
        factor = (lo - 1 < p.scrollFactors.size()) ? p.scrollFactors[lo - 1] : 1.0;
    }
    return cum + (timeMs - last) * factor;
}

void drawField(App& app, int left, int laneBase, double nowMs) {
    const skin::Skin& sk = app.skin;
    const bool textured = sk.loaded;
    const int judgeY = textured ? sk.judgeY : kJudgeLineY;
    const int laneY = textured ? sk.laneY : 0;
    const int laneH = textured ? sk.laneH : judgeY;
    const double pixelsPerMs = kPixelsPerMs * speedFactor(app);
    // Distance the lane covers, expressed in scroll milliseconds.
    const double maxTravel = static_cast<double>(judgeY - laneY) / pixelsPerMs;
    const int lanes = laneCountOf(app);
    const int keys = lanes - 1;

    // Positions measured on the artwork: the gauge window at gauge_x/gauge_width
    // and the rails between lane_x and the right margin.
    const int gaugeW = textured ? sk.gaugeWidth : kGaugeWidth;
    const int gaugeOffset = textured ? sk.gaugeX : 14;
    const int railOffset = textured ? sk.laneX : 40;
    const int railRight = textured ? sk.laneRightMargin : 10;
    const int scratchW = textured ? sk.scratchWidth : kScratchWidth;

    int panelW = kFieldWidth;
    if (textured && sk.panelRect.w > 0) panelW = sk.panelRect.w;

    // The rails fill the marked area, so a 5 key chart gets wider keys instead
    // of leaving the two unused columns visible.
    const int railWidth = panelW - railOffset - railRight;
    const int keyW = (keys > 0) ? (railWidth - scratchW) / keys : kKeyWidth;
    const int fieldWidth = panelW;

    auto laneX = [&](int slot) -> int {
        return left + railOffset + ((slot <= 0) ? 0 : (scratchW + (slot - 1) * keyW));
    };
    auto laneW = [&](int slot) -> int { return (slot <= 0) ? scratchW : keyW; };
    PlaySession& p = app.play;

    skin::Rect panelRect = sk.panelRect;
    if (panelRect.w <= 0 || panelRect.h <= 0)
        panelRect = skin::Rect{left, 0, fieldWidth, judgeY};
    else if (sk.panelFollowsField)
        panelRect.x = left;  // keep x glued to the playfield position

    // Gauge, clipped to the window cut into the artwork.
    {
        const int gx = left + gaugeOffset;
        const int gy = textured ? sk.gaugeY : laneY;
        int gh = textured ? sk.gaugeHeight : laneH;
        if (gh <= 0) gh = judgeY - gy;
        if (gy + gh > judgeY) gh = judgeY - gy;  // never past the judge line
        if (gh < 1) gh = 1;
        drawRect(app.renderer, gx, gy, gaugeW, gh, 20, 24, 36, 200);
        const float g = p.gauge < 0.0f ? 0.0f : (p.gauge > 100.0f ? 100.0f : p.gauge);
        const int fill = static_cast<int>(gh * (g / 100.0f));
        Uint8 cr = 0;
        Uint8 cg = 0;
        Uint8 cb = 0;
        if (app.gaugeMode == 1) {
            // The groove bar turns red once it is past the passing line.
            if (g >= 80.0f) {
                cr = 0xF2; cg = 0x3B; cb = 0x3B;
            } else {
                cr = 0x3B; cg = 0x8B; cb = 0xF2;
            }
        } else if (app.gaugeMode == 2) {
            cr = 0x70; cg = 0x70; cb = 0x70;
        } else {
            cr = 0x00; cg = 0xEC; cb = 0xBD;
        }
        drawRect(app.renderer, gx, gy + gh - fill, gaugeW, fill, cr, cg, cb);
    }

    if (textured && sk.panel && sk.panelLayer == 0) {
        skin::draw(app.renderer, sk.panel, panelRect);
    } else if (!textured) {
        drawRect(app.renderer, left, laneY, fieldWidth, laneH, 12, 15, 24);
    }

    for (int slot = 0; slot < lanes; slot++) {
        const int inset = textured ? sk.laneInset : 0;
        const int gap = textured ? sk.laneGap : 2;
        const int x = laneX(slot) + inset;
        const int w = laneW(slot) - gap - 2 * inset;
        if (laneBase + slot < bms::kLaneCount) {
            p.laneScreenX[laneBase + slot] = x;
            p.laneScreenW[laneBase + slot] = w;
        }
        p.laneJudgeY = judgeY;

        if (textured && sk.lane[slot]) {
            skin::draw(app.renderer, sk.lane[slot], skin::Rect{x, laneY, w, laneH});
        } else if (!(textured && sk.lane[slot])) {
            if (slot == 0) drawRect(app.renderer, x, laneY, w, laneH, 30, 26, 46);
            else drawRect(app.renderer, x, laneY, w, laneH, 18, 22, 34);
        }
        // Procedural separators only when the lane has no art of its own;
        // otherwise they read as a second tint over the texture.
        if (slot > 0 && !(textured && sk.lane[slot]))
            drawRect(app.renderer, x - 1, laneY, 1, laneH, 40, 50, 78, 160);

        const int lane = laneBase + slot;
        const double since = nowMs - p.laneHitMs[lane];
        const bool held = p.laneHeld[lane];
        if (held || (since >= 0.0 && since < 180.0)) {
            // Full brightness while the button is down, then a short fade.
            const Uint8 alpha =
                held ? 230 : static_cast<Uint8>(180.0 * (1.0 - since / 180.0));
            if (textured && sk.beam[slot])
                skin::draw(app.renderer, sk.beam[slot], skin::Rect{x, laneY, w, laneH}, 255, 255,
                           255, alpha);
            else
                drawRect(app.renderer, x, laneY, w, laneH, 90, 170, 255,
                         static_cast<Uint8>(alpha / 2));
        }
    }
    // A decorative panel can sit above the rails, under the notes.
    if (textured && sk.panel && sk.panelLayer == 1) skin::draw(app.renderer, sk.panel, panelRect);
    if (textured && sk.judgeLine) {
        int tw = 0, th = 0;
        SDL_QueryTexture(sk.judgeLine, nullptr, nullptr, &tw, &th);
        if (th > 0) {
            // Width follows the rails, height comes from the artwork.
            skin::draw(app.renderer, sk.judgeLine,
                       skin::Rect{left + railOffset, judgeY - th / 2, railWidth, th});
        }
    } else if (!textured) {
        drawRect(app.renderer, left + railOffset, judgeY, railWidth, 4, 255, 90, 120);
    }

    // With fewer lanes than the panel was drawn for, cover the leftover space.
    if (textured && sk.cover) {
        const int fullWidth = sk.scratchWidth + 7 * sk.laneWidth;
        if (fieldWidth < fullWidth)
            skin::draw(app.renderer, sk.cover,
                       skin::Rect{left + fieldWidth, laneY, fullWidth - fieldWidth, laneH});
    }

    for (size_t idx = 0; idx < p.chart.notes.size(); idx++) {
        const bms::Note& n = p.chart.notes[idx];
        if (n.lane < laneBase || n.lane >= laneBase + lanes) continue;
        const double delta = n.timeMs - nowMs;
        // Cull in scroll space, not in time: with a scroll change the notes cover
        // less (or more) distance per millisecond, so a time window would make
        // them pop in at the wrong height. This keeps the spawn line fixed at the
        // top of the lane whatever the scroll multiplier is.
        const double travel = scrollTimeAt(p, n.timeMs) - scrollTimeAt(p, nowMs);
        if (travel > maxTravel) break;  // notes are sorted by time
        if (delta < -200.0) continue;
        if (p.judged.size() == p.chart.notes.size() && p.judged[idx]) continue;

        if (p.laneHidden[n.lane]) continue;  // that lane is not on this interface

        const int slot = n.lane - laneBase;
        if (slot < 0 || slot >= lanes) continue;
        const int x = laneX(slot);
        const int laneWidth = laneW(slot);
        const int w = laneWidth - 8;  // small border gap around the note
        const int noteH = textured ? sk.noteHeight : 18;
        const int nx = x + (laneWidth - w) / 2;
        const int y = judgeY - static_cast<int>(travel * pixelsPerMs) - noteH / 2;
        if (y < laneY || y > judgeY + 8) continue;

        // A long note is the note art cut into three: the top and bottom pieces
        // are drawn at their natural size at the tail and the head, while the
        // single row between them is stretched to whatever length the note has.
        if (textured && sk.note[slot] && n.longNote && n.endMs > n.timeMs + 1.0) {
            int tw = 0;
            int th = 0;
            SDL_QueryTexture(sk.note[slot], nullptr, nullptr, &tw, &th);
            if (tw > 0 && th > 2) {
                const double tailTravel = scrollTimeAt(p, n.endMs) - scrollTimeAt(p, nowMs);
                const int yTail = judgeY - static_cast<int>(tailTravel * pixelsPerMs) - noteH / 2;
                const int topH = std::max(1, noteH / 2);
                const int bottomH = std::max(1, noteH - topH);
                const int bodyTop = std::min(yTail + topH, y - bottomH);
                if (bodyTop > yTail + topH) {
                    skin::drawPart(app.renderer, sk.note[slot],
                                   skin::Rect{0, th / 2, tw, 1},
                                   skin::Rect{nx, yTail + topH, w, bodyTop - (yTail + topH)});
                }
                skin::drawPart(app.renderer, sk.note[slot],
                               skin::Rect{0, 0, tw, th / 2},
                               skin::Rect{nx, yTail, w, topH});
                skin::drawPart(app.renderer, sk.note[slot],
                               skin::Rect{0, th / 2 + 1, tw, th - th / 2 - 1},
                               skin::Rect{nx, y - bottomH, w, bottomH});
            }
        }

        if (textured && sk.note[slot]) {
            if (sk.glow && app.assistLine)
                skin::draw(app.renderer, sk.glow, skin::Rect{nx - w / 2, y - noteH, w * 2,
                                                             noteH * 3},
                           255, 255, 255, 110);
            skin::draw(app.renderer, sk.note[slot], skin::Rect{nx, y, w, noteH});
        } else {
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
            drawRect(app.renderer, nx, y, w, noteH, r, g, b);
        }
    }

    // AUTO marks: a band across the lanes when everything plays itself, or the
    // word written down the scratch lane when only that lane does.
    if (p.autoOverlay == 1) {
        const int y = laneY + laneH / 2;
        font::drawTextAligned(app.renderer, left + railOffset + railWidth / 2, y, 3,
                              font::Align::Center, "AUTO PLAY", 70, 150, 255);
    } else if (p.autoOverlay == 2) {
        const char* letters = "AUTO";
        const int x = left + railOffset + sk.scratchWidth / 2;
        int y = laneY + 40;
        for (const char* c = letters; *c; ++c) {
            const std::string one(1, *c);
            font::drawTextAligned(app.renderer, x, y, 2, font::Align::Center, one, 70, 150, 255);
            y += 34;
        }
    }

    // FADE: a mask that hides notes as they reach the judge line. It sits above
    // the notes but below the judgement text and the hit effects, and its bottom
    // edge stops at the judge line so the line stays visible.
    if (app.randomMode >= 4 && textured && sk.fadeTex) {
        int tw = 0, th = 0;
        SDL_QueryTexture(sk.fadeTex, nullptr, nullptr, &tw, &th);
        if (th > 0) {
            // 4..6 mask the judge line (FAD1 own height, FAD2 half again, FADE half
            // the lane); 7..9 are the same sizes mirrored to the top of the lane,
            // which reads as notes fading in.
            const int level = (app.randomMode - 4) % 3;
            int fadeH = th;
            if (level == 1) fadeH = th * 3 / 2;
            else if (level == 2) fadeH = laneH / 2;
            if (fadeH > laneH) fadeH = laneH;

            if (app.randomMode <= 6) {
                skin::draw(app.renderer, sk.fadeTex,
                           skin::Rect{left + railOffset, judgeY - fadeH, railWidth, fadeH});
            } else {
                skin::drawFlipped(app.renderer, sk.fadeTex,
                                  skin::Rect{left + railOffset, laneY, railWidth, fadeH});
            }
        }
    }



}

// Hue (0-360) to RGB, used for the IIDX-style perfect flash.
void hueToRgb(double hue, Uint8& r, Uint8& g, Uint8& b) {
    const double h = std::fmod(hue, 360.0) / 60.0;
    const int i = static_cast<int>(h) % 6;
    const double f = h - std::floor(h);
    const double q = 1.0 - f;
    double rr = 1, gg = 1, bb = 1;
    switch (i) {
        case 0: rr = 1; gg = f; bb = 0; break;
        case 1: rr = q; gg = 1; bb = 0; break;
        case 2: rr = 0; gg = 1; bb = f; break;
        case 3: rr = 0; gg = q; bb = 1; break;
        case 4: rr = f; gg = 0; bb = 1; break;
        default: rr = 1; gg = 0; bb = q; break;
    }
    r = static_cast<Uint8>(rr * 255);
    g = static_cast<Uint8>(gg * 255);
    b = static_cast<Uint8>(bb * 255);
}

int judgeFrameOf(const std::string& name) {
    if (name == "GREAT") return 1;
    if (name == "GOOD") return 2;
    if (name == "BAD") return 3;
    if (name == "POOR") return 4;
    return 0;  // PGREAT
}

// Draws the judgement text and combo according to the skin's judge_style.
int fieldLeftOf(App& app) {
    if (app.skin.loaded) return skin::fieldLeft(app.skin, 0);
    if (app.fieldPos == 0) return kFieldMargin;
    if (app.fieldPos == 2) return kWidth - kFieldWidth - kFieldMargin;
    return (kWidth - kFieldWidth) / 2;
}

// Centre of the lanes themselves (the gauge column is not part of it), which is
// what the judgement text and the combo should sit on.
int fieldCenterOf(App& app) {
    const int left = fieldLeftOf(app);
    const int lanes = app.play.laneCount > 0 ? app.play.laneCount : 8;
    const int keys = lanes - 1;
    int panelW = kFieldWidth;
    if (app.skin.loaded) {
        panelW = (app.skin.panelRect.w > 0) ? app.skin.panelRect.w
                                            : (app.skin.scratchWidth + 7 * app.skin.laneWidth);
    }
    const int scratchW = app.skin.loaded ? app.skin.scratchWidth : kScratchWidth;
    const int keyW = keys > 0 ? (panelW - kGaugeWidth - scratchW) / keys : kKeyWidth;
    const int lanesW = scratchW + keys * keyW;
    return left + kGaugeWidth + lanesW / 2;
}

int fieldWidthOf(App& app) {
    if (app.skin.loaded)
        return app.skin.scratchWidth + (laneCountOf(app) - 1) * app.skin.laneWidth;
    return kScratchWidth + keyCountOf(app) * kKeyWidth;
}

// Truncates with an ellipsis so long titles cannot spill out of the panel.
std::string fitText(const std::string& text, int scale, int maxWidth) {
    if (maxWidth <= 0 || font::textWidth(text, scale) <= maxWidth) return text;
    std::string out;
    for (char c : text) {
        std::string probe = out + c;
        if (font::textWidth(probe + "...", scale) > maxWidth) break;
        out = probe;
    }
    return out.empty() ? std::string() : out + "...";
}

void drawJudgeAndCombo(App& app, int, int) {
    PlaySession& p = app.play;
    const skin::Skin& sk = app.skin;
    const int judgeY = sk.loaded ? sk.judgeY : kJudgeLineY;
    const double since = p.nowMs - p.lastJudgeMs;
    const bool visible = !p.lastJudge.empty() && since < 600.0;
    const double fade = visible ? (1.0 - since / 600.0) : 0.0;

    // EZ2 bounces on every judgement, IIDX does not.
    double bounce = 0.0;
    if (sk.judgeStyle == 0 && since >= 0.0 && since < 260.0) bounce = std::exp(-since / 70.0);

    Uint8 jr = 150, jg = 220, jb = 255;
    if (p.lastJudge == "GREAT") {
        jr = 180;
        jg = 255;
        jb = 180;
    } else if (p.lastJudge == "GOOD") {
        jr = 255;
        jg = 230;
        jb = 150;
    } else if (p.lastJudge == "BAD" || p.lastJudge == "POOR") {
        jr = 255;
        jg = 130;
        jb = 130;
    }

    if (sk.judgeStyle == 1) {
        // IIDX: colour flashes on change; a perfect cycles through hues.
        if (p.lastJudge == "PGREAT" && p.nowMs - p.lastJudgeMs < 900.0) {
            hueToRgb(p.nowMs * 0.4, jr, jg, jb);
        } else if (since >= 0.0 && since < 160.0) {
            const double k = 1.0 - since / 160.0;
            jr = static_cast<Uint8>(jr + (255 - jr) * k);
            jg = static_cast<Uint8>(jg + (255 - jg) * k);
            jb = static_cast<Uint8>(jb + (255 - jb) * k);
        }
    }

    const int textY = (sk.judgeStyle == 0) ? (judgeY - 96) : sk.judgeTextY;
    const int baseW = sk.loaded ? sk.judgeW : 240;
    const int baseH = sk.loaded ? sk.judgeH : 64;
    const double scale = 1.0 + 0.30 * bounce;
    const int w = static_cast<int>(baseW * scale);
    const int h = static_cast<int>(baseH * scale);
    const int centerX = fieldCenterOf(app);
    const int jy = textY - static_cast<int>(14.0 * bounce);

    if (visible) {
        const Uint8 alpha = static_cast<Uint8>(255.0 * std::min(1.0, fade * 2.0));
        const int jf = judgeFrameOf(p.lastJudge);
        if (sk.loaded && jf >= 0 && jf < 5 && sk.judgeImg[jf]) {
            skin::draw(app.renderer, sk.judgeImg[jf], skin::Rect{centerX - w / 2, jy, w, h}, 255,
                       255, 255, alpha);
        } else if (sk.loaded && sk.judge) {
            skin::drawFrame(app.renderer, sk.judge, jf, sk.judgeFrames,
                            skin::Rect{centerX - w / 2, jy, w, h}, 255, 255, 255, alpha);
        } else {
            font::drawTextAligned(app.renderer, centerX, jy + 16, 2, font::Align::Center,
                                  p.lastJudge, jr, jg, jb);
        }
    }

    if (p.combo <= 0) return;
    char text[32];
    std::snprintf(text, sizeof text, "%d", p.combo);

    if (sk.judgeStyle == 0) {
        // EZ2: combo near the top of the playfield, bouncing with the judgement.
        const int cw = sk.loaded ? sk.comboW : 36;
        const int ch = sk.loaded ? sk.comboH : 56;
        const double cs = 1.0 + 0.30 * bounce;
        int x = centerX - (cw * static_cast<int>(std::strlen(text))) / 2;
        // One combo line below the top of the lanes, per the layout request.
        const int y = sk.laneY + sk.ez2ComboDy - static_cast<int>(12.0 * bounce);
        for (const char* c = text; *c; c++) {
            const int d = *c - '0';
            if (d < 0 || d > 9) continue;
            if (sk.loaded && sk.comboImg[d]) {
                skin::draw(app.renderer, sk.comboImg[d],
                           skin::Rect{x, y, static_cast<int>(cw * cs),
                                      static_cast<int>(ch * cs)});
            } else if (sk.loaded && sk.combo) {
                skin::drawFrame(app.renderer, sk.combo, d, sk.comboFrames,
                                skin::Rect{x, y, static_cast<int>(cw * cs),
                                           static_cast<int>(ch * cs)});
            } else {
                font::drawText(app.renderer, x, y, 3, std::string(1, *c), 255, 235, 140);
            }
            x += static_cast<int>(cw * cs);
        }
        return;
    }

    // IIDX: combo sits to the right of the judgement text, no bounce.
    const int cw = sk.loaded ? sk.comboW : 36;
    const int ch = sk.loaded ? sk.comboH : 56;
    const int x = centerX + w / 2 + sk.iidxComboGap;
    const int y = textY + (baseH - ch) / 2;
    for (const char* c = text; *c; c++) {
        const int d = *c - '0';
        if (d < 0 || d > 9) continue;
        const int dx = x + (c - text) * cw;
        if (sk.loaded && sk.comboImg[d]) {
            skin::draw(app.renderer, sk.comboImg[d], skin::Rect{dx, y, cw, ch});
        } else if (sk.loaded && sk.combo) {
            skin::drawFrame(app.renderer, sk.combo, d, sk.comboFrames,
                            skin::Rect{dx, y, cw, ch}, 255, 255, 255, 255);
        } else {
            font::drawText(app.renderer, dx, y, 2, std::string(1, *c), 255, 235, 140);
        }
    }
}

void renderPlay(App& app) {
    if (!app.playValid) return;
    PlaySession& p = app.play;
    SDL_SetRenderDrawColor(app.renderer, 6, 8, 14, 255);
    SDL_RenderClear(app.renderer);

    // EZ2DJ layout: the BGA (or the jacket, or the bundled clip) is the backdrop
    // for the whole screen, and every other element is drawn on top of it.
    // With the BGA switched off the play field keeps the jacket behind it, so the
    // screen still has a backdrop instead of a black rectangle.
    if (app.bgaEnabled) bga::drawCover(app.bgaPlayer, 0, 0, kWidth, kHeight);
    else drawPlayJacket(app);

    bool doublePlay = false;
    for (const bms::Note& n : p.chart.notes)
        if (n.lane >= 8) {
            doublePlay = true;
            break;
        }

    const int judgeY = app.skin.loaded ? app.skin.judgeY : kJudgeLineY;
    if (!p.error.empty()) {
        font::drawText(app.renderer, 40, 200, 2, "PLAYBACK ERROR", 255, 120, 120);
        font::drawText(app.renderer, 40, 250, 1, p.error, 255, 170, 170);
    } else if (doublePlay) {
        drawField(app, kFieldMargin, 0, p.nowMs);
        drawField(app, kWidth - kFieldWidth - kFieldMargin, 8, p.nowMs);
    } else {
        int left = (kWidth - kFieldWidth) / 2;
        if (app.skin.loaded) left = skin::fieldLeft(app.skin, 0);
        else if (app.fieldPos == 0) left = kFieldMargin;
        else if (app.fieldPos == 2) left = kWidth - kFieldWidth - kFieldMargin;
        drawField(app, left, 0, p.nowMs);
    }

    const int hudY = judgeY;
    const int fieldL = fieldLeftOf(app);
    const int fieldW = fieldWidthOf(app);

    if (!(app.skin.loaded && app.skin.panel))
        drawRect(app.renderer, 0, hudY, kWidth, kHeight - hudY, 10, 12, 20);

    // Judgement text and combo. This call was dropped when the info bar was
    // trimmed, which is why the judgement vanished from the screen.
    drawJudgeAndCombo(app, fieldL, fieldW);

    // Info bar: score and accuracy only. Everything else crowded the panel.
    // Accuracy is measured against what has been judged so far, so it opens at
    // 100% and drifts down as misses accumulate.
    int judgedSoFar = 0;
    for (int i = 0; i < 5; i++) judgedSoFar += p.counts[i];
    const int total = p.chart.scoredNoteCount > 0 ? p.chart.scoredNoteCount : 1;
    double accuracy = judgedSoFar > 0 ? 100.0 * static_cast<double>(p.exScore) /
                                            (2.0 * static_cast<double>(judgedSoFar))
                                      : 100.0;
    if (accuracy > 100.0) accuracy = 100.0;  // the hard gauge scores double

    char line[128];
    const int textX = fieldL + 52;  // the panel's info box starts inset
    font::drawText(app.renderer, textX, hudY + 10, 1, "SCORE", 120, 170, 210);
    std::snprintf(line, sizeof line, "%d", p.exScore * 1000 / total);
    font::drawText(app.renderer, textX, hudY + 32, 1, line, 235, 240, 255);

    // Hit bursts sit above every other play element.
    if (app.skin.loaded && app.skin.explosion && app.skin.explosionFrames > 0) {
        const skin::Skin& sk = app.skin;
        const double total = sk.explosionFrames * sk.explosionFrameMs;
        SDL_SetTextureBlendMode(sk.explosion, SDL_BLENDMODE_ADD);
        for (int lane = 0; lane < p.laneCount && lane < bms::kLaneCount; lane++) {
            const double burst = p.nowMs - p.laneBurstMs[lane];
            if (burst < 0.0 || burst >= total) continue;
            const int frame = static_cast<int>(burst / std::max(1, sk.explosionFrameMs));
            const int w = p.laneScreenW[lane] > 0 ? p.laneScreenW[lane] : sk.laneWidth;
            const int cx = p.laneScreenX[lane] + w / 2 - sk.explosionW / 2;
            const int cy = p.laneJudgeY - sk.explosionH / 2;
            skin::drawFrame(app.renderer, sk.explosion, frame, sk.explosionFrames,
                            skin::Rect{cx, cy, sk.explosionW, sk.explosionH});
        }
        SDL_SetTextureBlendMode(sk.explosion, SDL_BLENDMODE_BLEND);
    }

    {
        Uint8 jr = 0, jg = 0, jb = 0;
        judgeColorOf(p.chart.rank, jr, jg, jb);
        Uint8 gr = 0, gg = 0, gb = 0;
        gaugeColorOf(app.gaugeMode, gr, gg, gb);
        font::drawText(app.renderer, textX, hudY + 76, 1, judge::rankName(p.chart.rank), jr, jg, jb);
        const char* bar = gaugeName(app.gaugeMode);
        const int w = font::textWidth(judge::rankName(p.chart.rank), 1);
        font::drawText(app.renderer, textX + w + 12, hudY + 76, 1, bar, gr, gg, gb);
    }

    font::drawText(app.renderer, textX, hudY + 100, 1, "ACCURACY", 120, 170, 210);
    std::snprintf(line, sizeof line, "%.2f%%", accuracy);
    font::drawText(app.renderer, textX, hudY + 122, 1, line, 235, 240, 255);

}

// -------------------------------------------------------------------- input

void handleKey(App& app, SDL_Keycode key, int scancode) {
    if (key == SDLK_ESCAPE) {
        if (app.screen == Screen::Play && key == SDLK_v) {
        toggleBga(app);
        return;
    }
    if (app.screen == Screen::Play) stopPlay(app);
        else if (app.screen == Screen::Info)
            startBlackFade(app, static_cast<int>(Screen::List), kActionNone);
        else app.running = false;
        return;
    }

    // Same rule as the pad: while a transition runs, or while the song is still
    // loading, the visible screen is not the one that would receive the key.
    if (app.screen == Screen::Loading || app.transition.phase != App::Transition::Phase::None)
        return;
    if (app.screen == Screen::Play) {
        if (key == SDLK_TAB) {
            app.play.autoplay = !app.play.autoplay;
            return;
        }
        const int lane = laneForKey(app, scancode);
        if (lane >= 0) {
            app.play.laneHeld[lane] = true;
            app.play.laneHeldByAxis[lane] = false;
        }
        pressLane(app, lane);
        return;
    }
    if (app.screen == Screen::Keys) {
        if (app.listenLane >= 0 && !app.listenButton && !app.listenAxis) {
            keymap::addKey(app.keys, app.listenLane, scancode);
            app.listenLane = -1;
            saveKeymap(app);
            return;
        }
        if (key == SDLK_UP) app.keyCursor = (app.keyCursor + keymap::kLanes - 1) % keymap::kLanes;
        else if (key == SDLK_DOWN) app.keyCursor = (app.keyCursor + 1) % keymap::kLanes;
        return;
    }
    if (app.screen == Screen::Info) {
        if (key == SDLK_v) {
            toggleBga(app);
            return;
        }
        if (key == SDLK_RETURN || key == SDLK_SPACE)
            startBlackFade(app, -1, kActionBeginLoad);
        else if (key == SDLK_y) cycleAutoMode(app);
        else if (key == SDLK_LEFT) app.speedIdx = (app.speedIdx + 4) % 5;
        else if (key == SDLK_RIGHT) app.speedIdx = (app.speedIdx + 1) % 5;
        else if (key == SDLK_r) app.randomMode = (app.randomMode + 1) % 10;
        else if (key == SDLK_g) app.gaugeMode = (app.gaugeMode + 1) % 3;
        else if (key == SDLK_a) cycleAutoMode(app);
        else if (key == SDLK_b || key == SDLK_BACKSPACE)
            startBlackFade(app, static_cast<int>(Screen::List), kActionNone);
        return;
    }
    if (app.screen == Screen::Result) {
        startBlackFade(app, static_cast<int>(Screen::List), kActionNone);
        return;
    }
    if (app.screen == Screen::Skins) {
        const int count = static_cast<int>(app.skinNames.size());
        if ((key == SDLK_UP || key == SDLK_DOWN) && count > 0) {
            const int step = (key == SDLK_UP) ? count - 1 : 1;
            app.skinCursor = (app.skinCursor + step) % count;
        } else if (key == SDLK_RETURN || key == SDLK_SPACE) {
            if (count > 0) applySkin(app, app.skinNames[static_cast<size_t>(app.skinCursor)]);
        } else if (key == SDLK_b || key == SDLK_BACKSPACE) {
            startBlackFade(app, static_cast<int>(Screen::List), kActionNone);
        }
        return;
    }
    if (key == SDLK_UP) {
        if (!app.songs.empty()) {
            app.songCursor = (app.songCursor + static_cast<int>(app.songs.size()) - 1) %
                             static_cast<int>(app.songs.size());
        }
    } else if (key == SDLK_DOWN) {
        if (!app.songs.empty()) {
            app.songCursor = (app.songCursor + 1) % static_cast<int>(app.songs.size());
        }
    } else if (key == SDLK_y) {
        cycleAutoMode(app);
    } else if (key == SDLK_RETURN || key == SDLK_SPACE) {
        app.chartCursor = 0;
        startBlackFade(app, -1, kActionOpenChart);
    } else if (key == SDLK_q) {
        app.running = false;
    }
}

// Releasing a key or button clears the beam for that lane.
void releaseLane(App& app, int lane) {
    if (lane >= 0 && lane < bms::kLaneCount) app.play.laneHeld[lane] = false;
}

void toggleBga(App& app);

void handlePadButton(App& app, Uint8 button) {
    app.lastButton = static_cast<int>(button);

    // A transition is mid-flight: the screen underneath is not the one the
    // player is looking at, so swallow the press.
    if (app.screen == Screen::Loading || app.transition.phase != App::Transition::Phase::None)
        return;

    if (app.screen == Screen::Play) {
        if (button == SDL_CONTROLLER_BUTTON_START) {
            stopPlay(app);
            return;
        }
        if (button == SDL_CONTROLLER_BUTTON_BACK) {
            app.play.autoplay = !app.play.autoplay;
            return;
        }
        if (button == SDL_CONTROLLER_BUTTON_RIGHTSTICK) {
            toggleBga(app);
            return;
        }
        const int lane = laneForButton(app, button);
        if (lane >= 0) {
            app.play.laneHeld[lane] = true;
            app.play.laneHeldByAxis[lane] = false;
        }
        pressLane(app, lane);
        return;
    }
    if ((app.screen == Screen::List || app.screen == Screen::Info) &&
        button == SDL_CONTROLLER_BUTTON_RIGHTSTICK) {
        toggleBga(app);
        return;
    }
    if (app.screen == Screen::Keys) {
        if (app.listenLane >= 0 && app.listenButton) {
            int recorded = static_cast<int>(button);
            if (app.keys.padLabels == 0) {
                // Store what the lookup will compare against.
                switch (recorded) {
                    case 0: recorded = 1; break;
                    case 1: recorded = 0; break;
                    case 2: recorded = 3; break;
                    case 3: recorded = 2; break;
                    default: break;
                }
            }
            keymap::addButton(app.keys, app.listenLane, recorded);
            app.listenLane = -1;
            saveKeymap(app);
            return;
        }
        if (button == SDL_CONTROLLER_BUTTON_START) {
            saveKeymap(app);
            app.screen = Screen::List;
            return;
        }
        if (button == SDL_CONTROLLER_BUTTON_DPAD_UP)
            app.keyCursor = (app.keyCursor + keymap::kLanes - 1) % keymap::kLanes;
        else if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN)
            app.keyCursor = (app.keyCursor + 1) % keymap::kLanes;
        else if (button == SDL_CONTROLLER_BUTTON_A) {
            app.listenLane = app.keyCursor;
            app.listenButton = false;
        } else if (button == SDL_CONTROLLER_BUTTON_Y) {
            app.listenLane = app.keyCursor;
            app.listenButton = true;
        } else if (button == SDL_CONTROLLER_BUTTON_X) {
            keymap::clearLane(app.keys, app.keyCursor);
            saveKeymap(app);
        } else if (button == SDL_CONTROLLER_BUTTON_B) {
            app.keys.padLabels = app.keys.padLabels ? 0 : 1;
            saveKeymap(app);
        } else if (button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) {
            app.listenLane = app.keyCursor;
            app.listenButton = false;
            app.listenAxis = true;
        } else if (button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) {
            // Walk the layouts the build actually supports (5, 7, 9). The old
            // fixed list still mentioned 10 and 14 keys, so the cycle landed on
            // layouts that no longer exist.
            const int current = keymap::layoutOf(app.keys);
            int idx = 0;
            for (int i = 0; i < keymap::kLayouts; i++)
                if (keymap::kLayoutList[i] == current) idx = i;
            const int next = keymap::kLayoutList[(idx + 1) % keymap::kLayouts];
            keymap::setLayout(app.keys, next);
            app.keyCursor = 0;
            saveKeymap(app);
        }
        return;
    }
    if (app.screen == Screen::Info) {
        const bms::Song* song = currentSong(app);
        const int charts = song ? static_cast<int>(song->charts.size()) : 0;
        if (button == g_menu.confirm) {
            startBlackFade(app, -1, kActionBeginLoad);
        } else if (button == SDL_CONTROLLER_BUTTON_DPAD_UP && charts > 0) {
            app.chartCursor = (app.chartCursor + charts - 1) % charts;
            clampAutoMode(app);
            openChart(app);
        } else if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN && charts > 0) {
            app.chartCursor = (app.chartCursor + 1) % charts;
            clampAutoMode(app);
            openChart(app);
        } else if (button == SDL_CONTROLLER_BUTTON_DPAD_LEFT) {
            app.speedIdx = (app.speedIdx + 4) % 5;
        } else if (button == SDL_CONTROLLER_BUTTON_DPAD_RIGHT) {
            app.speedIdx = (app.speedIdx + 1) % 5;
        } else if (button == g_menu.keyConfig) {
            // Y toggles the assist line (GUIDE) here.
            cycleAutoMode(app);

        } else if (button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER) {
            app.randomMode = (app.randomMode + 1) % 10;
        } else if (button == SDL_CONTROLLER_BUTTON_LEFTSHOULDER) {
            app.gaugeMode = (app.gaugeMode + 1) % 3;
        } else if (button == g_menu.back) {
            app.screen = Screen::List;
        }
        return;
    }
    if (app.screen == Screen::Result) {
        startBlackFade(app, static_cast<int>(Screen::List), kActionNone);
        return;
    }
    if (app.screen == Screen::Skins) {
        const int count = static_cast<int>(app.skinNames.size());
        if (button == SDL_CONTROLLER_BUTTON_DPAD_UP && count > 0) {
            app.skinCursor = (app.skinCursor + count - 1) % count;
        } else if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN && count > 0) {
            app.skinCursor = (app.skinCursor + 1) % count;
        } else if (button == g_menu.confirm && count > 0) {
            applySkin(app, app.skinNames[static_cast<size_t>(app.skinCursor)]);
        } else if (button == g_menu.back) {
            startBlackFade(app, static_cast<int>(Screen::List), kActionNone);
        }
        return;
    }
    if (button == SDL_CONTROLLER_BUTTON_DPAD_UP) {
        if (!app.songs.empty()) {
            app.songCursor = (app.songCursor + static_cast<int>(app.songs.size()) - 1) %
                             static_cast<int>(app.songs.size());
        }
    } else if (button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) {
        if (!app.songs.empty()) {
            app.songCursor = (app.songCursor + 1) % static_cast<int>(app.songs.size());
        }
    } else if (button == g_menu.assist) {
        cycleAutoMode(app);
    } else if (button == SDL_CONTROLLER_BUTTON_START) {
        // Plus opens the skin picker.
        refreshSkinNames(app);
        startBlackFade(app, static_cast<int>(Screen::Skins), kActionNone);
    } else if (button == SDL_CONTROLLER_BUTTON_BACK) {
        // Minus opens the key configuration.
        startBlackFade(app, static_cast<int>(Screen::Keys), kActionNone);
    } else if (button == g_menu.keyConfig) {
        app.screen = Screen::Keys;
    } else if (button == g_menu.confirm || button == SDL_CONTROLLER_BUTTON_A) {
        app.chartCursor = 0;
        startBlackFade(app, -1, kActionOpenChart);
    }
}

bool init(App& app, const std::string& root) {
#ifdef __SWITCH__
    // romfs:/ only exists after this call; without it the glyph atlas cannot be
    // opened and every character falls back to a placeholder box.
    romfsInit();
#endif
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
    bga::init(app.menuBga, app.renderer);
    bga::ensureBackground(app.menuBga, 0.0);
    bga::init(app.bgaPlayer, app.renderer);

    // Pair actions with the printed labels the player actually reads.
    g_menu.confirm = SDL_CONTROLLER_BUTTON_B;   // printed B
    g_menu.back = SDL_CONTROLLER_BUTTON_A;      // printed A
    g_menu.assist = SDL_CONTROLLER_BUTTON_X;    // printed X
    g_menu.keyConfig = SDL_CONTROLLER_BUTTON_Y; // printed Y
    std::printf("pad: open=%s back=%s assist=%s keys=%s\n", padName(g_menu.confirm).c_str(),
                padName(g_menu.back).c_str(), padName(g_menu.assist).c_str(),
                padName(g_menu.keyConfig).c_str());

    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (SDL_IsGameController(i)) {
            app.pad = SDL_GameControllerOpen(i);
            if (app.pad) break;
        }
    }

#ifdef __SWITCH__
    // The bundled default skin lives in romfs; copy every file of it to the SD
    // card once so it can be edited there. Enumerating the directory means new
    // assets (per-lane notes, split judgement images...) ship without a code
    // change.
    {
    }

    app.keymapPath = "sdmc:/switch/bms-nx/keymap.txt";
#else
    app.keymapPath = "keymap.txt";
#endif
    {
        std::string err;
        if (!keymap::load(app.keymapPath, app.keys, err)) {
            // Defaults (or a freshly reset layout): write them out so the file on
            // the SD card matches what the game is using.
            keymap::save(app.keymapPath, app.keys, err);
        }
    }

#ifdef __SWITCH__
    syncBundledSkin();
#endif

    // One line names the active skin; editing it by hand is a supported way to
    // switch skins until the in-game picker lands.
#ifdef __SWITCH__
    app.skinDir = "sdmc:/switch/bms-nx/skins/";
    const char* skinSel = "sdmc:/switch/bms-nx/skin.txt";
#else
    app.skinDir = "skins/";
    const char* skinSel = "skin.txt";
#endif
    {
        std::ifstream sel(skinSel);
        std::string name;
        std::getline(sel, name);
        while (!name.empty() && (name.back() == '\r' || name.back() == ' ')) name.pop_back();
            if (name.empty()) name = "default";
        app.skinFile = skinSel;
        app.skinCursor = 0;
        std::string err;
        if (!skin::load(app.renderer, app.skinDir + name, app.skin, err)) {
            std::printf("skin: %s (using built-in drawing)\n", err.c_str());
        }
    }

    // The mixer has to exist before the menus, because the skin's music plays
    // there: it used to be opened only when a song started, so every menu sound
    // was dropped on the floor.
    if (!audio::init()) logLine("audio: device failed to open at startup");
    else logLine("audio: device open at startup");

    // Skin sounds: missing files simply leave the sample empty.
    auto loadCue = [&](const std::string& path, wav::Sample& sample) {
        if (path.empty()) {
            logLine("sound: no path given (missing key and no default file)");
            return;
        }
        std::string err;
        if (!wav::load(path, sample, err)) {
            logLine("sound: %s", err.c_str());
        } else {
            logLine("sound: %s loaded, %d frames", path.c_str(), sample.frames);
        }
    };
    logLine("skin: dir=%s", app.skin.dir.c_str());
    loadCue(app.skin.cursorPath, app.cursorSnd);
    loadCue(app.skin.clearPath, app.clearSnd);
    loadCue(app.skin.failPath, app.failSnd);
    loadCue(app.skin.gameoverPath, app.gameoverSnd);
    app.clearLoop = app.skin.clearLoop;
    app.failLoop = app.skin.failLoop;

#ifdef __SWITCH__
    app.cachePath = "sdmc:/switch/bms-nx/library.dat";
#else
    app.cachePath = "library.dat";
#endif
    songdb::load(app.cachePath, app.cache);
#ifdef __SWITCH__
    app.scorePath = "sdmc:/switch/bms-nx/scores.dat";
#else
    app.scorePath = "scores.dat";
#endif
    songdb::loadScores(app.scorePath, app.scores);

    // A plain directory walk first: it only stats files, so a library that has
    // not changed is ready immediately from the cache.
    bms::scanFolder(root, app.foundCharts, 3);
    songdb::diff(app.cache, app.foundCharts, app.stale, app.scanRemoved);

    std::printf("bms-nx: %d files on disk, %d cached, %d to re-read\n",
                static_cast<int>(app.foundCharts.size()), static_cast<int>(app.cache.size()),
                static_cast<int>(app.stale.size()));

    if (app.stale.empty() && app.scanRemoved == 0 && !app.cache.empty()) {
        std::vector<bms::Entry> charts;
        charts.reserve(app.cache.size());
        for (const songdb::Entry& e : app.cache) {
            if (e.lanes == 0) continue;  // double play charts are not playable here
            bms::Entry entry;
            entry.path = e.path;
            entry.title = e.title;
            entry.artist = e.artist;
            charts.push_back(std::move(entry));
        }
        bms::groupSongs(std::move(charts), app.songs);
        std::printf("bms-nx: %d songs from the cache\n", static_cast<int>(app.songs.size()));
    } else {
        app.scanIndex = 0;
        app.screen = Screen::Scanning;
    }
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
                case SDL_KEYUP:
                    if (app.screen == Screen::Play)
                        releaseLane(app, laneForKey(app, event.key.keysym.scancode));
                    break;
                case SDL_CONTROLLERBUTTONUP:
                    if (app.screen == Screen::Play)
                        releaseLane(app, laneForButton(app, event.cbutton.button));
                    break;
                case SDL_KEYDOWN:
                    // Only escaping the loading screen is allowed while it runs.
                    if (app.screen == Screen::Loading) {
                        if (event.key.keysym.sym == SDLK_ESCAPE) cancelLoad(app);
                        break;
                    }
                    handleKey(app, event.key.keysym.sym, event.key.keysym.scancode);
                    break;
                case SDL_CONTROLLERBUTTONDOWN:
                    if (app.screen == Screen::Loading) {
                        if (event.cbutton.button == SDL_CONTROLLER_BUTTON_START) cancelLoad(app);
                        break;
                    }
                    handlePadButton(app, event.cbutton.button);
                    break;
                case SDL_CONTROLLERAXISMOTION: {
                    if (app.screen == Screen::Loading) break;
                    const int axis = event.caxis.axis;
                    const int value = event.caxis.value;
                    if (app.screen == Screen::Keys) {
                        // ZL/ZR arrive as axes; let a trigger pull satisfy a
                        // "press a button" prompt by binding the axis instead.
                        constexpr int kTriggerLeft = 5, kTriggerRight = 4;
                        if (app.listenLane >= 0 && app.listenButton &&
                            (axis == kTriggerLeft || axis == kTriggerRight)) {
                            if (value > 16000) {
                                keymap::addAxis(app.keys, app.listenLane, axis, 1);
                                app.listenLane = -1;
                                app.listenButton = false;
                                saveKeymap(app);
                            }
                            break;
                        }
                        if (app.listenLane >= 0 && app.listenAxis) {
                            constexpr int kThreshold = 16000;
                            if (value > kThreshold || value < -kThreshold) {
                                keymap::addAxis(app.keys, app.listenLane, axis,
                                                value < 0 ? -1 : 1);
                                app.listenLane = -1;
                                app.listenAxis = false;
                                saveKeymap(app);
                            }
                        }
                    } else if (app.screen == Screen::Play) {
                        const int lane = keymap::laneForAxis(app.keys, axis, value);
                        if (lane >= 0) {
                            const bool down = value > 16000 || value < -16000;
                            if (down) {
                                if (!app.play.laneHeld[lane]) pressLane(app, lane);
                                app.play.laneHeld[lane] = true;
                                app.play.laneHeldByAxis[lane] = true;
                                app.play.laneAxisAt[lane] = app.play.nowMs;
                            } else {
                                app.play.laneHeld[lane] = false;
                                app.play.laneHeldByAxis[lane] = false;
                            }
                        }
                    }
                    break;
                }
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

        // Menu music and the cursor click.
        {
            const bool menuOpen = app.screen == Screen::List || app.screen == Screen::Info ||
                                  app.screen == Screen::Skins || app.screen == Screen::Result;
            updateCue(app);

            const int row = (app.screen == Screen::Info) ? app.chartCursor : app.songCursor;
            if (menuOpen && row != app.lastCursorSound) {
                app.lastCursorSound = row;
                if (app.cursorSnd.frames > 0) audio::trigger(&app.cursorSnd, 1.0f, false);
            }
        }

        // The menu clip keeps playing so the list background is never static.
        bga::tickVideo(app.menuBga, static_cast<double>(SDL_GetTicks()));

        switch (app.screen) {
            case Screen::List:
                updateListArtwork(app);
                renderList(app);
                break;
            case Screen::Info:
                renderInfo(app);
                break;
            case Screen::Play:
                updatePlay(app);
                renderPlay(app);
                break;
            case Screen::Keys:
                renderKeys(app);
                break;
            case Screen::Result:
                renderResult(app);
                break;
            case Screen::Skins:
                renderSkins(app);
                break;
            case Screen::Scanning:
                stepScan(app);
                if (app.screen == Screen::Scanning) renderScanning(app);
                break;
            case Screen::Loading:
                stepLoad(app);
                if (app.screen == Screen::Loading) renderLoading(app);
                break;
        }
        updateTransition(app);
        renderTransition(app);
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
