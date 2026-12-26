#include "pch.hpp"
#include "sdk/runtime/object_probe.hpp"
#include "sdk/runtime/rtti.hpp"
#include "utils/memory.hpp"
#include <charconv>
#include <cstring>
#include <string_view>

namespace ext_client::sdk::inspection {
  auto parse_address(const char* text, std::uintptr_t& address) -> bool {
    if (!text) return false;
    std::string_view input{text};
    while (!input.empty() && input.front() == ' ') input.remove_prefix(1);
    while (!input.empty() && input.back() == ' ') input.remove_suffix(1);
    if (input.starts_with("0x") || input.starts_with("0X")) input.remove_prefix(2);
    std::uintptr_t parsed{};
    const auto result = std::from_chars(input.data(), input.data() + input.size(), parsed, 16);
    if (input.empty() || result.ec != std::errc{} || result.ptr != input.data() + input.size() ||
        !utils::memory::is_valid_ptr(reinterpret_cast<void*>(parsed))) return false;
    address = parsed;
    return true;
  }

  auto probe_address(std::uintptr_t address) -> object_probe {
    object_probe result;
    result.address = address;
    if (!utils::memory::is_valid_ptr(reinterpret_cast<void*>(address))) return result;
    if (utils::memory::safe_read_bytes(reinterpret_cast<const void*>(address), result.bytes.data(), result.bytes.size())) {
      result.byte_count = result.bytes.size();
    } else {
      for (std::size_t i = 0; i < result.bytes.size(); ++i) {
        if (!utils::memory::safe_read_bytes(reinterpret_cast<const void*>(address + i), &result.bytes[i], 1)) break;
        ++result.byte_count;
      }
    }
    if (result.byte_count >= sizeof(result.vtable)) {
      std::memcpy(&result.vtable, result.bytes.data(), sizeof(result.vtable));
      char name[128]{};
      if (rtti::class_name(result.vtable, name, sizeof(name))) result.class_name = name;
    }
    return result;
  }
}
