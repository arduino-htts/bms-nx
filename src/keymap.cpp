#include "keymap.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace keymap {

const int kLayoutList[kLayouts] = {5, 7, 9};

namespace {

// SDL_SCANCODE_* numbers, so the file stays meaningful without SDL headers.
constexpr int kScancodeG = 10;
constexpr int kScancodeB = 5;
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

int faceSwapped(int button) {
    switch (button) {
        case 0: return 1;  // A <-> B
        case 1: return 0;
        case 2: return 3;  // X <-> Y
        case 3: return 2;
        default: return button;
    }
}

void clear(Set& set) {
    for (int i = 0; i < kLanes; i++) {
        set.keyCount[i] = 0;
        set.buttonCount[i] = 0;
        set.axisCount[i] = 0;
        for (int j = 0; j < kMaxPerLane; j++) {
            set.keys[i][j] = kNoKey;
            set.buttons[i][j] = kNoButton;
        }
        for (int j = 0; j < 2; j++) {
            set.axes[i][j] = -1;
            set.axisDirs[i][j] = 0;
        }
    }
}

void addKeyTo(Set& set, int lane, int scancode) {
    if (lane < 0 || lane >= kLanes || scancode == kNoKey) return;
    for (int j = 0; j < set.keyCount[lane]; j++)
        if (set.keys[lane][j] == scancode) return;
    if (set.keyCount[lane] >= kMaxPerLane) return;
    set.keys[lane][set.keyCount[lane]++] = scancode;
}

void addButtonTo(Set& set, int lane, int button) {
    if (lane < 0 || lane >= kLanes || button < 0) return;
    for (int j = 0; j < set.buttonCount[lane]; j++)
        if (set.buttons[lane][j] == button) return;
    if (set.buttonCount[lane] >= kMaxPerLane) return;
    set.buttons[lane][set.buttonCount[lane]++] = button;
}

void addAxisTo(Set& set, int lane, int axis, int dir) {
    if (lane < 0 || lane >= kLanes || axis < 0) return;
    const int d = (dir >= 0) ? 1 : -1;
    for (int j = 0; j < set.axisCount[lane]; j++)
        if (set.axes[lane][j] == axis && set.axisDirs[lane][j] == d) return;
    if (set.axisCount[lane] >= 2) return;
    set.axes[lane][set.axisCount[lane]] = axis;
    set.axisDirs[lane][set.axisCount[lane]] = d;
    set.axisCount[lane]++;
}

// Every layout starts from the same pad layout; players then specialise each.
void fillDefaults(Set& set, int layout) {
    clear(set);
    addKeyTo(set, 0, kScancodeLShift);
    addKeyTo(set, 0, kScancodeRShift);
    addKeyTo(set, 1, kScancodeZ);
    addKeyTo(set, 2, kScancodeS);
    addKeyTo(set, 3, kScancodeX);
    addKeyTo(set, 4, kScancodeD);
    addKeyTo(set, 5, kScancodeC);
    addKeyTo(set, 6, kScancodeF);
    addKeyTo(set, 7, kScancodeV);

    addKeyTo(set, 8, kScancodeRShift);
    addKeyTo(set, 9, kScancodeK);
    addKeyTo(set, 10, kScancodeL);
    addKeyTo(set, 11, kScancodeSemicolon);
    addKeyTo(set, 12, kScancodeApostrophe);
    addKeyTo(set, 13, kScancodeComma);
    addKeyTo(set, 14, kScancodePeriod);
    addKeyTo(set, 15, kScancodeSlash);

    addButtonTo(set, 0, kBtnDpadLeft);
    addButtonTo(set, 0, kBtnDpadRight);
    addButtonTo(set, 1, kBtnA);
    addButtonTo(set, 1, kBtnLeftShoulder);
    addButtonTo(set, 2, kBtnB);
    addButtonTo(set, 3, kBtnX);
    addButtonTo(set, 4, kBtnY);
    addButtonTo(set, 5, kBtnA);
    addButtonTo(set, 5, kBtnLeftShoulder);
    addButtonTo(set, 6, kBtnB);
    addButtonTo(set, 6, kBtnRightShoulder);
    addButtonTo(set, 7, kBtnX);
    addButtonTo(set, 7, kBtnRightStick);
    addButtonTo(set, 8, kBtnLeftStick);

    addAxisTo(set, 0, 0, -1);

    // Nine key (pop'n) charts use no scratch: lanes 1..9 are the nine keys, so
    // they get a home row of letters and every face button.
    if (layout == 9) {
        clear(set);
        static const int kNineKeys[9] = {kScancodeZ, kScancodeS, kScancodeX, kScancodeD, kScancodeC,
                                         kScancodeF, kScancodeV, kScancodeG, kScancodeB};
        for (int i = 0; i < 9; i++) addKeyTo(set, i + 1, kNineKeys[i]);

        addButtonTo(set, 1, kBtnA);
        addButtonTo(set, 2, kBtnB);
        addButtonTo(set, 3, kBtnX);
        addButtonTo(set, 4, kBtnY);
        addButtonTo(set, 5, kBtnLeftShoulder);
        addButtonTo(set, 6, kBtnRightShoulder);
        addButtonTo(set, 7, kBtnLeftStick);
        addButtonTo(set, 8, kBtnRightStick);
        addButtonTo(set, 9, kBtnDpadRight);
    }
}

}  // namespace

int layoutIndexOf(int layout) {
    for (int i = 0; i < kLayouts; i++)
        if (kLayoutList[i] == layout) return i;
    return -1;  // a layout this build no longer has
}

int layoutOf(const Map& map) { return kLayoutList[map.active]; }

void setLayout(Map& map, int layout) {
    const int index = layoutIndexOf(layout);
    if (index >= 0) map.active = index;
}

const Set& activeSet(const Map& map) { return map.sets[map.active]; }
Set& activeSet(Map& map) { return map.sets[map.active]; }

Map defaults() {
    Map m;
    for (int i = 0; i < kLayouts; i++) fillDefaults(m.sets[i], kLayoutList[i]);
    m.active = 1;
    m.padLabels = 1;
    return m;
}

bool load(const std::string& path, Map& out, std::string& error) {
    (void)error;
    std::ifstream f(path);
    if (!f) {
        out = defaults();
        return false;
    }

    constexpr int kFormatVersion = 3;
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
        out = defaults();
        return false;
    }
    f.clear();
    f.seekg(0, std::ios::beg);

    Map m = defaults();
    int section = m.active;
    while (std::getline(f, line)) {
        std::istringstream ss(line);
        std::string token;
        ss >> token;
        if (token.empty() || token[0] == '#') continue;

        if (token == "version") continue;
        if (token == "padlabels") {
            int v = 1;
            ss >> v;
            m.padLabels = (v != 0) ? 1 : 0;
            continue;
        }
        if (token == "active") {
            int v = 7;
            ss >> v;
            const int index = layoutIndexOf(v);
            if (index >= 0) {
                m.active = index;
                section = index;
            } else {
                section = -1;
            }
            continue;
        }
        if (token.size() > 2 && token.front() == '[' && token.back() == ']') {
            const int layout = std::atoi(token.substr(1, token.size() - 2).c_str());
            section = layoutIndexOf(layout);
            continue;
        }

        int lane = -1;
        if (token == "lane") ss >> lane;
        else lane = std::atoi(token.c_str());
        if (lane < 0 || lane >= kLanes) continue;
        // Lines belonging to a layout this build dropped are read and ignored.
        if (section < 0 || section >= kLayouts) continue;

        Set& set = m.sets[section];
        set.keyCount[lane] = 0;
        set.buttonCount[lane] = 0;
        set.axisCount[lane] = 0;

        std::string what;
        while (ss >> what) {
            if (what == "key") {
                int code = kNoKey;
                ss >> code;
                addKeyTo(set, lane, code);
            } else if (what == "button" || what == "button2") {
                int code = kNoButton;
                ss >> code;
                addButtonTo(set, lane, code);
            } else if (what == "axis") {
                int axis = -1, dir = 0;
                ss >> axis >> dir;
                addAxisTo(set, lane, axis, dir);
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
    f << "version 3\n";
    f << "# padlabels 1 = printed labels, 0 = positional\n";
    f << "padlabels " << map.padLabels << "\n";
    f << "active " << layoutOf(map) << "\n";
    f << "# [layout] then: lane <n> [key <scancode>]... [button <b>]... [axis <a> <dir>]...\n";
    for (int i = 0; i < kLayouts; i++) {
        f << "[" << kLayoutList[i] << "]\n";
        const Set& set = map.sets[i];
        for (int lane = 0; lane < kLanes; lane++) {
            f << "lane " << lane;
            for (int j = 0; j < set.keyCount[lane]; j++) f << " key " << set.keys[lane][j];
            for (int j = 0; j < set.buttonCount[lane]; j++)
                f << " button " << set.buttons[lane][j];
            for (int j = 0; j < set.axisCount[lane]; j++)
                f << " axis " << set.axes[lane][j] << " " << set.axisDirs[lane][j];
            f << "\n";
        }
    }
    return static_cast<bool>(f);
}

int laneForScancode(const Map& map, int scancode) {
    if (scancode == kNoKey) return -1;
    const Set& set = activeSet(map);
    for (int i = 0; i < kLanes; i++)
        for (int j = 0; j < set.keyCount[i]; j++)
            if (set.keys[i][j] == scancode) return i;
    return -1;
}

int laneForButton(const Map& map, int button) {
    if (button < 0) return -1;
    const int wanted = (map.padLabels == 0) ? faceSwapped(button) : button;
    const Set& set = activeSet(map);
    for (int i = 0; i < kLanes; i++)
        for (int j = 0; j < set.buttonCount[i]; j++)
            if (set.buttons[i][j] == wanted) return i;
    return -1;
}

int displayButton(const Map& map, int stored) {
    if (stored < 0) return stored;
    return (map.padLabels == 0) ? faceSwapped(stored) : stored;
}

int laneForAxis(const Map& map, int axis, int value) {
    if (axis < 0) return -1;
    constexpr int kThreshold = 16000;
    const Set& set = activeSet(map);
    for (int i = 0; i < kLanes; i++) {
        for (int j = 0; j < set.axisCount[i]; j++) {
            if (set.axes[i][j] != axis) continue;
            if (set.axisDirs[i][j] >= 0 && value > kThreshold) return i;
            if (set.axisDirs[i][j] < 0 && value < -kThreshold) return i;
        }
    }
    return -1;
}

void addKey(Map& map, int lane, int scancode) { addKeyTo(activeSet(map), lane, scancode); }
void addButton(Map& map, int lane, int button) { addButtonTo(activeSet(map), lane, button); }
void addAxis(Map& map, int lane, int axis, int dir) { addAxisTo(activeSet(map), lane, axis, dir); }

void clearLane(Map& map, int lane) {
    if (lane < 0 || lane >= kLanes) return;
    Set& set = activeSet(map);
    set.keyCount[lane] = 0;
    set.buttonCount[lane] = 0;
    set.axisCount[lane] = 0;
    for (int j = 0; j < kMaxPerLane; j++) {
        set.keys[lane][j] = kNoKey;
        set.buttons[lane][j] = kNoButton;
    }
    for (int j = 0; j < 2; j++) {
        set.axes[lane][j] = -1;
        set.axisDirs[lane][j] = 0;
    }
}

}  // namespace keymap
