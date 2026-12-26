#pragma once
#include "sdk/ui/cif_wnd.hpp"

// CIFCheckBox: CIFWnd subclass, not CIFStatic (FA8880 / 733710).
// These are borrowed native views. Use on live objects on the game UI thread.
class cif_check_box : public cif_wnd {
public:
  static constexpr const char* k_class_name = "CIFCheckBox";
  static constexpr std::uint32_t k_vtable_addr = 0xFF4A04;
  static constexpr std::size_t k_class_size = 0x378;
  auto is_checked() const -> bool { return ext_client::off::field_at<std::uint8_t>(this, 0x374) != 0; }
  auto is_enabled() const -> bool { return ext_client::off::field_at<std::uint8_t>(this, 0x375) != 0; }
  auto set_checked(bool value) -> void {
    ext_client::off::as_fn<void(__thiscall*)(cif_check_box*, char)>(0x7337F0)(this, value);
  }
  auto set_enabled(bool value) -> void {
    ext_client::off::as_fn<int(__thiscall*)(cif_check_box*, char)>(0x733860)(this, value);
  }
};
