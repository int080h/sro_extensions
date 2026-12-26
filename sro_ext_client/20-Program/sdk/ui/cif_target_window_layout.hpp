#pragma once

#include "utils/memory.hpp"
#include <cstddef>
#include <cstdint>

namespace ext_client::sdk::target_ui {
  // v234: sub_7E6A50/7E6B60 root; sub_7E8090/7E8EB0/56CA10 HP children.
  inline constexpr std::size_t root_target = 0x378;
  inline constexpr std::size_t panel_target = 0x374;
  inline constexpr std::size_t panel_gauge = 0x37C;
  inline constexpr std::size_t hp_children[] = {0x37C, 0x388, 0x38C};
  inline constexpr std::uintptr_t gauge_vtable = 0x00FF056C;

  template<typename T> auto read(const void* object, std::size_t offset, T& value) noexcept -> bool {
    return object && utils::memory::safe_read(static_cast<const std::byte*>(object) + offset, value);
  }
  inline auto visible(const void* object) noexcept -> bool {
    std::uint8_t flag = 0;
    return read(object, 0x61, flag) && flag != 0;
  }
  inline auto target_id(const void* root) noexcept -> std::uint32_t {
    std::uint32_t id = 0;
    read(root, root_target, id);
    return id;
  }
  inline auto find_hp_panel(const void* root) noexcept -> void* {
    const auto id = target_id(root);
    if (!id || !visible(root)) return nullptr;
    for (const auto offset : hp_children) {
      void* panel = nullptr;
      std::uint32_t child_id = 0;
      if (!read(root, offset, panel) || !visible(panel) ||
          !read(panel, panel_target, child_id) || child_id != id) continue;
      void* gauge = nullptr;
      std::uintptr_t table = 0;
      int width = 0, height = 0;
      if (read(panel, panel_gauge, gauge) && visible(gauge) && read(gauge, 0, table) && table == gauge_vtable &&
          read(gauge, 0x48, width) && read(gauge, 0x4C, height) && width > 0 && height > 0) return panel;
    }
    return nullptr;
  }
} // namespace ext_client::sdk::target_ui
