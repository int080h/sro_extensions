#pragma once
#include "sdk/game/sro_macro_profile.hpp"
class cgwnd;
struct cgwnd_create_rect;
namespace ext_client::sdk::macro {
  using profile = macro_profile;
  auto install_drag_hooks(bool (*available)()) -> bool;
  auto uninstall_drag_hooks() -> void;
  auto capture(profile& out) -> bool;
  // The open native editor has unsaved map entries separate from active globals.
  auto capture_editor(profile& out) -> bool;
  auto reorder_editor(unsigned list, std::size_t from, std::size_t to, const std::vector<skill_entry>& expected) -> bool;
  auto remove_editor(unsigned list, std::size_t at, const std::vector<skill_entry>& expected) -> bool;
  auto editor_selected_list() -> unsigned;
  auto equipment_slots(std::array<cgwnd*,2>& out) -> bool;
  auto clear_equipment(unsigned binding) -> bool;
  auto refresh_equipment_bindings() -> void;
  auto configured_slots(std::array<cgwnd*,24>& out) -> bool;
  auto skill_grid_bounds(cgwnd_create_rect& out) -> bool;
  auto enabled(unsigned category) -> bool;
  auto main_window() -> cgwnd*;
  auto options_window() -> cgwnd*;
  auto options_open() -> bool;
  auto open_options(unsigned page = 1) -> bool;
  auto refresh_options() -> void;
  auto gather_editor(profile& out) -> bool;
  auto stage_and_save(const profile& value, unsigned category, bool owns_editor = false) -> bool;
  auto restore_staged_category(const profile& value, unsigned category) -> bool;
  auto skill_cooldown(std::uint32_t id) -> double;
  auto hunting_center(float& x, float& y, float& z) -> bool;
}
