#include "skin.h"

#include <SDL2/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

#include "../vendor/stb_image.h"

namespace skin {
namespace {

// Minimal INI reader: [section] headers, key = value, ';' and '#' comments.
std::map<std::string, std::string> readIni(const std::string& path) {
    std::map<std::string, std::string> values;
    std::ifstream f(path);
    if (!f) return values;
    std::string section;
    std::string line;
    while (std::getline(f, line)) {
        // strip comments
        for (size_t i = 0; i < line.size(); i++) {
            if (line[i] == ';' || line[i] == '#') {
                line.resize(i);
                break;
            }
        }
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\r'))
            line.pop_back();
        size_t start = line.find_first_not_of(" \t");
        if (start == std::string::npos) continue;
        line = line.substr(start);
        if (line[0] == '[') {
            const size_t close = line.find(']');
            section = (close == std::string::npos) ? std::string() : line.substr(1, close - 1);
            continue;
        }
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string value = line.substr(eq + 1);
        while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) key.pop_back();
        size_t vs = value.find_first_not_of(" \t");
        value = (vs == std::string::npos) ? std::string() : value.substr(vs);
        values[section + "." + key] = value;
    }
    return values;
}

int asInt(const std::map<std::string, std::string>& v, const char* key, int fallback) {
    auto it = v.find(key);
    if (it == v.end() || it->second.empty()) return fallback;
    return std::atoi(it->second.c_str());
}

std::string asString(const std::map<std::string, std::string>& v, const char* key) {
    auto it = v.find(key);
    return (it == v.end()) ? std::string() : it->second;
}

SDL_Texture* loadTexture(SDL_Renderer* renderer, const std::string& path) {
    int w = 0, h = 0, channels = 0;
    stbi_set_flip_vertically_on_load(0);
    unsigned char* pixels = stbi_load(path.c_str(), &w, &h, &channels, 4);
    if (!pixels) {
        std::printf("skin: cannot load %s (%s)\n", path.c_str(), stbi_failure_reason());
        return nullptr;
    }
    SDL_Texture* tex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                         SDL_TEXTUREACCESS_STATIC, w, h);
    if (!tex) {
        stbi_image_free(pixels);
        return nullptr;
    }
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_UpdateTexture(tex, nullptr, pixels, w * 4);
    stbi_image_free(pixels);
    return tex;
}

// Tries only the lane-specific files: "<name>_scratch.png" for the scratch and
// "<name>_<lane>.png" otherwise. The generic "<name>.png" is deliberately not
// used here, so white/black parity can fill lanes before the generic art does.
SDL_Texture* loadLaneSpecific(SDL_Renderer* r, const std::string& dir, const std::string& base,
                              int lane) {
    // Lane 0 is the scratch and gets its own name first.
    if (lane == 0) {
        const std::string scratch = dir + "/" + base + "_scratch.png";
        if (FILE* f = std::fopen(scratch.c_str(), "rb")) {
            std::fclose(f);
            return loadTexture(r, scratch);
        }
    }
    const std::string numbered = dir + "/" + base + "_" + std::to_string(lane) + ".png";
    if (FILE* f = std::fopen(numbered.c_str(), "rb")) {
        std::fclose(f);
        return loadTexture(r, numbered);
    }
    return nullptr;
}

// Generic "<name>.png", used only after parity has had its turn.
SDL_Texture* loadGeneric(SDL_Renderer* r, const std::string& dir, const std::string& base) {
    const std::string plain = dir + "/" + base + ".png";
    if (FILE* f = std::fopen(plain.c_str(), "rb")) {
        std::fclose(f);
        return loadTexture(r, plain);
    }
    return nullptr;
}

// Parses "W,H" or "W H" into a size pair.
void parseSize(const std::map<std::string, std::string>& v, const char* key, int& w, int& h) {
    auto it = v.find(key);
    if (it == v.end()) return;
    int a = 0, b = 0;
    if (std::sscanf(it->second.c_str(), "%d , %d", &a, &b) == 2 ||
        std::sscanf(it->second.c_str(), "%d,%d", &a, &b) == 2 ||
        std::sscanf(it->second.c_str(), "%d %d", &a, &b) == 2) {
        if (a > 0) w = a;
        if (b > 0) h = b;
    }
}

void parseRect(const std::map<std::string, std::string>& v, const char* key, Rect& out) {
    auto it = v.find(key);
    if (it == v.end()) return;
    int a = 0, b = 0, c = 0, d = 0;
    if (std::sscanf(it->second.c_str(), "%d , %d , %d , %d", &a, &b, &c, &d) == 4 ||
        std::sscanf(it->second.c_str(), "%d,%d,%d,%d", &a, &b, &c, &d) == 4) {
        out = Rect{a, b, c, d};
    }
}

// `panel_rect = field,y,w,h` keeps the panel glued to the playfield, so it still
// follows playfield = left/center/right.
bool parseFieldRect(const std::map<std::string, std::string>& v, const char* key, Rect& out) {
    auto it = v.find(key);
    if (it == v.end()) return false;
    int y = 0, w = 0, h = 0;
    if (std::sscanf(it->second.c_str(), "field , %d , %d , %d", &y, &w, &h) == 3 ||
        std::sscanf(it->second.c_str(), "field,%d,%d,%d", &y, &w, &h) == 3) {
        out = Rect{0, y, w, h};
        return true;
    }
    return false;
}

}  // namespace

SDL_Texture* loadImage(SDL_Renderer* renderer, const std::string& path) {
    return loadTexture(renderer, path);
}

bool load(SDL_Renderer* renderer, const std::string& dir, Skin& out, std::string& error) {
    unload(out);
    out.dir = dir;

    const auto ini = readIni(dir + "/skin.ini");
    if (ini.empty()) {
        error = "no skin.ini in " + dir;
        return false;
    }

    // A sound is looked up in the ini, then by its conventional file name, so a
    // skin that simply drops the wavs in place still works.
    auto soundPath = [&](const char* key, const char* fallbackFile) -> std::string {
        std::string value = asString(ini, key);
        if (value.empty() && std::string(key).rfind("sounds.", 0) == 0)
            value = asString(ini, key + 7);
        if (!value.empty()) {
            if (value[0] == '/') return value;
            return dir + "/" + value;
        }
        const std::string guess = dir + "/" + fallbackFile;
        if (FILE* probe = std::fopen(guess.c_str(), "rb")) {
            std::fclose(probe);
            return guess;
        }
        return "";
    };
    out.cursorPath = soundPath("sounds.cursor", "cursor.wav");
    out.clearPath = soundPath("sounds.clear", "clear.wav");
    out.failPath = soundPath("sounds.fail", "fail.wav");
    out.gameoverPath = soundPath("sounds.gameover", "gameover.wav");
    out.clearLoop = asString(ini, "sounds.clear_loop") == "1";
    out.failLoop = asString(ini, "sounds.fail_loop") == "1";

    out.playfield = 1;
    const std::string pf = asString(ini, "layout.playfield");
    if (pf == "left") out.playfield = 0;
    else if (pf == "right") out.playfield = 2;

    out.laneWidth = asInt(ini, "layout.lane_width", out.laneWidth);
    out.scratchWidth = asInt(ini, "layout.scratch_width", out.scratchWidth);
    out.noteHeight = asInt(ini, "layout.note_height", out.noteHeight);
    out.bgaSyncMode = (asString(ini, "play.bga_sync") == "song") ? 0 : 1;
    out.bgaOffsetMs = asInt(ini, "play.bga_offset_ms", 0);
    out.scrollX = asInt(ini, "select.scroll_x", out.scrollX);
    out.scrollY = asInt(ini, "select.scroll_y", out.scrollY);
    out.scrollW = asInt(ini, "select.scroll_w", out.scrollW);
    out.scrollH = asInt(ini, "select.scroll_h", out.scrollH);
    out.laneGap = asInt(ini, "layout.lane_gap", out.laneGap);
    out.laneY = asInt(ini, "layout.lane_y", out.laneY);
    out.laneH = asInt(ini, "layout.lane_h", out.laneH);
    out.judgeY = asInt(ini, "layout.judge_y", out.judgeY);
    out.judgeTextY = asInt(ini, "layout.judge_text_y", out.judgeTextY);
    out.comboX = asInt(ini, "layout.combo_x", out.comboX);
    out.laneInset = asInt(ini, "layout.lane_inset", out.laneInset);
    out.gaugeX = asInt(ini, "layout.gauge_x", out.gaugeX);
    out.gaugeWidth = asInt(ini, "layout.gauge_width", out.gaugeWidth);
    out.gaugeY = asInt(ini, "layout.gauge_y", out.gaugeY);
    out.gaugeHeight = asInt(ini, "layout.gauge_height", out.gaugeHeight);
    out.laneX = asInt(ini, "layout.lane_x", out.laneX);
    out.laneRightMargin = asInt(ini, "layout.lane_right", out.laneRightMargin);
    out.laneGap = asInt(ini, "layout.lane_gap", out.laneGap);
    parseSize(ini, "layout.judge_size", out.judgeW, out.judgeH);
    parseSize(ini, "layout.combo_size", out.comboW, out.comboH);
    parseSize(ini, "layout.explosion_size", out.explosionW, out.explosionH);
    {
        const std::string layer = asString(ini, "layout.panel_layer");
        if (layer == "front") out.panelLayer = 1;
        else if (layer == "back") out.panelLayer = 0;
    }
    out.ez2ComboDy = asInt(ini, "layout.ez2_combo_dy", out.ez2ComboDy);
    out.iidxComboGap = asInt(ini, "layout.iidx_combo_gap", out.iidxComboGap);
    {
        const std::string style = asString(ini, "layout.judge_style");
        if (style == "ez2") out.judgeStyle = 0;
        else if (style == "iidx") out.judgeStyle = 1;
    }
    out.comboY = asInt(ini, "layout.combo_y", out.comboY);
    if (parseFieldRect(ini, "layout.panel_rect", out.panelRect)) {
        out.panelFollowsField = true;
    } else {
        parseRect(ini, "layout.panel_rect", out.panelRect);
    }
    out.explosionFrames = asInt(ini, "textures.explosion_frames", out.explosionFrames);
    out.explosionFrameMs = asInt(ini, "textures.explosion_frame_ms", out.explosionFrameMs);
    out.judgeFrames = asInt(ini, "textures.judge_frames", out.judgeFrames);
    out.comboFrames = asInt(ini, "textures.combo_frames", out.comboFrames);

    // Judge line: the ini key wins, otherwise judge_line.png is picked up on its
    // own so a drop-in file works without editing the ini.
    {
        const std::string named = asString(ini, "textures.judge_line");
        if (!named.empty()) out.judgeLine = loadTexture(renderer, dir + "/" + named);
        if (!out.judgeLine) {
            const std::string guess = dir + "/judge_line.png";
            if (FILE* f = std::fopen(guess.c_str(), "rb")) {
                std::fclose(f);
                out.judgeLine = loadTexture(renderer, guess);
            }
        }
    }

    out.panel = loadTexture(renderer, dir + "/" + asString(ini, "textures.panel"));
    if (asString(ini, "textures.panel").empty()) out.panel = nullptr;

    for (int lane = 0; lane < 8; lane++) {
        out.lane[lane] = loadLaneSpecific(renderer, dir, "lane", lane);
        out.note[lane] = loadLaneSpecific(renderer, dir, "note", lane);
        out.beam[lane] = loadLaneSpecific(renderer, dir, "beam", lane);
    }

    auto loadNamed = [&](const char* key) -> SDL_Texture* {
        const std::string name = asString(ini, key);
        if (name.empty()) return nullptr;
        return loadTexture(renderer, dir + "/" + name);
    };
    // The glow is really the EZ2 assist line, so it keeps its own key.
    out.cover = loadNamed("textures.lane_cover");
    out.menuBg = loadNamed("textures.menu_bg");
    out.defBg = loadNamed("textures.def_bg");
    if (!out.defBg) {
        const std::string guess = dir + "/def_bg.png";
        if (FILE* f = std::fopen(guess.c_str(), "rb")) {
            std::fclose(f);
            out.defBg = loadTexture(renderer, guess);
        }
    }
    out.selectSong = loadNamed("textures.select_song");
    if (!out.selectSong) {
        const std::string guess = dir + "/select_song.png";
        if (FILE* f = std::fopen(guess.c_str(), "rb")) {
            std::fclose(f);
            out.selectSong = loadTexture(renderer, guess);
        }
    }
    out.decide = loadNamed("textures.decide");
    if (!out.decide) {
        for (const char* guess : {"/decide_diff.png", "/decide.png"}) {
            const std::string path = dir + guess;
            if (FILE* f = std::fopen(path.c_str(), "rb")) {
                std::fclose(f);
                out.decide = loadTexture(renderer, path);
                break;
            }
        }
    }
    out.selectFrame = loadNamed("textures.select_frame");
    if (!out.selectFrame) {
        const std::string guess = dir + "/select_frame.png";
        if (FILE* f = std::fopen(guess.c_str(), "rb")) {
            std::fclose(f);
            out.selectFrame = loadTexture(renderer, guess);
        }
    }
    out.resultBg = loadNamed("textures.result_bg");
    out.resultClear = loadNamed("textures.result_clear");
    out.resultFail = loadNamed("textures.result_fail");
    out.resultRank = loadNamed("textures.result_rank");

    // rank_aaa.png .. rank_f.png win over the strip when present.
    {
        static const char* kNames[8] = {"aaa", "aa", "a", "b", "c", "d", "e", "f"};
        for (int i = 0; i < 8; i++) {
            const std::string path = dir + "/rank_" + kNames[i] + ".png";
            if (FILE* f = std::fopen(path.c_str(), "rb")) {
                std::fclose(f);
                out.rankGlyph[i] = loadTexture(renderer, path);
            }
        }
    }
    if (!out.resultClear) {
        const std::string guess = dir + "/result_clear.png";
        if (FILE* f = std::fopen(guess.c_str(), "rb")) {
            std::fclose(f);
            out.resultClear = loadTexture(renderer, guess);
        }
    }
    if (!out.resultFail) {
        const std::string guess = dir + "/result_fail.png";
        if (FILE* f = std::fopen(guess.c_str(), "rb")) {
            std::fclose(f);
            out.resultFail = loadTexture(renderer, guess);
        }
    }
    if (!out.resultRank) {
        const std::string guess = dir + "/result_rank.png";
        if (FILE* f = std::fopen(guess.c_str(), "rb")) {
            std::fclose(f);
            out.resultRank = loadTexture(renderer, guess);
        }
    }
    // The two full screen plates that show the BGA state.
    if (!out.bgaOn) {
        const std::string guess = dir + "/bga_on.png";
        if (FILE* f = std::fopen(guess.c_str(), "rb")) {
            std::fclose(f);
            out.bgaOn = loadTexture(renderer, guess);
        }
    }
    if (!out.bgaOff) {
        const std::string guess = dir + "/bga_off.png";
        if (FILE* f = std::fopen(guess.c_str(), "rb")) {
            std::fclose(f);
            out.bgaOff = loadTexture(renderer, guess);
        }
    }
    if (!out.resultBg) out.resultBg = out.menuBg;
    out.fadeTex = loadNamed("textures.fade");
    if (!out.fadeTex) {
        const std::string guess = dir + "/fade.png";
        if (FILE* f = std::fopen(guess.c_str(), "rb")) {
            std::fclose(f);
            out.fadeTex = loadTexture(renderer, guess);
        }
    }
    {
        static const char* kLevelNames[6] = {"beginner", "normal", "hyper",
                                             "another", "insane", "unknown"};
        for (int i = 0; i < 6; i++) {
            const std::string path = dir + "/level_" + kLevelNames[i] + ".png";
            if (FILE* f = std::fopen(path.c_str(), "rb")) {
                std::fclose(f);
                out.levelName[i] = loadTexture(renderer, path);
            }
        }
    }
    {
        static const char* kBadgeNames[3] = {"5key", "7key", "9key"};
        for (int i = 0; i < 3; i++) {
            const std::string path = dir + "/" + kBadgeNames[i] + ".png";
            if (FILE* f = std::fopen(path.c_str(), "rb")) {
                std::fclose(f);
                out.modeBadge[i] = loadTexture(renderer, path);
            }
        }
    }
    {
        struct NamedFile {
            const char* name;
            SDL_Texture** slot;
        };
        const NamedFile files[] = {
            {"gate_1", &out.gateTop},   {"gate_2", &out.gateBottom}, {"clear", &out.clearText},
            {"fail", &out.failText},    {"new_record", &out.recordText},
        };
        for (const NamedFile& file : files) {
            const std::string path = dir + "/" + file.name + ".png";
            if (FILE* f = std::fopen(path.c_str(), "rb")) {
                std::fclose(f);
                *file.slot = loadTexture(renderer, path);
            }
        }
    }
    out.glow = loadNamed("textures.note_glow");
    out.explosion = loadNamed("textures.explosion");
    out.judge = loadNamed("textures.judge");

    // Individual judgement images win over the sheet.
    {
        static const char* kNames[5] = {"pgreat", "great", "good", "bad", "poor"};
        for (int i = 0; i < 5; i++) {
            const std::string named = dir + "/judge_" + kNames[i] + ".png";
            const std::string digits = dir + "/judge_" + std::to_string(i) + ".png";
            for (const std::string& candidate : {named, digits}) {
                if (FILE* f = std::fopen(candidate.c_str(), "rb")) {
                    std::fclose(f);
                    out.judgeImg[i] = loadTexture(renderer, candidate);
                    break;
                }
            }
        }
    }
    out.combo = loadNamed("textures.combo");

    // Individual digit images win over the 10 frame sheet.
    for (int digit = 0; digit < 10; digit++) {
        const std::string path = dir + "/combo_" + std::to_string(digit) + ".png";
        if (FILE* f = std::fopen(path.c_str(), "rb")) {
            std::fclose(f);
            out.comboImg[digit] = loadTexture(renderer, path);
        }
    }

    // White keys (1, 3, 5, 7) and black keys (2, 4, 6) can each be drawn once
    // and reused for the rest of their parity.
    {
        SDL_Texture* white = nullptr;
        SDL_Texture* black = nullptr;
        for (int lane = 1; lane <= 7; lane++) {
            if (!out.note[lane]) continue;
            if (lane % 2 == 1 && !white) white = out.note[lane];
            if (lane % 2 == 0 && !black) black = out.note[lane];
        }
        for (int lane = 1; lane <= 7; lane++) {
            if (out.note[lane]) continue;
            out.note[lane] = (lane % 2 == 1) ? white : black;
        }
        std::printf("skin: notes -> white=%s black=%s\n", white ? "yes" : "no",
                    black ? "yes" : "no");
    }

    // Beams follow the same white/black parity rule as notes.
    {
        SDL_Texture* white = nullptr;
        SDL_Texture* black = nullptr;
        for (int lane = 1; lane <= 7; lane++) {
            if (!out.beam[lane]) continue;
            if (lane % 2 == 1 && !white) white = out.beam[lane];
            if (lane % 2 == 0 && !black) black = out.beam[lane];
        }
        for (int lane = 1; lane <= 7; lane++) {
            if (out.beam[lane]) continue;
            out.beam[lane] = (lane % 2 == 1) ? white : black;
        }
    }

    // Anything still missing (or if there was no per-lane art at all) uses the
    // generic image, which is the last resort rather than the first.
    {
        SDL_Texture* laneGeneric = loadGeneric(renderer, dir, "lane");
        SDL_Texture* noteGeneric = loadGeneric(renderer, dir, "note");
        SDL_Texture* beamGeneric = loadGeneric(renderer, dir, "beam");
        for (int lane = 0; lane < 8; lane++) {
            if (!out.lane[lane]) out.lane[lane] = laneGeneric;
            if (!out.note[lane]) out.note[lane] = noteGeneric;
            if (!out.beam[lane]) out.beam[lane] = beamGeneric;
        }
    }

    // Use the art's own note height instead of a fixed 20 px.
    for (int lane = 0; lane < 8; lane++) {
        if (out.note[lane]) {
            int w = 0, h = 0;
            SDL_QueryTexture(out.note[lane], nullptr, nullptr, &w, &h);
            if (h > 0) out.noteHeight = h;
            break;
        }
    }

    out.loaded = true;
    std::printf("skin: loaded %s (playfield %d, lane %d px)\n", dir.c_str(), out.playfield,
                out.laneWidth);
    return true;
}

void unload(Skin& s) {
    // Lane 1..7 may share note textures by parity, so free each pointer once.
    std::vector<SDL_Texture*> freed;
    auto drop = [&freed](SDL_Texture*& t) {
        if (!t) return;
        bool seen = false;
        for (SDL_Texture* f : freed)
            if (f == t) seen = true;
        if (!seen) {
            SDL_DestroyTexture(t);
            freed.push_back(t);
        }
        t = nullptr;
    };
    drop(s.panel);
    drop(s.judgeLine);
    drop(s.fadeTex);
    drop(s.gateTop);
    drop(s.gateBottom);
    drop(s.clearText);
    drop(s.failText);
    drop(s.recordText);
    for (int i = 0; i < 3; i++) drop(s.modeBadge[i]);
    for (int i = 0; i < 6; i++) drop(s.levelName[i]);
    drop(s.menuBg);
    drop(s.defBg);
    drop(s.selectSong);
    drop(s.selectFrame);
    drop(s.decide);
    drop(s.resultBg);
    drop(s.resultClear);
    drop(s.resultFail);
    drop(s.resultRank);
    for (int i = 0; i < 8; i++) drop(s.rankGlyph[i]);
    for (int i = 0; i < 8; i++) {
        drop(s.lane[i]);
        drop(s.note[i]);
        drop(s.beam[i]);
    }
    drop(s.cover);
    drop(s.glow);
    drop(s.explosion);
    drop(s.judge);
    for (int i = 0; i < 5; i++) drop(s.judgeImg[i]);
    drop(s.combo);
    for (int i = 0; i < 10; i++) drop(s.comboImg[i]);
    s.loaded = false;
}

int fieldLeft(const Skin& skin, int laneBase) {
    const int width = 8 * skin.laneWidth;
    if (laneBase >= 8) return (1280 / 2) + 8;  // 2P field, right half
    switch (skin.playfield) {
        case 0: return 8;
        case 2: return 1280 - width - 8;
        default: return (1280 - width) / 2;
    }
}

// Measured column ranges of AAA, AA, A, B, C, D, E, F in result_rank.png.
constexpr float kRankBounds[8][2] = {
    {0.0000f, 0.1214f}, {0.1415f, 0.2434f}, {0.2912f, 0.3528f}, {0.4302f, 0.4774f},
    {0.5553f, 0.6138f}, {0.6893f, 0.7465f}, {0.8226f, 0.8673f}, {0.9572f, 1.0000f},
};

void drawRank(SDL_Renderer* r, SDL_Texture* sheet, int index, Rect dst) {
    if (!r || !sheet || index < 0 || index > 7) return;
    int tw = 0, th = 0;
    SDL_QueryTexture(sheet, nullptr, nullptr, &tw, &th);
    if (tw <= 0 || th <= 0) return;
    SDL_Rect src{static_cast<int>(kRankBounds[index][0] * tw), 0,
                 static_cast<int>((kRankBounds[index][1] - kRankBounds[index][0]) * tw), th};
    SDL_Rect out{dst.x, dst.y, dst.w, dst.h};
    SDL_RenderCopy(r, sheet, &src, &out);
}

void draw(SDL_Renderer* r, SDL_Texture* tex, Rect dst, unsigned char cr, unsigned char cg,
          unsigned char cb, unsigned char ca) {
    if (!r || !tex || dst.w <= 0 || dst.h <= 0) return;
    SDL_Rect rect{dst.x, dst.y, dst.w, dst.h};
    SDL_SetTextureColorMod(tex, cr, cg, cb);
    SDL_SetTextureAlphaMod(tex, ca);
    SDL_RenderCopy(r, tex, nullptr, &rect);
}

void drawFlipped(SDL_Renderer* r, SDL_Texture* tex, Rect dst) {
    if (!r || !tex || dst.w <= 0 || dst.h <= 0) return;
    SDL_Rect out{dst.x, dst.y, dst.w, dst.h};
    SDL_RenderCopyEx(r, tex, nullptr, &out, 0.0, nullptr, SDL_FLIP_VERTICAL);
}

void drawPart(SDL_Renderer* r, SDL_Texture* tex, Rect src, Rect dst,
              unsigned char cr, unsigned char cg, unsigned char cb, unsigned char ca) {
    if (!tex) return;
    SDL_SetTextureColorMod(tex, cr, cg, cb);
    SDL_SetTextureAlphaMod(tex, ca);
    SDL_Rect from{src.x, src.y, src.w, src.h};
    SDL_Rect to{dst.x, dst.y, dst.w, dst.h};
    SDL_RenderCopy(r, tex, &from, &to);
    SDL_SetTextureColorMod(tex, 255, 255, 255);
    SDL_SetTextureAlphaMod(tex, 255);
}

void drawFrame(SDL_Renderer* r, SDL_Texture* tex, int frame, int frames, Rect dst,
               unsigned char cr, unsigned char cg, unsigned char cb, unsigned char ca) {
    if (!r || !tex || frames <= 0 || frame < 0 || frame >= frames || dst.w <= 0 || dst.h <= 0) return;
    int tw = 0, th = 0;
    SDL_QueryTexture(tex, nullptr, nullptr, &tw, &th);
    const int fw = tw / frames;
    SDL_Rect src{frame * fw, 0, fw, th};
    SDL_Rect rect{dst.x, dst.y, dst.w, dst.h};
    SDL_SetTextureColorMod(tex, cr, cg, cb);
    SDL_SetTextureAlphaMod(tex, ca);
    SDL_RenderCopy(r, tex, &src, &rect);
}

}  // namespace skin
