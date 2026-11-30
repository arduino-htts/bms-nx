// Judgement windows and scoring.
//
// Windows follow the common LR2/beatoraja "normal" shape: a tight perfect band,
// then great/good, with bad as the edge of "counts as a hit". Anything later is
// a poor (miss). Kept free of SDL so it can be unit tested.
#pragma once

namespace judge {

enum class Result { Perfect, Great, Good, Bad, Poor };

struct Windows {
    double perfect = 20.0;  // +/- ms
    double great = 45.0;
    double good = 65.0;
    double bad = 80.0;
};

// |deltaMs| is the distance between the key press and the note time.
inline Result classify(double deltaMs, const Windows& w = {}) {
    const double d = deltaMs < 0 ? -deltaMs : deltaMs;
    if (d <= w.perfect) return Result::Perfect;
    if (d <= w.great) return Result::Great;
    if (d <= w.good) return Result::Good;
    if (d <= w.bad) return Result::Bad;
    return Result::Poor;
}

// Score weight per judgement, in "ex score" units.
inline int exScore(Result r) {
    switch (r) {
        case Result::Perfect: return 2;
        case Result::Great: return 1;
        default: return 0;
    }
}

inline bool breaksCombo(Result r) { return r == Result::Poor; }

inline const char* name(Result r) {
    switch (r) {
        case Result::Perfect: return "PGREAT";
        case Result::Great: return "GREAT";
        case Result::Good: return "GOOD";
        case Result::Bad: return "BAD";
        default: return "POOR";
    }
}

}  // namespace judge
