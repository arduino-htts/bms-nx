// Host check for the pl_mpeg integration: opens an MPEG-1 BGA and decodes a few
// frames, reporting size, duration and per-frame timestamps.
#include <cstdio>
#include <cstdlib>

#include "pl_mpeg.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <file.mpg>\n", argv[0]);
        return 2;
    }
    plm_t* plm = plm_create_with_filename(argv[1]);
    if (!plm) {
        std::printf("open failed\n");
        return 1;
    }
    if (!plm_has_headers(plm)) {
        std::printf("no headers\n");
        return 1;
    }
    std::printf("streams: video %d audio %d  size %dx%d  duration %.2fs\n",
                plm_get_num_video_streams(plm), plm_get_num_audio_streams(plm),
                static_cast<int>(plm_get_width(plm)), static_cast<int>(plm_get_height(plm)),
                plm_get_duration(plm));

    int frames = 0;
    plm_frame_t* frame = nullptr;
    while ((frame = plm_decode_video(plm)) && frames < 120) {
        frames++;
        if (frames <= 3 || frames % 30 == 0)
            std::printf("  frame %3d at %.3fs\n", frames, frame->time);
    }
    std::printf("decoded %d frames\n", frames);
    plm_destroy(plm);
    return frames > 0 ? 0 : 1;
}
