#include "pch.hpp"
#include "render/native_ui_font.hpp"
#include <imgui.h>
#include <cstdint>
#include <vector>

namespace ext_client::render {
  auto bake_gdi_ui_font(HDC dc, ImFontAtlas& atlas, ImFont& font) -> bool {
    TEXTMETRICW metrics{};
    if (!dc || !GetTextMetricsW(dc, &metrics) || metrics.tmHeight <= 0) return false;
    struct glyph_bitmap {
      int rectangle{};
      unsigned width{}, height{}, stride{};
      std::vector<std::uint8_t> coverage;
    };
    std::vector<glyph_bitmap> glyphs;
    glyphs.reserve(224);
    MAT2 identity{};
    identity.eM11.value = identity.eM22.value = 1;
    for (unsigned codepoint = 32; codepoint <= 255; ++codepoint) {
      GLYPHMETRICS glyph{};
      const DWORD bytes = GetGlyphOutlineW(dc, codepoint, GGO_GRAY8_BITMAP, &glyph, 0, nullptr, &identity);
      if (bytes == GDI_ERROR || bytes > 65536 || glyph.gmBlackBoxX > 128 || glyph.gmBlackBoxY > 128) continue;
      glyph_bitmap bitmap{};
      bitmap.width = glyph.gmBlackBoxX;
      bitmap.height = glyph.gmBlackBoxY;
      bitmap.stride = (bitmap.width + 3) & ~3u;
      if (bytes) {
        if (bytes < bitmap.stride * bitmap.height) continue;
        bitmap.coverage.resize(bytes);
        if (GetGlyphOutlineW(dc, codepoint, GGO_GRAY8_BITMAP, &glyph, bytes, bitmap.coverage.data(), &identity) == GDI_ERROR) continue;
      }
      // Blank glyphs (spaces) retain GDI advances without drawing a pixel.
      bitmap.rectangle = atlas.AddCustomRectFontGlyph(&font, static_cast<ImWchar>(codepoint),
        bitmap.width ? bitmap.width : 1, bitmap.height ? bitmap.height : 1,
        static_cast<float>(glyph.gmCellIncX),
        ImVec2(static_cast<float>(glyph.gmptGlyphOrigin.x),
               static_cast<float>(metrics.tmAscent - glyph.gmptGlyphOrigin.y)));
      glyphs.push_back(std::move(bitmap));
    }
    if (glyphs.empty() || !atlas.Build() || !atlas.TexPixelsAlpha8) return false;
    for (const auto& glyph : glyphs) {
      const auto* rectangle = atlas.GetCustomRectByIndex(glyph.rectangle);
      if (!rectangle || !rectangle->IsPacked()) return false;
      for (unsigned y = 0; y < rectangle->Height; ++y) {
        for (unsigned x = 0; x < rectangle->Width; ++x) {
          const auto coverage = !glyph.coverage.empty() && x < glyph.width && y < glyph.height
            ? glyph.coverage[y * glyph.stride + x] : 0;
          const auto alpha = static_cast<unsigned char>((coverage * 255 + 32) / 64);
          const auto index = (rectangle->Y + y) * atlas.TexWidth + rectangle->X + x;
          atlas.TexPixelsAlpha8[index] = alpha;
          if (atlas.TexPixelsRGBA32) atlas.TexPixelsRGBA32[index] = IM_COL32(255,255,255,alpha);
        }
      }
    }
    font.Scale = 1.0f;
    font.FontSize = static_cast<float>(metrics.tmHeight);
    font.Ascent = static_cast<float>(metrics.tmAscent);
    font.Descent = -static_cast<float>(metrics.tmDescent);
    return true;
  }
}
