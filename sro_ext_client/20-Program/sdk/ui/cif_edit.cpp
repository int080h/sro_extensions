#include "pch.hpp"
#include "sdk/ui/cif_edit.hpp"
#include "sdk/ui/cif_edit_layout.hpp"

#include "utils/offsets.hpp"
#include "utils/memory.hpp"
#include <Windows.h>

namespace {

  using ext_client::off::as_fn;
} // namespace

auto cif_edit::set_text(const wchar_t* text) -> char {
  using set_text_fn = char(__thiscall*)(cif_edit * self, const wchar_t* text);
  const auto fn = as_fn<set_text_fn>(0x0070ADB0);
  return fn(this, text);
}

auto cif_edit::set_text(const ext_client::msvc9::wstring& text) -> char {
  return set_text(text.data());
}

auto cif_edit::text(wchar_t* dst, std::size_t dst_count) const -> bool {
  return ext_client::sdk::edit_ui::read_text(this, dst, dst_count);
}

// Native edit input uses the active-input owner (13BAFA0), separately from
// keyboard focus (13BAFA4) and capture (13BAF9C). Follow 70DD00's exit path.
auto cif_edit::owns_input() const -> bool {
  return ext_client::off::global_at<cgwnd*>(0x013BAFA0) == this ||
         ext_client::off::global_at<cgwnd*>(0x013BAFA4) == this ||
         ext_client::off::global_at<cgwnd*>(0x013BAF9C) == this;
}
auto cif_edit::release_focus(cgwnd* return_to) -> void {
  if (ext_client::off::global_at<cgwnd*>(0x013BAF9C) == this)
    as_fn<char(__thiscall*)(cgwnd*)>(0x00D5DCD0)(this);
  if (ext_client::off::global_at<cgwnd*>(0x013BAFA4) == this)
    as_fn<void(__cdecl*)(cgwnd*)>(0x00D5DE20)(nullptr);
  if (ext_client::off::global_at<cgwnd*>(0x013BAFA0) != this) return;
  if (!return_to) return_to = get_parent();
  if (!return_to || !ext_client::utils::memory::is_game_ptr(return_to)) return;
  auto* manager = ext_client::off::global_at<void*>(0x013BAE00);
  HWND game_window = nullptr;
  if (manager) ext_client::utils::memory::safe_read(static_cast<const std::byte*>(manager) + 0x34, game_window);
  if (game_window && IsWindow(game_window)) SetFocus(game_window);
  // Never pass null: D5DD00 reads the replacement's pickability byte.
  as_fn<cgwnd*(__thiscall*)(cgwnd*)>(0x00D5DD00)(return_to);
}
auto cif_edit::set_max_length(std::size_t count) -> bool {
  if (!count || count > 4095) return false;
  ext_client::off::field_at<int>(this, 0x410) = static_cast<int>(count);
  ext_client::off::field_at<int>(this, 0x414) = static_cast<int>(count);
  return true;
}
