// Skinnable play screen.
//
// A skin is a directory with skin.ini plus PNGs. Every texture is optional: a
// missing file leaves that element to the built-in procedural drawing, so a
// half-finished skin still runs. See docs/skin-format.md for the asset spec.
#pragma once

#include <string>

struct SDL_Renderer;
struct SDL_Texture;

namespace skin {

struct Rect {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

struct Skin {
    bool loaded = false;
    std::string dir;

    // Sound cues declared by the skin; empty when the skin has none.
    std::string menuBgmPath;   // loops behind the song list and the detail screen
    std::string cursorPath;    // moving the selection
    std::string clearPath;
    std::string failPath;
    std::string gameoverPath;
    bool clearLoop = false;
    bool failLoop = false;

    // Layout
    int playfield = 1;  // 0 = left, 1 = center, 2 = right
    int laneWidth = 44;     // one key column
    int scratchWidth = 72;  // the scratch column is wider
    int noteHeight = 20;    // taken from note.png so art is not stretched

    // Movie placement: 0 = aligned to the song clock, 1 = starts with its event
    // (the default: a BMS movie is authored to begin where the chart shows it).
    int bgaSyncMode = 1;
    int bgaOffsetMs = 0;
    // Scroll indicator drawn on the list and detail screens.
    int scrollX = 1244;
    int scrollY = 110;
    int scrollW = 6;
    int scrollH = 470;

    // Decorative panel handling. Both panel and lane art are usually opaque, so
    // one would hide the other:
    //   panel_layer = back   panel behind the lanes (default)
    //   panel_layer = front  panel above the lanes, below the notes
    // lane_inset shrinks each lane column horizontally, which lets the panel
    // show through the gaps between rails.
    int panelLayer = 0;
    int laneInset = 0;

    // Drawn sizes, independent of the source art's pixel size.
    int judgeW = 240;
    int judgeH = 64;
    int comboW = 36;
    int comboH = 56;
    int explosionW = 96;
    int explosionH = 96;
    int laneGap = 2;  // horizontal gap between rails
    // Positions inside the panel, measured from the panel's left edge on the
    // artwork: the gauge window and where the rails start/stop.
    int gaugeX = 14;
    int gaugeWidth = 16;
    int gaugeY = 30;        // top of the gauge window inside the panel
    int gaugeHeight = 0;    // 0 = down to the judge line
    int laneX = 40;
    int laneRightMargin = 10;
    Rect panelRect{0, 0, 0, 0};  // 0 width/height means "derive from lanes"
    bool panelFollowsField = false;  // panelRect.x is relative to the field
    int laneY = 72;
    int laneH = 568;
    int judgeY = 640;
    int judgeTextY = 380;
    int comboX = 24;
    int comboY = 150;

    // Judgement presentation:
    //   0 = EZ2 style  - judge text on the lanes just above the judge line and a
    //                    combo near the top of the playfield, both bouncing.
    //   1 = IIDX style - fixed judge text with the combo to its right, colours
    //                    flash on change and a perfect flashes through hues.
    int judgeStyle = 1;
    // EZ2: how far below lane_y the combo sits (roughly one combo line).
    // IIDX: horizontal gap between the judgement text and the combo; 0 hugs it.
    int ez2ComboDy = 80;
    int iidxComboGap = 0;

    // Textures (nullptr = not provided)
    SDL_Texture* panel = nullptr;
    SDL_Texture* judgeLine = nullptr;  // drawn along the judgement position
    // Shown on the song list and the difficulty page to say whether the BGA is on.
    SDL_Texture* bgaOn = nullptr;
    SDL_Texture* bgaOff = nullptr;
    SDL_Texture* fadeTex = nullptr;    // note mask just above the judge line
    SDL_Texture* gateTop = nullptr;    // transition shutters, top half and bottom half
    SDL_Texture* gateBottom = nullptr;
    SDL_Texture* clearText = nullptr;  // "Stage Clear!" / FAILED / NEW RECORD banners
    SDL_Texture* failText = nullptr;
    SDL_Texture* recordText = nullptr;
    // 5KEY / 7KEY / 9KEY badges for the detail screen (index 0 = 5, 1 = 7, 2 = 9).
    SDL_Texture* modeBadge[3] = {nullptr};
    // Difficulty names (beginner, normal, hyper, another, insane, unknown) shown
    // inside the fifth option box.
    SDL_Texture* levelName[6] = {nullptr};
    // Menu artwork: one shared background, plus a dedicated result background.
    SDL_Texture* menuBg = nullptr;
    SDL_Texture* defBg = nullptr;  // static backdrop for the menus
    SDL_Texture* selectSong = nullptr;   // right hand list panel
    SDL_Texture* selectFrame = nullptr;  // full screen frame drawn on top
    SDL_Texture* decide = nullptr;       // "decide" prompt on the detail screen
    SDL_Texture* resultBg = nullptr;
    SDL_Texture* resultClear = nullptr;  // full screen "stage clear" art
    SDL_Texture* resultFail = nullptr;   // full screen "failed" art
    SDL_Texture* resultRank = nullptr;   // AAA..F glyph strip
    // Individual glyphs, which keep their own aspect instead of being squeezed
    // into a fixed cell.
    SDL_Texture* rankGlyph[8] = {nullptr};
    SDL_Texture* lane[16] = {nullptr};
    SDL_Texture* note[16] = {nullptr};
    // Covers the area the active layout does not use (e.g. the two missing key
    // columns of a 5 key chart drawn on a 7 key panel).
    SDL_Texture* cover = nullptr;
    SDL_Texture* glow = nullptr;  // EZ2 assist line; only shown when enabled
    SDL_Texture* beam[16] = {nullptr};  // beam_0 is the scratch beam
    SDL_Texture* explosion = nullptr;
    SDL_Texture* judge = nullptr;  // sprite sheet fallback
    // One image per judgement, which is easier to author than a sheet.
    // Order: PGREAT, GREAT, GOOD, BAD, POOR.
    SDL_Texture* judgeImg[5] = {nullptr};
    SDL_Texture* combo = nullptr;  // sprite sheet fallback
    // One image per digit, easier to author than a 10 frame strip.
    SDL_Texture* comboImg[10] = {nullptr};

    int explosionFrames = 8;
    int explosionFrameMs = 40;
    int judgeFrames = 5;
    int comboFrames = 10;
};

// Loads <dir>/skin.ini and any textures it references. Returns false when the
// ini is missing; `out.loaded` reflects whether anything usable was found.
bool load(SDL_Renderer* renderer, const std::string& dir, Skin& out, std::string& error);
void unload(Skin& skin);

// Rank glyphs are packed with uneven spacing, so the strip is addressed by
// measured fractions rather than equal slices. 0 = AAA ... 7 = F.
void drawRank(SDL_Renderer* renderer, SDL_Texture* sheet, int index, Rect dst);

// Loads a PNG outside the skin layout (song jackets, banners).
SDL_Texture* loadImage(SDL_Renderer* renderer, const std::string& path);

// Left edge of an 8 lane field. `laneBase` is 0 for 1P, 8 for 2P.
int fieldLeft(const Skin& skin, int laneBase);

// Draws a texture scaled into `dst`, tinted. No-op when `tex` is null.
void draw(SDL_Renderer* r, SDL_Texture* tex, Rect dst, unsigned char cr = 255, unsigned char cg = 255,
          unsigned char cb = 255, unsigned char ca = 255);

// Draws part of a texture (a source rectangle) into `dst`. Used to slice a note
// into the pieces a long note body is assembled from.
void drawPart(SDL_Renderer* r, SDL_Texture* tex, Rect src, Rect dst,
              unsigned char cr = 255, unsigned char cg = 255, unsigned char cb = 255,
              unsigned char ca = 255);

// Draws one frame of a horizontal sprite sheet.
// Same as draw() but mirrored vertically, used by the top-anchored fog masks.
void drawFlipped(SDL_Renderer* r, SDL_Texture* tex, Rect dst);

void drawFrame(SDL_Renderer* r, SDL_Texture* tex, int frame, int frames, Rect dst,
               unsigned char cr = 255, unsigned char cg = 255, unsigned char cb = 255,
               unsigned char ca = 255);

}  // namespace skin
