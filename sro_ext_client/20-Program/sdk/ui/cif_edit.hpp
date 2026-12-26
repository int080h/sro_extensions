#pragma once

#include "sdk/ui/cif_static.hpp"
#include "utils/msvc9_stl.hpp"

// ---------------------------------------------------------------------------
// CIFEdit — Single-line text input widget (extends CIFStatic)
// Class Size: 0xB4B0
// ---------------------------------------------------------------------------
class cif_edit : public cif_static {
public:
  static constexpr const char* k_class_name = "CIFEdit";
  static constexpr std::size_t k_class_size = 0xB4B0;

  // Native input gates at +0x410/+0x414 (70AB70, 70DD00). UI thread only.
  auto set_max_length(std::size_t count) -> bool;
  auto release_focus(cgwnd* return_to = nullptr) -> void;
  auto owns_input() const -> bool;

  // 1. Text Content & Input
  auto set_text(const wchar_t* text) -> char;
  auto set_text(const ext_client::msvc9::wstring& text) -> char;
  auto text(wchar_t* dst, std::size_t dst_count) const -> bool;
};
