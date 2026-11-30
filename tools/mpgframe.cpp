// Dumps one decoded frame as a PPM, using exactly the code path the game uses
// (plm_buffer + plm_video, i.e. the bare video decoder).
//
//   mpgframe file.mpg out.ppm [frameIndex]
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "pl_mpeg.h"

int main(int argc, char** argv) {
    if (argc < 3) {
        std::printf("usage: %s <file> <out.ppm> [frame]\n", argv[0]);
        return 2;
    }
    const int wanted = (argc > 3) ? std::atoi(argv[3]) : 0;

    plm_buffer_t* buffer = plm_buffer_create_with_filename(argv[1]);
    if (!buffer) {
        std::printf("open failed\n");
        return 1;
    }
    plm_video_t* video = plm_video_create_with_buffer(buffer, 1);
    if (!video) {
        std::printf("no video\n");
        return 1;
    }
    const int w = plm_video_get_width(video);
    const int h = plm_video_get_height(video);
    std::printf("size %dx%d, dumping frame %d\n", w, h, wanted);

    plm_frame_t* frame = nullptr;
    for (int i = 0; i <= wanted; i++) {
        frame = plm_video_decode(video);
        if (!frame) {
            std::printf("stream ended at frame %d\n", i);
            break;
        }
    }
    if (!frame) return 1;

    unsigned char* rgba = static_cast<unsigned char*>(std::malloc(static_cast<size_t>(w) * h * 4));
    plm_frame_to_rgba(frame, rgba, w * 4);

    FILE* out = std::fopen(argv[2], "wb");
    if (!out) return 1;
    std::fprintf(out, "P6\n%d %d\n255\n", w, h);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const unsigned char* p = rgba + (static_cast<size_t>(y) * w + x) * 4;
            std::fputc(p[0], out);
            std::fputc(p[1], out);
            std::fputc(p[2], out);
        }
    }
    std::fclose(out);
    std::free(rgba);
    std::printf("wrote %s (t=%.3fs)\n", argv[2], frame->time);
    plm_video_destroy(video);
    return 0;
}
