#pragma once
#include "utils/memory.hpp"
#include <array>
#include <cstddef>
#include <cstdint>

namespace ext_client::sdk::inventory_ui {
  // v234: constructor 7963E0; allocation 7964F0; page selection 793D30.
  inline constexpr std::uintptr_t vtable = 0x00FFD46C;
  inline constexpr std::size_t max_slots = 96, slots_per_page = 32;
  inline constexpr std::size_t items_offset = 0x3A8, slots_offset = 0x3B8, page_offset = 0x3D4;
  template<class T> auto read(const void* object, std::size_t offset, T& value) noexcept -> bool {
    return object && utils::memory::safe_read(static_cast<const std::byte*>(object) + offset, value);
  }
  template<class T> auto copy_list(const void* object, std::size_t offset,
                                 std::array<T*, max_slots>& out, std::size_t& count) noexcept -> bool {
    out.fill(nullptr); count = 0;
    std::uintptr_t begin = 0, end = 0, capacity = 0;
    if (!read(object, offset, begin) || !read(object, offset + 4, end) ||
        !read(object, offset + 8, capacity)) return false;
    if (!begin) return end == 0 && capacity == 0;
    if (end < begin || capacity < end || (end - begin) % sizeof(T*) != 0 ||
        (end - begin) / sizeof(T*) > max_slots) return false;
    const auto size = (end - begin) / sizeof(T*);
    for (std::size_t i = 0; i < size; ++i) {
      if (!utils::memory::safe_read(reinterpret_cast<const T* const*>(begin + i * sizeof(T*)), out[i])) {
        out.fill(nullptr); return false;
      }
    }
    count = size; return true;
  }
  inline auto page(const void* inventory) noexcept -> int {
    std::uint8_t value = 0;
    return read(inventory, page_offset, value) && value < 3 ? value : -1;
  }
}
