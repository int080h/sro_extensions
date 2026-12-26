#pragma once

#include <d3d9.h>
#include <string>

namespace ext_client::render {
  // Borrowed engine textures. Call only on the game render thread; never Release them.
  auto get_texture(const std::string& ddj_path) -> IDirect3DTexture9*;
  auto clear_texture_cache() -> void;
} // namespace ext_client::render
