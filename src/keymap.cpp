#include "keymap.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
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
constexpr int kScancodeK = 14;
constexpr int kScancodeL = 15;
constexpr int kScancodeRShift = 229;
constexpr int kScancodeSemicolon = 51;
constexpr int kScancodeApostrophe = 52;
constexpr int kScancodeComma = 54;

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

}  // namespace

Map defaults() {
    Map m{};
    for (int i = 0; i < kLanes; i++) {
        m.key[i] = kNoKey;
        m.button[i] = kNoButton;
        m.button2[i] = kNoButton;
        m.axis[i] = -1;
        m.axisDir[i] = 0;
    }

    // 1P, LR2/IIDX style.
    m.key[0] = kScancodeLShift;  // scratch
    m.key[1] = kScancodeZ;
    m.key[2] = kScancodeS;
    m.key[3] = kScancodeX;
    m.key[4] = kScancodeD;
    m.key[5] = kScancodeC;
    m.key[6] = kScancodeF;
    m.key[7] = kScancodeV;

    // 2P side (double play) on the right hand.
    m.key[8] = kScancodeRShift;
    m.key[9] = kScancodeK;
    m.key[10] = kScancodeL;
    m.key[11] = kScancodeSemicolon;
    m.key[12] = kScancodeApostrophe;
    m.key[13] = kScancodeComma;
    m.key[14] = 55;  // SDL_SCANCODE_PERIOD
    m.key[15] = 56;  // SDL_SCANCODE_SLASH

    // Pad: face buttons + shoulders + stick clicks, so seven keys are reachable
    // without moving the thumbs far.
    m.button[0] = kBtnDpadLeft;  // scratch
    m.button[1] = kBtnA;
    m.button[2] = kBtnB;
    m.button[3] = kBtnX;
    m.button[4] = kBtnY;
    m.button[5] = kBtnLeftShoulder;
    m.button[6] = kBtnRightShoulder;
    m.button[7] = kBtnRightStick;
    m.button[8] = kBtnLeftStick;
    m.button[9] = kBtnDpadRight;

    // Second bindings: duplicate the middle keys and the scratch, which is how
    // 7/5 key charts are actually played on a pad.
    m.button2[1] = kBtnLeftShoulder;   // key 1 also on L
    m.button2[5] = kBtnA;              // key 5 also on A
    m.button2[6] = kBtnB;              // key 6 also on B
    m.button2[7] = kBtnX;              // key 7 also on X
    m.button2[0] = kBtnDpadRight;      // scratch also on right d-pad

    // Stick directions bound to the scratch, which is the natural fit on a pad.
    m.axis[0] = 0;   // left stick X
    m.axisDir[0] = -1;
    return m;
}

bool load(const std::string& path, Map& out, std::string& error) {
    (void)error;  // a missing file is not an error: defaults apply
    std::ifstream f(path);
    if (!f) {
        // Missing file is not an error: defaults apply and get written on exit.
        out = defaults();
        return false;
    }
    Map m = defaults();
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream ss(line);
        std::string first;
        ss >> first;
        if (first.empty() || first[0] == '#') continue;
        int lane = -1;
        if (first == "lane") {
            ss >> lane;
        } else {
            lane = std::atoi(first.c_str());
        }
        if (lane < 0 || lane >= kLanes) continue;
        std::string token;
        while (ss >> token) {
            if (token == "key") {
                int code = kNoKey;
                ss >> code;
                m.key[lane] = code;
            } else if (token == "button") {
                int code = kNoButton;
                ss >> code;
                m.button[lane] = code;
            } else if (token == "padlabels") {
                int flag = 0;
                ss >> flag;
                m.padLabels = (flag != 0) ? 1 : 0;
            } else if (token == "axis") {
                int a = -1, d = 0;
                ss >> a >> d;
                m.axis[lane] = a;
                m.axisDir[lane] = (d >= 0) ? 1 : -1;
            } else if (token == "layout") {
                int v = 7;
                ss >> v;
                m.layout = v;
            } else if (token == "button2") {
                int code = kNoButton;
                ss >> code;
                m.button2[lane] = code;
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
    f << "# padlabels 1 = A/B/X/Y follow the printed labels, 0 = positional\n";
    f << "padlabels " << map.padLabels << "\n";
    f << "# layout 5 | 7 | 10 | 14 sets how many lanes the config screen edits\n";
    f << "layout " << map.layout << "\n";
    f << "# lane <n> key <scancode> button <button> button2 <button> axis <axis> <dir>\n";
    f << "# key 0 = unbound, button -1 = unbound\n";
    for (int i = 0; i < kLanes; i++)
        f << "lane " << i << " key " << map.key[i] << " button " << map.button[i] << " button2 "
          << map.button2[i] << " axis " << map.axis[i] << " " << map.axisDir[i] << "\n";
    return static_cast<bool>(f);
}

int laneForScancode(const Map& map, int scancode) {
    if (scancode == kNoKey) return -1;
    for (int i = 0; i < kLanes; i++)
        if (map.key[i] == scancode) return i;
    return -1;
}

namespace {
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

int laneForAxis(const Map& map, int axis, int value) {
    if (axis < 0) return -1;
    constexpr int kThreshold = 16000;  // roughly half deflection
    for (int i = 0; i < kLanes; i++) {
        if (map.axis[i] != axis) continue;
        if (map.axisDir[i] >= 0 && value > kThreshold) return i;
        if (map.axisDir[i] < 0 && value < -kThreshold) return i;
    }
    return -1;
}

int laneForButton(const Map& map, int button) {
    if (button < 0) return -1;
    if (map.padLabels == 0) button = faceSwapped(button);
    for (int i = 0; i < kLanes; i++) {
        if (map.button[i] == button) return i;
        if (map.button2[i] == button) return i;
    }
    return -1;
}

}  // namespace keymap
