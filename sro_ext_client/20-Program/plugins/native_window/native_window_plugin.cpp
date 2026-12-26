#include "pch.hpp"
#include "plugins/native_window/native_window_plugin.hpp"
#include "core/event_bus.hpp"
#include "core/plugin_manager.hpp"
#include "render/menu_builder.hpp"
#include "sdk/render/cg_interface.hpp"
#include "sdk/ui/cif_builder.hpp"
#include "utils/log.hpp"
#include <array>
#include <cwchar>

using ext_client::utils::log_msg;
using namespace ext_client::core::event;

namespace ext_client::plugins::native_window {
  namespace {
    constexpr int k_window = 90000;
    constexpr int k_body = 3;
    constexpr int k_edit = 10, k_check = 11, k_status = 12;
    constexpr int k_apply = 20, k_reset = 21;
    bool g_show = false;
    bool g_shown = false;
    bool g_failed = false;
    cgwnd* g_root = nullptr;
    cg_interface* g_hud = nullptr;

    auto child(int id) -> cgwnd* {
      return cif_builder::is_alive(g_root) ? cif_builder::find(g_root, id) : nullptr;
    }

    auto on_command(cgwnd*, int id, void*) -> void {
      if (!cif_builder::is_alive(g_root)) return;
      if (id == k_reset) {
        cif_builder::set_text(child(k_edit), L"My game window");
        cif_builder::set_checked(child(k_check), true);
        cif_builder::set_text(child(k_status), L"Defaults restored");
      } else if (id == k_apply) {
        wchar_t entered[128]{}, status[180]{};
        cif_builder::get_text(child(k_edit), entered, std::size(entered));
        swprintf_s(status, L"Applied: %s (%s)", entered[0] ? entered : L"Untitled",
                   cif_builder::is_checked(child(k_check)) ? L"enabled" : L"disabled");
        cif_builder::set_text(child(k_status), status);
      } else if (id == k_check) {
        cif_builder::set_text(child(k_status),
          cif_builder::is_checked(child(k_check)) ? L"Option enabled" : L"Option disabled");
      }
    }

    auto build_window() -> bool {
      if (cif_builder::is_alive(g_root)) return true;
      if (g_failed || !cg_interface::is_ingame_hud_ready()) return false;
      // Event callbacks execute later than registration; scope the owning plugin
      // here so native command callbacks respect its enabled state too.
      plugin_owner_scope owner("native_window");
      auto* parent = reinterpret_cast<cgwnd*>(cg_interface::get());
      g_root = cif_builder::window(parent, k_window, {100, 70, 480, 350}, L"Extensions");
      if (!g_root) {
        log_msg("[native_window] native frame creation failed");
        g_failed = true;
        return false;
      }

      // Every custom control is compiled into the DLL. CIFCheckBox uses the
      // engine's existing ifcheckbox.txt and artwork from the game's archive.
      const std::array controls{
        cif_builder::panel(g_root, k_body, {16, 48, 448, 212}),
        cif_builder::label(g_root, 4, {32, 62, 416, 24}, L"Create interfaces with the game engine"),
        cif_builder::label(g_root, 5, {32, 92, 416, 20}, L"Type a name, change the option, then press Apply."),
        cif_builder::label(g_root, 6, {32, 128, 112, 24}, L"Window name"),
        cif_builder::panel(g_root, 7, {142, 124, 306, 32}, "interface\\ifcommon\\bg_tile\\com_bg_tile_a.ddj"),
        cif_builder::edit(g_root, k_edit, {150, 128, 288, 24}, L"My game window"),
        cif_builder::checkbox(g_root, k_check, {32, 179, 16, 16}, true, on_command),
        cif_builder::label(g_root, 8, {56, 175, 380, 24}, L"Enable this option"),
        cif_builder::label(g_root, 9, {32, 219, 416, 20}, L"Drag the caption to move the window."),
        cif_builder::label(g_root, k_status, {24, 268, 432, 24}, L"Ready"),
        cif_builder::button(g_root, k_apply, {126, 307, 110, 24}, L"Apply", on_command),
        cif_builder::button(g_root, k_reset, {244, 307, 110, 24}, L"Reset", on_command)
      };
      for (auto* control : controls) {
        if (!control) {
          log_msg("[native_window] incomplete control tree; rolling back");
          cif_builder::destroy(g_root);
          g_root = nullptr;
          g_failed = true;
          return false;
        }
      }
      log_msg("[native_window] built native window and %u controls", static_cast<unsigned>(controls.size()));
      return true;
    }

    auto handle_tick() -> void {
      auto* hud = cg_interface::get();
      if (hud != g_hud || !cif_builder::is_alive(g_root)) {
        if (hud != g_hud && cif_builder::is_alive(g_root)) cif_builder::destroy(g_root);
        g_root = nullptr;
        if (hud != g_hud) g_failed = false;
        g_hud = hud;
      }
      const bool ready = cg_interface::is_ingame_hud_ready();
      if (!g_show || !ready) {
        if (cif_builder::is_alive(g_root)) cif_builder::set_visible(g_root, false);
        g_shown = false;
        return;
      }
      if (g_shown && cif_builder::is_alive(g_root) && !g_root->is_visible()) {
        // CIFMainFrame handles its own stock close command.
        g_show = false; g_shown = false;
        return;
      }
      if (build_window()) {
        cif_builder::set_visible(g_root, true);
        g_shown = true;
      }
    }

    auto handle_menu(ext_client::render::menu::menu_builder& ui) -> void {
      ui.section("Native Window");
      ui.checkbox("Show interface window", &g_show);
    }

    auto handle_shutdown() -> void {
      // Core has detached and drained custom UI adapters. Leave native object
      // ownership to the game; do not delete its controls from the unload thread.
      g_root = nullptr;
      g_hud = nullptr;
      g_show = false;
    }
  } // namespace

  auto initialize() -> void {
    REGISTER_PLUGIN("native_window", "Native Window");
    ADD_EVENT(EVENT_ON_MENU, handle_menu);
    ADD_EVENT(EVENT_ON_TICK, handle_tick);
    ADD_EVENT(EVENT_ON_SHUTDOWN, handle_shutdown);
  }
  PLUGIN_INIT(initialize);
} // namespace ext_client::plugins::native_window
