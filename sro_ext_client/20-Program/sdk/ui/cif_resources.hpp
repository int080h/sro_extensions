#pragma once
#include "sdk/types/cgwnd_create_rect.hpp"
#include <algorithm>
#include <string>
#include <string_view>

// Shared native/ImGui resource rules, verified against the v234 client.
namespace ext_client::native_ui {
  namespace resources {
    inline constexpr char main_frame[] = "interface\\frame\\mframe_wnd_";
    inline constexpr char background[] = "interface\\ifcommon\\bg_tile\\com_bg_tile_a.ddj";
    inline constexpr char panel[] = "interface\\ifcommon\\bg_tile\\com_bg_tile_b.ddj";
    inline constexpr char button[] = "interface\\system\\sys_button.ddj";
    inline constexpr char close[] = "interface\\ifcommon\\com_windowclose.ddj";
    inline constexpr char checkbox_off[] = "interface\\ifcommon\\com_checkbutton_off.ddj";
    // Verified in the deployed Media.pk2 resinfo/ifcheckbox.txt.
    inline constexpr char checkbox_on[] = "interface\\ifcommon\\com_checkbutton_on.ddj";
    inline constexpr char tab_on[] = "interface\\ifcommon\\com_tab_on.ddj";
    inline constexpr char tab_off[] = "interface\\ifcommon\\com_tab_off.ddj";
  }
  enum class button_state { normal, focus, pressed, disabled };
  // CIFButton::SetTexture (733320) derives separate DDJs; never atlas-crop by
  // aspect ratio. A missing variant must fall back to the complete base image.
  inline auto button_state_path(std::string_view base, button_state state) -> std::string {
    if (!base.ends_with(".ddj")) return {};
    const std::string_view suffix = state == button_state::focus ? "_focus" :
      state == button_state::pressed ? "_press" : state == button_state::disabled ? "_disable" : "";
    if (suffix.empty()) return std::string(base);
    auto stem = base.substr(0, base.size() - 4);
    if (stem.ends_with(suffix)) return std::string(base);
    return std::string(stem) + std::string(suffix) + ".ddj";
  }
  // CIFMainFrame::OnCreate (90DD80): native stock chrome. Body fill belongs to
  // our builder; CIFFrame itself supplies only the eight border pieces.
  struct main_frame_metrics {
    static constexpr int caption_id = 0, drag_id = 1, close_id = 2;
    static constexpr int caption_left = 10, caption_top = 12, caption_height = 12;
    static constexpr int caption_width_reduction = 21;
    static constexpr int drag_height = 34, drag_right_exclusion = 32;
    static constexpr int close_right = 26, close_top = 10, close_size = 16;
    static constexpr int body_inset = 8, body_top = 34, body_bottom = 8;
    static auto caption(int width) -> cgwnd_create_rect {
      return {caption_left, caption_top, (std::max)(1, width - caption_width_reduction), caption_height};
    }
    static auto drag(int width, int height = drag_height, int right = drag_right_exclusion) -> cgwnd_create_rect {
      return {caption_left, 0, (std::max)(1, width - caption_left - right), height};
    }
    static auto close(int width) -> cgwnd_create_rect {
      return {width - close_right, close_top, close_size, close_size};
    }
    static auto body(int width, int height) -> cgwnd_create_rect {
      return {body_inset, body_top, (std::max)(1, width - 2 * body_inset),
              (std::max)(1, height - body_top - body_bottom)};
    }
  };
}
