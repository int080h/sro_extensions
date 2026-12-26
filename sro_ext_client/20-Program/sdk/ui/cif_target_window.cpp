#include "pch.hpp"
#include "sdk/ui/cif_target_window.hpp"
#include "sdk/ui/cif_target_window_layout.hpp"
#include "sdk/ui/cif_gauge.hpp"
#include "sdk/ui/cif_static.hpp"

#include "sdk/render/cg_interface.hpp"
#include "sdk/runtime/rtti.hpp"
#include "utils/memory.hpp"
#include "utils/offsets.hpp"

namespace {
  using ext_client::off::field_at;
  using ext_client::utils::memory::is_game_ptr;
} // namespace

auto cif_target_window::target_slot_id() const -> std::uint32_t {
  return ext_client::sdk::target_ui::target_id(this);
}

auto cif_target_window::hp_panel() -> cif_wnd* {
  return static_cast<cif_wnd*>(ext_client::sdk::target_ui::find_hp_panel(this));
}

auto cif_target_window::name_label() -> cif_static* {
  auto* panel = hp_panel();
  return panel ? field_at<cif_static*>(panel, 0x378) : nullptr;
}

auto cif_target_window::hp_gauge() -> cif_gauge* {
  auto* panel = hp_panel();
  return panel ? field_at<cif_gauge*>(panel, 0x37C) : nullptr;
}

auto cif_target_window::rank_label() -> cif_static* {
  auto* panel = hp_panel();
  return panel && is_special_mob(panel) ? field_at<cif_static*>(panel, 0x380) : nullptr;
}

auto cif_target_window::special_mob_window() -> cif_wnd* {
  cif_wnd* child = nullptr;
  ext_client::sdk::target_ui::read(this, 0x388, child);
  return child;
}

auto cif_target_window::is_live_target_panel(const void* panel) -> bool {
  return ext_client::sdk::target_ui::find_hp_panel(panel) != nullptr;
}

auto cif_target_window::active() -> cif_target_window* {
  auto* iface = cg_interface::get();
  if (!iface) return nullptr;
  auto* root = iface->target_window();
  return root && root->is_visible() && root->target_slot_id() ? root : nullptr;
}

auto cif_target_window::hp_gauge(void* panel) -> cif_gauge* {
  if (!panel) return nullptr;
  return reinterpret_cast<cif_target_window*>(panel)->hp_gauge();
}

auto cif_target_window::name_label(void* panel) -> cif_static* {
  if (!panel) return nullptr;
  return reinterpret_cast<cif_target_window*>(panel)->name_label();
}

auto cif_target_window::rank_label(void* panel) -> cif_static* {
  if (!panel) return nullptr;
  return reinterpret_cast<cif_target_window*>(panel)->rank_label();
}

auto cif_target_window::is_common_enemy(const void* wnd) -> bool {
  if (!wnd) return false;
  return ext_client::gfx_runtime::is_class_name_match(wnd, "CIFTargetWindowCommonEnemy");
}

auto cif_target_window::is_special_mob(const void* wnd) -> bool {
  if (!wnd) return false;
  return ext_client::gfx_runtime::is_class_name_match(wnd, "CIFTargetWindowSpecialMob");
}

auto cif_target_window::is_supported(const void* wnd) -> bool {
  return is_live_target_panel(wnd);
}

auto cif_target_window::target_slot_id(void* wnd) -> std::uint32_t {
  if (!wnd) return 0;
  return reinterpret_cast<cif_target_window*>(wnd)->target_slot_id();
}

auto cif_target_window::hp_percent_label(void* wnd) -> cif_static* {
  return rank_label(wnd);
}

auto cif_target_window::hp_label(void* special_mob_wnd) -> cif_static* {
  return rank_label(special_mob_wnd);
}
