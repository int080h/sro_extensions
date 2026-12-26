#pragma once

#include <d3d9.h>

namespace ext_client::sdk::render {
  // Native v234 archive loader at 0x004E59C0 (cdecl, VC9 string argument).
  // Returns an engine-owned texture; the caller acquires no COM reference.
  auto load_archive_texture(const char* path) -> IDirect3DTexture9*;
} // namespace ext_client::sdk::render
