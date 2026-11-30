// User-editable lane bindings.
//
// A lane can hold any number of keyboard keys, controller buttons and stick
// directions, because real layouts duplicate the middle keys and the scratch.
// Stored as plain text next to the NRO:
//
//   sdmc:/switch/bms-nx/keymap.txt
//
//   layout 7
//   padlabels 0
//   lane 0 key 225 key 226 button 13 button 14 axis 0 -1
//
// Scancodes (not keycodes) keep the physical key position on any layout.
#pragma once

#include <string>

namespace keymap {

constexpr int kLanes = 16;
constexpr int kMaxPerLane = 6;  // any mix of keys / buttons / stick directions
constexpr int kNoKey = 0;
constexpr int kNoButton = -1;

struct Map {
    int keys[kLanes][kMaxPerLane];
    int keyCount[kLanes];
    int buttons[kLanes][kMaxPerLane];
    int buttonCount[kLanes];
    int axes[kLanes][2];
    int axisDirs[kLanes][2];
    int axisCount[kLanes];

    // 1 = SDL indices follow the printed labels (what Switch reports), 0 =
    // positional. A mismatch here is what makes a pad feel "reversed".
    int padLabels;
    // 5 / 7 / 10 / 14: how many lanes the config screen edits.
    int layout;
};

Map defaults();

bool load(const std::string& path, Map& out, std::string& error);
bool save(const std::string& path, const Map& map, std::string& error);

int laneForScancode(const Map& map, int scancode);
int laneForButton(const Map& map, int button);
int laneForAxis(const Map& map, int axis, int value);

// The controller index to *show* for a stored binding. Lookup compares against
// the swapped index when padLabels is 0, so the label must apply the same
// transform or the config screen lists names that contradict the actual key.
int displayButton(const Map& map, int stored);

// Adds a binding; the same control bound twice is ignored.
void addKey(Map& map, int lane, int scancode);
void addButton(Map& map, int lane, int button);
void addAxis(Map& map, int lane, int axis, int dir);
void clearLane(Map& map, int lane);

}  // namespace keymap
