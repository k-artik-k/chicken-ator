#include "assets.h"
#include <objidl.h>
#include <cstring>

using namespace Gdiplus;

namespace {
class BinReader {
public:
    const uint8_t* ptr;
    size_t len, pos;
    BinReader(const void* p, size_t l) : ptr((const uint8_t*)p), len(l), pos(0) {}
    bool ok(size_t n) const { return pos + n <= len; }
    uint8_t u8() { uint8_t v = ptr[pos]; pos += 1; return v; }
    uint16_t u16() { uint16_t v; memcpy(&v, ptr + pos, 2); pos += 2; return v; }
    int16_t i16() { int16_t v; memcpy(&v, ptr + pos, 2); pos += 2; return v; }
    uint32_t u32() { uint32_t v; memcpy(&v, ptr + pos, 4); pos += 4; return v; }
    float f32() { float v; memcpy(&v, ptr + pos, 4); pos += 4; return v; }
    RGBA rgba() { RGBA c; c.r=u8(); c.g=u8(); c.b=u8(); c.a=u8(); return c; }
    void mat(float m[6]) { for (int i=0;i<6;i++) m[i]=f32(); }
    void bytes(void* dst, size_t n) { memcpy(dst, ptr + pos, n); pos += n; }
    std::string str(size_t n) { std::string s((const char*)(ptr + pos), n); pos += n; return s; }

    void readPaths(std::vector<VecPath>& out) {
        uint16_t cnt = u16();
        out.resize(cnt);
        for (uint16_t i = 0; i < cnt; i++) {
            out[i].x0 = f32();
            out[i].y0 = f32();
            uint16_t sc = u16();
            out[i].segs.resize(sc);
            for (uint16_t j = 0; j < sc; j++) {
                uint8_t q = u8();
                out[i].segs[j].isQuad = (q != 0);
                if (q == 0) {
                    out[i].segs[j].x1 = f32();
                    out[i].segs[j].y1 = f32();
                } else {
                    out[i].segs[j].cx = f32();
                    out[i].segs[j].cy = f32();
                    out[i].segs[j].x1 = f32();
                    out[i].segs[j].y1 = f32();
                }
            }
        }
    }

    void readFrames(std::vector<TimelineFrame>& out) {
        uint32_t cnt = u32();
        out.resize(cnt);
        for (uint32_t i = 0; i < cnt; i++) {
            uint16_t pc = u16(), rc = u16(), sc = u16();
            out[i].places.resize(pc);
            for (uint16_t j = 0; j < pc; j++) {
                PlaceCmd& pl = out[i].places[j];
                pl.depth = u16();
                pl.flags = u8();
                if (pl.flags & 2) pl.cid = u16();
                if (pl.flags & 4) mat(pl.mat);
                if (pl.flags & 8) {
                    for (int k=0;k<4;k++) pl.cx.mul[k] = i16();
                    for (int k=0;k<4;k++) pl.cx.add[k] = i16();
                }
                if (pl.flags & 16) pl.rat = u16();
                if (pl.flags & 32) { uint8_t nl = u8(); pl.nm = str(nl); }
            }
            out[i].removes.resize(rc);
            for (uint16_t j = 0; j < rc; j++) out[i].removes[j] = u16();
            out[i].sounds.resize(sc);
            for (uint16_t j = 0; j < sc; j++) {
                SoundCmd& s = out[i].sounds[j];
                s.id = u16();
                s.stop = (u8() != 0);
                s.noMult = (u8() != 0);
                s.loops = u16();
                uint8_t ec = u8();
                s.env.resize(ec);
                for (uint8_t k = 0; k < ec; k++) {
                    s.env[k].pos44 = u32();
                    s.env[k].lvol = f32();
                    s.env[k].rvol = f32();
                }
            }
        }
    }
};

GraphicsPath* buildGdipPath(const std::vector<VecPath>& paths, bool closeFig) {
    GraphicsPath* gp = new GraphicsPath(FillModeAlternate);
    for (const auto& p : paths) {
        gp->StartFigure();
        float x = p.x0, y = p.y0;
        for (const auto& s : p.segs) {
            if (!s.isQuad) {
                gp->AddLine(x, y, s.x1, s.y1);
            } else {
                float c1x = x + (2.0f / 3.0f) * (s.cx - x);
                float c1y = y + (2.0f / 3.0f) * (s.cy - y);
                float c2x = s.x1 + (2.0f / 3.0f) * (s.cx - s.x1);
                float c2y = s.y1 + (2.0f / 3.0f) * (s.cy - s.y1);
                gp->AddBezier(x, y, c1x, c1y, c2x, c2y, s.x1, s.y1);
            }
            x = s.x1; y = s.y1;
        }
        if (closeFig) gp->CloseFigure();
    }
    return gp;
}
} // namespace

AssetPack::~AssetPack() {
    for (auto& kv : bitmaps) delete kv.second;
    for (auto& kv : shapes) {
        for (auto& g : kv.second.groups) {
            for (auto& f : g.fills) delete f.cachedPath;
            for (auto& l : g.lines) delete l.cachedPath;
        }
    }
    for (auto& kv : fonts) {
        for (auto& gl : kv.second.glyphs) delete gl.cachedPath;
    }
}

bool LoadAssetsFromResource(AssetPack& pack) {
    HRSRC hRes = FindResourceW(NULL, MAKEINTRESOURCEW(101), MAKEINTRESOURCEW(10));
    if (!hRes) return false;
    HGLOBAL hMem = LoadResource(NULL, hRes);
    if (!hMem) return false;
    DWORD sz = SizeofResource(NULL, hRes);
    const void* data = LockResource(hMem);
    if (!data || sz < 8) return false;

    BinReader r(data, sz);
    char magic[4];
    r.bytes(magic, 4);
    if (memcmp(magic, "CHKA", 4) != 0) return false;
    uint32_t ver = r.u32();
    if (ver != 1) return false;

    // 1. Bitmaps
    uint32_t bcnt = r.u32();
    for (uint32_t i = 0; i < bcnt; i++) {
        uint16_t bid = r.u16();
        uint32_t jlen = r.u32();
        HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE, jlen);
        if (hg) {
            void* p = GlobalLock(hg);
            r.bytes(p, jlen);
            GlobalUnlock(hg);
            IStream* stream = nullptr;
            if (CreateStreamOnHGlobal(hg, TRUE, &stream) == S_OK && stream) {
                Bitmap* bmp = Bitmap::FromStream(stream);
                stream->Release();
                if (bmp && bmp->GetLastStatus() == Ok) {
                    pack.bitmaps[bid] = bmp;
                } else {
                    delete bmp;
                }
            } else {
                GlobalFree(hg);
            }
        } else {
            r.pos += jlen;
        }
    }

    // 2. Sounds
    uint32_t scnt = r.u32();
    for (uint32_t i = 0; i < scnt; i++) {
        SoundClip sc;
        sc.id = r.u16();
        sc.sampleRate = r.u32();
        uint32_t n = r.u32();
        sc.samples.resize(n);
        if (n > 0) r.bytes(sc.samples.data(), n * 2);
        pack.sounds[sc.id] = std::move(sc);
    }

    // 3. Shapes
    uint32_t shcnt = r.u32();
    for (uint32_t i = 0; i < shcnt; i++) {
        ShapeDef sh;
        sh.id = r.u16();
        for (int k=0;k<4;k++) sh.bounds[k] = r.f32();
        uint16_t gcnt = r.u16();
        sh.groups.resize(gcnt);
        for (uint16_t g = 0; g < gcnt; g++) {
            uint16_t fc = r.u16();
            sh.groups[g].fills.resize(fc);
            for (uint16_t fi = 0; fi < fc; fi++) {
                ShapeFill& sf = sh.groups[g].fills[fi];
                sf.style.type = r.u8();
                if (sf.style.type == 0) {
                    sf.style.color = r.rgba();
                } else if (sf.style.type == 1 || sf.style.type == 2) {
                    r.mat(sf.style.mat);
                    uint8_t nst = r.u8();
                    sf.style.stops.resize(nst);
                    for (uint8_t s = 0; s < nst; s++) {
                        sf.style.stops[s].ratio = r.u8();
                        sf.style.stops[s].color = r.rgba();
                    }
                } else if (sf.style.type == 3) {
                    sf.style.bmpId = r.u16();
                    r.mat(sf.style.mat);
                }
                r.readPaths(sf.paths);
                sf.cachedPath = buildGdipPath(sf.paths, true);
            }
            uint16_t lc = r.u16();
            sh.groups[g].lines.resize(lc);
            for (uint16_t li = 0; li < lc; li++) {
                ShapeLine& sl = sh.groups[g].lines[li];
                sl.width = r.f32();
                sl.color = r.rgba();
                r.readPaths(sl.paths);
                sl.cachedPath = buildGdipPath(sl.paths, false);
            }
        }
        pack.shapes[sh.id] = std::move(sh);
    }

    // 4. Morphs
    uint32_t mcnt = r.u32();
    for (uint32_t i = 0; i < mcnt; i++) {
        MorphDef md;
        md.id = r.u16();
        uint16_t fc = r.u16();
        md.fills.resize(fc);
        for (uint16_t fi = 0; fi < fc; fi++) {
            MorphFillStyle& mf = md.fills[fi];
            mf.type = r.u8();
            if (mf.type == 0) {
                mf.c1 = r.rgba(); mf.c2 = r.rgba();
            } else if (mf.type == 1 || mf.type == 2) {
                r.mat(mf.m1); r.mat(mf.m2);
                uint8_t nst = r.u8();
                mf.s1.resize(nst); mf.s2.resize(nst);
                for (uint8_t s = 0; s < nst; s++) {
                    mf.s1[s].ratio = r.u8(); mf.s1[s].color = r.rgba();
                    mf.s2[s].ratio = r.u8(); mf.s2[s].color = r.rgba();
                }
            } else if (mf.type == 3) {
                mf.bmpId = r.u16(); r.mat(mf.m1); r.mat(mf.m2);
            }
        }
        uint16_t lc = r.u16();
        md.lines.resize(lc);
        for (uint16_t li = 0; li < lc; li++) {
            md.lines[li].w1 = r.f32(); md.lines[li].w2 = r.f32();
            md.lines[li].c1 = r.rgba(); md.lines[li].c2 = r.rgba();
        }
        uint32_t pcnt = r.u32();
        md.pairs.resize(pcnt);
        for (uint32_t pi = 0; pi < pcnt; pi++) {
            for (int k=0;k<6;k++) md.pairs[pi].a[k] = r.f32();
            for (int k=0;k<6;k++) md.pairs[pi].b[k] = r.f32();
        }
        uint16_t flc = r.u16();
        md.fillLoops.resize(flc);
        for (uint16_t fl = 0; fl < flc; fl++) {
            md.fillLoops[fl].styleIdx = r.u16();
            uint16_t lpc = r.u16();
            md.fillLoops[fl].loops.resize(lpc);
            for (uint16_t lp = 0; lp < lpc; lp++) {
                uint16_t sc = r.u16();
                md.fillLoops[fl].loops[lp].segs.resize(sc);
                for (uint16_t s = 0; s < sc; s++) {
                    uint16_t ei = r.u16(); uint8_t rv = r.u8();
                    md.fillLoops[fl].loops[lp].segs[s] = {ei, rv};
                }
            }
        }
        uint16_t lsc = r.u16();
        md.lineStrips.resize(lsc);
        for (uint16_t ls = 0; ls < lsc; ls++) {
            md.lineStrips[ls].styleIdx = r.u16();
            uint16_t stc = r.u16();
            md.lineStrips[ls].strips.resize(stc);
            for (uint16_t st = 0; st < stc; st++) {
                uint16_t sc = r.u16();
                md.lineStrips[ls].strips[st].resize(sc);
                for (uint16_t s = 0; s < sc; s++) md.lineStrips[ls].strips[st][s] = r.u16();
            }
        }
        pack.morphs[md.id] = std::move(md);
    }

    // 5. Fonts
    uint32_t fcnt = r.u32();
    for (uint32_t i = 0; i < fcnt; i++) {
        FontDef fd;
        fd.id = r.u16();
        uint16_t gc = r.u16();
        fd.glyphs.resize(gc);
        for (uint16_t g = 0; g < gc; g++) {
            r.readPaths(fd.glyphs[g].paths);
            if (!fd.glyphs[g].paths.empty()) {
                fd.glyphs[g].cachedPath = buildGdipPath(fd.glyphs[g].paths, true);
            }
        }
        pack.fonts[fd.id] = std::move(fd);
    }

    // 6. Texts
    uint32_t tcnt = r.u32();
    for (uint32_t i = 0; i < tcnt; i++) {
        TextDef td;
        td.id = r.u16();
        r.mat(td.mat);
        uint16_t rc = r.u16();
        td.runs.resize(rc);
        for (uint16_t ri = 0; ri < rc; ri++) {
            TextRun& tr = td.runs[ri];
            tr.fid = r.u16();
            tr.color = r.rgba();
            tr.h = r.f32(); tr.x = r.f32(); tr.y = r.f32();
            uint16_t gc = r.u16();
            tr.glyphs.resize(gc);
            for (uint16_t g = 0; g < gc; g++) {
                uint16_t gi = r.u16(); float adv = r.f32();
                tr.glyphs[g] = {gi, adv};
            }
        }
        pack.texts[td.id] = std::move(td);
    }

    // 7. EditTexts
    uint32_t etcnt = r.u32();
    for (uint32_t i = 0; i < etcnt; i++) {
        EditTextDef et;
        et.id = r.u16();
        for (int k=0;k<4;k++) et.bounds[k] = r.f32();
        uint8_t vl = r.u8(); et.varName = r.str(vl);
        uint8_t il = r.u8(); et.initText = r.str(il);
        et.size = r.f32();
        et.color = r.rgba();
        et.align = r.u8(); et.ro = r.u8(); et.border = r.u8();
        pack.editTexts[et.id] = std::move(et);
    }

    // 8. Buttons
    uint32_t btcnt = r.u32();
    for (uint32_t i = 0; i < btcnt; i++) {
        ButtonDef bd;
        bd.id = r.u16();
        uint16_t rc = r.u16();
        bd.recs.resize(rc);
        for (uint16_t ri = 0; ri < rc; ri++) {
            ButtonRec& br = bd.recs[ri];
            br.stateMask = r.u8();
            br.cid = r.u16();
            br.depth = r.u16();
            r.mat(br.mat);
            for (int k=0;k<4;k++) br.cx.mul[k] = r.i16();
            for (int k=0;k<4;k++) br.cx.add[k] = r.i16();
        }
        pack.buttons[bd.id] = std::move(bd);
    }

    // 9. Sprites
    uint32_t spcnt = r.u32();
    for (uint32_t i = 0; i < spcnt; i++) {
        SpriteDef sd;
        sd.id = r.u16();
        sd.fc = r.u16();
        r.readFrames(sd.frames);
        pack.sprites[sd.id] = std::move(sd);
    }

    // 10. MainFrames
    r.readFrames(pack.mainFrames);
    return true;
}
