// BMS/BME/BML/PMS chart loader — no SDL, no libnx, so it builds and tests on a PC.
//
// Scope for the first playable build: BGM channel (01), BPM changes (03/08),
// measure length (02), note channels 11-19 and 51-59 (LN treated as notes),
// STP (09) ignored, BGA ignored, #RANDOM upper branch only.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace bms {

// Lane index used by the player. -1 marks an unscored keysound (BGM channel).
constexpr int kLaneNone = -1;
constexpr int kLaneCount = 16;  // 1P: 7 keys + scratch, 2P: 7 keys + scratch

struct Note {
    double timeMs = 0.0;  // absolute position from chart start
    int lane = kLaneNone; // kLaneNone for BGM, 0..7 otherwise
    int wav = 0;          // 1-based #WAV index, 0 = silent
    bool longNote = false;
    double endMs = 0.0;   // where a long note stops; equals timeMs when it has no body
};

struct BpmChange {
    double timeMs = 0.0;
    double bpm = 120.0;
};

struct Chart {
    std::string path;   // full path of the .bms
    std::string dir;    // directory containing it
    std::string title;
    std::string artist;
    std::string genre;
    std::string subtitle;
    std::string subartist;
    std::string stageFile;  // #STAGEFILE: the jacket shown before the song

    double bpm = 130.0;  // initial BPM
    int playLevel = 0;
    int difficulty = 0;  // 0..5 (-1 for unknown is mapped to 0)
    // #RANK: 0 VERY HARD, 1 HARD, 2 NORMAL, 3 EASY, 4 VERY EASY. Charts that say
    // nothing are judged NORMAL.
    int rank = 2;
    int player = 1;
    int total = 0;
    int base = 36;  // #BASE: 36 (0-9A-Z) or 62 (0-9A-Za-z)

    std::vector<Note> notes;             // sorted by timeMs
    std::vector<BpmChange> bpmChanges;   // sorted by timeMs, includes the initial one

    // Scroll speed multipliers (channel SC with #SCROLLxx, channel SP with
    // #SPEEDxx). They change how fast notes travel, never the timing.
    struct ScrollChange {
        double timeMs = 0.0;
        double factor = 1.0;
    };
    std::vector<ScrollChange> scrollChanges;  // sorted by timeMs

    // #STOPxx on channel 09: the chart freezes for that long, then continues.
    struct StopEvent {
        double timeMs = 0.0;      // where the freeze starts
        double durationMs = 0.0;  // how long it lasts
    };
    std::vector<StopEvent> stops;  // sorted by timeMs
    std::vector<std::string> wavPaths;   // index 0 unused, 1-based like #WAVxx

    // BGA: #BMPxx definitions plus the channel 04 events that select them.
    std::vector<std::string> bmpPaths;
    struct BgaEvent {
        double timeMs = 0.0;
        int bmp = 0;
    };
    std::vector<BgaEvent> bgaEvents;
    double lengthMs = 0.0;               // end of the last measure
    int scoredNoteCount = 0;             // notes with lane >= 0
    // #LNOBJ: an object that marks the end of a long note. The note before it in
    // the same lane becomes the head, and the marker itself is not a note.
    int lnObj = 0;
    // #LNTYPE: 1 pairs the objects of a 5x channel into head and tail, 2 (the
    // MGQ style) treats every object as a head whose note runs to the next one.
    int lnType = 1;

    // Keysound indices actually referenced, so the loader can skip unused files.
    std::vector<int> usedWavs;

    // Objects seen per channel ("01", "04", "11"...), including the channels we
    // deliberately ignore. Written to the play log so a noisy chart can be
    // diagnosed without guessing.
    std::vector<std::pair<std::string, int>> channelObjectCounts;
};

struct Entry {
    std::string path;
    std::string title;
    std::string artist;
    std::string genre;
};

// Parses one chart. Returns false and fills `error` on unrecoverable problems.
bool parseFile(const std::string& path, Chart& out, std::string& error);

// One song folder. The list shows these; the charts inside are picked on the
// detail screen.
struct Song {
    std::string folder;
    std::string title;   // from the first chart that declares one
    std::string artist;
    std::vector<Entry> charts;
};

// Groups every chart under `root` by its folder, keeping a stable name order.
void scanSongs(const std::string& root, std::vector<Song>& out, int maxDepth = 3);

// Groups already-known charts (from the cache) without touching the disk.
void groupSongs(std::vector<Entry> charts, std::vector<Song>& out);

// Parses chart text directly (used by tests).
bool parseText(const std::string& text, const std::string& path, Chart& out, std::string& error);

// Scans root (recursively, bounded depth) for *.bms/*.bme/*.bml/*.pms and reads
// only the header of each so listing stays fast. Sorted by title.
void scanFolder(const std::string& root, std::vector<Entry>& out, int maxDepth = 3);

// Case-insensitive resolution of a #WAV path inside the chart directory.
// Returns an empty string when nothing matches.
std::string resolveKeysound(const Chart& chart, const std::string& declared);

// Formats milliseconds as M:SS.mmm
std::string formatTime(double ms);

}  // namespace bms
