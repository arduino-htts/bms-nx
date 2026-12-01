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

    // Same decision the game makes: a program stream has pack headers before the
    // sequence header, and the bare decoder cannot skip them.
    int programStream = 0;
    if (FILE* probe = std::fopen(argv[1], "rb")) {
        unsigned char head[65536];
        const size_t got = std::fread(head, 1, sizeof head, probe);
        std::fclose(probe);
        for (size_t i = 0; i + 3 < got; i++) {
            if (head[i] != 0 || head[i + 1] != 0 || head[i + 2] != 1) continue;
            if (head[i + 3] == 0xBA) { programStream = 1; break; }
            if (head[i + 3] == 0xB3) break;
        }
    }

    plm_t* plm = nullptr;
    plm_video_t* video = nullptr;
    if (programStream) {
        plm = plm_create_with_filename(argv[1]);
        if (!plm || !plm_has_headers(plm) || plm_get_num_video_streams(plm) == 0) {
            std::printf("no video\n");
            return 1;
        }
    } else {
        plm_buffer_t* buffer = plm_buffer_create_with_filename(argv[1]);
        if (!buffer) {
            std::printf("open failed\n");
            return 1;
        }
        video = plm_video_create_with_buffer(buffer, 1);
        if (!video) {
            std::printf("no video\n");
            return 1;
        }
    }
    const int w = programStream ? static_cast<int>(plm_get_width(plm))
                                : plm_video_get_width(video);
    const int h = programStream ? static_cast<int>(plm_get_height(plm))
                                : plm_video_get_height(video);
    std::printf("size %dx%d (%s), dumping frame %d\n", w, h,
                programStream ? "program stream" : "elementary", wanted);

    plm_frame_t* frame = nullptr;
    for (int i = 0; i <= wanted; i++) {
        frame = programStream ? plm_decode_video(plm) : plm_video_decode(video);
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
