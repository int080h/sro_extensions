#pragma once
#include <array>
#include <cstdint>
#include <cstddef>
#include <span>

namespace ext_client::native_ui {
  // CGWnd message-map ABI, verified in D5A2B0/D5A540/D5A2F0 (v234).
  struct message_entry {
    std::uint32_t kind{}, notification{}, first_id{}, last_id{}, signature{}, reserved{};
    std::uintptr_t function{};
    std::int32_t this_adjustment{}, vb_index{}, vb_offset{};
  };
  struct message_map { const message_map* base{}; const message_entry* entries{}; };
  static_assert(sizeof(message_entry) == 40);
  static_assert(offsetof(message_entry, function) == 24);
  static_assert(sizeof(message_map) == 8);

  // Keep the native RTTI locator preceding slot zero, and copy exactly one full
  // primary table. Never assume a fixed 64 slots or read into a secondary table.
  struct instance_table {
    std::array<std::uintptr_t, 129> storage{};
    std::size_t count{};
    bool copy(std::span<const std::uintptr_t> source, std::uintptr_t code_begin, std::uintptr_t code_end) {
      count = 0;
      if (source.size() < 2 || code_begin >= code_end) return false;
      storage[0] = source[0];
      for (std::size_t i = 1; i < source.size() && i < storage.size(); ++i) {
        if (source[i] < code_begin || source[i] >= code_end) return count >= 46;
        storage[i] = source[i];
        ++count;
      }
      count = 0; // No proven boundary: fail instead of truncating a table.
      return false;
    }
    auto slots() -> std::uintptr_t* { return storage.data() + 1; }
  };
}
