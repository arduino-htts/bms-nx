// Host check for the pl_mpeg integration.
//
//   mpgcheck file.mpg          program stream (demuxer)
//   mpgcheck file.mpg --raw    raw MPEG-1 elementary stream (video decoder only)
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "pl_mpeg.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: %s <file.mpg> [--raw]\n", argv[0]);
        return 2;
    }
    const bool raw = argc > 2 && std::strcmp(argv[2], "--raw") == 0;

    if (!raw) {
        plm_t* plm = plm_create_with_filename(argv[1]);
        if (!plm) {
            std::printf("open failed\n");
            return 1;
        }
        if (!plm_has_headers(plm)) {
            std::printf("no headers (not an MPEG program stream)\n");
            plm_destroy(plm);
            return 1;
        }
        std::printf("PS: video %d audio %d  %dx%d  duration %.2fs\n", plm_get_num_video_streams(plm),
                    plm_get_num_audio_streams(plm), static_cast<int>(plm_get_width(plm)),
                    static_cast<int>(plm_get_height(plm)), plm_get_duration(plm));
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

    // Raw elementary stream: skip the demuxer and feed the video decoder.
    plm_buffer_t* buffer = plm_buffer_create_with_filename(argv[1]);
    if (!buffer) {
        std::printf("open failed\n");
        return 1;
    }
    plm_video_t* video = plm_video_create_with_buffer(buffer, 1);
    if (!video) {
        std::printf("no video stream\n");
        return 1;
    }
    std::printf("ES: %dx%d\n", plm_video_get_width(video), plm_video_get_height(video));
    int frames = 0;
    plm_frame_t* frame = nullptr;
    while ((frame = plm_video_decode(video)) && frames < 120) {
        frames++;
        if (frames <= 3 || frames % 30 == 0)
            std::printf("  frame %3d at %.3fs\n", frames, frame->time);
    }
    std::printf("decoded %d frames\n", frames);
    plm_video_destroy(video);
    return frames > 0 ? 0 : 1;
}
