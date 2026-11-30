// Extracts the video elementary stream from an MPEG program stream, so the bare
// pl_mpeg video decoder (which cannot skip pack/PES headers reliably) sees clean
// data. Also usable as a host test:
//
//   mpges in.mpg out.m1v
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

bool readFile(const char* path, std::vector<unsigned char>& out) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (size <= 0) {
        std::fclose(f);
        return false;
    }
    out.resize(static_cast<size_t>(size));
    const size_t got = std::fread(out.data(), 1, out.size(), f);
    std::fclose(f);
    out.resize(got);
    return got > 0;
}

bool startCodeAt(const std::vector<unsigned char>& data, size_t i) {
    return i + 3 < data.size() && data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1;
}

}  // namespace

// Returns the elementary stream bytes; empty when the input is not a program
// stream (in which case the caller should use the file as-is).
std::vector<unsigned char> extractElementaryStream(const std::vector<unsigned char>& ps) {
    std::vector<unsigned char> es;
    es.reserve(ps.size());

    // Only treat the file as a program stream when a pack header appears early.
    size_t scan = 0;
    bool isPs = false;
    while (scan + 4 <= ps.size() && scan < 4096) {
        if (startCodeAt(ps, scan) && ps[scan + 3] == 0xBA) {
            isPs = true;
            break;
        }
        scan++;
    }
    if (!isPs) return es;

    size_t i = scan;
    while (i + 4 <= ps.size()) {
        if (!startCodeAt(ps, i)) {
            es.push_back(ps[i]);
            i++;
            continue;
        }
        const unsigned char type = ps[i + 3];
        if (type == 0xBA) {  // pack header
            // MPEG-2 packs start with 0x44 and carry a 3 bit stuffing length.
            const size_t len = (ps[i + 4] & 0xC0) == 0x40 ? 14 + (ps[i + 13] & 0x07) : 12;
            i += len;
        } else if (type == 0xBB) {  // system header
            const size_t len = 6 + ((static_cast<size_t>(ps[i + 4]) << 8) | ps[i + 5]);
            i += len;
        } else if ((type >= 0xC0 && type <= 0xDF) || type == 0xBD || type == 0xBE) {
            // Audio, private and padding packets: skip.
            const size_t len = 6 + ((static_cast<size_t>(ps[i + 4]) << 8) | ps[i + 5]);
            i += len;
        } else if (type >= 0xE0 && type <= 0xEF) {  // video PES
            const size_t packet = ((static_cast<size_t>(ps[i + 4]) << 8) | ps[i + 5]);
            size_t body = i + 6;
            const size_t end = packet ? std::min(ps.size(), i + 6 + packet) : ps.size();
            if (body + 3 < ps.size() && (ps[body] & 0xC0) == 0x80) {
                // MPEG-2 PES: header length byte at +2 from the body start.
                body += 3 + ps[body + 2];
            }
            // Copy the rest of the packet, stopping at the next non-video start
            // code so a following pack/PES header never leaks into the ES.
            while (body < end) {
                if (startCodeAt(ps, body)) {
                    const unsigned char next = ps[body + 3];
                    if (next == 0xBA || (next >= 0xB9 && next <= 0xBF) ||
                        (next >= 0xC0 && next <= 0xEF))
                        break;
                }
                es.push_back(ps[body]);
                body++;
            }
            i = body;
        } else {
            es.push_back(ps[i]);
            i++;
        }
    }
    return es;
}

#ifdef MPGES_MAIN
int main(int argc, char** argv) {
    if (argc < 3) {
        std::printf("usage: %s <in.mpg> <out.m1v>\n", argv[0]);
        return 2;
    }
    std::vector<unsigned char> ps;
    if (!readFile(argv[1], ps)) {
        std::printf("cannot read %s\n", argv[1]);
        return 1;
    }
    const std::vector<unsigned char> es = extractElementaryStream(ps);
    if (es.empty()) {
        std::printf("not a program stream\n");
        return 1;
    }
    FILE* f = std::fopen(argv[2], "wb");
    if (!f) return 1;
    std::fwrite(es.data(), 1, es.size(), f);
    std::fclose(f);
    std::printf("%zu bytes of ES written\n", es.size());
    return 0;
}
#endif
