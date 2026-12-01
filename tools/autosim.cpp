// Simulates the automatic lane pass over a real chart, without SDL or audio, to
// find charts where the automatic judgement can never fire.
//
//   autosim <chart.bms> [more charts...]
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include "../src/bms.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <chart.bms> [...]\n", argv[0]);
        return 2;
    }
    for (int arg = 1; arg < argc; arg++) {
        bms::Chart chart;
        std::string error;
        if (!bms::parseFile(argv[arg], chart, error)) {
            std::printf("PARSE FAIL %s: %s\n", argv[arg], error.c_str());
            continue;
        }

        std::vector<size_t> laneNotes[bms::kLaneCount];
        int bgm = 0;
        for (size_t i = 0; i < chart.notes.size(); i++) {
            const int lane = chart.notes[i].lane;
            if (lane < 0) bgm++;
            else if (lane < bms::kLaneCount) laneNotes[lane].push_back(i);
        }

        // EVERY lane automatic, as AUTO mode does it.
        std::vector<unsigned char> judged(chart.notes.size(), 0);
        size_t cursor[bms::kLaneCount] = {0};
        int fired = 0;
        const double end = chart.lengthMs + 2000.0;
        for (double now = 0.0; now <= end; now += 1.0) {
            for (int lane = 0; lane < bms::kLaneCount; lane++) {
                auto& list = laneNotes[lane];
                while (cursor[lane] < list.size()) {
                    const size_t index = list[cursor[lane]];
                    const bms::Note& n = chart.notes[index];
                    if (now < n.timeMs - 8.0) break;
                    if (!judged[index]) {
                        judged[index] = 1;
                        fired++;
                    }
                    cursor[lane]++;
                }
            }
        }

        int keys = 0;
        for (const auto& n : chart.notes)
            if (n.lane >= 0) keys++;

        const char* verdict = (keys > 0 && fired == 0) ? "  <-- AUTO WOULD BE SILENT" : "";
        std::printf("%-58s notes=%5d keys=%5d bgm=%4d autoFired=%5d%s\n",
                    std::string(argv[arg]).substr(std::string(argv[arg]).find_last_of("/\\") + 1).c_str(),
                    static_cast<int>(chart.notes.size()), keys, bgm, fired, verdict);
    }
    return 0;
}
