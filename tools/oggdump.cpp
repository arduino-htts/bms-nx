// Decodes every keysound the way the game does and prints its duration, so the
// result can be compared with what ffprobe reports for the same file.
//
//   oggdump <folder>
#include <cstdio>
#include <string>

#include "../src/wav.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <file> [file...]\n", argv[0]);
        return 2;
    }
    for (int i = 1; i < argc; i++) {
        wav::Sample sample;
        std::string error;
        if (!wav::load(argv[i], sample, error)) {
            std::printf("FAIL %s: %s\n", argv[i], error.c_str());
            continue;
        }
        std::printf("OK %s %d frames\n", argv[i], sample.frames);
    }
    return 0;
}
