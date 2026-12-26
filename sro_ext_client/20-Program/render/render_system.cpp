#include "pch.hpp"
#include "render/render_system.hpp"
#include <imgui.h>

#include "core/config.hpp"
#include "core/event_bus.hpp"
#include "core/hooks/engine_hooks.hpp"
#include "render/plugin_menu.hpp"
#include "render/imgui_renderer.hpp"
#include "render/game_ui_skin.hpp"
#include "render/texture_cache.hpp"
#include "render/input_handler.hpp"
#include "sdk/render/cgfx_video3d.hpp"
#include "utils/log.hpp"
#include "utils/process.hpp"

#include <d3d9.h>
#include <mutex>

using ext_client::utils::log_msg;
using namespace ext_client::core::event;

namespace ext_client::render {

  namespace {
    imgui_renderer g_imgui;
    input_handler g_input;

    HWND g_cached_hwnd = nullptr;

    auto resolve_hwnd(cgfx_video3d *app) -> HWND {
      if (!app) {
        return nullptr;
      }
      if (HWND hwnd = app->get_hwnd(); hwnd && IsWindow(hwnd)) {
        g_cached_hwnd = hwnd;
        return hwnd;
      }
      if (HWND hwnd = app->get_hwnd_device(); hwnd && IsWindow(hwnd)) {
        g_cached_hwnd = hwnd;
        return hwnd;
      }
      if (!g_cached_hwnd || !IsWindow(g_cached_hwnd))
        g_cached_hwnd = FindWindowA(nullptr, "SRO_CLIENT");
      return g_cached_hwnd;
    }

    auto invalidate_hwnd_cache() -> void {
      g_cached_hwnd = nullptr;
    }
    auto install_input(HWND hwnd) -> bool {
      if (!g_input.install(
              hwnd, []() { TRIGGER_EVENT(EVENT_ON_MENU_TOGGLE); },
              [](const char *reason) { ext_client::utils::process::shutdown_guard::arm(reason); }))
        return false;
      g_input.set_imgui_ready(true);
      return true;
    }
  } // namespace

  auto render_system::get() -> render_system & {
    static render_system instance;
    return instance;
  }

  auto render_system::detach_input() -> bool {
    std::lock_guard lock(core::event::dispatch_mutex());
    return g_input.uninstall();
  }

  auto render_system::uninstall() -> bool {
    if (!g_input.uninstall())
      return false;
    g_imgui.shutdown();
    clear_texture_cache();
    invalidate_hwnd_cache();

    m_imgui_ready = false;
    m_device = nullptr;
    m_menu_visible = false;
    m_capture_input_frames = 0;
    log_msg("[render_system] uninstalled");
    return true;
  }

  auto render_system::is_imgui_ready() const -> bool {
    return m_imgui_ready;
  }

  auto render_system::game_hwnd() const -> HWND {
    return g_input.hwnd();
  }

  auto render_system::client_mouse_pos(int &x, int &y) const -> bool {
    return g_input.client_mouse_pos(x, y);
  }

  auto render_system::init_imgui(IDirect3DDevice9 *device) -> void {
    if (!device || (m_imgui_ready && m_device == device)) {
      return;
    }

    if (m_imgui_ready && !uninstall())
      return;
    auto *app = cgfx_video3d::get();
    const HWND hwnd = resolve_hwnd(app);
    if (!hwnd) {
      return;
    }

    if (!g_imgui.initialize(hwnd, device)) {
      return;
    }

    if (!install_input(hwnd)) {
      g_imgui.shutdown();
      return;
    }

    m_device = device;
    m_imgui_ready = true;
    core::config::sync_to_runtime();
    log_msg("[render_system] imgui ready (device=%p hwnd=%p)", device, hwnd);
  }

  auto render_system::toggle_menu() -> void {
    set_menu_visible(!m_menu_visible);
  }

  auto render_system::set_menu_visible(bool visible) -> void {
    if (m_menu_visible == visible) {
      return;
    }
    m_menu_visible = visible;

    if (!m_imgui_ready)
      return;
    ImGuiIO &io = ImGui::GetIO();
    io.ClearEventsQueue();
    io.ClearInputKeys();
    io.ClearInputMouse();

    if (visible) {
      m_capture_input_frames = 2;
    } else {
      m_capture_input_frames = 0;
    }
  }

  auto render_system::on_end_scene(IDirect3DDevice9 *device) -> void {
    static bool s_logged_first_end_scene = false;
    if (!s_logged_first_end_scene) {
      s_logged_first_end_scene = true;
      log_msg("[render_system] on_end_scene first entry (device=%p)", device);
    }
    // Native plugins must keep ticking even if the ImGui backend cannot initialize.
    ext_client::core::hooks::core_hooks::tick();
    init_imgui(device);

    if (m_imgui_ready) {
      auto *app = cgfx_video3d::get();
      const HWND hwnd = resolve_hwnd(app);
      if (hwnd && hwnd != g_input.hwnd()) {
        if (!uninstall())
          return;
        init_imgui(device);
      }
    }

    if (!m_imgui_ready) {
      return;
    }

    g_imgui.begin_frame();

    if (m_capture_input_frames > 0) {
      if (m_capture_input_frames == 2) {
        ImGui::SetNextWindowFocus();
      }
      --m_capture_input_frames;
    }
    menu_draw_context ctx{};
    ctx.menu_visible = m_menu_visible;

    TRIGGER_EVENT(EVENT_ON_MENU_OVERLAY, ctx);

    if (m_menu_visible) {
      bool open = m_menu_visible;
      if (ui_skin::begin_game_window("##ExtensionsPanel", "Extensions", &open,
                                    ImVec2(800,500), ImVec2(480,300), ImVec2(1600,1200))) {
        if (ImGui::BeginTabBar("AntigravityTabs")) {
          draw_plugin_tabs(&ctx);
          ImGui::EndTabBar();
        }
      }
      ui_skin::end_game_window();

      if (!open) {
        set_menu_visible(false);
        ctx.menu_visible = false;
      }
    }

    const ImGuiIO &io = ImGui::GetIO();
    ctx.wants_capture_mouse = m_menu_visible && io.WantCaptureMouse;
    ctx.wants_capture_keyboard = m_menu_visible && io.WantCaptureKeyboard;
    g_input.set_wants_capture_mouse(ctx.wants_capture_mouse);
    g_input.set_wants_capture_keyboard(ctx.wants_capture_keyboard);
    core::config::publish_runtime();
    g_imgui.end_frame();

  }

  // =========================================================================
  // D3D Event Subscriptions
  // =========================================================================

  namespace {
    struct render_event_registrar {
      render_event_registrar() {
        ADD_EVENT(EVENT_ON_D3D_DEVICE_CREATED, [](d3d_device_created_context &) { clear_texture_cache(); });
        ADD_EVENT(EVENT_ON_D3D_END_SCENE,
                  [](d3d_end_scene_context &ctx) { render_system::get().on_end_scene(ctx.device); });
        ADD_EVENT(EVENT_ON_D3D_PRE_RESET, []() {
          clear_texture_cache();
          g_imgui.on_device_lost();
        });
        ADD_EVENT(EVENT_ON_D3D_POST_RESET, []() { g_imgui.on_device_restored(); });
        ADD_EVENT(EVENT_ON_MENU_TOGGLE, []() { render_system::get().toggle_menu(); });
      }
    };
    const render_event_registrar g_render_event_registrar{};
  } // namespace
} // namespace ext_client::render
