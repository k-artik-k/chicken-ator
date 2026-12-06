#pragma once
#include "assets.h"

namespace Renderer {
    Gdiplus::Color ToGdipColor(RGBA c, const Cxform* cx);
    RGBA ApplyCx(RGBA c, const Cxform* cx);
    void DrawShape(Gdiplus::Graphics& g, const AssetPack& pack, uint16_t cid, const Cxform* cx);
    void DrawMorph(Gdiplus::Graphics& g, const AssetPack& pack, uint16_t cid, uint16_t ratio, const Cxform* cx);
    void DrawTextDef(Gdiplus::Graphics& g, const AssetPack& pack, uint16_t cid, const Cxform* cx);
}
