#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace ext_client::sdk::inspection {
  struct object_identity {
    std::uintptr_t address{};
    std::uint32_t vtable{};
    std::string class_name;
  };
  struct object_probe : object_identity {
    std::array<std::uint8_t, 128> bytes{};
    std::size_t byte_count{};
  };
  // Bounded reads and static RTTI parsing only. Never invokes the supplied
  // address's vtable, even when it points to readable non-object memory.
  auto probe_address(std::uintptr_t address) -> object_probe;
  auto parse_address(const char* text, std::uintptr_t& address) -> bool;
}
