// Host-side chart inspector: what the parser sees, which keysounds resolve, and
// how long each one decodes to. Not part of the NRO.
//
//   g++ -std=c++17 -O2 -I src tools/inspect.cpp src/bms.cpp src/encoding.cpp src/wav.cpp \
//       stb_vorbis.o -o inspect
//   ./inspect "I:/BMS/Castor/cstr_7+7.bms"
#include <cstdio>
#include <string>
#include <vector>

#include "../src/bms.h"
#include "../src/wav.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: inspect <chart.bms> [--all]\n");
        return 2;
    }
    const bool showAll = argc > 2 && std::string(argv[2]) == "--all";

    bms::Chart chart;
    std::string err;
    if (!bms::parseFile(argv[1], chart, err)) {
        std::printf("parse failed: %s\n", err.c_str());
        return 1;
    }
    std::printf("title   : %s\n", chart.title.c_str());
    std::printf("notes   : %d scored, %d total events\n", chart.scoredNoteCount,
                static_cast<int>(chart.notes.size()));
    std::printf("bpm     : %.2f   length %s\n", chart.bpm, bms::formatTime(chart.lengthMs).c_str());
    std::printf("keysound table: %d entries, %d referenced\n",
                static_cast<int>(chart.wavPaths.size() - 1), static_cast<int>(chart.usedWavs.size()));
    std::printf("channels:\n");
    for (const auto& kv : chart.channelObjectCounts)
        std::printf("  %s  %d objects\n", kv.first.c_str(), kv.second);
    std::printf("\n");

    int missing = 0;
    double totalSeconds = 0.0;
    for (size_t id = 1; id < chart.wavPaths.size(); id++) {
        const std::string& declared = chart.wavPaths[id];
        if (declared.empty()) continue;
        const std::string path = bms::resolveKeysound(chart, declared);
        if (path.empty()) {
            missing++;
            std::printf("  [%3zu] %-24s -> MISSING\n", id, declared.c_str());
            continue;
        }
        wav::Sample sample;
        std::string loadErr;
        if (!wav::load(path, sample, loadErr)) {
            missing++;
            std::printf("  [%3zu] %-24s -> %s FAILED: %s\n", id, declared.c_str(), path.c_str(),
                        loadErr.c_str());
            continue;
        }
        totalSeconds += sample.seconds();
        if (showAll)
            std::printf("  [%3zu] %-24s -> %-24s %6.2f s\n", id, declared.c_str(), path.c_str(),
                        sample.seconds());
    }
    std::printf("\nmissing/failed: %d   decoded total: %.1f s\n", missing, totalSeconds);
    if (!showAll) std::printf("(pass --all to list every keysound)\n");
    return 0;
}
