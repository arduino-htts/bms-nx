// Library cache: the folder scan and #TITLE/#STAGEFILE reads are the slow part of
// starting up with thousands of charts, so the results are cached next to the
// NRO keyed by each file's size and modification time. A start-up only re-reads
// the files that changed.
#pragma once

#include <string>
#include <vector>

#include "bms.h"

namespace songdb {

// Bump this whenever the way a song's name is derived changes: the cache stores
// the derived titles, so an older file would keep showing the old names.
constexpr int kCacheVersion = 4;

struct Entry {
    std::string path;
    long long mtime = 0;
    long long size = 0;
    std::string title;
    std::string artist;
    std::string stageFile;
    int difficulty = 0;
    int level = 0;
    // 5, 7 or 9 for playable charts; 0 marks a double play chart, which is
    // dropped because a handheld cannot present ten lanes meaningfully.
    int lanes = 0;
};

// Best result for one chart, persisted separately from the library cache.
struct Score {
    std::string path;
    int exScore = 0;
    int counts[5] = {0, 0, 0, 0, 0};
    int maxCombo = 0;
    double accuracy = 0.0;
};

bool loadScores(const std::string& path, std::vector<Score>& out);
bool saveScores(const std::string& path, const std::vector<Score>& scores);
const Score* bestFor(const std::vector<Score>& scores, const std::string& chartPath);

// Reads the cache; returns false when it is missing or unreadable.
bool load(const std::string& path, std::vector<Entry>& out);
bool save(const std::string& path, const std::vector<Entry>& entries);

// Fills the entry from a chart file. Returns false when it cannot be parsed.
bool probe(const std::string& chartPath, Entry& out);

// Compares the cache against the files on disk. `stale` receives the paths that
// are new or changed; `removed` counts cache rows whose file is gone.
void diff(const std::vector<Entry>& cached, const std::vector<bms::Entry>& found,
          std::vector<Entry>& stale, int& removed);

}  // namespace songdb
