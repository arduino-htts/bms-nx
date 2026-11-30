#include "keymap.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace keymap {
namespace {

// SDL_SCANCODE_* numbers, so the file stays meaningful without SDL headers.
constexpr int kScancodeZ = 29;
constexpr int kScancodeS = 22;
constexpr int kScancodeX = 27;
constexpr int kScancodeD = 7;
constexpr int kScancodeC = 6;
constexpr int kScancodeF = 9;
constexpr int kScancodeV = 25;
constexpr int kScancodeLShift = 225;
constexpr int kScancodeRShift = 229;
constexpr int kScancodeK = 14;
constexpr int kScancodeL = 15;
constexpr int kScancodeSemicolon = 51;
constexpr int kScancodeApostrophe = 52;
constexpr int kScancodeComma = 54;
constexpr int kScancodePeriod = 55;
constexpr int kScancodeSlash = 56;

// SDL_GameControllerButton numbers.
constexpr int kBtnA = 0;
constexpr int kBtnB = 1;
constexpr int kBtnX = 2;
constexpr int kBtnY = 3;
constexpr int kBtnLeftShoulder = 9;
constexpr int kBtnRightShoulder = 10;
constexpr int kBtnDpadLeft = 13;
constexpr int kBtnDpadRight = 14;
constexpr int kBtnLeftStick = 7;
constexpr int kBtnRightStick = 8;

// Positional <-> labelled order for the four face buttons.
int faceSwapped(int button) {
    switch (button) {
        case 0: return 1;  // A <-> B
        case 1: return 0;
        case 2: return 3;  // X <-> Y
        case 3: return 2;
        default: return button;
    }
}

}  // namespace

Map defaults() {
    Map m{};
    for (int i = 0; i < kLanes; i++) {
        for (int j = 0; j < kMaxPerLane; j++) {
            m.keys[i][j] = kNoKey;
            m.buttons[i][j] = kNoButton;
        }
        for (int j = 0; j < 2; j++) {
            m.axes[i][j] = -1;
            m.axisDirs[i][j] = 0;
        }
    }
    m.padLabels = 1;
    m.layout = 7;

    // 1P, LR2/IIDX style, with the scratch reachable from either shift.
    addKey(m, 0, kScancodeLShift);
    addKey(m, 0, kScancodeRShift);
    addKey(m, 1, kScancodeZ);
    addKey(m, 2, kScancodeS);
    addKey(m, 3, kScancodeX);
    addKey(m, 4, kScancodeD);
    addKey(m, 5, kScancodeC);
    addKey(m, 6, kScancodeF);
    addKey(m, 7, kScancodeV);

    // 2P side on the right hand.
    addKey(m, 8, kScancodeRShift);
    addKey(m, 9, kScancodeK);
    addKey(m, 10, kScancodeL);
    addKey(m, 11, kScancodeSemicolon);
    addKey(m, 12, kScancodeApostrophe);
    addKey(m, 13, kScancodeComma);
    addKey(m, 14, kScancodePeriod);
    addKey(m, 15, kScancodeSlash);

    // Pad: face buttons, shoulders and stick clicks, with duplicates on the
    // middle keys and the scratch the way 7/5 key layouts are actually played.
    addButton(m, 0, kBtnDpadLeft);
    addButton(m, 0, kBtnDpadRight);
    addButton(m, 1, kBtnA);
    addButton(m, 1, kBtnLeftShoulder);
    addButton(m, 2, kBtnB);
    addButton(m, 3, kBtnX);
    addButton(m, 4, kBtnY);
    addButton(m, 5, kBtnA);
    addButton(m, 5, kBtnLeftShoulder);
    addButton(m, 6, kBtnB);
    addButton(m, 6, kBtnRightShoulder);
    addButton(m, 7, kBtnX);
    addButton(m, 7, kBtnRightStick);
    addButton(m, 8, kBtnLeftStick);

    addAxis(m, 0, 0, -1);  // left stick left fires the scratch
    return m;
}

bool load(const std::string& path, Map& out, std::string& error) {
    (void)error;  // a missing file is not an error: defaults apply
    std::ifstream f(path);
    if (!f) {
        out = defaults();
        return false;
    }
    Map m = defaults();
    for (int i = 0; i < kLanes; i++) clearLane(m, i);

    // Bindings written before the pad order was corrected store swapped button
    // numbers, which cannot be repaired by flipping the flag. Require the new
    // format version so an old file is replaced by correct defaults.
    constexpr int kFormatVersion = 2;
    std::string line;
    int version = 0;
    while (std::getline(f, line)) {
        std::istringstream ss(line);
        std::string token;
        ss >> token;
        if (token == "version") {
            ss >> version;
            break;
        }
        if (!token.empty() && token[0] != '#') break;
    }
    if (version < kFormatVersion) {
        f.clear();
        f.seekg(0, std::ios::beg);
        out = defaults();
        return false;
    }
    f.clear();
    f.seekg(0, std::ios::beg);

    while (std::getline(f, line)) {
        std::istringstream ss(line);
        std::string token;
        ss >> token;
        if (token.empty() || token[0] == '#') continue;
        if (token == "layout") {
            int v = 7;
            ss >> v;
            m.layout = (v == 5 || v == 7 || v == 10 || v == 14) ? v : 7;
            continue;
        }
        if (token == "padlabels") {
            int v = 0;
            ss >> v;
            m.padLabels = (v != 0) ? 1 : 0;
            continue;
        }
        int lane = -1;
        if (token == "lane") ss >> lane;
        else lane = std::atoi(token.c_str());
        if (lane < 0 || lane >= kLanes) continue;

        clearLane(m, lane);
        std::string what;
        while (ss >> what) {
            if (what == "key") {
                int code = kNoKey;
                ss >> code;
                addKey(m, lane, code);
            } else if (what == "button" || what == "button2") {
                int code = kNoButton;
                ss >> code;
                addButton(m, lane, code);
            } else if (what == "axis") {
                int axis = -1, dir = 0;
                ss >> axis >> dir;
                addAxis(m, lane, axis, dir);
            }
        }
    }
    out = m;
    return true;
}

bool save(const std::string& path, const Map& map, std::string& error) {
    std::ofstream f(path, std::ios::trunc);
    if (!f) {
        error = "cannot write " + path;
        return false;
    }
    f << "# bms-nx keymap\n";
    f << "version 2\n";
    f << "# layout 5 | 7 | 10 | 14\n";
    f << "# padlabels 1 = A/B/X/Y follow the printed labels, 0 = positional\n";
    f << "# lane <n> [key <scancode>]... [button <button>]... [axis <axis> <dir>]...\n";
    f << "layout " << map.layout << "\n";
    f << "padlabels " << map.padLabels << "\n";
    for (int i = 0; i < kLanes; i++) {
        f << "lane " << i;
        for (int j = 0; j < map.keyCount[i]; j++) f << " key " << map.keys[i][j];
        for (int j = 0; j < map.buttonCount[i]; j++) f << " button " << map.buttons[i][j];
        for (int j = 0; j < map.axisCount[i]; j++)
            f << " axis " << map.axes[i][j] << " " << map.axisDirs[i][j];
        f << "\n";
    }
    return static_cast<bool>(f);
}

int laneForScancode(const Map& map, int scancode) {
    if (scancode == kNoKey) return -1;
    for (int i = 0; i < kLanes; i++)
        for (int j = 0; j < map.keyCount[i]; j++)
            if (map.keys[i][j] == scancode) return i;
    return -1;
}

int laneForButton(const Map& map, int button) {
    if (button < 0) return -1;
    const int wanted = (map.padLabels == 0) ? faceSwapped(button) : button;
    for (int i = 0; i < kLanes; i++)
        for (int j = 0; j < map.buttonCount[i]; j++)
            if (map.buttons[i][j] == wanted) return i;
    return -1;
}

int displayButton(const Map& map, int stored) {
    if (stored < 0) return stored;
    return (map.padLabels == 0) ? faceSwapped(stored) : stored;
}

int laneForAxis(const Map& map, int axis, int value) {
    if (axis < 0) return -1;
    constexpr int kThreshold = 16000;  // roughly half deflection
    for (int i = 0; i < kLanes; i++) {
        for (int j = 0; j < map.axisCount[i]; j++) {
            if (map.axes[i][j] != axis) continue;
            if (map.axisDirs[i][j] >= 0 && value > kThreshold) return i;
            if (map.axisDirs[i][j] < 0 && value < -kThreshold) return i;
        }
    }
    return -1;
}

void addKey(Map& map, int lane, int scancode) {
    if (lane < 0 || lane >= kLanes || scancode == kNoKey) return;
    for (int j = 0; j < map.keyCount[lane]; j++)
        if (map.keys[lane][j] == scancode) return;
    if (map.keyCount[lane] >= kMaxPerLane) return;
    map.keys[lane][map.keyCount[lane]++] = scancode;
}

void addButton(Map& map, int lane, int button) {
    if (lane < 0 || lane >= kLanes || button < 0) return;
    for (int j = 0; j < map.buttonCount[lane]; j++)
        if (map.buttons[lane][j] == button) return;
    if (map.buttonCount[lane] >= kMaxPerLane) return;
    map.buttons[lane][map.buttonCount[lane]++] = button;
}

void addAxis(Map& map, int lane, int axis, int dir) {
    if (lane < 0 || lane >= kLanes || axis < 0) return;
    const int d = (dir >= 0) ? 1 : -1;
    for (int j = 0; j < map.axisCount[lane]; j++)
        if (map.axes[lane][j] == axis && map.axisDirs[lane][j] == d) return;
    if (map.axisCount[lane] >= 2) return;
    map.axes[lane][map.axisCount[lane]] = axis;
    map.axisDirs[lane][map.axisCount[lane]] = d;
    map.axisCount[lane]++;
}

void clearLane(Map& map, int lane) {
    if (lane < 0 || lane >= kLanes) return;
    map.keyCount[lane] = 0;
    map.buttonCount[lane] = 0;
    map.axisCount[lane] = 0;
    for (int j = 0; j < kMaxPerLane; j++) {
        map.keys[lane][j] = kNoKey;
        map.buttons[lane][j] = kNoButton;
    }
    for (int j = 0; j < 2; j++) {
        map.axes[lane][j] = -1;
        map.axisDirs[lane][j] = 0;
    }
}

}  // namespace keymap
