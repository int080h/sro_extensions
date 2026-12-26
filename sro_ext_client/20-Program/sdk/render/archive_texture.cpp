#include "pch.hpp"
#include "sdk/render/archive_texture.hpp"
#include "utils/memory.hpp"
#include "utils/msvc9_stl.hpp"
#include "utils/offsets.hpp"

namespace ext_client::sdk::render {
  auto load_archive_texture(const char* path) -> IDirect3DTexture9* {
    if (!path || !*path) return nullptr;
    msvc9::string native_path(path);
    using load_fn = IDirect3DTexture9* (__cdecl*)(const void*);
    auto* texture = off::as_fn<load_fn>(0x004E59C0)(native_path.raw());
    void** table = nullptr;
    if (!utils::memory::safe_read(texture, table) || !utils::memory::is_readable_ptr(table)) return nullptr;
    IDirect3DTexture9* verified = nullptr;
    if (FAILED(texture->QueryInterface(__uuidof(IDirect3DTexture9), reinterpret_cast<void**>(&verified))) || !verified)
      return nullptr;
    verified->Release(); // Only release the temporary QueryInterface reference.
    return texture;
  }
} // namespace ext_client::sdk::render
