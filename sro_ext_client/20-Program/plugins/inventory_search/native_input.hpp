#pragma once
#include "sdk/ui/cif_edit.hpp"
#include "sdk/ui/cif_builder.hpp"
#include "utils/offsets.hpp"
namespace ext_client::plugins::inventory_search {
  inline auto finish_native_input(cgwnd* edit, cgwnd* parent, bool clicked) -> void {
    if (!cif_builder::is_alive(edit)) return;
    auto* input = reinterpret_cast<cif_edit*>(edit);
    if (!input->owns_input()) return;
    auto* manager = off::global_at<void*>(0x013BAE00);
    HWND window = nullptr;
    if (manager) utils::memory::safe_read(static_cast<const std::byte*>(manager) + 0x34, window);
    if (!window || GetForegroundWindow() != window) return;
    POINT point{};
    const bool valid = GetCursorPos(&point) && ScreenToClient(window, &point);
    const auto rect = edit->get_bounds();
    const bool inside = valid && point.x >= rect.x && point.y >= rect.y &&
      point.x < rect.x + rect.w && point.y < rect.y + rect.h;
    if ((valid && !inside && clicked) || (GetAsyncKeyState(VK_RETURN) & 0x8000) ||
        (GetAsyncKeyState(VK_ESCAPE) & 0x8000)) input->release_focus(parent);
  }
  inline auto mouse_buttons() -> unsigned {
    return ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 1u : 0u) |
      ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) ? 2u : 0u) |
      ((GetAsyncKeyState(VK_MBUTTON) & 0x8000) ? 4u : 0u);
  }
}
