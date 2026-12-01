// Host-side tests for the BMS parser. No SDL, no libnx: build with
//   g++ -std=c++17 -O1 -Wall src/bms.cpp tests/parser_tests.cpp -o parser_tests
//
// Measure numbering follows the BMS spec: the first measure is 000, so a chart
// whose first data line is "#00111" starts one measure (4 beats) in.
#include <cmath>
#include <fstream>
#include <cstdio>
#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <unistd.h>   // rmdir, used by the scan test
#endif
#include <string>
#include <vector>

#include <initializer_list>

#include "../src/bms.h"
#include "../src/encoding.h"
#include "../src/judge.h"
#include "../src/keymap.h"
#include "../src/songdb.h"
#include "../src/wav.h"

namespace {

int g_failures = 0;
int g_checks = 0;

void check(bool cond, const char* what, const std::string& detail = {}) {
    g_checks++;
    if (!cond) {
        g_failures++;
        std::printf("FAIL  %s %s\n", what, detail.c_str());
    }
}

void checkNear(double actual, double expected, const char* what, double tol = 0.5) {
    g_checks++;
    if (std::fabs(actual - expected) > tol) {
        g_failures++;
        std::printf("FAIL  %s: got %.3f want %.3f\n", what, actual, expected);
    }
}

bms::Chart parseOk(const std::string& text, const char* what) {
    bms::Chart chart;
    std::string err;
    bool ok = bms::parseText(text, "test.bms", chart, err);
    check(ok, what, err);
    return chart;
}

std::vector<double> scoredTimes(const bms::Chart& c) {
    std::vector<double> out;
    for (const auto& n : c.notes)
        if (n.lane >= 0) out.push_back(n.timeMs);
    return out;
}

// 120 BPM -> one beat is 500 ms, one 4/4 measure is 2000 ms.
void testBasicTiming() {
    const char* text =
        "#TITLE Timing\n"
        "#ARTIST Someone\n"
        "#BPM 120\n"
        "#WAV01 kick.wav\n"
        "#00111:0100\n"        // measure 001, first half -> 2000 ms, lane 0
        "#00112:0001\n"        // measure 001, second half -> 3000 ms, lane 1
        "#00211:00010000\n";   // measure 002, quarter -> 4500 ms, lane 0
    bms::Chart c = parseOk(text, "basic parses");
    check(c.title == "Timing", "title parsed");
    checkNear(c.bpm, 120.0, "initial bpm");
    check(c.scoredNoteCount == 3, "three scored notes", std::to_string(c.scoredNoteCount));

    std::vector<double> t = scoredTimes(c);
    check(t.size() == 3, "three scored times", std::to_string(t.size()));
    if (t.size() == 3) {
        checkNear(t[0], 2000.0, "measure 001 starts after measure 000");
        checkNear(t[1], 3000.0, "second half of measure 001");
        checkNear(t[2], 4500.0, "quarter into measure 002");
    }
    checkNear(c.lengthMs, 6000.0, "three measures of 2000 ms");
}

void testLaneMapping() {
    const char* text =
        "#BPM 120\n"
        "#00116:01\n"   // scratch
        "#00118:01\n"   // key 6
        "#00119:01\n"   // key 7
        "#00151:01\n";  // long note on lane 0
    bms::Chart c = parseOk(text, "lane chart parses");
    bool seenScratch = false, seenKey6 = false, seenKey7 = false, seenLn = false;
    for (const auto& n : c.notes) {
        if (n.lane == 0 && !n.longNote) seenScratch = true;
        if (n.lane == 6) seenKey6 = true;
        if (n.lane == 7) seenKey7 = true;
        if (n.longNote && n.lane == 1) seenLn = true;
    }
    check(seenScratch, "channel 16 -> scratch lane 0");
    check(seenKey6, "channel 18 -> lane 6");
    check(seenKey7, "channel 19 -> lane 7");
    check(seenLn, "channel 51 -> long note on lane 1");
}

void testBgmIsUnscored() {
    const char* text =
        "#BPM 120\n"
        "#WAV01 bgm.wav\n"
        "#00101:01\n"
        "#00111:01\n";
    bms::Chart c = parseOk(text, "bgm chart parses");
    check(c.scoredNoteCount == 1, "only the 1P note is scored", std::to_string(c.scoredNoteCount));
    int bgm = 0;
    for (const auto& n : c.notes)
        if (n.lane == bms::kLaneNone) bgm++;
    check(bgm == 1, "one BGM event kept for playback");
}

// 120 BPM, then 200 BPM from the middle of measure 001:
// measure 000 = 2000 ms; measure 001 = 1000 ms (120 BPM) + 600 ms (200 BPM)
void testBpmChange() {
    const char* text =
        "#BPM 120\n"
        "#00103:00C8\n"   // hex C8 = 200 at fraction 0.5
        "#00211:01\n";
    bms::Chart c = parseOk(text, "bpm change parses");
    std::vector<double> t = scoredTimes(c);
    check(t.size() == 1, "one note after the change", std::to_string(t.size()));
    if (!t.empty()) checkNear(t[0], 3600.0, "measure 002 starts at 3600 ms (2000 + 1600)", 1.0);
    check(c.bpmChanges.size() >= 2, "bpm change recorded", std::to_string(c.bpmChanges.size()));
    if (c.bpmChanges.size() >= 2) checkNear(c.bpmChanges[1].bpm, 200.0, "new bpm value");
}

// Measure 002 is halved (2 beats), so measure 003 starts 1000 ms after 002.
void testMeasureLength() {
    const char* text =
        "#BPM 120\n"
        "#00202:0.5\n"
        "#00311:01\n";
    bms::Chart c = parseOk(text, "measure length parses");
    std::vector<double> t = scoredTimes(c);
    check(t.size() == 1, "one note", std::to_string(t.size()));
    if (!t.empty()) checkNear(t[0], 5000.0, "short measure shifts the next one", 1.0);
}

void testRandomTakesFirstBranch() {
    const char* text =
        "#BPM 120\n"
        "#RANDOM 2\n"
        "#IF 1\n"
        "#00111:01\n"
        "#ENDIF\n"
        "#IF 2\n"
        "#00112:01010101\n"
        "#ENDIF\n"
        "#00113:01\n";
    bms::Chart c = parseOk(text, "random chart parses");
    // first branch (1 note) + the note outside the block (1 note)
    check(c.scoredNoteCount == 2, "only the first #RANDOM branch is kept",
          std::to_string(c.scoredNoteCount));
}

void testWavTable() {
    const char* text =
        "#BPM 120\n"
        "#WAV01 a.wav\n"
        "#WAV02 b.wav\n"
        "#WAV07 unused.wav\n"
        "#00111:0102\n"
        "#00112:0001\n";
    bms::Chart c = parseOk(text, "wav table parses");
    check(c.wavPaths.size() == 8, "wav table sized by highest index",
          std::to_string(c.wavPaths.size()));
    check(c.wavPaths[1] == "a.wav" && c.wavPaths[2] == "b.wav", "wav names stored");
    check(c.usedWavs.size() == 2, "only referenced keysounds listed",
          std::to_string(c.usedWavs.size()));
}

void testFormatTime() {
    check(bms::formatTime(0) == "0:00.000", "formatTime zero", bms::formatTime(0));
    check(bms::formatTime(61234) == "1:01.234", "formatTime 61.234s", bms::formatTime(61234));
}

std::string bytes(std::initializer_list<int> values) {
    std::string s;
    for (int v : values) s += static_cast<char>(v);
    return s;
}

// UTF-8 bytes of the Japanese word for "test", used by the tests below.
const std::string kTestWord = bytes({0xE3, 0x83, 0x86, 0xE3, 0x82, 0xB9, 0xE3, 0x83, 0x88});

// The Japanese word for "test": CP932 83 65 83 58 83 67,
// UTF-8 E3 83 86 E3 82 B9 E3 83 88.
void testEncodingConversion() {
    const std::string sjis = bytes({0x83, 0x65, 0x83, 0x58, 0x83, 0x67});
    const std::string utf8 = bytes({0xE3, 0x83, 0x86, 0xE3, 0x82, 0xB9, 0xE3, 0x83, 0x88});
    check(encoding::toUtf8(sjis) == utf8, "CP932 title converts to UTF-8",
          encoding::toUtf8(sjis));

    const std::string ascii = "#TITLE PLAIN";
    check(encoding::toUtf8(ascii) == ascii, "valid UTF-8 passes through");

    // UTF-16LE BOM + "A"
    const std::string u16 = bytes({0xFF, 0xFE, 0x41, 0x00});
    check(encoding::toUtf8(u16) == "A", "UTF-16LE BOM decodes", encoding::toUtf8(u16));

    check(encoding::isValidUtf8(utf8), "UTF-8 validator accepts UTF-8");
    check(!encoding::isValidUtf8(sjis), "UTF-8 validator rejects CP932");
}

// A chart file on disk in Shift-JIS must load with a readable title.
void testShiftJisFileOnDisk() {
    const char* path = "sjis_chart_test.bms";
    {
        std::string data;
        data += "#TITLE ";
        data += bytes({0x83, 0x65, 0x83, 0x58, 0x83, 0x67});  // 銉嗐偣銉?
        data += "\n#BPM 120\n#00111:01\n";
        FILE* f = std::fopen(path, "wb");
        check(f != nullptr, "temp chart created");
        if (!f) return;
        std::fwrite(data.data(), 1, data.size(), f);
        std::fclose(f);
    }
    bms::Chart c;
    std::string err;
    const bool ok = bms::parseFile(path, c, err);
    check(ok, "Shift-JIS chart parses", err);
    check(c.title == kTestWord, "Shift-JIS title is UTF-8 after loading", c.title);
    std::remove(path);
}


// Minimal 48 kHz stereo PCM16 WAV built in memory: two frames of silence then
// two frames at half scale.
void testWavDecode() {
    std::string body;
    auto u16 = [&](uint16_t v) {
        body += static_cast<char>(v & 0xFF);
        body += static_cast<char>((v >> 8) & 0xFF);
    };
    auto u32 = [&](uint32_t v) {
        for (int i = 0; i < 4; i++) body += static_cast<char>((v >> (8 * i)) & 0xFF);
    };
    std::string data;
    for (int i = 0; i < 4; i++) {  // 4 frames, interleaved stereo
        int16_t v = static_cast<int16_t>(i * 8192);
        data += static_cast<char>(v & 0xFF);
        data += static_cast<char>((v >> 8) & 0xFF);
        data += static_cast<char>(v & 0xFF);
        data += static_cast<char>((v >> 8) & 0xFF);
    }

    std::string riff;
    riff += "RIFF";
    u32(static_cast<uint32_t>(36 + data.size()));
    riff += body;
    body.clear();
    riff += "WAVEfmt ";
    u32(16);
    u16(1);        // PCM
    u16(2);        // channels
    u32(48000);    // rate
    u32(48000 * 4);
    u16(4);        // block align
    u16(16);       // bits
    riff += body;
    body.clear();
    riff += "data";
    u32(static_cast<uint32_t>(data.size()));
    riff += body;
    riff += data;

    wav::Sample sample;
    std::string err;
    const bool ok = wav::decode(reinterpret_cast<const uint8_t*>(riff.data()), riff.size(), sample,
                               err);
    check(ok, "WAV decodes", err);
    check(sample.frames == 4, "WAV frame count", std::to_string(sample.frames));
    if (sample.frames == 4) {
        check(sample.pcm[0] == 0 && sample.pcm[1] == 0, "first frame silent");
        check(sample.pcm[6] == 3 * 8192, "fourth frame value");
    }
}


// BGA/Layer channels (04, 06, 07, 0A, 0B...) carry #BMP numbers, never keysound
// ids. A chart full of frame-by-frame BGA must not produce extra notes.
void testBgaChannelsAreIgnored() {
    const char* text =
        "#BPM 120\n"
        "#WAV01 kick.wav\n"
        "#BMP01 frame1.png\n"
        "#BMP02 frame2.png\n"
        "#00104:0102010201020102\n"  // BGA base, dense
        "#00106:0201020102010201\n"  // BGA poor
        "#00107:0102010201020102\n"  // BGA layer
        "#0010A:0201020102010201\n"  // BGA layer 2
        "#0010B:0101010101010101\n"
        "#00111:01\n";               // one real note
    bms::Chart c = parseOk(text, "bga chart parses");
    check(c.scoredNoteCount == 1, "BGA channels contribute no scored notes",
          std::to_string(c.scoredNoteCount));
    int total = static_cast<int>(c.notes.size());
    check(total == 1, "BGA channels contribute no events at all", std::to_string(total));
}


// Nested #RANDOM blocks: the old parser reset "active" on every #ENDIF, which
// pulled in the outer block's later branches and duplicated the chart data.
void testNestedRandomBlocks() {
    const char* text =
        "#BPM 120\n"
        "#RANDOM 2\n"
        "#IF 1\n"
        "  #RANDOM 2\n"
        "  #IF 1\n"
        "  #00111:01\n"
        "  #ENDIF\n"
        "  #IF 2\n"
        "  #00112:0101\n"
        "  #ENDIF\n"
        "  #ENDRANDOM\n"
        "  #00113:01\n"
        "#ENDIF\n"
        "#IF 2\n"
        "#00115:01010101\n"
        "#ENDIF\n"
        "#ENDRANDOM\n"
        "#00116:01\n";
    bms::Chart c = parseOk(text, "nested random parses");
    // outer #IF 1 -> inner #IF 1 (1 note) + the note after #ENDRANDOM (1 note),
    // outer #IF 2 skipped, trailing note outside the block (1 note).
    check(c.scoredNoteCount == 3, "nested #RANDOM keeps only the first branch at each level",
          std::to_string(c.scoredNoteCount));
}


// Charts often declare #WAV01 kick.wav while the folder only has KICK.OGG.
// Resolution must be case-insensitive and extension-tolerant.
void testKeysoundFallsBackToOtherExtension() {
    const char* dir = "keysound_case_test";
    std::remove(dir);
#ifdef _WIN32
    _mkdir(dir);
#else
    mkdir(dir, 0755);
#endif
    const char* oggPath = "keysound_case_test/KICK.OGG";
    FILE* f = std::fopen(oggPath, "wb");
    check(f != nullptr, "temp ogg created");
    if (!f) return;
    std::fclose(f);

    bms::Chart c;
    std::string err;
    const std::string chart = "#BPM 120\n#WAV01 kick.wav\n#00111:01\n";
    check(bms::parseText(chart, std::string(dir) + "/song.bms", c, err), "chart parses", err);

    const std::string resolved = bms::resolveKeysound(c, "kick.wav");
    check(resolved.size() > 0, "declared .wav resolves to something");
    bool endsWithOgg = resolved.size() > 4 &&
                       (resolved.compare(resolved.size() - 4, 4, ".OGG") == 0 ||
                        resolved.compare(resolved.size() - 4, 4, ".ogg") == 0);
    check(endsWithOgg, "falls back to the ogg file that exists", resolved);

    std::remove(oggPath);
    std::remove((std::string(dir) + "/song.bms").c_str());
#ifdef _WIN32
    _rmdir(dir);
#else
    rmdir(dir);
#endif

    check(bms::resolveKeysound(c, "nothing.wav").empty(), "missing keysound resolves to empty");
}


// Double play charts put half the arrangement on 2P channels (21-29). Dropping
// them makes a 7+7 chart sound like a skeleton of itself.
void testPlayerTwoChannelsPlay() {
    const char* text =
        "#BPM 120\n"
        "#PLAYER 3\n"
        "#00111:01\n"   // 1P key 1
        "#00121:01\n"   // 2P key 1
        "#00126:01\n"   // 2P scratch
        "#00101:01\n";  // shared BGM
    bms::Chart c = parseOk(text, "2P chart parses");
    check(c.scoredNoteCount == 3, "2P notes are scored too", std::to_string(c.scoredNoteCount));
    bool saw2pKey = false, saw2pScratch = false;
    for (const auto& n : c.notes) {
        if (n.lane == 9) saw2pKey = true;      // channel 21 -> 2P key 1
        if (n.lane == 8) saw2pScratch = true;  // channel 26 -> 2P scratch
    }
    check(saw2pKey, "channel 21 maps to 2P key lane 9");
    check(saw2pScratch, "channel 26 maps to 2P scratch lane 8");
}


// #WAVxx ids are base36: 0A is 10, 10 is 36. Parsing them with atoi() collapsed
// every lettered id onto 0/1 and silently dropped most of the keysound table
// (Castor: 99 entries instead of 272, with the long BGM tracks missing).
void testBase36WavIds() {
    const char* text =
        "#BPM 120\n"
        "#WAV01 a.wav\n"
        "#WAV0A b.wav\n"   // 10
        "#WAV10 c.wav\n"   // 36
        "#WAVZZ d.wav\n"   // 1295
        "#00111:0A\n"
        "#00112:10\n";
    bms::Chart c = parseOk(text, "base36 chart parses");
    check(c.wavPaths.size() == 1296, "table extends to the highest base36 id",
          std::to_string(c.wavPaths.size()));
    if (c.wavPaths.size() > 1295) {
        check(c.wavPaths[10] == "b.wav", "#WAV0A is id 10", c.wavPaths[10]);
        check(c.wavPaths[36] == "c.wav", "#WAV10 is id 36", c.wavPaths[36]);
        check(c.wavPaths[1295] == "d.wav", "#WAVZZ is id 1295", c.wavPaths[1295]);
    }
    bool saw10 = false, saw36 = false;
    for (int id : c.usedWavs) {
        if (id == 10) saw10 = true;
        if (id == 36) saw36 = true;
    }
    check(saw10 && saw36, "notes reference the base36 ids");
}


void testJudgementWindows() {
    using judge::Result;
    check(judge::classify(0.0) == Result::Perfect, "dead on is perfect");
    check(judge::classify(-21.0) == Result::Perfect, "early 21 ms is perfect");
    check(judge::classify(23.0) == Result::Great, "23 ms late is great");
    check(judge::classify(-44.0) == Result::Great, "44 ms early is great");
    check(judge::classify(60.0) == Result::Good, "60 ms is good");
    check(judge::classify(75.0) == Result::Bad, "75 ms is bad");
    check(judge::classify(-95.0) == Result::Poor, "95 ms is poor");
    check(judge::exScore(Result::Perfect) == 2 && judge::exScore(Result::Great) == 1 &&
              judge::exScore(Result::Good) == 0,
          "ex score weights");
    check(judge::breaksCombo(Result::Poor) && !judge::breaksCombo(Result::Bad),
          "only poor breaks the combo");
}


// Bindings must survive a save/load round trip, because that file is the only
// thing standing between a player and their layout.
void testKeymapRoundTrip() {
    keymap::Map map = keymap::defaults();
    keymap::clearLane(map, 3);
    // Three keys, two buttons and a stick direction on one lane.
    keymap::addKey(map, 3, 42);
    keymap::addKey(map, 3, 43);
    keymap::addKey(map, 3, 44);
    keymap::addKey(map, 3, 42);  // duplicate must be ignored
    keymap::addButton(map, 3, 11);
    keymap::addButton(map, 3, 12);
    keymap::addAxis(map, 3, 2, -1);

    const char* path = "keymap_test.txt";
    std::string err;
    check(keymap::save(path, map, err), "keymap saves", err);

    keymap::Map loaded;
    check(keymap::load(path, loaded, err), "keymap loads", err);
    const keymap::Set& set = keymap::activeSet(loaded);
    check(set.keyCount[3] == 3, "three keys survive", std::to_string(set.keyCount[3]));
    check(set.buttonCount[3] == 2, "two buttons survive", std::to_string(set.buttonCount[3]));
    check(set.axisCount[3] == 1, "stick direction survives");
    check(keymap::laneForScancode(loaded, 44) == 3, "each key maps back to the lane");
    check(keymap::laneForScancode(loaded, 43) == 3, "second key maps back too");
    check(keymap::laneForButton(loaded, 12) == 3, "second button maps back");
    check(keymap::laneForAxis(loaded, 2, -20000) == 3, "stick negative direction fires");
    check(keymap::laneForAxis(loaded, 2, 20000) == -1, "opposite direction does not fire");
    check(keymap::laneForScancode(loaded, 9999) == -1, "unknown scancode is unbound");

    // Layouts must not leak into each other: a 5 key binding stays in 5 key.
    keymap::setLayout(loaded, 5);
    keymap::clearLane(loaded, 1);
    keymap::addKey(loaded, 1, 77);
    check(keymap::laneForScancode(loaded, 77) == 1, "5 key binding lives in the 5 key set");
    keymap::setLayout(loaded, 7);
    check(keymap::laneForScancode(loaded, 77) == -1, "7 key set does not see the 5 key binding");
    check(keymap::laneForScancode(loaded, 44) == 3, "7 key bindings survived the switch");

    keymap::Map fallback;
    check(!keymap::load("no_such_keymap.txt", fallback, err), "missing keymap reports false");
    check(keymap::laneForScancode(fallback, keymap::defaults().sets[1].keys[1][0]) == 1,
          "missing keymap keeps defaults");

    std::remove(path);
}

void testBgaAndTextHeaders() {
    const char* text =
        "#TITLE Song\n"
        "#SUBTITLE ~another~\n"
        "#ARTIST Composer\n"
        "#SUBARTIST Arranger\n"
        "#STAGEFILE jacket.png\n"
        "#BMP01 base1.png\n"
        "#BMP02 base2.png\n"
        "#00104:0100\n"     // BGA base: image 1 then nothing
        "#00104:0202\n"     // both halves image 2
        "#00111:01\n";      // one note so the chart is valid
    bms::Chart c = parseOk(text, "bga chart parses");

    check(c.subtitle == "~another~", "subtitle parsed", c.subtitle);
    check(c.subartist == "Arranger", "subartist parsed", c.subartist);
    check(c.stageFile == "jacket.png", "stagefile parsed", c.stageFile);
    check(c.bmpPaths.size() > 2, "bmp table sized", std::to_string(c.bmpPaths.size()));
    if (c.bmpPaths.size() > 2) {
        check(c.bmpPaths[1] == "base1.png" && c.bmpPaths[2] == "base2.png", "bmp entries parsed");
    }
    check(c.bgaEvents.size() == 3, "channel 04 produces bga events",
          std::to_string(c.bgaEvents.size()));
    if (c.bgaEvents.size() == 3) {
        check(c.bgaEvents[0].bmp == 1 && c.bgaEvents[1].bmp == 2 && c.bgaEvents[2].bmp == 2,
              "bga event ids");
        check(c.bgaEvents[0].timeMs <= c.bgaEvents[1].timeMs, "bga events ordered");
    }
    // BGA image ids must not leak into the notes or the keysound usage.
    check(c.scoredNoteCount == 1, "BGA did not become notes",
          std::to_string(c.scoredNoteCount));
}


// The cache must round-trip and must be rejected when its rule version is old.
void testLibraryCache() {
    const char* path = "library_test.dat";
    std::vector<songdb::Entry> entries;
    songdb::Entry e;
    e.path = "song/a.bms";
    e.mtime = 12345;
    e.size = 678;
    e.title = "A Song";
    e.artist = "Someone";
    e.stageFile = "jacket.png";
    e.difficulty = 3;
    e.level = 11;
    entries.push_back(e);

    check(songdb::save(path, entries), "library cache saves");

    std::vector<songdb::Entry> loaded;
    check(songdb::load(path, loaded), "library cache loads");
    check(loaded.size() == 1, "one row survives", std::to_string(loaded.size()));
    if (!loaded.empty()) {
        check(loaded[0].path == "song/a.bms" && loaded[0].level == 11 &&
                  loaded[0].title == "A Song" && loaded[0].difficulty == 3,
              "row fields survive");
    }

    // An older header means the derived titles cannot be trusted.
    std::remove(path);
    {
        std::ofstream f(path);
        f << "bms-nx-library 1\\n";
        f.close();
    }
    std::vector<songdb::Entry> old;
    check(!songdb::load(path, old), "old cache version is rejected");
    std::remove(path);
}


// SC/SP change how fast notes travel, never their timestamps.
void testScrollChannel() {
    const char* path = "scroll_test.bms";
    std::ofstream f(path);
    f << "#TITLE Scroll\n#BPM 120\n#SCROLL01 2.0\n#SPEED01 0.5\n";
    f << "#00111:0100\n";       // a note at beat 0
    f << "#001SC:0100\n";       // scroll doubles at beat 0
    f << "#002SP:0100\n";       // and halves at beat 1
    f.close();

    bms::Chart chart;
    std::string err;
    check(bms::parseFile(path, chart, err), "scroll chart parses");
    check(chart.scrollChanges.size() == 2,
          "both scroll objects recorded", std::to_string(chart.scrollChanges.size()));
    if (chart.scrollChanges.size() == 2) {
        check(chart.scrollChanges[0].factor == 2.0, "SC factor from #SCROLL01");
        check(chart.scrollChanges[1].factor == 0.5, "SP factor from #SPEED01");
        check(chart.scrollChanges[0].timeMs < chart.scrollChanges[1].timeMs,
              "scroll changes are ordered");
    }
    std::remove(path);
}


// Channel 09 freezes the chart; the duration comes from #STOPxx.
void testStopChannel() {
    const char* path = "stop_test.bms";
    std::ofstream f(path);
    f << "#TITLE Stop\n#BPM 120\n#STOP01 48\n#WAV01 stop.wav\n";
    f << "#00111:0100\n";
    f << "#00209:0100\n";
    f.close();

    bms::Chart chart;
    std::string err;
    check(bms::parseFile(path, chart, err), "stop chart parses");
    check(chart.stops.size() == 1, "stop recorded", std::to_string(chart.stops.size()));
    if (!chart.stops.empty()) {
        // 48/192 of a measure at 120 BPM = 1/4 of 2000 ms = 500 ms.
        const double d = chart.stops[0].durationMs;
        check(d > 495.0 && d < 505.0, "stop duration in ms", std::to_string(d));
    }
    std::remove(path);
}


// A BGA object is a note: it can sit at any slot inside a measure, not only at
// the measure line, and several of them can share one measure.
void testBgaFraction() {
    const char* text =
        "#BPM 120\n"
        "#BMP01 a.png\n"
        "#BMP02 b.png\n"
        "#00111:01\n"          // a note so the chart is valid
        "#00104:00000002\n"    // four slots, object in the last one = 3/4 of measure 1
        "#00204:0102\n";       // two slots, objects at 0 and 1/2 of measure 2
    bms::Chart c = parseOk(text, "fractional BGA chart parses");

    check(c.bgaEvents.size() == 3, "three BGA objects", std::to_string(c.bgaEvents.size()));
    if (c.bgaEvents.size() == 3) {
        const double measure = 2000.0;  // 120 BPM, 4/4
        check(std::abs(c.bgaEvents[0].timeMs - (measure + measure * 0.75)) < 1.0,
              "object at 3/4 of measure 1", std::to_string(c.bgaEvents[0].timeMs));
        check(std::abs(c.bgaEvents[1].timeMs - (2 * measure)) < 1.0,
              "object on the measure 2 line", std::to_string(c.bgaEvents[1].timeMs));
        check(std::abs(c.bgaEvents[2].timeMs - (2 * measure + measure * 0.5)) < 1.0,
              "object at 1/2 of measure 2", std::to_string(c.bgaEvents[2].timeMs));
        check(c.bgaEvents[0].bmp == 2, "first object is #BMP02");
    }
}


// Channel 08 names a #BPMxx definition; reading the id as the tempo itself turned
// every declared tempo change into nonsense.
void testBpmIndexChannel() {
    const char* text =
        "#BPM 120\n"
        "#BPM01 60\n"
        "#BPM02 240\n"
        "#00008:01\n"      // measure 0: switch to 60 BPM through channel 08
        "#00108:02\n"      // measure 1: back to 240
        "#00111:01\n";     // a note, so the chart counts as playable
    bms::Chart c = parseOk(text, "chart with #BPMxx parses");

    bool sawSlow = false;
    bool sawFast = false;
    for (const auto& change : c.bpmChanges) {
        if (std::abs(change.bpm - 60.0) < 0.001) sawSlow = true;
        if (std::abs(change.bpm - 240.0) < 0.001) sawFast = true;
    }
    check(sawSlow, "channel 08 resolves #BPM01 to 60");
    check(sawFast, "channel 08 resolves #BPM02 to 240");
    check(c.bpmChanges.size() >= 2, "tempo changes are recorded",
          std::to_string(c.bpmChanges.size()));
}


// #LNOBJ: the marked object is the tail of a long note, so the note before it in
// the same lane is the head and the marker is neither played nor counted.
void testLongNoteObj() {
    const char* text =
        "#BPM 120\n"
        "#LNOBJ ZZ\n"
        "#WAV01 hit\n"
        "#WAVZZ tail\n"
        "#00111:0100000000000000\n"
        "#00111:00000000000000ZZ\n"   // different line, same lane: pairs with the note above
        "#00112:0100\n";
    bms::Chart c = parseOk(text, "chart with #LNOBJ parses");

    int laneOne = 0;
    int longNotes = 0;
    for (const bms::Note& n : c.notes) {
        if (n.lane == 1) laneOne++;
        if (n.longNote) longNotes++;
    }
    check(laneOne == 1, "the marker is not a note of its own", std::to_string(laneOne));
    check(longNotes == 1, "the note before the marker became a long note", std::to_string(longNotes));
    check(c.lnObj != 0, "#LNOBJ was read");

    bool markerPlayed = false;
    for (const bms::Note& n : c.notes)
        if (n.wav == c.lnObj && n.lane == 1) markerPlayed = true;
    check(!markerPlayed, "the marker keysound is not triggered");
}


// #LNTYPE 2 (MGQ): every object on a 5x channel is a head, so none of them is
// dropped as a tail.
void testLongNoteType2() {
    const char* text =
        "#BPM 120\n"
        "#LNTYPE 2\n"
        "#WAV01 hit\n"
        "#00151:01000000\n"
        "#00152:01010101\n";
    bms::Chart c = parseOk(text, "chart with #LNTYPE 2 parses");

    int laneOne = 0;
    int laneTwo = 0;
    int longOnes = 0;
    for (const bms::Note& n : c.notes) {
        if (n.lane == 1) laneOne++;
        if (n.lane == 2) laneTwo++;
        if (n.longNote) longOnes++;
    }
    check(laneOne == 1, "one object in lane 1 stays a head", std::to_string(laneOne));
    check(laneTwo == 4, "all four objects in lane 2 stay heads", std::to_string(laneTwo));
    check(longOnes == 5, "every object is marked as a long note", std::to_string(longOnes));
    check(c.lnType == 2, "#LNTYPE was read");

    // Every head knows where its body stops: the next object in the lane.
    double firstEnd = 0.0;
    bool took = false;
    for (const bms::Note& n : c.notes) {
        if (n.lane == 2 && !took) {
            firstEnd = n.endMs;
            took = true;
        }
    }
    check(firstEnd > 0.0, "the body ends at the following object", std::to_string(firstEnd));
}

// The default notation still pairs the objects, which the existing charts rely on.
void testLongNoteType1() {
    const char* text =
        "#BPM 120\n"
        "#WAV01 hit\n"
        "#00151:01000000\n"
        "#00151:00000001\n";
    bms::Chart c = parseOk(text, "chart with paired long notes parses");
    int laneOne = 0;
    for (const bms::Note& n : c.notes)
        if (n.lane == 1) laneOne++;
    check(laneOne == 1, "a pair collapses to one head", std::to_string(laneOne));
}

}  // namespace

int main() {
    testBasicTiming();
    testLaneMapping();
    testBgmIsUnscored();
    testBpmChange();
    testMeasureLength();
    testRandomTakesFirstBranch();
    testWavTable();
    testFormatTime();
    testEncodingConversion();
    testShiftJisFileOnDisk();
    testWavDecode();
    testBgaChannelsAreIgnored();
    testNestedRandomBlocks();
    testKeysoundFallsBackToOtherExtension();
    testPlayerTwoChannelsPlay();
    testBase36WavIds();
    testJudgementWindows();
    testBgaAndTextHeaders();
    testLibraryCache();
    testScrollChannel();
    testBgaFraction();
    testBpmIndexChannel();
    testLongNoteObj();
    testLongNoteType2();
    testLongNoteType1();
    testStopChannel();
    testKeymapRoundTrip();

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
