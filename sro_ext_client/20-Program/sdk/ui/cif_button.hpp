#pragma once

#include "sdk/ui/cif_static.hpp"

// ---------------------------------------------------------------------------
// CIFButton — Clickable button widget (extends CIFStatic)
// Native VTable: 0x00FF48D4 | Class Size: 0x3E8
// ---------------------------------------------------------------------------
class cif_button : public cif_static {
public:
  static constexpr const char* k_class_name = "CIFButton";
  static constexpr std::uint32_t k_vtable_addr = 0x00FF48D4;
  static constexpr std::size_t   k_class_size  = 0x03E8;
  auto is_enabled() const -> bool { return ext_client::off::field_at<std::uint8_t>(this, 0x3E4) != 0; }
  auto set_enabled(bool value) -> void {
    // 732920 also resets the current texture/text state. Re-applying an
    // unchanged enabled state destroys native hover/press feedback.
    if (is_enabled() == value) return;
    ext_client::off::as_fn<void(__thiscall*)(cif_button*, char)>(0x732920)(this, value);
  }
};
