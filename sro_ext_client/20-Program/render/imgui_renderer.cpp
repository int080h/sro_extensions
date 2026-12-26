#include "pch.hpp"
#include "render/imgui_renderer.hpp"
#include "render/game_ui_skin.hpp"
#include "render/native_ui_font.hpp"
#include "utils/log.hpp"

#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <imgui_impl_win32.h>
#include <vector>

using ext_client::utils::log_msg;

namespace ext_client::render {

  namespace {
    ImFont* s_native_ui_font = nullptr;
    std::vector<unsigned char> s_native_font_data;

    auto load_native_ui_font() -> void {
      // Read the installed typeface through GDI; no loose font file is needed.
      s_native_ui_font = nullptr;
      s_native_font_data.clear();
      ImGui::GetIO().Fonts->AddFontDefault();
      HDC dc = CreateCompatibleDC(nullptr);
      if (!dc) return;
      HFONT font = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                               ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Tahoma");
      if (font) {
        HGDIOBJ previous = SelectObject(dc, font);
        const DWORD size = GetFontData(dc, 0, 0, nullptr, 0);
        if (size != GDI_ERROR && size > 0 && size < 16 * 1024 * 1024) {
          s_native_font_data.resize(size);
          if (GetFontData(dc, 0, 0, s_native_font_data.data(), size) == size) {
            ImFontConfig config;
            config.FontDataOwnedByAtlas = false;
            config.OversampleH = 1;
            config.OversampleV = 1;
            config.PixelSnapH = true;
            TEXTMETRICW metrics{};
            const float size = GetTextMetricsW(dc, &metrics) ? static_cast<float>(metrics.tmHeight) : 14.0f;
            s_native_ui_font = ImGui::GetIO().Fonts->AddFontFromMemoryTTF(
              s_native_font_data.data(), static_cast<int>(s_native_font_data.size()), size, &config);
            if (s_native_ui_font && !bake_gdi_ui_font(dc, *ImGui::GetIO().Fonts, *s_native_ui_font))
              log_msg("[imgui] GDI font bake failed; using unscaled Tahoma fallback");
          }
        }
        SelectObject(dc, previous);
        DeleteObject(font);
      }
      DeleteDC(dc);
    }

    auto apply_style() -> void { ui_skin::apply_game_style(ImGui::GetStyle()); }
  } // namespace

  auto native_ui_font() -> ImFont* { return s_native_ui_font; }

  imgui_renderer::~imgui_renderer() {
    shutdown();
  }

  auto imgui_renderer::initialize(HWND hwnd, IDirect3DDevice9 *device) -> bool {
    if (m_initialized || !device || !hwnd) {
      return false;
    }

    ImGui::CreateContext();

    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    io.ConfigFlags &= ~(ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad);
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    io.IniFilename = nullptr;
    io.MouseDrawCursor = false;

    apply_style();
    load_native_ui_font();
    if (s_native_ui_font) io.FontDefault = s_native_ui_font;

    if (!ImGui_ImplWin32_Init(hwnd)) {
      ImGui::DestroyContext();
      return false;
    }
    if (!ImGui_ImplDX9_Init(device)) {
      ImGui_ImplWin32_Shutdown();
      ImGui::DestroyContext();
      return false;
    }

    m_hwnd = hwnd;
    m_initialized = true;
    return true;
  }

  auto imgui_renderer::shutdown() -> void {
    if (!m_initialized) {
      return;
    }

    ImGui_ImplDX9_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    s_native_ui_font = nullptr;
    s_native_font_data.clear();

    m_initialized = false;
    m_hwnd = nullptr;
  }

  auto imgui_renderer::is_initialized() const -> bool {
    return m_initialized;
  }

  auto imgui_renderer::rebind_hwnd(HWND new_hwnd) -> void {
    if (!m_initialized || !new_hwnd || new_hwnd == m_hwnd) {
      return;
    }

    const HWND old_hwnd = m_hwnd;
    ImGui_ImplWin32_Shutdown();
    ImGui_ImplWin32_Init(new_hwnd);
    m_hwnd = new_hwnd;
    log_msg("[imgui_renderer] rebound hwnd %p -> %p", old_hwnd, new_hwnd);
  }

  auto imgui_renderer::on_device_lost() -> void {
    if (!m_initialized) {
      return;
    }
    ImGui_ImplDX9_InvalidateDeviceObjects();
  }

  auto imgui_renderer::on_device_restored() -> void {
    if (!m_initialized) {
      return;
    }
    ImGui_ImplDX9_CreateDeviceObjects();
  }

  auto imgui_renderer::begin_frame() -> void {
    if (!m_initialized) {
      return;
    }
    ImGui_ImplDX9_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
  }

  auto imgui_renderer::end_frame() -> void {
    if (!m_initialized) {
      return;
    }
    ImGui::EndFrame();
    ImGui::Render();

    ImDrawData *draw_data = ImGui::GetDrawData();
    if (draw_data == nullptr || draw_data->TotalVtxCount <= 0) {
      return;
    }
    if (draw_data->DisplaySize.x <= 0.0f || draw_data->DisplaySize.y <= 0.0f) {
      return;
    }
    ImGui_ImplDX9_RenderDrawData(draw_data);
  }

  auto imgui_renderer::hwnd() const -> HWND {
    return m_hwnd;
  }
} // namespace ext_client::render
