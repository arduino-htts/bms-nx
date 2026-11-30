#include "encoding.h"

#include <cstdint>
#include <cstring>

#include "cp932.inc"

namespace encoding {
namespace {

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out += static_cast<char>(cp);
    } else if (cp <= 0x7FF) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp <= 0xFFFF) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

bool lookupCp932(uint32_t sjis, uint32_t& cp) {
    int lo = 0;
    int hi = kCp932TableSize - 1;
    const uint32_t key = sjis << 16;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        const uint32_t entry = kCp932Table[mid];
        const uint32_t entryKey = entry & 0xFFFF0000u;
        if (entryKey == key) {
            cp = entry & 0xFFFFu;
            return true;
        }
        if (entryKey < key) lo = mid + 1;
        else hi = mid - 1;
    }
    return false;
}

bool isCp932Lead(unsigned char b) {
    return (b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC);
}

}  // namespace

bool isValidUtf8(const std::string& s) {
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            i++;
            continue;
        }
        int len = 0;
        if ((c & 0xE0) == 0xC0) len = 2;
        else if ((c & 0xF0) == 0xE0) len = 3;
        else if ((c & 0xF8) == 0xF0) len = 4;
        else return false;
        if (i + static_cast<size_t>(len) > s.size()) return false;
        for (int k = 1; k < len; k++) {
            const unsigned char cc = static_cast<unsigned char>(s[i + static_cast<size_t>(k)]);
            if ((cc & 0xC0) != 0x80) return false;
        }
        i += static_cast<size_t>(len);
    }
    return true;
}

std::string cp932ToUtf8(const std::string& raw) {
    std::string out;
    out.reserve(raw.size() * 3 / 2);
    size_t i = 0;
    while (i < raw.size()) {
        const unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c < 0x80) {
            out += static_cast<char>(c);
            i++;
            continue;
        }
        uint32_t cp = 0;
        if (c >= 0xA1 && c <= 0xDF) {  // half-width katakana
            if (lookupCp932(c, cp)) {
                appendUtf8(out, cp);
            } else {
                appendUtf8(out, 0xFFFD);
            }
            i++;
            continue;
        }
        if (isCp932Lead(c) && i + 1 < raw.size()) {
            const unsigned char trail = static_cast<unsigned char>(raw[i + 1]);
            const uint32_t sjis = (static_cast<uint32_t>(c) << 8) | trail;
            if (lookupCp932(sjis, cp)) {
                appendUtf8(out, cp);
            } else {
                appendUtf8(out, 0xFFFD);
            }
            i += 2;
            continue;
        }
        appendUtf8(out, 0xFFFD);
        i++;
    }
    return out;
}

std::string utf16ToUtf8(const std::string& raw, bool littleEndian) {
    std::string out;
    out.reserve(raw.size());
    size_t i = 0;
    auto unitAt = [&](size_t pos) -> uint32_t {
        const unsigned char a = static_cast<unsigned char>(raw[pos]);
        const unsigned char b = static_cast<unsigned char>(raw[pos + 1]);
        return littleEndian ? (static_cast<uint32_t>(b) << 8) | a
                            : (static_cast<uint32_t>(a) << 8) | b;
    };
    while (i + 1 < raw.size()) {
        const uint32_t unit = unitAt(i);
        i += 2;
        if (unit >= 0xD800 && unit <= 0xDBFF && i + 1 < raw.size()) {
            const uint32_t low = unitAt(i);
            if (low >= 0xDC00 && low <= 0xDFFF) {
                i += 2;
                appendUtf8(out, 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00));
                continue;
            }
        }
        appendUtf8(out, unit);
    }
    return out;
}

std::string toUtf8(const std::string& raw) {
    if (raw.size() >= 3 && static_cast<unsigned char>(raw[0]) == 0xEF &&
        static_cast<unsigned char>(raw[1]) == 0xBB && static_cast<unsigned char>(raw[2]) == 0xBF) {
        return raw.substr(3);
    }
    if (raw.size() >= 2) {
        const auto b0 = static_cast<unsigned char>(raw[0]);
        const auto b1 = static_cast<unsigned char>(raw[1]);
        if (b0 == 0xFF && b1 == 0xFE) return utf16ToUtf8(raw.substr(2), true);
        if (b0 == 0xFE && b1 == 0xFF) return utf16ToUtf8(raw.substr(2), false);
    }
    if (isValidUtf8(raw)) return raw;
    return cp932ToUtf8(raw);
}

}  // namespace encoding
