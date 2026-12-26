#pragma once
#include <Windows.h>
struct ImFontAtlas;
struct ImFont;

namespace ext_client::render {
  // The selected DC font supplies hinted final-size Latin glyphs. Call during
  // atlas creation, before the renderer uploads its font texture.
  auto bake_gdi_ui_font(HDC dc, ImFontAtlas& atlas, ImFont& font) -> bool;
}
