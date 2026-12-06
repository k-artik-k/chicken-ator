#pragma once
#include <windows.h>
#include <gdiplus.h>
#include <stdint.h>
#include <vector>
#include <string>
#include <unordered_map>

struct RGBA {
    uint8_t r, g, b, a;
};

struct Cxform {
    int16_t mul[4] = {256, 256, 256, 256};
    int16_t add[4] = {0, 0, 0, 0};
    bool isIdentity() const {
        return mul[0]==256 && mul[1]==256 && mul[2]==256 && mul[3]==256 &&
               add[0]==0 && add[1]==0 && add[2]==0 && add[3]==0;
    }
};

struct VecSeg {
    bool isQuad;
    float x1, y1, cx, cy;
};

struct VecPath {
    float x0, y0;
    std::vector<VecSeg> segs;
};

struct GradStop {
    uint8_t ratio;
    RGBA color;
};

struct FillStyle {
    uint8_t type; // 0=solid, 1=linear, 2=radial, 3=bitmap
    RGBA color;
    float mat[6];
    std::vector<GradStop> stops;
    uint16_t bmpId;
};

struct ShapeFill {
    FillStyle style;
    std::vector<VecPath> paths;
    Gdiplus::GraphicsPath* cachedPath = nullptr;
};

struct ShapeLine {
    float width;
    RGBA color;
    std::vector<VecPath> paths;
    Gdiplus::GraphicsPath* cachedPath = nullptr;
};

struct ShapeGroup {
    std::vector<ShapeFill> fills;
    std::vector<ShapeLine> lines;
};

struct ShapeDef {
    uint16_t id;
    float bounds[4];
    std::vector<ShapeGroup> groups;
};

struct MorphFillStyle {
    uint8_t type;
    RGBA c1, c2;
    float m1[6], m2[6];
    std::vector<GradStop> s1, s2;
    uint16_t bmpId;
};

struct MorphLineStyle {
    float w1, w2;
    RGBA c1, c2;
};

struct MorphEdgePair {
    float a[6], b[6];
};

struct MorphLoop {
    std::vector<std::pair<uint16_t, uint8_t>> segs;
};

struct MorphFillLoops {
    uint16_t styleIdx;
    std::vector<MorphLoop> loops;
};

struct MorphLineStrips {
    uint16_t styleIdx;
    std::vector<std::vector<uint16_t>> strips;
};

struct MorphDef {
    uint16_t id;
    std::vector<MorphFillStyle> fills;
    std::vector<MorphLineStyle> lines;
    std::vector<MorphEdgePair> pairs;
    std::vector<MorphFillLoops> fillLoops;
    std::vector<MorphLineStrips> lineStrips;
};

struct FontGlyph {
    std::vector<VecPath> paths;
    Gdiplus::GraphicsPath* cachedPath = nullptr;
};

struct FontDef {
    uint16_t id;
    std::vector<FontGlyph> glyphs;
};

struct TextRun {
    uint16_t fid;
    RGBA color;
    float h, x, y;
    std::vector<std::pair<uint16_t, float>> glyphs;
};

struct TextDef {
    uint16_t id;
    float mat[6];
    std::vector<TextRun> runs;
};

struct EditTextDef {
    uint16_t id;
    float bounds[4];
    std::string varName;
    std::string initText;
    float size;
    RGBA color;
    uint8_t align, ro, border;
};

struct ButtonRec {
    uint8_t stateMask;
    uint16_t cid, depth;
    float mat[6];
    Cxform cx;
};

struct ButtonDef {
    uint16_t id;
    std::vector<ButtonRec> recs;
};

struct PlaceCmd {
    uint16_t depth;
    uint8_t flags; // 1=mv, 2=cid, 4=mat, 8=cx, 16=rat, 32=nm
    uint16_t cid = 0;
    float mat[6] = {1,0,0,1,0,0};
    Cxform cx;
    uint16_t rat = 0;
    std::string nm;
};

struct SoundEnvPt {
    uint32_t pos44;
    float lvol, rvol;
};

struct SoundCmd {
    uint16_t id;
    bool stop;
    bool noMult;
    uint16_t loops;
    std::vector<SoundEnvPt> env;
};

struct TimelineFrame {
    std::vector<PlaceCmd> places;
    std::vector<uint16_t> removes;
    std::vector<SoundCmd> sounds;
};

struct SpriteDef {
    uint16_t id;
    uint16_t fc;
    std::vector<TimelineFrame> frames;
};

struct SoundClip {
    uint16_t id;
    uint32_t sampleRate;
    std::vector<int16_t> samples;
};

struct AssetPack {
    std::unordered_map<uint16_t, Gdiplus::Bitmap*> bitmaps;
    std::unordered_map<uint16_t, SoundClip> sounds;
    std::unordered_map<uint16_t, ShapeDef> shapes;
    std::unordered_map<uint16_t, MorphDef> morphs;
    std::unordered_map<uint16_t, FontDef> fonts;
    std::unordered_map<uint16_t, TextDef> texts;
    std::unordered_map<uint16_t, EditTextDef> editTexts;
    std::unordered_map<uint16_t, ButtonDef> buttons;
    std::unordered_map<uint16_t, SpriteDef> sprites;
    std::vector<TimelineFrame> mainFrames;

    ~AssetPack();
};

bool LoadAssetsFromResource(AssetPack& pack);
