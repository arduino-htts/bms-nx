#include "bms.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <unordered_map>

#include <dirent.h>
#include <sys/stat.h>

#include "encoding.h"

namespace bms {
namespace {

struct RawLine {
    int measure = 0;
    char channel[3] = {0, 0, 0};
    std::string data;
};

int digitValue(char c, int base) {
    if (c >= '0' && c <= '9') return c - '0';
    if (base >= 16 && c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (base >= 36 && c >= 'A' && c <= 'Z') return c - 'A' + 10;
    if (base >= 62 && c >= 'a' && c <= 'z') return c - 'a' + 36;
    return -1;
}

int pairValue(const char* p, int base) {
    int hi = digitValue(p[0], base);
    int lo = digitValue(p[1], base);
    if (hi < 0 || lo < 0) return 0;
    return hi * base + lo;
}

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t')) b++;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r')) e--;
    return s.substr(b, e - b);
}

std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

bool isChartExtension(const std::string& name) {
    std::string lower;
    for (char c : name) lower += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return lower.size() > 4 &&
           (lower.compare(lower.size() - 4, 4, ".bms") == 0 ||
            lower.compare(lower.size() - 4, 4, ".bme") == 0 ||
            lower.compare(lower.size() - 4, 4, ".bml") == 0 ||
            lower.compare(lower.size() - 4, 4, ".pms") == 0);
}

// Lane for a note channel; -1 when the channel is not a playable lane.
// Channel table, matching the BMS spec as implemented by Bemuse:
//   1P: 11..15, 18, 19 = keys 1-7, 16 = scratch
//   2P: 21..25, 28, 29 = keys 8-14, 26 = scratch 2
//   5x / 6x are the long-note variants of the same layout.
// Everything else (01 is BGM, handled separately) is an identifier channel:
// 02 measure length, 03/08 BPM, 04/06/07/0A BGA, 09 STOP, SC/SP scroll & speed,
// D1..D9 and E1..E9 landmines. None of those play a keysound.
int laneForChannel(const std::string& ch) {
    if (ch.size() != 2) return -1;
    int base = -1;
    switch (ch[0]) {
        case '1':  // 1P keys
        case '5':  // 1P long notes
            base = 0;
            break;
        case '2':  // 2P keys
        case '6':  // 2P long notes
            base = 8;
            break;
        default:
            return -1;
    }
    switch (ch[1]) {
        case '6': return base + 0;  // scratch
        case '1': return base + 1;
        case '2': return base + 2;
        case '3': return base + 3;
        case '4': return base + 4;
        case '5': return base + 5;
        case '8': return base + 6;
        case '9': return base + 7;
        default: return -1;
    }
}

bool isLongNoteChannel(const std::string& ch) { return ch.size() == 2 && ch[0] == '5'; }

struct MeasureData {
    double lengthMul = 1.0;
    std::vector<std::pair<double, double>> bpmEvents;  // fraction, bpm
    std::vector<RawLine> channels;                     // note/bgm lines
};

}  // namespace

bool parseText(const std::string& text, const std::string& path, Chart& out, std::string& error) {
    out = Chart{};
    out.path = path;
    size_t slash = path.find_last_of("/\\");
    out.dir = (slash == std::string::npos) ? std::string(".") : path.substr(0, slash);

    std::map<int, MeasureData> measures;
    std::unordered_map<int, double> bpmByIndex;  // #BPMxx
    std::unordered_map<int, double> stopByIndex;  // #STOPxx (not applied yet)
        std::unordered_map<int, double> scrollByIndex;  // #SCROLLxx: scroll multiplier
        std::unordered_map<int, double> speedByIndex;   // #SPEEDxx: legacy scroll multiplier
    std::unordered_map<int, std::string> wavByIndex;
    std::vector<std::string> bmpByIndex;  // #BMPxx, index -> image file
    std::vector<RawLine> dataLines;

    std::istringstream stream(text);
    std::string raw;

    // #RANDOM / #IF / #ELSEIF / #ELSE / #ENDIF can nest, and the previous
    // version treated every #ENDIF as "everything is active again". On a chart
    // with nested blocks that pulls in every branch, which duplicates the BGM
    // and note data (audibly: the song plays twice, slightly offset).
    struct CondFrame {
        bool parentActive = true;
        bool matched = false;
    };
    std::vector<CondFrame> condStack;
    bool activeBranch = true;

    while (std::getline(stream, raw)) {
        if (!raw.empty() && raw.back() == '\r') raw.pop_back();
        std::string line = trim(raw);
        if (line.empty() || line[0] != '#') continue;

        std::string body = line.substr(1);
        std::string cmd;
        std::string arg;
        size_t space = body.find(' ');
        size_t tab = body.find('\t');
        size_t sep = std::min(space == std::string::npos ? body.size() : space,
                              tab == std::string::npos ? body.size() : tab);
        cmd = upper(body.substr(0, sep));
        if (sep < body.size()) arg = trim(body.substr(sep + 1));

        // ---- conditional blocks: keep the first branch only, nesting aware ----
        if (cmd == "RANDOM" || cmd == "SETRANDOM") {
            condStack.push_back(CondFrame{activeBranch, false});
            activeBranch = false;  // nothing is active until the first #IF
            continue;
        }
        if (cmd.rfind("IF", 0) == 0) {
            // "#IF 1" carries the index in the argument; "#IF1" in the command.
            const int idx = cmd.size() > 2 ? std::atoi(cmd.c_str() + 2) : std::atoi(arg.c_str());
            if (!condStack.empty()) {
                CondFrame& frame = condStack.back();
                const bool take = frame.parentActive && !frame.matched && idx == 1;
                if (take) frame.matched = true;
                activeBranch = take;
            } else {
                activeBranch = (idx == 1);
            }
            continue;
        }
        if (cmd == "ELSEIF" || cmd == "ELSE") {
            if (!condStack.empty()) {
                CondFrame& frame = condStack.back();
                const bool take = frame.parentActive && !frame.matched;
                if (take) frame.matched = true;
                activeBranch = take;
            } else {
                activeBranch = false;
            }
            continue;
        }
        if (cmd == "ENDIF") {
            if (!condStack.empty()) {
                activeBranch = condStack.back().parentActive;
                condStack.pop_back();
            } else {
                activeBranch = true;
            }
            continue;
        }
        if (cmd == "ENDRANDOM") {
            if (!condStack.empty()) {
                activeBranch = condStack.back().parentActive;
                condStack.pop_back();
            } else {
                activeBranch = true;
            }
            continue;
        }
        if (!activeBranch) continue;

        // ---- data lines: #mmmcc:data (3 digit measure, 2 char channel, ':') ----
        if (body.size() > 6 && std::isdigit(static_cast<unsigned char>(body[0])) &&
            std::isdigit(static_cast<unsigned char>(body[1])) &&
            std::isdigit(static_cast<unsigned char>(body[2])) && body[5] == ':') {
            RawLine rl;
            rl.measure = std::atoi(body.substr(0, 3).c_str());
            rl.channel[0] = body[3];
            rl.channel[1] = body[4];
            rl.data = trim(body.substr(6));
            if (rl.data.size() >= 2) dataLines.push_back(std::move(rl));
            continue;
        }

        // ---- header commands ----
        if (cmd == "TITLE") out.title = arg;
        else if (cmd == "SUBTITLE") out.subtitle = arg;
        else if (cmd == "ARTIST") out.artist = arg;
        else if (cmd == "GENRE") out.genre = arg;
        else if (cmd == "BPM") out.bpm = std::atof(arg.c_str());
        else if (cmd == "PLAYLEVEL") out.playLevel = std::atoi(arg.c_str());
        else if (cmd == "DIFFICULTY") out.difficulty = std::atoi(arg.c_str());
        else if (cmd == "RANK") out.rank = std::atoi(arg.c_str());
        else if (cmd == "LNOBJ") out.lnObj = pairValue(arg.c_str(), out.base);
        else if (cmd == "LNTYPE") out.lnType = std::atoi(arg.c_str());
        else if (cmd == "PLAYER") out.player = std::atoi(arg.c_str());
        else if (cmd == "TOTAL") out.total = std::atoi(arg.c_str());
        else if (cmd == "SUBARTIST") out.subartist = arg;
        else if (cmd == "STAGEFILE") out.stageFile = arg;
        else if (cmd.rfind("BMP", 0) == 0 && cmd.size() > 3) {
            const int index = static_cast<int>(pairValue(cmd.c_str() + 3, 36));
            if (index > 0) {
                if (static_cast<size_t>(index) >= bmpByIndex.size())
                    bmpByIndex.resize(static_cast<size_t>(index) + 1);
                bmpByIndex[static_cast<size_t>(index)] = arg;
            }
        }
        else if (cmd == "BASE") {
            int b = std::atoi(arg.c_str());
            out.base = (b == 62) ? 62 : 36;
        } else if (cmd.rfind("WAV", 0) == 0 && cmd.size() > 3) {
            // #WAVxx ids are base36 ("0A".."0Z", "10".."ZZ"), not decimal.
            const int index = static_cast<int>(pairValue(cmd.c_str() + 3, 36));
            if (index > 0) wavByIndex[index] = arg;
        } else if (cmd.rfind("BPM", 0) == 0 && cmd.size() > 3) {
            const int index = static_cast<int>(pairValue(cmd.c_str() + 3, 36));
            if (index > 0) bpmByIndex[index] = std::atof(arg.c_str());
        } else if (cmd.rfind("STOP", 0) == 0 && cmd.size() > 4) {
            const int index = static_cast<int>(pairValue(cmd.c_str() + 4, 36));
            if (index > 0) stopByIndex[index] = std::atof(arg.c_str());
        } else if (cmd.rfind("SCROLL", 0) == 0 && cmd.size() > 6) {
            // #SCROLLxx: multiplier applied by channel SC objects.
            const int index = static_cast<int>(pairValue(cmd.c_str() + 6, 36));
            if (index > 0) scrollByIndex[index] = std::atof(arg.c_str());
        } else if (cmd.rfind("SPEED", 0) == 0 && cmd.size() > 5) {
            // #SPEEDxx: the older spelling, driven by channel SP.
            const int index = static_cast<int>(pairValue(cmd.c_str() + 5, 36));
            if (index > 0) speedByIndex[index] = std::atof(arg.c_str());
        }
    }

    if (out.bpm <= 0.0) out.bpm = 130.0;

    // Largest WAV index decides the lookup vector size.
    int maxWav = 0;
    for (const auto& kv : wavByIndex) maxWav = std::max(maxWav, kv.first);
    out.wavPaths.assign(static_cast<size_t>(maxWav) + 1, std::string());
    for (const auto& kv : wavByIndex) out.wavPaths[static_cast<size_t>(kv.first)] = kv.second;
    out.bmpPaths = bmpByIndex;

    int maxMeasure = 0;
    for (const RawLine& rl : dataLines) {
        maxMeasure = std::max(maxMeasure, rl.measure);
        MeasureData& m = measures[rl.measure];
        std::string ch(rl.channel, 2);
        if (ch == "02") {
            m.lengthMul = std::atof(rl.data.c_str());
            if (m.lengthMul <= 0.0) m.lengthMul = 1.0;
        } else if (ch == "03" || ch == "08") {
            size_t pairs = rl.data.size() / 2;
            for (size_t i = 0; i < pairs; i++) {
                double frac = static_cast<double>(i) / static_cast<double>(pairs);
                double value = 0.0;
                if (ch == "03") {
                    // Channel 03 carries the tempo itself, as two hexadecimal digits.
                    value = static_cast<double>(pairValue(rl.data.c_str() + i * 2, 16));
                } else {
                    // Channel 08 carries the *id* of a #BPMxx definition, so it has
                    // to be looked up: reading the id as a tempo (1, 2, 3 ...) is
                    // what made declared tempo changes sound like nonsense.
                    const int index = static_cast<int>(pairValue(rl.data.c_str() + i * 2, out.base));
                    if (index > 0) {
                        const auto it = bpmByIndex.find(index);
                        if (it != bpmByIndex.end()) value = it->second;
                    }
                }
                if (value > 0.0) m.bpmEvents.emplace_back(frac, value);
            }
        } else {
            m.channels.push_back(rl);
        }
    }

    // ---- timeline: timeAt(measure, fraction) ----
    // BPM is defined per measure in the chart, so we replay the measure list.
    std::vector<double> measureStart(static_cast<size_t>(maxMeasure) + 2, 0.0);
    {
        double t = 0.0;
        double bpmNow = out.bpm;
        for (int m = 0; m <= maxMeasure; m++) {
            measureStart[static_cast<size_t>(m)] = t;
            auto it = measures.find(m);
            double mul = (it == measures.end()) ? 1.0 : it->second.lengthMul;
            double beats = 4.0 * mul;
            std::vector<std::pair<double, double>> events;
            if (it != measures.end()) events = it->second.bpmEvents;
            std::sort(events.begin(), events.end());
            double cursor = 0.0;
            for (const auto& ev : events) {
                if (ev.first > cursor) t += (ev.first - cursor) * beats * 60.0 / bpmNow;
                cursor = ev.first;
                bpmNow = ev.second;
            }
            t += (1.0 - cursor) * beats * 60.0 / bpmNow;
        }
        measureStart[static_cast<size_t>(maxMeasure) + 1] = t;
        out.lengthMs = t * 1000.0;
    }

    auto timeAt = [&](int measure, double frac) -> double {
        double t = measureStart[static_cast<size_t>(measure)];
        double bpmNow = out.bpm;
        // Replay BPM changes from the start up to this measure to know the BPM here.
        for (int m = 0; m < measure; m++) {
            auto it = measures.find(m);
            if (it == measures.end()) continue;
            std::vector<std::pair<double, double>> events = it->second.bpmEvents;
            std::sort(events.begin(), events.end());
            for (const auto& ev : events) bpmNow = ev.second;
        }
        auto it = measures.find(measure);
        double mul = (it == measures.end()) ? 1.0 : it->second.lengthMul;
        double beats = 4.0 * mul;
        if (it != measures.end()) {
            std::vector<std::pair<double, double>> events = it->second.bpmEvents;
            std::sort(events.begin(), events.end());
            double cursor = 0.0;
            for (const auto& ev : events) {
                if (ev.first >= frac) break;
                if (ev.first > cursor) t += (ev.first - cursor) * beats * 60.0 / bpmNow;
                cursor = ev.first;
                bpmNow = ev.second;
            }
            if (frac > cursor) t += (frac - cursor) * beats * 60.0 / bpmNow;
        } else {
            t += frac * beats * 60.0 / bpmNow;
        }
        return t * 1000.0;
    };

    // initial BPM change entry
    out.bpmChanges.push_back({0.0, out.bpm});

    // ---- emit notes ----
    for (const auto& kv : measures) {
        int m = kv.first;
        const MeasureData& md = kv.second;
        for (const auto& ev : md.bpmEvents) {
            out.bpmChanges.push_back({timeAt(m, ev.first), ev.second});
        }
        for (const RawLine& rl : md.channels) {
            std::string ch(rl.channel, 2);
            {
                auto it2 = std::find_if(
                    out.channelObjectCounts.begin(), out.channelObjectCounts.end(),
                    [&](const std::pair<std::string, int>& e) { return e.first == ch; });
                const int objects = static_cast<int>(rl.data.size() / 2);
                if (it2 == out.channelObjectCounts.end())
                    out.channelObjectCounts.emplace_back(ch, objects);
                else
                    it2->second += objects;
            }
            // Channel 04 is the BGA base layer: its objects are image ids, not
            // keysounds, so they become BGA events instead of notes.
            if (ch == "04") {
                const size_t objects = rl.data.size() / 2;
                for (size_t i = 0; i < objects; i++) {
                    const int value = pairValue(rl.data.c_str() + i * 2, out.base);
                    if (value <= 0) continue;
                    Chart::BgaEvent ev;
                    ev.timeMs = timeAt(m, static_cast<double>(i) / static_cast<double>(objects));
                    ev.bmp = value;
                    out.bgaEvents.push_back(ev);
                }
                continue;
            }

            bool bgm = (ch == "01");
            // Channel 09 freezes the chart for a while (#STOPxx, in 1/192 of a
            // measure). The duration depends on the BPM in force at that point.
            if (ch == "09") {
                const size_t pairs = rl.data.size() / 2;
                for (size_t i = 0; i < pairs; i++) {
                    const int value = pairValue(rl.data.c_str() + i * 2, out.base);
                    if (value == 0) continue;
                    const auto it = stopByIndex.find(value);
                    if (it == stopByIndex.end()) continue;
                    const double frac = static_cast<double>(i) / static_cast<double>(pairs);
                    const double timeMs = timeAt(m, frac);
                    // BPM in force here: the last change inside this measure,
                    // otherwise the chart's initial tempo.
                    double bpmHere = out.bpm;
                    const auto measure = measures.find(rl.measure);
                    if (measure != measures.end()) {
                        for (const auto& ev : measure->second.bpmEvents)
                            if (ev.first <= frac) bpmHere = ev.second;
                    }
                    Chart::StopEvent stop;
                    stop.timeMs = timeMs;
                    // 192 units per measure, a measure is 4 beats, a beat is 60000/bpm.
                    stop.durationMs = it->second * (4.0 * 60000.0 / bpmHere) / 192.0;
                    out.stops.push_back(stop);
                }
                continue;
            }

            // Scroll speed channels: SC (with #SCROLLxx) and the legacy SP
            // (with #SPEEDxx). They never move a note in time, only in space.
            if (ch == "SC" || ch == "SP") {
                const auto& table = (ch == "SC") ? scrollByIndex : speedByIndex;
                const size_t pairs = rl.data.size() / 2;
                for (size_t i = 0; i < pairs; i++) {
                    const int value = pairValue(rl.data.c_str() + i * 2, out.base);
                    if (value == 0) continue;
                    const auto it = table.find(value);
                    Chart::ScrollChange change;
                    change.timeMs = timeAt(m, static_cast<double>(i) / static_cast<double>(pairs));
                    change.factor = (it != table.end()) ? it->second : 1.0;
                    out.scrollChanges.push_back(change);
                }
                continue;
            }

            int lane = laneForChannel(ch);
            bool ln = isLongNoteChannel(ch);
            if (!bgm && lane < 0) continue;

            size_t pairs = rl.data.size() / 2;
            if (pairs == 0) continue;
            for (size_t i = 0; i < pairs; i++) {
                int value = pairValue(rl.data.c_str() + i * 2, out.base);
                if (value == 0) continue;
                Note n;
                n.timeMs = timeAt(m, static_cast<double>(i) / static_cast<double>(pairs));
                n.lane = bgm ? kLaneNone : lane;
                n.wav = value;
                n.longNote = ln;
                out.notes.push_back(n);
            }
        }
    }

    // Pop'n music charts (nine keys) put their upper keys on the 2P key channels
    // while using no scratch at all, which is what separates them from double
    // play. Folding those onto lanes 6..9 lets the nine key layout play them.
    {
        bool usesScratch = false;
        bool usesSecondSide = false;
        for (const Note& n : out.notes) {
            if (n.lane == 0 || n.lane == 8) usesScratch = true;
            if (n.lane >= 9) usesSecondSide = true;
        }
        if (usesSecondSide && !usesScratch && out.player != 3) {
            for (Note& n : out.notes) {
                if (n.lane >= 9 && n.lane <= 12) n.lane -= 3;
            }
        }
    }

    std::stable_sort(out.bgaEvents.begin(), out.bgaEvents.end(),
                     [](const Chart::BgaEvent& a, const Chart::BgaEvent& b) {
                         return a.timeMs < b.timeMs;
                     });

    std::stable_sort(out.notes.begin(), out.notes.end(),
                     [](const Note& a, const Note& b) { return a.timeMs < b.timeMs; });

    // A long note is written as two objects on a 5x channel: the head and the
    // tail. Both carry the same keysound, so playing both makes every LN ring
    // twice. Keep the head, drop the tail. In the MGQ notation (#LNTYPE 2) every
    // object is already a head - the note runs to the next object in its lane - so
    // nothing is dropped there.
    if (out.lnType != 2) {
        bool inLongNote[bms::kLaneCount] = {false};
        std::vector<Note> kept;
        kept.reserve(out.notes.size());
        for (const Note& n : out.notes) {
            if (n.lane < 0 || n.lane >= bms::kLaneCount || !n.longNote) {
                kept.push_back(n);
                continue;
            }
            if (!inLongNote[n.lane]) {
                inLongNote[n.lane] = true;
                kept.push_back(n);
            } else {
                inLongNote[n.lane] = false;
                // Close the head that this object ends.
                for (size_t k = kept.size(); k-- > 0;)
                    if (kept[k].lane == n.lane && kept[k].longNote && kept[k].endMs == 0.0) {
                        kept[k].endMs = n.timeMs;
                        break;
                    }
            }
        }
        out.notes.swap(kept);
    }

    if (out.lnType == 2) {
        for (size_t i = 0; i < out.notes.size(); i++) {
            if (!out.notes[i].longNote) continue;
            for (size_t j = i + 1; j < out.notes.size(); j++) {
                if (out.notes[j].lane != out.notes[i].lane) continue;
                out.notes[i].endMs = out.notes[j].timeMs;
                break;
            }
        }
    }

    // #LNOBJ works the other way round: the marker object is the *tail*, so the
    // note before it in the same lane becomes a long note and the marker is
    // dropped - it is an end marker, not a key to press.
    if (out.lnObj > 0) {
        std::vector<Note> kept;
        kept.reserve(out.notes.size());
        int lastInLane[bms::kLaneCount];
        for (int& slot : lastInLane) slot = -1;
        for (const Note& n : out.notes) {
            if (n.lane >= 0 && n.lane < bms::kLaneCount && n.wav == out.lnObj) {
                const int prev = lastInLane[n.lane];
                if (prev >= 0) {
                    kept[static_cast<size_t>(prev)].longNote = true;
                    kept[static_cast<size_t>(prev)].endMs = n.timeMs;
                }
                continue;
            }
            if (n.lane >= 0 && n.lane < bms::kLaneCount)
                lastInLane[n.lane] = static_cast<int>(kept.size());
            kept.push_back(n);
        }
        out.notes.swap(kept);
    }
    std::stable_sort(out.stops.begin(), out.stops.end(),
                     [](const Chart::StopEvent& a, const Chart::StopEvent& b) {
                         return a.timeMs < b.timeMs;
                     });

    std::stable_sort(out.scrollChanges.begin(), out.scrollChanges.end(),
                     [](const Chart::ScrollChange& a, const Chart::ScrollChange& b) {
                         return a.timeMs < b.timeMs;
                     });

    std::sort(out.bpmChanges.begin(), out.bpmChanges.end(),
              [](const BpmChange& a, const BpmChange& b) { return a.timeMs < b.timeMs; });

    std::vector<bool> used(static_cast<size_t>(maxWav) + 1, false);
    for (const Note& n : out.notes) {
        if (n.lane >= 0) out.scoredNoteCount++;
        if (n.wav > 0 && static_cast<size_t>(n.wav) < used.size()) used[static_cast<size_t>(n.wav)] = true;
    }
    for (size_t i = 1; i < used.size(); i++) {
        if (used[i]) out.usedWavs.push_back(static_cast<int>(i));
    }

    if (out.title.empty()) {
        size_t s = path.find_last_of("/\\");
        out.title = (s == std::string::npos) ? path : path.substr(s + 1);
    }
    if (out.notes.empty()) {
        error = "no notes found";
        return false;
    }
    return true;
}

bool parseFile(const std::string& path, Chart& out, std::string& error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        error = "cannot open " + path;
        return false;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    // Charts are UTF-8, UTF-16 or Shift-JIS; everything downstream is UTF-8.
    return parseText(encoding::toUtf8(ss.str()), path, out, error);
}

void scanFolder(const std::string& root, std::vector<Entry>& out, int maxDepth) {
    struct Frame {
        std::string dir;
        int depth;
    };
    std::vector<Frame> stack{{root, 0}};
    while (!stack.empty()) {
        Frame f = stack.back();
        stack.pop_back();
        DIR* d = opendir(f.dir.c_str());
        if (!d) continue;
        struct dirent* de = nullptr;
        while ((de = readdir(d)) != nullptr) {
            std::string name = de->d_name;
            if (name == "." || name == "..") continue;
            std::string full = f.dir;
            if (!full.empty() && full.back() != '/') full += '/';
            full += name;
            struct stat st{};
            if (stat(full.c_str(), &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) {
                if (f.depth < maxDepth) stack.push_back({full, f.depth + 1});
                continue;
            }
            if (!isChartExtension(name)) continue;

            Entry e;
            e.path = full;
            // Read a header-sized prefix only, and normalise its encoding
            // before looking for #TITLE/#ARTIST.
            std::string head;
            {
                std::ifstream in(full, std::ios::binary);
                head.resize(16384);
                in.read(&head[0], static_cast<std::streamsize>(head.size()));
                head.resize(static_cast<size_t>(in.gcount()));
            }
            if (head.size() == 16384) {
                size_t cut = head.find_last_of('\n');
                if (cut != std::string::npos) head.resize(cut);
            }
            head = encoding::toUtf8(head);

            std::istringstream hs(head);
            std::string line;
            int scanned = 0;
            while (std::getline(hs, line) && scanned < 400) {
                scanned++;
                std::string t = upper(trim(line));
                if (t.rfind("#TITLE ", 0) == 0) e.title = trim(line.substr(7));
                else if (t.rfind("#ARTIST ", 0) == 0) e.artist = trim(line.substr(8));
                else if (t.rfind("#GENRE ", 0) == 0) e.genre = trim(line.substr(7));
            }
            if (e.title.empty()) e.title = name;
            out.push_back(std::move(e));
        }
        closedir(d);
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.title < b.title; });
}

namespace {

// Charts routinely declare "kick.wav" while the rip only contains "KICK.OGG":
// the author transcoded the audio but never edited the #WAV lines. Every
// mainline player tolerates that, so resolve names case-insensitively against
// the real directory contents and fall back to the other common extensions.
struct DirListing {
    std::map<std::string, std::string> byLowerName;  // lower name -> actual name
};

const DirListing& listingFor(const std::string& dir) {
    static std::map<std::string, DirListing> cache;
    auto it = cache.find(dir);
    if (it != cache.end()) return it->second;

    DirListing listing;
    if (DIR* d = opendir(dir.c_str())) {
        while (struct dirent* de = readdir(d)) {
            std::string name = de->d_name;
            if (name == "." || name == "..") continue;
            std::string lower = name;
            for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            listing.byLowerName.emplace(std::move(lower), std::move(name));
        }
        closedir(d);
    }
    return cache.emplace(dir, std::move(listing)).first->second;
}

std::string lower(std::string v) {
    for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return v;
}

}  // namespace

std::string resolveKeysound(const Chart& chart, const std::string& declared) {
    if (declared.empty()) return std::string();
    std::string base = chart.dir;
    if (!base.empty() && base.back() != '/') base += '/';

    std::string wanted = declared;
    for (char& c : wanted)
        if (c == '\\') c = '/';  // some charts use Windows separators
    const std::string key = lower(wanted);

    static const char* kExtensions[] = {".ogg", ".wav", ".mp3", ".flac", ".opus", ".m4a"};
    const size_t slash = key.find_last_of('/');
    const std::string relDir = (slash == std::string::npos) ? std::string() : key.substr(0, slash + 1);
    const std::string baseName = (slash == std::string::npos) ? key : key.substr(slash + 1);
    const size_t dot = baseName.find_last_of('.');
    const std::string stem = (dot == std::string::npos) ? baseName : baseName.substr(0, dot);

    // The directory listing is read once and cached, so the common case is a
    // couple of hash lookups. Probing the card with stat() for every keysound was
    // costing tens of seconds on a big chart.
    if (!relDir.empty()) {
        // A declaration that points into a subdirectory still has to be checked.
        auto isFile = [](const std::string& path) {
            struct stat st{};
            return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
        };
        if (isFile(base + wanted)) return base + wanted;
        if (isFile(base + key)) return base + key;
        for (const char* ext : kExtensions) {
            const std::string candidate = base + relDir + stem + ext;
            if (isFile(candidate)) return candidate;
        }
        return std::string();
    }

    const DirListing& listing = listingFor(chart.dir);
    auto hit = listing.byLowerName.find(baseName);
    if (hit != listing.byLowerName.end()) return base + hit->second;
    for (const char* ext : kExtensions) {
        auto alt = listing.byLowerName.find(stem + ext);
        if (alt != listing.byLowerName.end()) return base + alt->second;
    }

    // Last resort for a card that changed underneath us: probe directly.
    auto isFile = [](const std::string& path) {
        struct stat st{};
        return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
    };
    if (isFile(base + wanted)) return base + wanted;
    for (const char* ext : kExtensions) {
        const std::string candidate = base + stem + ext;
        if (isFile(candidate)) return candidate;
    }
    return std::string();
}

std::string formatTime(double ms) {
    if (ms < 0) ms = 0;
    int total = static_cast<int>(ms / 1000.0);
    int minutes = total / 60;
    int seconds = total % 60;
    int millis = static_cast<int>(ms) % 1000;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%d:%02d.%03d", minutes, seconds, millis);
    return std::string(buf);
}

void scanSongs(const std::string& root, std::vector<Song>& out, int maxDepth) {
    std::vector<Entry> charts;
    scanFolder(root, charts, maxDepth);
    groupSongs(std::move(charts), out);
}

void groupSongs(std::vector<Entry> charts, std::vector<Song>& out) {
    out.clear();
    std::map<std::string, size_t> byFolder;
    for (Entry& entry : charts) {
        std::string folder = entry.path;
        const size_t slash = folder.find_last_of('/');
        folder = (slash == std::string::npos) ? std::string() : folder.substr(0, slash);

        auto it = byFolder.find(folder);
        if (it == byFolder.end()) {
            Song song;
            song.folder = folder;
            byFolder.emplace(folder, out.size());
            song.charts.push_back(std::move(entry));
            out.push_back(std::move(song));
        } else {
            out[it->second].charts.push_back(std::move(entry));
        }
    }

    // A folder is one song. Its name is the song name, which is what the player
    // sees in the list: no title surgery, no guessing from the chart headers.
    for (Song& song : out) {
        std::string name = song.folder;
        const size_t slash = name.find_last_of('/');
        if (slash != std::string::npos) name = name.substr(slash + 1);
        song.title = name;

        for (const Entry& chart : song.charts) {
            if (song.artist.empty() && !chart.artist.empty()) song.artist = chart.artist;
        }
        if (song.title.empty()) {
            const size_t slash = song.folder.find_last_of('/');
            song.title = (slash == std::string::npos) ? song.folder : song.folder.substr(slash + 1);
        }
        // Stable ordering inside a folder: easier to find a difficulty.
        std::sort(song.charts.begin(), song.charts.end(), [](const Entry& a, const Entry& b) {
            return a.title < b.title;
        });
    }
}

}  // namespace bms
