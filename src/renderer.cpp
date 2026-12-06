#include "renderer.h"
#include <algorithm>
#include <cmath>

using namespace Gdiplus;

namespace Renderer {

static uint8_t clampU8(int v) {
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

RGBA ApplyCx(RGBA c, const Cxform* cx) {
    if (!cx || cx->isIdentity()) return c;
    RGBA out;
    out.r = clampU8((c.r * cx->mul[0]) / 256 + cx->add[0]);
    out.g = clampU8((c.g * cx->mul[1]) / 256 + cx->add[1]);
    out.b = clampU8((c.b * cx->mul[2]) / 256 + cx->add[2]);
    out.a = clampU8((c.a * cx->mul[3]) / 256 + cx->add[3]);
    return out;
}

Color ToGdipColor(RGBA c, const Cxform* cx) {
    RGBA f = ApplyCx(c, cx);
    return Color(f.a, f.r, f.g, f.b);
}

static bool validMatrix(const float m[6]) {
    float det = m[0] * m[3] - m[1] * m[2];
    return std::fabs(det) > 1e-6f;
}

static void fillLinear(Graphics& g, GraphicsPath* path, const float mat[6], const std::vector<GradStop>& stops, const Cxform* cx) {
    if (stops.empty()) return;
    if (stops.size() == 1 || !validMatrix(mat)) {
        SolidBrush sb(ToGdipColor(stops[0].color, cx));
        g.FillPath(&sb, path);
        return;
    }
    Color cFirst = ToGdipColor(stops.front().color, cx);
    Color cLast  = ToGdipColor(stops.back().color, cx);
    LinearGradientBrush lgb(PointF(-8192.0f, 0.0f), PointF(8192.0f, 0.0f), cFirst, cLast);

    std::vector<Color> cols;
    std::vector<REAL> pos;
    cols.push_back(cFirst);
    pos.push_back(0.0f);
    float prev = 0.0f;
    for (const auto& s : stops) {
        float p = 0.5f + ((s.ratio / 255.0f) - 0.5f) * 0.1f;
        if (p <= prev) p = prev + 1e-4f;
        if (p > 0.999f) p = 0.999f;
        cols.push_back(ToGdipColor(s.color, cx));
        pos.push_back(p);
        prev = p;
    }
    cols.push_back(cLast);
    pos.push_back(1.0f);

    lgb.SetInterpolationColors(cols.data(), pos.data(), (INT)cols.size());
    Matrix gm(mat[0], mat[1], mat[2], mat[3], mat[4], mat[5]);
    lgb.SetTransform(&gm);
    g.FillPath(&lgb, path);
}

static void fillRadial(Graphics& g, GraphicsPath* path, const float mat[6], const std::vector<GradStop>& stops, const Cxform* cx) {
    if (stops.empty()) return;
    if (stops.size() == 1 || !validMatrix(mat)) {
        SolidBrush sb(ToGdipColor(stops[0].color, cx));
        g.FillPath(&sb, path);
        return;
    }
    Color cInner = ToGdipColor(stops.front().color, cx);
    Color cOuter = ToGdipColor(stops.back().color, cx);

    GraphicsPath ellipsePath;
    ellipsePath.AddEllipse(-819.2f, -819.2f, 1638.4f, 1638.4f);
    Matrix gm(mat[0], mat[1], mat[2], mat[3], mat[4], mat[5]);
    ellipsePath.Transform(&gm);

    PathGradientBrush pgb(&ellipsePath);
    PointF center(0.0f, 0.0f);
    gm.TransformPoints(&center, 1);
    pgb.SetCenterPoint(center);

    // PathGradientBrush interpolation goes 0.0 (perimeter) -> 1.0 (center)
    std::vector<Color> cols;
    std::vector<REAL> pos;
    cols.push_back(cOuter);
    pos.push_back(0.0f);
    float prev = 0.0f;
    for (int i = (int)stops.size() - 1; i >= 0; i--) {
        float p = 1.0f - (stops[i].ratio / 255.0f);
        if (i == 0 && stops[0].ratio == 0) p = 1.0f;
        else if (p >= 0.999f) p = 0.999f;
        if (p <= prev) p = std::min(0.9995f, prev + 1e-4f);
        cols.push_back(ToGdipColor(stops[i].color, cx));
        pos.push_back(p);
        prev = p;
    }
    if (pos.back() < 1.0f) {
        cols.push_back(cInner);
        pos.push_back(1.0f);
    }
    pgb.SetInterpolationColors(cols.data(), pos.data(), (INT)cols.size());

    if (cOuter.GetA() == 255) {
        SolidBrush sbOuter(cOuter);
        g.FillPath(&sbOuter, path);
    } else if (cOuter.GetA() > 0) {
        Region outerRgn(path);
        outerRgn.Exclude(&ellipsePath);
        SolidBrush sbOuter(cOuter);
        GraphicsState st = g.Save();
        g.SetClip(&outerRgn, CombineModeIntersect);
        g.FillPath(&sbOuter, path);
        g.Restore(st);
    }

    GraphicsState st = g.Save();
    g.SetClip(path, CombineModeIntersect);
    g.FillPath(&pgb, &ellipsePath);
    g.Restore(st);
}

void DrawShape(Graphics& g, const AssetPack& pack, uint16_t cid, const Cxform* cx) {
    auto it = pack.shapes.find(cid);
    if (it == pack.shapes.end()) return;
    const ShapeDef& sh = it->second;
    for (const auto& grp : sh.groups) {
        for (const auto& f : grp.fills) {
            if (!f.cachedPath) continue;
            if (f.style.type == 0) {
                SolidBrush sb(ToGdipColor(f.style.color, cx));
                g.FillPath(&sb, f.cachedPath);
            } else if (f.style.type == 1) {
                fillLinear(g, f.cachedPath, f.style.mat, f.style.stops, cx);
            } else if (f.style.type == 2) {
                fillRadial(g, f.cachedPath, f.style.mat, f.style.stops, cx);
            } else if (f.style.type == 3) {
                auto bit = pack.bitmaps.find(f.style.bmpId);
                if (bit != pack.bitmaps.end() && validMatrix(f.style.mat)) {
                    TextureBrush tb(bit->second, WrapModeTile);
                    Matrix bm(f.style.mat[0], f.style.mat[1], f.style.mat[2], f.style.mat[3], f.style.mat[4], f.style.mat[5]);
                    bm.Scale(0.05f, 0.05f, MatrixOrderPrepend);
                    tb.SetTransform(&bm);
                    g.FillPath(&tb, f.cachedPath);
                    if (cx && cx->mul[0] == 0 && cx->mul[1] == 0 && cx->mul[2] == 0) {
                        RGBA w = {255, 255, 255, 255};
                        SolidBrush sb(ToGdipColor(w, cx));
                        g.FillPath(&sb, f.cachedPath);
                    }
                }
            }
        }
        for (const auto& l : grp.lines) {
            if (!l.cachedPath) continue;
            Pen pen(ToGdipColor(l.color, cx), std::max(0.75f, l.width));
            pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
            pen.SetLineJoin(LineJoinRound);
            g.DrawPath(&pen, l.cachedPath);
        }
    }
}

static float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static RGBA lerpRGBA(RGBA a, RGBA b, float t) {
    RGBA out;
    out.r = clampU8((int)std::lround(lerpf(a.r, b.r, t)));
    out.g = clampU8((int)std::lround(lerpf(a.g, b.g, t)));
    out.b = clampU8((int)std::lround(lerpf(a.b, b.b, t)));
    out.a = clampU8((int)std::lround(lerpf(a.a, b.a, t)));
    return out;
}

void DrawMorph(Graphics& g, const AssetPack& pack, uint16_t cid, uint16_t ratio, const Cxform* cx) {
    auto it = pack.morphs.find(cid);
    if (it == pack.morphs.end()) return;
    const MorphDef& m = it->second;
    float t = std::max(0.0f, std::min(1.0f, ratio / 65535.0f));

    struct Edge { float x0, y0, cx, cy, x1, y1; };
    std::vector<Edge> edges(m.pairs.size());
    for (size_t i = 0; i < m.pairs.size(); i++) {
        const auto& pr = m.pairs[i];
        edges[i].x0 = lerpf(pr.a[0], pr.b[0], t);
        edges[i].y0 = lerpf(pr.a[1], pr.b[1], t);
        edges[i].cx = lerpf(pr.a[2], pr.b[2], t);
        edges[i].cy = lerpf(pr.a[3], pr.b[3], t);
        edges[i].x1 = lerpf(pr.a[4], pr.b[4], t);
        edges[i].y1 = lerpf(pr.a[5], pr.b[5], t);
    }

    auto addQuad = [](GraphicsPath& gp, float x0, float y0, float cx, float cy, float x1, float y1) {
        float c1x = x0 + (2.0f/3.0f)*(cx - x0);
        float c1y = y0 + (2.0f/3.0f)*(cy - y0);
        float c2x = x1 + (2.0f/3.0f)*(cx - x1);
        float c2y = y1 + (2.0f/3.0f)*(cy - y1);
        gp.AddBezier(x0, y0, c1x, c1y, c2x, c2y, x1, y1);
    };

    for (const auto& fl : m.fillLoops) {
        if (fl.styleIdx >= m.fills.size()) continue;
        const auto& st = m.fills[fl.styleIdx];
        GraphicsPath gp(FillModeAlternate);
        for (const auto& lp : fl.loops) {
            if (lp.segs.empty()) continue;
            gp.StartFigure();
            for (const auto& seg : lp.segs) {
                const Edge& e = edges[seg.first];
                if (seg.second) addQuad(gp, e.x1, e.y1, e.cx, e.cy, e.x0, e.y0);
                else addQuad(gp, e.x0, e.y0, e.cx, e.cy, e.x1, e.y1);
            }
            gp.CloseFigure();
        }
        if (st.type == 0) {
            SolidBrush sb(ToGdipColor(lerpRGBA(st.c1, st.c2, t), cx));
            g.FillPath(&sb, &gp);
        } else if (st.type == 1 || st.type == 2) {
            float mat[6];
            for (int k=0;k<6;k++) mat[k] = lerpf(st.m1[k], st.m2[k], t);
            std::vector<GradStop> stops(st.s1.size());
            for (size_t k=0;k<st.s1.size();k++) {
                stops[k].ratio = (uint8_t)std::lround(lerpf(st.s1[k].ratio, st.s2[k].ratio, t));
                stops[k].color = lerpRGBA(st.s1[k].color, st.s2[k].color, t);
            }
            if (st.type == 1) fillLinear(g, &gp, mat, stops, cx);
            else fillRadial(g, &gp, mat, stops, cx);
        }
    }

    for (const auto& ls : m.lineStrips) {
        if (ls.styleIdx >= m.lines.size()) continue;
        const auto& st = m.lines[ls.styleIdx];
        GraphicsPath gp(FillModeAlternate);
        for (const auto& strip : ls.strips) {
            if (strip.empty()) continue;
            gp.StartFigure();
            for (uint16_t ei : strip) {
                const Edge& e = edges[ei];
                addQuad(gp, e.x0, e.y0, e.cx, e.cy, e.x1, e.y1);
            }
        }
        Pen pen(ToGdipColor(lerpRGBA(st.c1, st.c2, t), cx), std::max(0.75f, lerpf(st.w1, st.w2, t)));
        pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
        pen.SetLineJoin(LineJoinRound);
        g.DrawPath(&pen, &gp);
    }
}

void DrawTextDef(Graphics& g, const AssetPack& pack, uint16_t cid, const Cxform* cx) {
    auto it = pack.texts.find(cid);
    if (it == pack.texts.end()) return;
    const TextDef& td = it->second;
    GraphicsState st = g.Save();
    Matrix tm(td.mat[0], td.mat[1], td.mat[2], td.mat[3], td.mat[4], td.mat[5]);
    g.MultiplyTransform(&tm, MatrixOrderPrepend);

    for (const auto& run : td.runs) {
        auto fit = pack.fonts.find(run.fid);
        if (fit == pack.fonts.end()) continue;
        const FontDef& fnt = fit->second;
        float sc = run.h / 51.2f;
        float x = run.x;
        float y = run.y;
        SolidBrush sb(ToGdipColor(run.color, cx));
        for (const auto& gpair : run.glyphs) {
            if (gpair.first < fnt.glyphs.size() && fnt.glyphs[gpair.first].cachedPath) {
                GraphicsState gst = g.Save();
                Matrix gm;
                gm.Translate(x, y);
                gm.Scale(sc, sc);
                g.MultiplyTransform(&gm, MatrixOrderPrepend);
                g.FillPath(&sb, fnt.glyphs[gpair.first].cachedPath);
                g.Restore(gst);
            }
            x += gpair.second;
        }
    }
    g.Restore(st);
}

} // namespace Renderer
