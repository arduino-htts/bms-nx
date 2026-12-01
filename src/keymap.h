// User-editable lane bindings, kept separate per key layout.
//
// A 5 key chart and a 7 key chart share the same physical pad, but players want
// different bindings, so every layout (5 / 7 / 10 / 14) owns its own set.
//
//   sdmc:/switch/bms-nx/keymap.txt
//
//   version 3
//   padlabels 1
//   active 7
//   [7]
//   lane 0 key 225 key 226 button 13
//   [5]
//   lane 0 key 225
//
// Scancodes (not keycodes) keep the physical key position on any layout.
#pragma once

#include <string>

namespace keymap {

constexpr int kLanes = 16;
constexpr int kMaxPerLane = 6;  // any mix of keys / buttons / stick directions
constexpr int kLayouts = 2;     // 5, 7, 10 and 14 keys
constexpr int kNoKey = 0;
constexpr int kNoButton = -1;

// One layout's bindings.
struct Set {
    int keys[kLanes][kMaxPerLane];
    int keyCount[kLanes];
    int buttons[kLanes][kMaxPerLane];
    int buttonCount[kLanes];
    int axes[kLanes][2];
    int axisDirs[kLanes][2];
    int axisCount[kLanes];
};

struct Map {
    Set sets[kLayouts];
    int active = 1;     // index into kLayoutList: 1 = 7 keys
    int padLabels = 1;  // 1 = printed labels, 0 = positional
};

// 5, 7, 10, 14 keys, in the order the sets are stored.
extern const int kLayoutList[kLayouts];
int layoutIndexOf(int layout);
int layoutOf(const Map& map);
void setLayout(Map& map, int layout);

const Set& activeSet(const Map& map);
Set& activeSet(Map& map);

Map defaults();

bool load(const std::string& path, Map& out, std::string& error);
bool save(const std::string& path, const Map& map, std::string& error);

int laneForScancode(const Map& map, int scancode);
int laneForButton(const Map& map, int button);
int laneForAxis(const Map& map, int axis, int value);
int displayButton(const Map& map, int stored);

void addKey(Map& map, int lane, int scancode);
void addButton(Map& map, int lane, int button);
void addAxis(Map& map, int lane, int axis, int dir);
void clearLane(Map& map, int lane);

}  // namespace keymap
