#pragma once
#include "utils/memory.hpp"
#include <algorithm>
#include <cstddef>

namespace ext_client::sdk::edit_ui {
  // CIFEdit v234: 70ADB0/70DD00 update these before display-cache refresh.
  inline constexpr std::size_t text_offset = 0x549C, length_offset = 0x468;
  inline constexpr int max_length = 4096;
  inline auto read_text(const void* edit, wchar_t* dst, std::size_t count) -> bool {
    if (!dst || !count) return false;
    dst[0] = 0;
    if (!utils::memory::is_game_ptr(edit)) return false;
    const auto* bytes = static_cast<const std::byte*>(edit);
    int length = 0;
    if (!utils::memory::safe_read(bytes + length_offset, length) || length < 0 || length > max_length) return false;
    const auto copied = (std::min)(static_cast<std::size_t>(length), count - 1);
    if (copied && !utils::memory::safe_read_bytes(bytes + text_offset, dst, copied * sizeof(wchar_t))) {
      dst[0] = 0; return false;
    }
    dst[copied] = 0;
    return true;
  }
}
