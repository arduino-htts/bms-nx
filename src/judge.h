// Judgement windows and scoring.
//
// Windows follow the common LR2/beatoraja "normal" shape: a tight perfect band,
// then great/good, with bad as the edge of "counts as a hit". Anything later is
// a poor (miss). Kept free of SDL so it can be unit tested.
#pragma once

namespace judge {

enum class Result { Perfect, Great, Good, Bad, Poor };

struct Windows {
    double perfect = 22.0;  // +/- ms
    double great = 45.0;
    double good = 65.0;
    double bad = 80.0;
};

// The two easy strictness levels share a forgiving window, the two hard ones
// share a window a little tighter than normal, exactly as the chart declares.
inline Windows easyWindows() {
    Windows w;
    w.perfect = 45.0;
    w.great = 90.0;
    w.good = 135.0;
    w.bad = 180.0;
    return w;
}

inline Windows hardWindows() {
    Windows w;
    w.perfect = 18.0;
    w.great = 40.0;
    w.good = 60.0;
    w.bad = 74.0;
    return w;
}

// #RANK: 0 VERY HARD, 1 HARD, 2 NORMAL, 3 EASY, 4 VERY EASY.
inline Windows windowsForRank(int rank) {
    if (rank >= 3) return easyWindows();
    if (rank <= 1) return hardWindows();
    return Windows();
}

inline const char* rankName(int rank) {
    switch (rank) {
        case 0: return "VERY HARD";
        case 1: return "HARD";
        case 3: return "EASY";
        case 4: return "VERY EASY";
        default: return "NORMAL";
    }
}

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
