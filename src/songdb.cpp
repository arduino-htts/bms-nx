#include "songdb.h"

#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <cstring>
#include <sstream>

namespace songdb {
namespace {

long long stamp(const std::string& path, long long& size) {
    struct stat info{};
    if (stat(path.c_str(), &info) != 0) {
        size = 0;
        return 0;
    }
    size = static_cast<long long>(info.st_size);
    return static_cast<long long>(info.st_mtime);
}

// Fields may contain spaces, so everything after the last separator is the path
// and the rest are key=value pairs joined by tabs.
std::string escape(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (char c : text) {
        if (c == '\t' || c == '\n' || c == '\r') out += ' ';
        else out += c;
    }
    return out;
}

}  // namespace

bool load(const std::string& path, std::vector<Entry>& out) {
    std::ifstream f(path);
    if (!f) return false;

    std::string line;
    std::getline(f, line);
    // "bms-nx-library <version>"; an older version means the derived titles may
    // be wrong, so it is treated as a miss and rebuilt.
    const std::string prefix = "bms-nx-library ";
    if (line.rfind(prefix, 0) != 0) return false;
    if (std::atoi(line.c_str() + prefix.size()) < kCacheVersion) return false;

    out.clear();
    while (std::getline(f, line)) {
        std::istringstream ss(line);
        std::string tok;
        Entry e;
        while (std::getline(ss, tok, '\t')) {
            if (tok.rfind("p=", 0) == 0) e.path = tok.substr(2);
            else if (tok.rfind("m=", 0) == 0) e.mtime = std::atoll(tok.c_str() + 2);
            else if (tok.rfind("s=", 0) == 0) e.size = std::atoll(tok.c_str() + 2);
            else if (tok.rfind("t=", 0) == 0) e.title = tok.substr(2);
            else if (tok.rfind("a=", 0) == 0) e.artist = tok.substr(2);
            else if (tok.rfind("g=", 0) == 0) e.stageFile = tok.substr(2);
            else if (tok.rfind("d=", 0) == 0) e.difficulty = std::atoi(tok.c_str() + 2);
            else if (tok.rfind("l=", 0) == 0) e.level = std::atoi(tok.c_str() + 2);
            else if (tok.rfind("k=", 0) == 0) e.lanes = std::atoi(tok.c_str() + 2);
        }
        if (!e.path.empty()) out.push_back(std::move(e));
    }
    return true;
}

bool save(const std::string& path, const std::vector<Entry>& entries) {
    std::ofstream f(path, std::ios::trunc);
    if (!f) return false;
    f << "bms-nx-library " << kCacheVersion << "\n";
    for (const Entry& e : entries) {
        f << "p=" << escape(e.path) << "\tm=" << e.mtime << "\ts=" << e.size
          << "\tt=" << escape(e.title) << "\ta=" << escape(e.artist)
          << "\tg=" << escape(e.stageFile) << "\td=" << e.difficulty << "\tl=" << e.level
          << "\tk=" << e.lanes << "\n";
    }
    return static_cast<bool>(f);
}

bool probe(const std::string& chartPath, Entry& out) {
    bms::Chart chart;
    std::string error;
    if (!bms::parseFile(chartPath, chart, error)) return false;
    out.path = chartPath;
    out.title = chart.title;
    out.artist = chart.artist;
    out.stageFile = chart.stageFile;
    out.difficulty = chart.difficulty;
    out.level = chart.playLevel;

    // Key mode from the lanes the notes use; double play is rejected.
    int maxLane = 0;
    for (const bms::Note& n : chart.notes)
        if (n.lane > maxLane) maxLane = n.lane;
    out.lanes = (maxLane <= 5) ? 5 : (maxLane <= 7 ? 7 : 0);
    long long size = 0;
    out.mtime = stamp(chartPath, size);
    out.size = size;
    return true;
}

void diff(const std::vector<Entry>& cached, const std::vector<bms::Entry>& found,
          std::vector<Entry>& stale, int& removed) {
    std::map<std::string, const Entry*> byPath;
    for (const Entry& e : cached) byPath[e.path] = &e;

    std::map<std::string, bool> seen;
    for (const bms::Entry& f : found) {
        seen[f.path] = true;
        auto it = byPath.find(f.path);
        long long size = 0;
        const long long mtime = stamp(f.path, size);
        if (it == byPath.end() || it->second->mtime != mtime || it->second->size != size) {
            Entry fresh;
            fresh.path = f.path;
            stale.push_back(std::move(fresh));
        }
    }

    removed = 0;
    for (const Entry& e : cached)
        if (seen.find(e.path) == seen.end()) removed++;
}

bool loadScores(const std::string& path, std::vector<Score>& out) {
    std::ifstream f(path);
    if (!f) return false;
    std::string line;
    std::getline(f, line);
    if (line.rfind("bms-nx-scores 1", 0) != 0) return false;

    out.clear();
    while (std::getline(f, line)) {
        std::istringstream ss(line);
        std::string tok;
        Score score;
        while (std::getline(ss, tok, '\t')) {
            if (tok.rfind("p=", 0) == 0) score.path = tok.substr(2);
            else if (tok.rfind("x=", 0) == 0) score.exScore = std::atoi(tok.c_str() + 2);
            else if (tok.rfind("a=", 0) == 0) score.accuracy = std::atof(tok.c_str() + 2);
            else if (tok.rfind("c=", 0) == 0) score.maxCombo = std::atoi(tok.c_str() + 2);
            else if (tok.rfind("n=", 0) == 0) {
                const char* p2 = tok.c_str() + 2;
                for (int i = 0; i < 5; i++) {
                    score.counts[i] = std::atoi(p2);
                    const char* comma = std::strchr(p2, ',');
                    p2 = comma ? comma + 1 : p2 + std::strlen(p2);
                }
            }
        }
        if (!score.path.empty()) out.push_back(std::move(score));
    }
    return true;
}

bool saveScores(const std::string& path, const std::vector<Score>& scores) {
    std::ofstream f(path, std::ios::trunc);
    if (!f) return false;
    f << "bms-nx-scores 1\n";
    for (const Score& s : scores) {
        f << "p=" << escape(s.path) << "\tx=" << s.exScore << "\ta=" << s.accuracy
          << "\tc=" << s.maxCombo << "\tn=" << s.counts[0] << ',' << s.counts[1] << ','
          << s.counts[2] << ',' << s.counts[3] << ',' << s.counts[4] << "\n";
    }
    return static_cast<bool>(f);
}

const Score* bestFor(const std::vector<Score>& scores, const std::string& chartPath) {
    for (const Score& s : scores)
        if (s.path == chartPath) return &s;
    return nullptr;
}

}  // namespace songdb
