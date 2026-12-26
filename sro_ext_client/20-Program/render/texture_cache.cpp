#include "pch.hpp"
#include "render/texture_cache.hpp"
#include "sdk/render/archive_texture.hpp"

#include <cctype>
#include <mutex>
#include <unordered_map>

namespace ext_client::render {
  namespace {
    std::unordered_map<std::string, IDirect3DTexture9*> g_textures;
    std::mutex g_mutex;

    auto normalize_path(std::string path) -> std::string {
      for (char& c : path) {
        c = c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      }
      return path;
    }
  }

  auto get_texture(const std::string& ddj_path) -> IDirect3DTexture9* {
    if (ddj_path.empty()) return nullptr;
    const auto path = normalize_path(ddj_path);
    if (path == "icon\\xxx" || path == "xxx") return nullptr;
    std::lock_guard lock(g_mutex);
    const auto found = g_textures.find(path);
    if (found != g_textures.end()) return found->second;
    auto* texture = sdk::render::load_archive_texture(path.c_str());
    // Remember failures too; invalidation on reset/device change allows a retry.
    g_textures.emplace(path, texture);
    return texture;
  }

  auto clear_texture_cache() -> void {
    std::lock_guard lock(g_mutex);
    g_textures.clear();
  }
} // namespace ext_client::render
