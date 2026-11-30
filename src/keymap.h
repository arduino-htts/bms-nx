// User-editable lane bindings.
//
// Each lane can carry one keyboard scancode and one controller button. Stored as
// plain text next to the NRO so a player can edit it on a PC too:
//
//   sdmc:/switch/bms-nx/keymap.txt
//
//   # lane <n> key <SDL scancode> button <SDL controller button>
//   lane 0 key 225 button 13
//
// Scancodes (not keycodes) are used so the physical key position stays the same
// on any layout. -1 / 0 mean "not bound".
#pragma once

#include <string>

namespace keymap {

constexpr int kLanes = 16;
// Play-mode presets, which decide how many lanes the config screen edits.
enum class Layout { FiveKey = 5, SevenKey = 7, TenKey = 10, DoublePlay = 14 };
constexpr int kNoKey = 0;
constexpr int kNoButton = -1;

struct Map {
    int key[kLanes];
    // Analogue stick directions, which suit the scratch: an axis index plus the
    // direction (-1 or +1). -1 means unbound.
    int axis[kLanes];
    int axisDir[kLanes];
    int layout = 7;
    // Two controller buttons per lane: on 7/5 key layouts the middle keys and
    // the scratch are usually covered by two fingers, so players want both.
    int button[kLanes];
    int button2[kLanes];
    // 1 = SDL indices follow the printed labels, 0 = positional (SDL default on
    // Nintendo pads). Mismatch here is what makes a pad feel "reversed".
    int padLabels = 0;
};

// IIDX-style defaults: Z S X D C F V + Left Shift for the scratch, and a pad
// layout that spreads the seven keys over the face buttons, shoulders and
// sticks so a controller is actually playable.
Map defaults();

bool load(const std::string& path, Map& out, std::string& error);
bool save(const std::string& path, const Map& map, std::string& error);

// Lane bound to this scancode/button, or -1.
int laneForScancode(const Map& map, int scancode);
int laneForButton(const Map& map, int button);
// Lane triggered by an axis crossing its threshold, or -1.
int laneForAxis(const Map& map, int axis, int value);

}  // namespace keymap
