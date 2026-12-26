#pragma once
#include <Windows.h>
#include <cstdint>

namespace ext_client::utils::exception_diagnostics {
  // Separate append-only fault log. Never calls the normal logger or game code.
  extern HANDLE output;
  extern volatile LONG busy;
  bool read(const void* address, void* destination, SIZE_T bytes) noexcept;
  bool executable(std::uintptr_t address) noexcept;
  void initialize(HMODULE module, const char* path = "ext_client.exceptions.log") noexcept;
  void shutdown() noexcept;
  void report(EXCEPTION_POINTERS* pointers) noexcept;
}
