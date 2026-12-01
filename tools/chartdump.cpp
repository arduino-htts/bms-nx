// Prints the timing the parser derives: measure length, first note, first BGA
// event and the song length, so a chart's declaration can be compared with what
// the player will actually do.
//
//   chartdump <chart.bms>
#include <cstdio>
#include <string>

#include "../src/bms.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <chart.bms>\n", argv[0]);
        return 2;
    }
    for (int arg = 1; arg < argc; arg++) {
        bms::Chart chart;
        std::string error;
        if (!bms::parseFile(argv[arg], chart, error)) {
            std::printf("parse failed: %s\n", error.c_str());
            continue;
        }
        const double measureMs = 4.0 * 60000.0 / chart.bpm;
        double firstNote = -1.0;
        for (const bms::Note& note : chart.notes)
            if (note.lane >= 0) {
                firstNote = note.timeMs;
                break;
            }
        double firstBga = -1.0;
        if (!chart.bgaEvents.empty()) firstBga = chart.bgaEvents.front().timeMs;
        double firstBgm = -1.0;
        for (const bms::Note& note : chart.notes)
            if (note.lane < 0) {
                firstBgm = note.timeMs;
                break;
            }

        std::printf("%s\n", argv[arg]);
        std::printf("  bpm %.3f  measure %.1f ms\n", chart.bpm, measureMs);
        std::printf("  first BGM  %.1f ms  (measure %.2f)\n", firstBgm, firstBgm / measureMs);
        std::printf("  first BGA  %.1f ms  (measure %.2f)\n", firstBga, firstBga / measureMs);
        std::printf("  first note %.1f ms  (measure %.2f)\n", firstNote, firstNote / measureMs);
        std::printf("  length     %.1f ms\n", chart.lengthMs);
    }
    return 0;
}
