#include "pch.hpp"
#include "render/skill_grid.hpp"
#include "render/game_ui_skin.hpp"
#include "sdk/ui/cif_resources.hpp"
#include <imgui_internal.h>
#include "render/item_icon_renderer.hpp"
#include "render/item_tooltip_renderer.hpp"
#include "render/tooltip_style.hpp"
#include "render/imgui_renderer.hpp"
#include "sdk/ui/cui_string_manager.hpp"
#include "utils/string.hpp"
#include "utils/memory.hpp"

#include <cmath>

namespace ext_client::render::ui_skin {
  auto apply_game_style(ImGuiStyle& style) -> void {
    ImGui::StyleColorsDark(&style);
    style.WindowPadding = ImVec2(12,10);
    style.FramePadding = ImVec2(6,3);
    style.ItemSpacing = ImVec2(8,6);
    style.ItemInnerSpacing = ImVec2(6,4);
    style.WindowRounding = style.ChildRounding = style.FrameRounding = 0;
    style.PopupRounding = style.ScrollbarRounding = style.GrabRounding = style.TabRounding = 0;
    style.FrameBorderSize = 1;
    style.ScrollbarSize = 14;
    style.DisabledAlpha = 0.5f;
    auto* colors = style.Colors;
    const ImVec4 brass(0.48f,0.42f,0.27f,1);
    const ImVec4 light_brass(0.65f,0.57f,0.36f,1);
    const ImVec4 dark(0.10f,0.10f,0.10f,1);
    colors[ImGuiCol_Text] = ImVec4(0.92f,0.92f,0.90f,1);
    colors[ImGuiCol_TextDisabled] = ImVec4(0.60f,0.60f,0.58f,1);
    colors[ImGuiCol_WindowBg] = colors[ImGuiCol_PopupBg] = dark;
    colors[ImGuiCol_ChildBg] = ImVec4(0.15f,0.15f,0.15f,1);
    colors[ImGuiCol_Border] = ImVec4(0.40f,0.38f,0.29f,1);
    colors[ImGuiCol_FrameBg] = ImVec4(0.07f,0.07f,0.07f,1);
    colors[ImGuiCol_FrameBgHovered] = colors[ImGuiCol_FrameBgActive] = ImVec4(0.20f,0.19f,0.16f,1);
    colors[ImGuiCol_Button] = colors[ImGuiCol_Header] = colors[ImGuiCol_TabSelected] = brass;
    colors[ImGuiCol_ButtonHovered] = colors[ImGuiCol_HeaderHovered] = colors[ImGuiCol_TabHovered] = light_brass;
    colors[ImGuiCol_ButtonActive] = colors[ImGuiCol_HeaderActive] = ImVec4(0.33f,0.29f,0.20f,1);
    colors[ImGuiCol_Tab] = dark;
    colors[ImGuiCol_CheckMark] = ImVec4(0.92f,0.27f,0.18f,1);
    colors[ImGuiCol_SliderGrab] = brass;
    colors[ImGuiCol_SliderGrabActive] = colors[ImGuiCol_SeparatorHovered] = light_brass;
    colors[ImGuiCol_Separator] = colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.34f,0.32f,0.26f,1);
    colors[ImGuiCol_ScrollbarGrabHovered] = brass;
    colors[ImGuiCol_ScrollbarGrabActive] = light_brass;
    colors[ImGuiCol_TextSelectedBg] = ImVec4(0.48f,0.42f,0.27f,0.6f);
    colors[ImGuiCol_NavHighlight] = light_brass;
  }

  // =========================================================================
  // Texture path constants (confirmed from client binary strings)
  // =========================================================================
  namespace {
    inline constexpr char k_tab_on[]        = "interface\\ifcommon\\com_tab_on.ddj";
    inline constexpr char k_tab_off[]       = "interface\\ifcommon\\com_tab_off.ddj";
    inline constexpr auto& k_button = ext_client::native_ui::resources::button;
    inline constexpr char k_close[]         = "interface\\ifcommon\\com_windowclose.ddj";

    inline constexpr char k_gage_red[]      = "interface\\ifcommon\\com_fatigue_gage_red.ddj";
    inline constexpr char k_gage_skyblue[]  = "interface\\ifcommon\\com_fatigue_gage_skyblue.ddj";
    inline constexpr char k_gage_green[]    = "interface\\ifcommon\\com_green_grad_gage.ddj";
    inline constexpr char k_gage_orange[]   = "interface\\ifcommon\\com_orange_grad_gage.ddj";
    inline constexpr char k_gage_yellow[]   = "interface\\ifcommon\\com_fatigue_gage_yellow.ddj";
    inline constexpr char k_gage_purple[]   = "interface\\ifcommon\\com_fatigue_gage_puple.ddj";
    inline constexpr char k_gage_gray[]     = "interface\\ifcommon\\com_fatigue_gage_gray.ddj";

    inline constexpr char k_avatar_prefix[] = "interface\\ifcommon\\com_re_avatar0";
    inline constexpr char k_avatar_suffix[] = "_r.ddj";

    auto equip_slot_texture_path(equip_slot_kind kind) -> const char* {
      switch (kind) {
        case equip_slot_kind::weapon:        return "interface\\equipment\\equip_slot_weapon.ddj";
        case equip_slot_kind::shield:        return "interface\\equipment\\equip_slot_shield.ddj";
        case equip_slot_kind::helm:          return "interface\\equipment\\equip_slot_helm.ddj";
        case equip_slot_kind::mail:          return "interface\\equipment\\equip_slot_mail.ddj";
        case equip_slot_kind::shoulderguard: return "interface\\equipment\\equip_slot_shoulderguard.ddj";
        case equip_slot_kind::gauntlet:      return "interface\\equipment\\equip_slot_gauntlet.ddj";
        case equip_slot_kind::pants:         return "interface\\equipment\\equip_slot_pants.ddj";
        case equip_slot_kind::boots:         return "interface\\equipment\\equip_slot_boots.ddj";
        case equip_slot_kind::earring:       return "interface\\equipment\\equip_slot_earring.ddj";
        case equip_slot_kind::necklace:      return "interface\\equipment\\equip_slot_necklace.ddj";
        case equip_slot_kind::ring_l:        return "interface\\equipment\\equip_slot_l_ring.ddj";
        case equip_slot_kind::ring_r:        return "interface\\equipment\\equip_slot_r_ring.ddj";
        case equip_slot_kind::specialdress:  return "interface\\equipment\\equip_slot_specialdress.ddj";
        case equip_slot_kind::none:          return nullptr;
      }
      return nullptr;
    }

    auto gauge_texture_path(gauge_color color) -> const char* {
      switch (color) {
        case gauge_color::red:     return k_gage_red;
        case gauge_color::skyblue: return k_gage_skyblue;
        case gauge_color::green:   return k_gage_green;
        case gauge_color::orange:  return k_gage_orange;
        case gauge_color::yellow:  return k_gage_yellow;
        case gauge_color::purple:  return k_gage_purple;
        case gauge_color::gray:    return k_gage_gray;
      }
      return k_gage_gray;
    }

    auto gauge_fallback_color(gauge_color color) -> ImU32 {
      switch (color) {
        case gauge_color::red:     return IM_COL32(202, 44, 52, 255);
        case gauge_color::skyblue: return IM_COL32(58, 158, 228, 255);
        case gauge_color::green:   return IM_COL32(58, 178, 80, 255);
        case gauge_color::orange:  return IM_COL32(228, 138, 42, 255);
        case gauge_color::yellow:  return IM_COL32(228, 198, 62, 255);
        case gauge_color::purple:  return IM_COL32(148, 72, 200, 255);
        case gauge_color::gray:    return IM_COL32(110, 110, 122, 255);
      }
      return IM_COL32(110, 110, 122, 255);
    }

    // CIF UI DDJs are complete images. State variants are separate resources.
    auto draw_ui_texture(IDirect3DTexture9* tex, const ImVec2& p0, const ImVec2& p1, int = 0) -> void {
      if (tex) ImGui::GetWindowDrawList()->AddImage(reinterpret_cast<ImTextureID>(tex), p0, p1,
        ImVec2(), ImVec2(1, 1), ImGui::GetColorU32(IM_COL32_WHITE));
    }
    auto state_texture(const char* base, ext_client::native_ui::button_state state) -> IDirect3DTexture9* {
      const auto path = ext_client::native_ui::button_state_path(base, state);
      auto* texture = path.empty() ? nullptr : ui_texture(path.c_str());
      return texture ? texture : ui_texture(base);
    }
    auto draw_outlined_text(ImDrawList* dl, const ImVec2& pos, ImU32 color, const char* text) -> void {
      dl->AddText(ImVec2(pos.x + 1.0f, pos.y + 1.0f), palette::text_shadow, text);
      dl->AddText(pos, color, text);
    }

    // Icon + animated edges + badges, drawn inside an existing slot frame.
    auto draw_item_contents(const sdk::game::item_tooltip_data& data, const ImVec2& p0, const ImVec2& p1, bool native_badges = false) -> void {
      ImDrawList* dl = ImGui::GetWindowDrawList();

      auto* icon_tex = !data.icon_path.empty() ? ext_client::render::get_texture(data.icon_path) : nullptr;
      if (icon_tex) {
        dl->AddImage(reinterpret_cast<ImTextureID>(icon_tex),
                     ImVec2(p0.x + 2.0f, p0.y + 2.0f), ImVec2(p1.x - 2.0f, p1.y - 2.0f), ImVec2(), ImVec2(1, 1), ImGui::GetColorU32(IM_COL32_WHITE));
      }

      const bool animate_devil = data.is_devil_spirit && data.is_devil_spirit_active && !data.is_expired;
      if (data.is_sox) {
        auto* sox_tex = ext_client::render::get_sox_edge_texture();
        if (sox_tex) {
          ImVec2 uv0{}, uv1{};
          ext_client::render::get_sox_uvs(ext_client::render::calculate_sox_frame(data.opt_level), uv0, uv1);
          dl->AddImage(reinterpret_cast<ImTextureID>(sox_tex), p0, p1, uv0, uv1, ImGui::GetColorU32(IM_COL32_WHITE));
        }
      }
      if (animate_devil) {
        auto* nasrun_tex = ext_client::render::get_nasrun_edge_texture();
        if (nasrun_tex) {
          ImVec2 uv0{}, uv1{};
          ext_client::render::get_nasrun_uvs(ext_client::render::calculate_nasrun_frame(data.opt_level), uv0, uv1);
          dl->AddImage(reinterpret_cast<ImTextureID>(nasrun_tex), p0, p1, uv0, uv1, ImGui::GetColorU32(IM_COL32_WHITE));
        }
      }

      if (data.opt_level > 0 && !native_badges) {
        char opt_buf[16];
        std::snprintf(opt_buf, sizeof(opt_buf), "+%u", data.opt_level);
        const ImVec2 opt_pos(p0.x + 2.0f, p0.y + 1.0f);
        draw_outlined_text(dl, opt_pos, IM_COL32(255, 220, 60, 255), opt_buf);
      }
      if (data.stack_count > 1) {
        char cnt_buf[16];
        std::snprintf(cnt_buf, sizeof(cnt_buf), "%u", data.stack_count);
        if (native_badges) {
          const ImVec2 pos(std::floor(p0.x + 2), std::floor(p0.y + 1));
          dl->AddText(ImGui::GetFont(), 11.0f, ImVec2(pos.x + 1, pos.y + 1), IM_COL32(0,0,0,230), cnt_buf);
          dl->AddText(ImGui::GetFont(), 11.0f, pos, ImGui::GetColorU32(IM_COL32_WHITE), cnt_buf);
        } else {
          const ImVec2 text_sz = ImGui::CalcTextSize(cnt_buf);
          const ImVec2 cnt_pos(p1.x - text_sz.x - 2.0f, p1.y - text_sz.y - 1.0f);
          draw_outlined_text(dl, cnt_pos, IM_COL32(255,255,255,255), cnt_buf);
        }
      }
    }

    // Shared interactive slot footer: hit-test button, hover border, tooltip.
    auto slot_hit_test(const char* str_id, const ImVec2& p0, const ImVec2& p1,
                       const sdk::game::item_tooltip_data* data) -> bool {
      ImGui::SetCursorScreenPos(p0);
      const bool clicked = ImGui::InvisibleButton(str_id, ImVec2(p1.x - p0.x, p1.y - p0.y));
      if (ImGui::IsItemHovered()) {
        ImGui::GetWindowDrawList()->AddRect(p0, p1, IM_COL32(255, 216, 108, 235), 2.0f, 0, 1.5f);
        if (data) {
          ext_client::render::render_item_tooltip_from_data(*data);
        }
      }
      return clicked;
    }

    auto draw_generic_slot_frame(const ImVec2& p0, const ImVec2& p1) -> void {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(p0, p1, IM_COL32(12, 16, 24, 235), 2.0f);
      dl->AddRect(p0, p1, palette::border_gold_dim, 2.0f);
      dl->AddRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), IM_COL32(0, 0, 0, 160), 1.0f);
    }

    // -------------------------------------------------------------------
    // Native window frame (CIFFrame). The engine composes the resinfo DDJ
    // prefix with the eight piece names "left_up / mid_up / right_up /
    // left_side / right_side / left_down / mid_down / right_down" + ".ddj"
    // (client sub_411880). Standard windows use "interface\frame\mframe_wnd_".
    // -------------------------------------------------------------------
    inline constexpr char k_frame_prefixes[][48] = {
      "interface\\messagebox\\msgbox2_window_", // ornate gold-trim frame (used by the native inventory / message windows)
      "interface\\frame\\mframe_wnd_",          // standard modern window frame
      "interface\\equipment\\equip_window_",    // equipment window frame
    };

    struct tex_dims {
      float w = 0.0f;
      float h = 0.0f;
    };

    auto tex_dims_of(IDirect3DTexture9* tex) -> tex_dims {
      if (!tex || !ext_client::utils::memory::is_valid_ptr(tex)) {
        return {};
      }
      D3DSURFACE_DESC desc{};
      if (SUCCEEDED(tex->GetLevelDesc(0, &desc))) {
        return {static_cast<float>(desc.Width), static_cast<float>(desc.Height)};
      }
      return {};
    }

    struct frame_pieces {
      IDirect3DTexture9* lu{};
      IDirect3DTexture9* mu{};
      IDirect3DTexture9* ru{};
      IDirect3DTexture9* ls{};
      IDirect3DTexture9* rs{};
      IDirect3DTexture9* ld{};
      IDirect3DTexture9* md{};
      IDirect3DTexture9* rd{};
      bool complete() const { return lu && mu && ru && ls && rs && ld && md && rd; }
    };

    auto load_window_frame() -> frame_pieces {
      char path[96];
      for (const auto* prefix : k_frame_prefixes) {
        auto piece = [&](const char* name) -> IDirect3DTexture9* {
          std::snprintf(path, sizeof(path), "%s%s.ddj", prefix, name);
          return ui_texture(path);
        };
        frame_pieces p{
          piece("left_up"), piece("mid_up"), piece("right_up"),
          piece("left_side"), piece("right_side"),
          piece("left_down"), piece("mid_down"), piece("right_down")
        };
        if (p.complete()) {
          return p;
        }
      }
      return {};
    }

    // Draws the eight native frame pieces into (w0, w1). Corners keep their
    // native size, edges stretch between them (same layout the engine uses).
    // Returns the height of the top (title) strip, or 0.0f when unavailable.
    auto draw_window_frame(const ImVec2& w0, const ImVec2& w1) -> float {
      const frame_pieces p = load_window_frame();
      if (!p.complete()) {
        return 0.0f;
      }

      ImDrawList* dl = ImGui::GetWindowDrawList();
      const auto lu = tex_dims_of(p.lu);
      const auto mu = tex_dims_of(p.mu);
      const auto ru = tex_dims_of(p.ru);
      const auto ls = tex_dims_of(p.ls);
      const auto rs = tex_dims_of(p.rs);
      const auto ld = tex_dims_of(p.ld);
      const auto md = tex_dims_of(p.md);
      const auto rd = tex_dims_of(p.rd);
      if (lu.w <= 0.0f || mu.h <= 0.0f || ld.h <= 0.0f) {
        return 0.0f;
      }

      const float win_w = w1.x - w0.x;
      const float win_h = w1.y - w0.y;

      // Shrink the patch if the window is smaller than the art allows.
      float scale = 1.0f;
      const float need_w = ls.w + rs.w + 64.0f;
      const float need_h = lu.h + ld.h + 48.0f;
      if (need_w > win_w) {
        scale = std::min(scale, win_w / need_w);
      }
      if (need_h > win_h) {
        scale = std::min(scale, win_h / need_h);
      }

      const float lu_w = lu.w * scale, lu_h = lu.h * scale;
      const float ru_w = ru.w * scale, ru_h = ru.h * scale;
      const float ld_w = ld.w * scale, ld_h = ld.h * scale;
      const float rd_w = rd.w * scale, rd_h = rd.h * scale;
      const float mu_h = mu.h * scale;
      const float md_h = md.h * scale;
      const float ls_w = ls.w * scale;
      const float rs_w = rs.w * scale;

      // Top corners + title strip
      draw_ui_texture(p.lu, ImVec2(w0.x, w0.y), ImVec2(w0.x + lu_w, w0.y + lu_h), 0);
      draw_ui_texture(p.ru, ImVec2(w1.x - ru_w, w0.y), ImVec2(w1.x, w0.y + ru_h), 0);
      if (mu_h > 0.0f && ru_w > 0.0f) {
        draw_ui_texture(p.mu, ImVec2(w0.x + lu_w, w0.y), ImVec2(w1.x - ru_w, w0.y + mu_h), 0);
      }
      // Bottom corners + bottom strip
      draw_ui_texture(p.ld, ImVec2(w0.x, w1.y - ld_h), ImVec2(w0.x + ld_w, w1.y), 0);
      draw_ui_texture(p.rd, ImVec2(w1.x - rd_w, w1.y - rd_h), ImVec2(w1.x, w1.y), 0);
      if (md_h > 0.0f && rd_w > 0.0f) {
        draw_ui_texture(p.md, ImVec2(w0.x + ld_w, w1.y - md_h), ImVec2(w1.x - rd_w, w1.y), 0);
      }
      // Side edges
      if (ls_w > 0.0f) {
        draw_ui_texture(p.ls, ImVec2(w0.x, w0.y + lu_h), ImVec2(w0.x + ls_w, w1.y - ld_h), 0);
      }
      if (rs_w > 0.0f) {
        draw_ui_texture(p.rs, ImVec2(w1.x - rs_w, w0.y + ru_h), ImVec2(w1.x, w1.y - rd_h), 0);
      }

      return mu_h;
    }

    // These DDJs are single images, including rectangular frame pieces.
    // Aspect ratio cannot distinguish a frame edge from a button state strip.
    auto native_image(const char* path, const ImVec2& pos, const ImVec2& size = ImVec2()) -> void {
      if (auto* tex = ui_texture(path)) {
        const auto dims = tex_dims_of(tex);
        ImGui::GetWindowDrawList()->AddImage(reinterpret_cast<ImTextureID>(tex), pos,
          ImVec2(pos.x + (size.x > 0 ? size.x : dims.w), pos.y + (size.y > 0 ? size.y : dims.h)),
          ImVec2(), ImVec2(1, 1), ImGui::GetColorU32(IM_COL32_WHITE));
      }
    }

    auto native_tile(const char* path, const ImVec2& pos, const ImVec2& size) -> void {
      auto* tex = ui_texture(path);
      const auto dims = tex_dims_of(tex);
      auto* dl = ImGui::GetWindowDrawList();
      if (!tex || dims.w <= 0 || dims.h <= 0) {
        dl->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(35, 35, 35, 255));
        return;
      }
      for (float y = 0; y < size.y; y += dims.h) {
        for (float x = 0; x < size.x; x += dims.w) {
          const float w = std::min(dims.w, size.x - x), h = std::min(dims.h, size.y - y);
          dl->AddImage(reinterpret_cast<ImTextureID>(tex), ImVec2(pos.x + x, pos.y + y),
            ImVec2(pos.x + x + w, pos.y + y + h), ImVec2(), ImVec2(w / dims.w, h / dims.h), ImGui::GetColorU32(IM_COL32_WHITE));
        }
      }
    }

    auto native_frame(const char* prefix, const ImVec2& pos, const ImVec2& size) -> void {
      auto path = [&](const char* suffix) { return std::string(prefix) + suffix + ".ddj"; };
      const auto lu = tex_dims_of(ui_texture(path("left_up").c_str()));
      const auto ru = tex_dims_of(ui_texture(path("right_up").c_str()));
      const auto ld = tex_dims_of(ui_texture(path("left_down").c_str()));
      const auto rd = tex_dims_of(ui_texture(path("right_down").c_str()));
      auto piece = [&](const char* suffix, float x, float y) {
        native_image(path(suffix).c_str(), ImVec2(pos.x + x, pos.y + y));
      };
      piece("left_up", 0, 0); piece("right_up", size.x - ru.w, 0);
      piece("left_down", 0, size.y - ld.h); piece("right_down", size.x - rd.w, size.y - rd.h);
      // Repeat the source pixels instead of stretching stone and bevel detail.
      native_tile(path("mid_up").c_str(), ImVec2(pos.x + lu.w, pos.y), ImVec2(size.x - lu.w - ru.w, lu.h));
      native_tile(path("mid_down").c_str(), ImVec2(pos.x + ld.w, pos.y + size.y - ld.h), ImVec2(size.x - ld.w - rd.w, ld.h));
      native_tile(path("left_side").c_str(), ImVec2(pos.x, pos.y + lu.h), ImVec2(lu.w, size.y - lu.h - ld.h));
      native_tile(path("right_side").c_str(), ImVec2(pos.x + size.x - ru.w, pos.y + ru.h), ImVec2(ru.w, size.y - ru.h - rd.h));
    }

  } // namespace

  // =========================================================================
  // Slot art mapping
  // =========================================================================
  // Engine equipment order (cic_player::equipment_slot_name_loc and the native
  // window layout in resinfo/ifequipment.txt):
  //   0=Head 1=Breast 2=Shoulder 3=Hand 4=Leg 5=Foot 6=Weapon 7=Shield
  //   8=Job Dress 9=Earring 10=Necklace 11=Ring L 12=Ring R
  auto equip_slot_kind_from_index(std::uint8_t equipment_slot) -> equip_slot_kind {
    switch (equipment_slot) {
      case 0:  return equip_slot_kind::helm;
      case 1:  return equip_slot_kind::mail;
      case 2:  return equip_slot_kind::shoulderguard;
      case 3:  return equip_slot_kind::gauntlet;
      case 4:  return equip_slot_kind::pants;
      case 5:  return equip_slot_kind::boots;
      case 6:  return equip_slot_kind::weapon;
      case 7:  return equip_slot_kind::shield;
      case 8:  return equip_slot_kind::specialdress;
      case 9:  return equip_slot_kind::earring;
      case 10: return equip_slot_kind::necklace;
      case 11: return equip_slot_kind::ring_l;
      case 12: return equip_slot_kind::ring_r;
      default: return equip_slot_kind::none;
    }
  }

  // Visual slots (cic_user::visual_slot_name_loc): same armor-first order,
  // 8 = avatar dress.
  auto visual_slot_kind_from_index(std::uint8_t visual_slot) -> equip_slot_kind {
    switch (visual_slot) {
      case 0:  return equip_slot_kind::helm;
      case 1:  return equip_slot_kind::mail;
      case 2:  return equip_slot_kind::shoulderguard;
      case 3:  return equip_slot_kind::gauntlet;
      case 4:  return equip_slot_kind::pants;
      case 5:  return equip_slot_kind::boots;
      case 6:  return equip_slot_kind::weapon;
      case 7:  return equip_slot_kind::shield;
      case 8:  return equip_slot_kind::specialdress;
      default: return equip_slot_kind::none;
    }
  }

  // =========================================================================
  // Textures
  // =========================================================================
  auto ui_texture(const char* ddj_path) -> IDirect3DTexture9* {
    if (!ddj_path) {
      return nullptr;
    }
    return ext_client::render::get_texture(ddj_path);
  }

  // =========================================================================
  // Window chrome
  // =========================================================================
  namespace {
    // Tracks whether begin_game_window opened the fixed content child, so
    // end_game_window only ends what was actually begun.
    struct window_scope { bool content = false; bool font = false; };
    std::vector<window_scope> s_windows;
  }

  auto begin_game_window(const char* str_id,
                         const std::string& title,
                         bool* open,
                         const ImVec2& default_size,
                         const ImVec2& size_min,
                         const ImVec2& size_max,
                         bool native_character) -> bool {
    constexpr float k_title_h = 26.0f;
    const float k_close_sz = native_character ? 16.0f : 18.0f;

    ImGui::SetNextWindowSize(default_size, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(size_min, size_max);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 10.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    s_windows.push_back({false, native_character});
    if (s_windows.back().font) ImGui::PushFont(ext_client::render::native_ui_font());

    const bool visible = ImGui::Begin(str_id, nullptr,
                                      ImGuiWindowFlags_NoTitleBar |
                                      ImGuiWindowFlags_NoCollapse |
                                      ImGuiWindowFlags_NoMove |
                                      ImGuiWindowFlags_NoBackground |
                                      ((size_min.x == size_max.x && size_min.y == size_max.y) ? ImGuiWindowFlags_NoResize : 0));

    if (visible) {
      ImDrawList* dl = ImGui::GetWindowDrawList();
      ImVec2 w0 = ImGui::GetWindowPos();
      const float win_w = ImGui::GetWindowWidth();
      const float win_h = ImGui::GetWindowHeight();
      // Native caption hit area excludes the close button. Body clicks never
      // move the window; ImGui owns capture/release and occlusion checks.
      const auto drag = ext_client::native_ui::main_frame_metrics::drag(static_cast<int>(win_w));
      ImGui::SetCursorScreenPos(ImVec2(w0.x + drag.x, w0.y + drag.y));
      ImGui::InvisibleButton("##cif_drag_area", ImVec2(static_cast<float>(drag.width), static_cast<float>(drag.height)));
      if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        const auto delta = ImGui::GetIO().MouseDelta;
        w0 = ImVec2(w0.x + delta.x, w0.y + delta.y);
        ImGui::SetWindowPos(w0);
      }
      const ImVec2 w1(w0.x + win_w, w0.y + win_h);

      // Native frame corners contain real transparency. Do not put an opaque
      // rectangle behind their silhouette.
      if (!native_character)
        dl->AddRectFilledMultiColor(w0, w1, palette::panel_bg_top, palette::panel_bg_top,
                                    palette::panel_bg_bottom, palette::panel_bg_bottom);

      // Native 9-patch frame (interface\frame\mframe_wnd_*); vector chrome
      // fallback when the frame pieces are unavailable.
      float title_h = 0;
      if (native_character) {
        const auto body = ext_client::native_ui::main_frame_metrics::body(static_cast<int>(win_w), static_cast<int>(win_h));
        native_tile(ext_client::native_ui::resources::background,
                    ImVec2(w0.x + body.x, w0.y + body.y), ImVec2(static_cast<float>(body.width), static_cast<float>(body.height)));
        native_frame(ext_client::native_ui::resources::main_frame, w0, ImVec2(win_w, win_h));
        // The 68px top DDJ also contains background below the 32px title.
        // The input drag zone is 34px; retain the inspector's 32px visual
        // caption strip so existing archive-derived content offsets stay put.
        title_h = 32.0f;
      } else {
        title_h = draw_window_frame(w0, w1);
      }
      const bool native_frame = title_h > 0.0f;
      if (native_frame) {
        title_h = std::max(title_h, 20.0f);
      } else {
        // Double gold border: outer bright, inner dim
        dl->AddRect(w0, ImVec2(w1.x - 1.0f, w1.y - 1.0f), palette::border_gold, 0.0f, 0, 2.0f);
        dl->AddRect(ImVec2(w0.x + 3.0f, w0.y + 3.0f), ImVec2(w1.x - 3.0f, w1.y - 3.0f), palette::border_inner, 0.0f, 0, 1.0f);

        // Title bar strip
        const ImVec2 tb1(w1.x, w0.y + k_title_h);
        dl->AddRectFilledMultiColor(w0, tb1, IM_COL32(38, 44, 58, 250), IM_COL32(38, 44, 58, 250), IM_COL32(24, 28, 38, 250), IM_COL32(24, 28, 38, 250));
        dl->AddLine(ImVec2(w0.x + 2.0f, tb1.y), ImVec2(w1.x - 2.0f, tb1.y), palette::border_gold, 1.0f);
        title_h = k_title_h;
      }

      // Clip complete UTF-8 text instead of trimming arbitrary bytes from it.
      const float font_h = ImGui::GetFontSize();
      const ImVec2 tpos((std::max)(w0.x + 10, w0.x + (win_w - ImGui::CalcTextSize(title.c_str()).x) * 0.5f),
                        std::floor(w0.y + (native_character ? ext_client::native_ui::main_frame_metrics::caption_top : (title_h - font_h) * 0.5f)));
      dl->PushClipRect(ImVec2(w0.x+10,w0.y), ImVec2(w1.x-36,w0.y+title_h), true);
      draw_outlined_text(dl, tpos, native_character ? IM_COL32_WHITE : palette::title_text, title.c_str());
      dl->PopClipRect();

      // Close button (textured, hover/press states), top-right in the strip
      const ImVec2 cb0(native_character ? w1.x - ext_client::native_ui::main_frame_metrics::close_right : w1.x - k_close_sz - 7.0f,
                      w0.y + (native_character ? ext_client::native_ui::main_frame_metrics::close_top : (title_h - k_close_sz) * 0.5f));
      const ImVec2 cb1(cb0.x + k_close_sz, cb0.y + k_close_sz);
      ImGui::SetCursorScreenPos(cb0);
      if (ImGui::InvisibleButton("##skin_close", ImVec2(k_close_sz, k_close_sz)) && open) {
        *open = false;
      }
      const bool cb_hover = ImGui::IsItemHovered();
      const bool cb_down = cb_hover && ImGui::IsItemActive();
      auto* close_tex = state_texture(k_close, cb_down ? ext_client::native_ui::button_state::pressed : ext_client::native_ui::button_state::normal);
      if (close_tex) {
        if (native_character) dl->AddImage(reinterpret_cast<ImTextureID>(close_tex), cb0, cb1);
        else draw_ui_texture(close_tex, cb0, cb1, cb_hover ? 1 : 0);
      } else {
        const ImU32 cb_col = cb_hover ? IM_COL32(220, 90, 80, 255) : palette::label_text;
        dl->AddCircleFilled(ImVec2((cb0.x + cb1.x) * 0.5f, (cb0.y + cb1.y) * 0.5f), 8.0f, IM_COL32(30, 34, 44, 240));
        const float cx = (cb0.x + cb1.x) * 0.5f;
        const float cy = (cb0.y + cb1.y) * 0.5f;
        dl->AddLine(ImVec2(cx - 4.0f, cy - 4.0f), ImVec2(cx + 4.0f, cy + 4.0f), cb_col, 1.6f);
        dl->AddLine(ImVec2(cx - 4.0f, cy + 4.0f), ImVec2(cx + 4.0f, cy - 4.0f), cb_col, 1.6f);
      }

      // Fixed content region below the title bar (own scrollbar)
      const float inset = native_character ? 13.0f : 12.0f;
      ImGui::SetCursorScreenPos(ImVec2(w0.x + inset, w0.y + title_h + 6.0f));
      ImGui::BeginChild("##skin_content", ImVec2(win_w - inset * 2, win_h - title_h - (native_character ? 26.0f : 14.0f)),
                        ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
      s_windows.back().content = true;
    }

    return visible;
  }

  auto end_game_window() -> void {
    const auto scope = s_windows.back();
    s_windows.pop_back();
    if (scope.content) {
      ImGui::EndChild();
    }
    ImGui::End();
    if (scope.font) ImGui::PopFont();
    ImGui::PopStyleVar(3);
  }

  // =========================================================================
  // Primitives
  // =========================================================================
  namespace {
    auto native_caption(const std::string& text, const ImVec2& pos, const ImVec2& size,
                         ImU32 color = IM_COL32_WHITE, int align = 0) -> void {
      const auto measured = ImGui::CalcTextSize(text.c_str());
      const float x = align == 1 ? (size.x - measured.x) * 0.5f : align == 2 ? size.x - measured.x : 0;
      auto* dl = ImGui::GetWindowDrawList();
      dl->PushClipRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), true);
      draw_outlined_text(dl, ImVec2(std::floor(pos.x + x), std::floor(pos.y + (size.y - measured.y) * 0.5f)),
                         ImGui::GetColorU32(color), text.c_str());
      dl->PopClipRect();
    }

    auto native_button(const char* id, const char* path, const ImVec2& pos,
                        const ImVec2& size, const char* label = "") -> bool {
      native_image(path, pos, size);
      ImGui::SetCursorScreenPos(pos);
      const bool clicked = ImGui::InvisibleButton(id, size);
      if (*label) native_caption(label, pos, size, IM_COL32(225, 232, 242, 255), 1);
      if (ImGui::IsItemHovered())
        ImGui::GetWindowDrawList()->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), palette::border_gold);
      return clicked;
    }

    auto mastery_icon_path(std::uint32_t id) -> std::string {
      const char* stem = nullptr;
      switch (id) {
        case 1: case 257: stem = "sword"; break;
        case 2: case 258: stem = "spear"; break;
        case 3: case 259: stem = "bow"; break;
        case 4: case 260: stem = "cold"; break;
        case 5: case 261: stem = "lightning"; break;
        case 6: case 262: stem = "fire"; break;
        case 7: case 263: case 276: stem = "water"; break;
        case 513: stem = "warrior"; break;
        case 514: stem = "wizard"; break;
        case 515: stem = "rog"; break;
        case 516: stem = "warlock"; break;
        case 517: stem = "bard"; break;
        case 518: stem = "cleric"; break;
      }
      if (!stem) return {};
      return std::string(id >= 513 ? "icon\\skillmastery\\europe\\eu_" : "icon\\skillmastery\\china\\mastery_") + stem + ".ddj";
    }

  }

  auto game_inventory_view(const std::vector<std::optional<sdk::game::item_tooltip_data>>& slots,
                           const std::vector<std::optional<sdk::game::item_tooltip_data>>& equipment,
                           std::size_t capacity, std::uint64_t gold, int& page,
                           const std::vector<std::optional<sdk::game::item_tooltip_data>>& avatars,
                           const std::vector<std::optional<sdk::game::item_tooltip_data>>& job_items) -> void {
    const auto origin = ImGui::GetCursorScreenPos();
    auto at = [&](float x, float y) { return ImVec2(origin.x + x, origin.y + y); };
    // ifinventory.txt: 176px bag, four columns and eight rows of 36px cells.
    native_tile("interface\\ifcommon\\bg_tile\\com_bg_tile_d.ddj", at(16, 40), ImVec2(144, 288));
    native_frame("interface\\inventory\\int_window_", at(0, 24), ImVec2(176, 308));
    native_image("interface\\inventory\\int_window_downbox.ddj", at(0, 329));
    native_image("interface\\ifcommon\\com_moneybutton.ddj", at(12, 334));
    ImGui::GetWindowDrawList()->AddRectFilled(at(37,335), at(141,352), IM_COL32(5,7,10,245));
    ImGui::GetWindowDrawList()->AddRect(at(37,335), at(141,352), IM_COL32(76,78,80,255));
    const std::string gold_text = ext_client::utils::string::format_thousands(gold);
    const float gold_size = std::min(13.0f, 101.0f * ImGui::GetFontSize() / ImGui::CalcTextSize(gold_text.c_str()).x);
    const auto gold_width = ImGui::CalcTextSize(gold_text.c_str()).x * gold_size / ImGui::GetFontSize();
    ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), gold_size, at(std::floor(140 - gold_width), 337),
                                      IM_COL32(188,189,255,255), gold_text.c_str());
    native_caption("G..", at(143, 337), ImVec2(24, 15));
    const int pages = std::max(1, static_cast<int>((capacity + 31) / 32));
    page = std::clamp(page, 0, pages - 1);
    const int displayed_page = page;
    for (int i = 0; i < std::min(pages, 2); ++i) {
      ImGui::PushID(i);
      const auto label = "Page " + std::to_string(i + 1);
      if (native_button("##page", i == displayed_page ? k_tab_on : k_tab_off, at(4 + i * 60.0f, 0), ImVec2(60, 24), label.c_str())) page = i;
      ImGui::PopID();
    }
    // Expanded bags retain access to later pages through the native page tab.
    if (pages > 2) {
      if (native_button("##nextpage", k_tab_off, at(124, 0), ImVec2(48, 24), ">")) page = (page + 1) % pages;
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("Page %d / %d", displayed_page + 1, pages);
    }
    for (std::size_t i = 0; i < 32; ++i) {
      const auto cell = at(18 + static_cast<float>(i % 4) * 36, 37 + static_cast<float>(i / 4) * 36);
      const auto end = ImVec2(cell.x + 36, cell.y + 36);
      native_image("interface\\ifcommon\\lattice_window\\com_lattice_right_up.ddj", cell);
      const auto* data = i < slots.size() && slots[i] ? &*slots[i] : nullptr;
      if (data) draw_item_contents(*data, cell, end, true);
      ImGui::PushID(static_cast<int>(i));
      slot_hit_test("##item", cell, end, data);
      if (displayed_page * 32 + i >= capacity)
        ImGui::GetWindowDrawList()->AddRectFilled(cell, end, IM_COL32(0, 0, 0, 150));
      ImGui::PopID();
    }
    // ifequipment.txt positions. Native backgrounds are 40px, weapons 56px;
    // the 32px item icon occupies the inset four (or twelve) pixels.
    native_tile("interface\\ifcommon\\bg_tile\\com_bg_tile_d.ddj", at(198, 12), ImVec2(154, 331));
    native_frame("interface\\equipment\\equip_window_", at(186, 0), ImVec2(178, 355));
    static int equipment_view = 0;
    const ImVec2 normal_positions[] = {{5,86},{141,86},{141,129},{5,129},{5,172},{141,172},
                                      {12,12},{134,12},{141,308},{5,215},{141,215},{5,258},{141,258}};
    const ImVec2 avatar_positions[] = {{5,86},{5,129},{141,129},{141,86},{5,172}};
    const ImVec2 job_positions[] = {{5,86},{5,129},{141,86},{141,129},{5,172},{141,172},
                                   {12,12},{5,215},{141,215},{5,258},{141,258}};
    const char* avatar_art[] = {"helm", "cloth", "pandernt", "plag", "extraneous01"};
    const auto& items = equipment_view == 1 ? avatars : equipment_view == 2 ? job_items : equipment;
    const int count = equipment_view == 1 ? 5 : equipment_view == 2 ? 11 : 13;
    for (int i = 0; i < count; ++i) {
      const auto offset = equipment_view == 1 ? avatar_positions[i] : equipment_view == 2 ? job_positions[i] : normal_positions[i];
      const auto cell = at(186 + offset.x, offset.y);
      const bool weapon = equipment_view != 1 && (i == 6 || (equipment_view == 0 && i == 7));
      const float inset = weapon ? 12.0f : 4.0f;
      const auto kind_index = equipment_view == 2 && i >= 7 ? i + 2 : i;
      const std::string art = equipment_view == 1 ? std::string("interface\\equipment\\equip_slot_") + avatar_art[i] + ".ddj" :
                             equip_slot_texture_path(equip_slot_kind_from_index(static_cast<std::uint8_t>(kind_index)));
      native_image(art.c_str(), ImVec2(cell.x - inset, cell.y - inset));
      const auto* data = static_cast<std::size_t>(i) < items.size() && items[i] ? &*items[i] : nullptr;
      const ImVec2 end(cell.x + 32, cell.y + 32);
      if (data) draw_item_contents(*data, ImVec2(cell.x - 2, cell.y - 2), ImVec2(end.x + 2, end.y + 2), true);
      ImGui::PushID(i + 32);
      slot_hit_test("##equipment", cell, end, data);
      ImGui::PopID();
    }
    const char* cycle_art[] = {"interface\\equipment\\equip_slot_avata_button.ddj",
                               "interface\\equipment\\equip_slot_job_button.ddj",
                               "interface\\equipment\\equip_slot_equipment_button.ddj"};
    const char* cycle_hint[] = {"Show avatar equipment", "Show job equipment", "Show normal equipment"};
    if (native_button("##equipment_view_cycle", cycle_art[equipment_view], at(187,305), ImVec2(40,40)))
      equipment_view = (equipment_view + 1) % 3;
    if (ImGui::IsItemHovered()) {
      begin_detail_tooltip();
      ImGui::TextUnformatted(cycle_hint[equipment_view]);
      end_detail_tooltip();
    }
    // The native animated model is rendered directly by CIFEquipment; it is
    // not a DDJ texture and cannot be copied into this draw list.
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(ImVec2(364, 356));
  }

  auto game_skill_view(const std::vector<native_skill_mastery>& masteries,
                       const std::vector<c_skill_manager::s_skill_details>& skills,
                       std::uint32_t sp, std::uint32_t total_level, std::uint32_t cap,
                       std::uint32_t& active_mastery) -> void {
    const auto origin = ImGui::GetCursorScreenPos();
    auto at = [&](float x, float y) { return ImVec2(origin.x + x, origin.y + y); };
    native_tile("interface\\ifcommon\\bg_tile\\com_bg_tile_d.ddj", at(12, 12), ImVec2(340, 321));
    native_frame("interface\\equipment\\equip_window_", origin, ImVec2(364, 333));
    const native_skill_mastery* selected = nullptr;
    for (const auto& m : masteries) if (m.id == active_mastery) selected = &m;
    if (!selected && !masteries.empty()) { selected = &masteries.front(); active_mastery = selected->id; }
    auto category = [](std::uint32_t id) {
      if (id == 514 || id == 516) return 1;
      if (id == 517 || id == 518) return 2;
      if (id == 1000 || id == 277 || id == 264 || id == 255) return 3;
      if ((id >= 260 && id <= 263) || (id >= 4 && id <= 7) || id == 276) return 1;
      return 0;
    };
    int active_category = selected ? category(selected->id) : 0;
    const bool european = std::any_of(masteries.begin(), masteries.end(), [](const auto& m) { return m.id >= 513 && m.id <= 518; });
    const char* categories[] = {"Melee", "Caster", "Buff", "Job"};
    const char* chinese_categories[] = {"Weapon", "Force", "Buff", "Job"};
    for (int i = 0; i < 4; ++i) {
      ImGui::PushID(i);
      if (native_button("##category", i == active_category ? k_tab_on : k_tab_off, at(4 + i * 55.0f, 0), ImVec2(54, 24),
                        european ? categories[i] : chinese_categories[i])) {
        for (const auto& m : masteries) if (category(m.id) == i) { active_mastery = m.id; selected = &m; active_category = i; break; }
      }
      ImGui::PopID();
    }
    native_frame("interface\\inventory\\int_window_", at(0, 24), ImVec2(364, 296));
    native_tile("interface\\ifcommon\\bg_tile\\com_bg_tile_d.ddj", at(14, 28), ImVec2(336, 29));
    int tab = 0;
    for (const auto& m : masteries) {
      if (category(m.id) != active_category) continue;
      ImGui::PushID(static_cast<int>(m.id));
      std::string label = m.name;
      const auto suffix = label.find(" Mastery");
      if (suffix != std::string::npos) label.resize(suffix);
      const char* art = m.id == active_mastery ? "interface\\skill\\skl_mastery_tab_on.ddj" : "interface\\skill\\skl_mastery_tab_off.ddj";
      if (native_button("##mastery", art, at(14 + tab * 70.0f, 28), ImVec2(68, 28), label.c_str())) { active_mastery = m.id; selected = &m; }
      ++tab;
      ImGui::PopID();
    }
    // 352x44 header from ifskillboard.txt. The branch builder in sub_77D700
    // creates 328x60 rows; sub_77EED0 places slots at (37 + 36*n, 3).
    native_image("interface\\skill\\skl_mastery_subject.ddj", at(6, 57));
    if (selected) {
      const auto emblem = mastery_icon_path(selected->id);
      if (!emblem.empty()) native_image(emblem.c_str(), at(13, 64), ImVec2(32, 32));
      native_caption(selected->name.find("Mastery") == std::string::npos ? selected->name + " Mastery" : selected->name, at(54, 69), ImVec2(175, 24), IM_COL32(155, 214, 239, 255));
      native_caption("Lv " + std::to_string(selected->level), at(297, 69), ImVec2(46, 24), IM_COL32(155, 214, 239, 255), 1);
    }
    if (selected && selected->can_upgrade)
      native_image("interface\\skill\\skl_mastery_levelup.ddj", at(225,70), ImVec2(64,20));
    ImGui::SetCursorScreenPos(at(10, 98));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 10);
    ImGui::BeginChild("##native_skill_rows", ImVec2(328, 225), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    static float pending_scroll = -1;
    static std::uint32_t displayed_mastery = 0;
    if (displayed_mastery != active_mastery) {
      displayed_mastery = active_mastery;
      pending_scroll = 0;
    }
    if (pending_scroll >= 0) { ImGui::SetScrollY(pending_scroll); pending_scroll = -1; }
    const auto rows_origin = ImGui::GetCursorScreenPos();
    const skill_grid grid(skills, selected ? selected->id : 0, selected ? selected->rows : 0);
    const int rows = grid.rows();
    ImGuiListClipper clipper;
    clipper.Begin(rows, 55.0f);
    while (clipper.Step()) for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
      const auto pos = ImVec2(rows_origin.x, rows_origin.y + row * 55.0f);
      native_image("interface\\skill\\skl_mastery_bar.ddj", pos);
      if (selected && static_cast<std::size_t>(row) < selected->row_emblems.size() && !selected->row_emblems[row].empty())
        native_image(selected->row_emblems[row].c_str(), ImVec2(pos.x + 7, pos.y + 8), ImVec2(20, 20));
      const int columns = grid.columns(row);
      for (int column = 0; column < columns; ++column) {
        const auto* skill = grid.cell(row, column);
        const auto cell = ImVec2(pos.x + 37 + column * 36.0f, pos.y + 3);
        const bool locked = skill && skill->ui_state_known && !skill->ui_unlocked;
        native_image(locked ? "interface\\skill\\skl_mastery_disable.ddj" :
                     skill && !skill->icon_path.empty() ? skill->icon_path.c_str() : "interface\\skill\\skl_mastery_nothing.ddj", cell, ImVec2(32,32));
        if (skill && skill->is_learned) {
          native_image("interface\\skill\\skl_level_tab.ddj", ImVec2(cell.x+19,cell.y+17));
          const auto level = std::to_string(skill->level);
          for (std::size_t digit = 0; digit < level.size(); ++digit) {
            const auto path = std::string("interface\\skill\\skl_lv_number_") + level[digit] + ".ddj";
            native_image(path.c_str(), ImVec2(cell.x+(level.size()==1?26:24)+digit*5,cell.y+24));
          }
          if (skill->is_max_level) native_image("interface\\skill\\skl_level_max.ddj", ImVec2(cell.x,cell.y+32));
        }
        if (skill && skill->ui_can_upgrade)
          native_image(skill->is_learned ? "interface\\skill\\skl_button_up.ddj" : "interface\\skill\\skl_button_add.ddj",
                       ImVec2(cell.x,cell.y+32),ImVec2(32,20));
        ImGui::PushID(row * 16 + column);
        ImGui::SetCursorScreenPos(cell);
        ImGui::InvisibleButton("##skill", ImVec2(32, skill ? 52.0f : 32.0f));
        if (skill && ImGui::IsItemHovered()) ext_client::render::render_skill_tooltip(*skill);
        ImGui::PopID();
      }
    }
    if (!selected || rows == 0) ImGui::TextDisabled("No learned skills available.");
    ImGui::SetCursorPos(ImVec2(0, std::max(0, rows) * 55.0f));
    ImGui::Dummy(ImVec2(1, 5));
    const float scroll = ImGui::GetScrollY();
    const float maximum = std::max(0.0f, (rows - 4) * 55.0f);
    const bool rows_hovered = ImGui::IsWindowHovered();
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    // The game uses a 16px gold track and thumb. ImGui retains wheel scrolling.
    const auto track = at(338, 98);
    native_tile("interface\\ifcommon\\com_scroll_bar.ddj", track, ImVec2(16, 225));
    auto arrow = [&](bool down, float y) {
      const ImVec2 p = at(338, y);
      if (auto* texture = ui_texture("interface\\ifcommon\\com_left_arrow.ddj"))
        ImGui::GetWindowDrawList()->AddImageQuad(texture, p, ImVec2(p.x+16,p.y), ImVec2(p.x+16,p.y+16), ImVec2(p.x,p.y+16),
          down ? ImVec2(1,0) : ImVec2(0,1), down ? ImVec2(1,1) : ImVec2(0,0),
          down ? ImVec2(0,1) : ImVec2(1,0), down ? ImVec2(0,0) : ImVec2(1,1), ImGui::GetColorU32(IM_COL32_WHITE));
      ImGui::SetCursorScreenPos(p);
      return ImGui::InvisibleButton(down ? "##skill_down" : "##skill_up", ImVec2(16,16));
    };
    float requested = scroll;
    if (arrow(false, 98)) requested -= 55;
    if (arrow(true, 307)) requested += 55;
    const float thumb_y = 114 + (maximum > 0 ? std::clamp(scroll / maximum, 0.0f, 1.0f) * 177 : 0);
    native_image("interface\\ifcommon\\com_scroll_button.ddj", at(338, thumb_y));
    ImGui::SetCursorScreenPos(at(338, 114));
    ImGui::InvisibleButton("##skill_scroll_track", ImVec2(16, 193));
    if (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left))
      requested = std::clamp((ImGui::GetIO().MousePos.y - origin.y - 122) / 177, 0.0f, 1.0f) * maximum;
    if (rows_hovered && ImGui::GetIO().MouseWheel != 0)
      requested = scroll - ImGui::GetIO().MouseWheel * 55;
    if (requested != scroll) pending_scroll = std::clamp(std::round(requested / 55) * 55, 0.0f, maximum);
    native_image("interface\\skill\\skl_wnd_box.ddj", at(0, 320));
    native_caption("Skill point   " + std::to_string(sp), at(14, 331), ImVec2(162, 16), palette::title_text);
    native_caption("Mastery level total   " + std::to_string(total_level) + "/" + std::to_string(cap), at(183, 331), ImVec2(164, 16), IM_COL32(155, 214, 239, 255), 2);
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(ImVec2(364, 356));
  }

  auto game_character_overview(const cic_player::s_combat_stats& stats,
                               const std::string& name) -> void {
    // CIFPlayerInfo at (13,38) in the 390x414 main popup. Coordinates below
    // are relative to its 364x356 child, from ifplayerinfo_trijob2.txt.
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    auto at = [&](float x, float y) { return ImVec2(origin.x + x, origin.y + y); };
    auto art = [&](const char* path, float x, float y, float w = 0, float h = 0) {
      native_image(path, at(x, y), ImVec2(w, h));
    };
    // The upper frame contains stone pixels below its nameplate. Native
    // background children cover those pixels inside the EXP panel.
    native_frame("interface\\frame\\sframe_wnd_", origin, ImVec2(364, 356));
    native_tile("interface\\ifcommon\\bg_tile\\com_bg_tile_d.ddj", at(16, 26), ImVec2(332, 37));
    native_tile("interface\\ifcommon\\bg_tile\\com_bg_tile_b.ddj", at(16, 75), ImVec2(332, 173));
    native_tile("interface\\ifcommon\\bg_tile\\com_bg_tile_b.ddj", at(16, 260), ImVec2(332, 80));
    art("interface\\character\\chr_window_left_01.ddj", 0, 27);
    art("interface\\character\\chr_window_right_01.ddj", 348, 27);
    art("interface\\character\\chr_window_left_02.ddj", 0, 248);
    art("interface\\character\\chr_window_right_02.ddj", 348, 248);
    art("interface\\character\\chr_window_mid_mid01.ddj", 16, 63, 332, 12);
    art("interface\\character\\chr_window_mid_mid02.ddj", 16, 248, 332, 12);
    art("interface\\character\\chr_job_window.ddj", 0, 260);
    art("interface\\character\\chr_stat_window.ddj", 15, 107);
    art("interface\\character\\chr_stat_window.ddj", 15, 136);

    constexpr ImU32 white = IM_COL32(255, 255, 255, 255);
    constexpr ImU32 gold = IM_COL32(239, 218, 164, 255);
    constexpr ImU32 yellow = IM_COL32(255, 217, 83, 255);
    auto text = [&](const std::string& value, float x, float y, float w, float h,
                    ImU32 color = IM_COL32(255, 255, 255, 255), int align = 0) {
      std::string shown = value;
      while (!shown.empty() && ImGui::CalcTextSize(shown.c_str()).x > w) {
        // Remove a full UTF-8 codepoint when fitting localized labels.
        size_t end = shown.size() - 1;
        while (end > 0 && (static_cast<unsigned char>(shown[end]) & 0xc0) == 0x80) --end;
        shown.resize(end);
      }
      if (shown != value && w > 15) {
        while (!shown.empty() && ImGui::CalcTextSize((shown + "...").c_str()).x > w) {
          size_t end = shown.size() - 1;
          while (end > 0 && (static_cast<unsigned char>(shown[end]) & 0xc0) == 0x80) --end;
          shown.resize(end);
        }
        shown += "...";
      }
      const auto measured = ImGui::CalcTextSize(shown.c_str());
      const float offset = align == 1 ? (w - measured.x) * 0.5f : align == 2 ? w - measured.x : 0;
      draw_outlined_text(ImGui::GetWindowDrawList(), at(x + offset, y + (h - measured.y) * 0.5f), color, shown.c_str());
      if (shown != value && ImGui::IsMouseHoveringRect(at(x, y), at(x + w, y + h)))
        ImGui::SetTooltip("%s", value.c_str());
    };
    auto loc = [](const wchar_t* key, const char* fallback) {
      return ext_client::sdk::ui::get_string_utf8(key, fallback);
    };
    text(name, 9, 8, 346, 12, white, 1);
    text("Lv." + std::to_string(stats.level), 310, 8, 45, 12, IM_COL32(255, 226, 123, 255), 2);
    // The native code places EXP labels above their values (as in the reference).
    text(loc(L"UIIT_STT_CURRENT_EXP", "Current Exp."), 32, 32, 136, 12, IM_COL32(178, 235, 96, 255), 1);
    text(std::to_string(stats.exp), 32, 51, 136, 12, IM_COL32(178, 235, 96, 255), 1);
    text(loc(L"UIIT_STT_NEXT_EXP", "Next Exp."), 197, 32, 135, 12, IM_COL32(165, 183, 140, 255), 1);
    text(std::to_string(stats.next_exp), 197, 51, 135, 12, IM_COL32(165, 183, 140, 255), 1);
    text(loc(L"UIIT_STT_CURRENT_STAT_POINT", "Stat Point"), 17, 85, 80, 12, yellow);
    text(std::to_string(stats.stat_points), 89, 85, 28, 12, yellow, 2);
    text(loc(L"UIIT_STT_TC_HONOR_POINT", "Honor Point"), 170, 85, 80, 12, yellow);
    text(stats.honor_points, 277, 85, 55, 12, yellow, 2);

    auto gauge = [&](const char* path, float x, float y, float w, float h, float ratio) {
      ratio = std::clamp(ratio, 0.0f, 1.0f);
      if (auto* tex = ui_texture(path); tex && ratio > 0) {
        ImGui::GetWindowDrawList()->AddImage(reinterpret_cast<ImTextureID>(tex), at(x, y),
          at(x + w * ratio, y + h), ImVec2(), ImVec2(ratio, 1));
      }
    };
    text(loc(L"PARAM_STR", "Str"), 17, 113, 46, 12, gold, 1);
    text(loc(L"PARAM_INT", "Int"), 17, 142, 46, 12, gold, 1);
    text(std::to_string(stats.str), 84, 114, 30, 12, white, 1);
    text(std::to_string(stats.int_), 84, 143, 30, 12, white, 1);
    text(loc(L"PARAM_HP", "HP"), 130, 115, 23, 11);
    text(loc(L"PARAM_MP", "MP"), 130, 144, 23, 11);
    gauge("interface\\character\\chr_hp.ddj", 153, 113, 188, 12,
          stats.max_hp ? static_cast<float>(stats.cur_hp) / stats.max_hp : 0);
    gauge("interface\\character\\chr_mp.ddj", 153, 142, 188, 12,
          stats.max_mp ? static_cast<float>(stats.cur_mp) / stats.max_mp : 0);
    text(std::to_string(stats.cur_hp) + "/" + std::to_string(stats.max_hp), 153, 114, 188, 11, white, 1);
    text(std::to_string(stats.cur_mp) + "/" + std::to_string(stats.max_mp), 153, 144, 188, 11, white, 1);
    // Inspector controls are informational; allocation remains in the native UI.
    for (float y : {109.0f, 138.0f}) {
      art("interface\\ifcommon\\com_plus_button_disable.ddj", 62, y);
      if (ImGui::IsMouseHoveringRect(at(62, y), at(82, y + 20)))
        ImGui::SetTooltip("Allocate stat points in the game's Character window.");
    }

    auto stat = [&](const wchar_t* key, const char* fallback, const std::string& value, float x, float y) {
      text(loc(key, fallback), x, y, x == 14 ? 83.0f : 58.0f, 15, gold);
      text(value, x + 61, y, 98, 15, white, 1);
    };
    stat(L"UIIT_STT_PHYSICAL_ATTACK", "Phy. atk", std::to_string(stats.min_phy_atk) + " ~" + std::to_string(stats.max_phy_atk), 14, 171);
    stat(L"UIIT_STT_MAGICAL_ATTACK", "Mag. atk", std::to_string(stats.min_mag_atk) + " ~" + std::to_string(stats.max_mag_atk), 202, 171);
    stat(L"UIIT_STT_PHYSICAL_DEFENCE", "Phy. def", std::to_string(stats.phy_def), 14, 191);
    stat(L"UIIT_STT_MAGICAL_DEFENCE", "Mag. def", std::to_string(stats.mag_def), 202, 191);
    stat(L"UIIT_STT_PHYSICAL_BALANCE", "Phy. balance", std::to_string(static_cast<int>(stats.phy_balance_pct)) + " %", 14, 212);
    stat(L"UIIT_STT_MAGICAL_BALANCE", "Mag. balance", std::to_string(static_cast<int>(stats.mag_balance_pct)) + " %", 202, 212);
    stat(L"UIIT_STT_HIT_RATIO", "Hit rate", std::to_string(stats.hit_rate), 14, 233);
    stat(L"UIIT_STT_PARRY_RATIO", "Parry ratio", std::to_string(stats.parry_rate), 202, 233);
    const std::string none = "<" + loc(L"UIIT_STT_NONE", "Nothing") + ">";
    const auto alias = ext_client::utils::string::to_utf8(stats.job_alias.c_str());
    text(loc(L"UIIT_STT_CHAR_ALIAS", "Job alias"), 20, 273, 99, 15);
    text(alias.empty() ? none : alias, 147, 273, 195, 15);
    text(loc(L"UIIT_STT_CHAR_JOBGRADE", "Job level"), 20, 296, 99, 15);
    text(stats.job_level ? stats.job_name + " Lv." + std::to_string(stats.job_level) : none, 147, 296, 195, 15, white, 1);
    text(loc(L"UIIT_STT_CHAR_JOBEXP", "Job experience"), 20, 322, 99, 15);
    gauge("interface\\character\\chr_job.ddj", 136, 322, 204, 8, stats.job_exp_ratio);
    text(std::to_string(static_cast<int>(std::clamp(stats.job_exp_ratio, 0.0f, 1.0f) * 100)) + "%", 149, 323, 181, 15, white, 1);
    ImGui::Dummy(ImVec2(364, 356));
  }

  auto game_tab(const char* label, bool active, const ImVec2& size) -> bool {
    ImVec2 sz = size;
    if (sz.x <= 0.0f) {
      sz.x = ImGui::CalcTextSize(label).x + 26.0f;
    }
    if (sz.y <= 0.0f) {
      sz.y = 22.0f;
    }

    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);
    const bool hovered = ImGui::IsMouseHoveringRect(p0, p1);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    auto* tex = ui_texture(active ? k_tab_on : k_tab_off);
    if (tex) {
      draw_ui_texture(tex, p0, p1);
      if (hovered && !active) {
        dl->AddRectFilled(p0, p1, palette::hover_overlay, 3.0f);
      }
    } else {
      dl->AddRectFilled(p0, p1, active ? IM_COL32(46, 52, 68, 250) : IM_COL32(22, 26, 36, 235), 3.0f);
      dl->AddRect(p0, p1, active ? palette::border_gold : palette::border_gold_dim, 3.0f);
      dl->AddLine(ImVec2(p0.x, p0.y + 1.0f), ImVec2(p1.x, p0.y + 1.0f),
                  active ? palette::gold_text : palette::border_gold_dim, 2.0f);
      if (hovered && !active) {
        dl->AddRectFilled(p0, p1, palette::hover_overlay, 3.0f);
      }
    }

    const ImVec2 t_sz = ImGui::CalcTextSize(label);
    draw_outlined_text(dl,
                       ImVec2(p0.x + (sz.x - t_sz.x) * 0.5f, p0.y + (sz.y - t_sz.y) * 0.5f),
                       active ? palette::gold_text : palette::label_text, label);

    ImGui::SetCursorScreenPos(p0);
    const bool clicked = ImGui::InvisibleButton(label, sz);
    return clicked;
  }

  auto game_button(const char* label, const ImVec2& size, bool active) -> bool {
    if (ImGui::GetCurrentWindow()->SkipItems) return false;
    const char* end = ImGui::FindRenderedTextEnd(label);
    const std::string caption(label, end);
    const auto text_size = ImGui::CalcTextSize(caption.c_str());
    const ImVec2 sz(size.x > 0 ? size.x : text_size.x + 22, size.y > 0 ? size.y : 24);
    const auto p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);
    const bool clicked = ImGui::InvisibleButton(label, sz);
    const bool disabled = (ImGui::GetItemFlags() & ImGuiItemFlags_Disabled) != 0;
    const bool hovered = ImGui::IsItemHovered();
    const bool pressed = hovered && ImGui::IsItemActive();
    using ext_client::native_ui::button_state;
    auto* tex = state_texture(k_button, disabled ? button_state::disabled :
      pressed ? button_state::pressed : hovered ? button_state::focus : button_state::normal);
    auto* dl = ImGui::GetWindowDrawList();
    if (tex) draw_ui_texture(tex, p0, p1);
    else {
      dl->AddRectFilled(p0, p1, ImGui::GetColorU32(pressed ? IM_COL32(38, 35, 28, 255) : IM_COL32(92, 84, 60, 255)));
      dl->AddRect(p0, p1, ImGui::GetColorU32(palette::border_gold_dim));
    }
    if (active) dl->AddRect(p0, p1, ImGui::GetColorU32(palette::border_gold));
    native_caption(caption, p0, sz, disabled ? IM_COL32(180, 180, 180, 255) : IM_COL32_WHITE, 1);
    return clicked;
  }

  auto game_checkbox(const char* label, bool* value) -> bool {
    auto* window = ImGui::GetCurrentWindow();
    if (window->SkipItems || !value) return false;
    const auto id = window->GetID(label);
    const auto label_size = ImGui::CalcTextSize(label, nullptr, true);
    const float height = (std::max)(16.0f, ImGui::GetFrameHeight());
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const ImRect bounds(pos, ImVec2(pos.x + 16 + (label_size.x > 0 ? ImGui::GetStyle().ItemInnerSpacing.x + label_size.x : 0), pos.y + height));
    ImGui::ItemSize(bounds, ImGui::GetStyle().FramePadding.y);
    if (!ImGui::ItemAdd(bounds, id)) return false;
    bool hovered = false, held = false;
    const bool clicked = ImGui::ButtonBehavior(bounds, id, &hovered, &held);
    if (clicked) { *value = !*value; ImGui::MarkItemEdited(id); }
    const ImVec2 box(std::floor(pos.x), std::floor(pos.y + (height - 16) * 0.5f));
    auto* dl = ImGui::GetWindowDrawList();
    native_image(ext_client::native_ui::resources::checkbox_off, box, ImVec2(16,16));
    if (!ui_texture(ext_client::native_ui::resources::checkbox_off)) {
      dl->AddRectFilled(box, ImVec2(box.x+16,box.y+16), ImGui::GetColorU32(palette::inset_bg));
      dl->AddRect(box, ImVec2(box.x+16,box.y+16), ImGui::GetColorU32(palette::border_gold_dim));
    }
    // Same layered images as CIFCheckBox: off background + checked child.
    if (*value) {
      if (ui_texture(ext_client::native_ui::resources::checkbox_on))
        native_image(ext_client::native_ui::resources::checkbox_on, box, ImVec2(16,16));
      else ImGui::RenderCheckMark(dl, ImVec2(box.x+2,box.y+2), ImGui::GetColorU32(IM_COL32(235,70,45,255)), 12);
    }
    if (label_size.x > 0) ImGui::RenderText(ImVec2(pos.x+16+ImGui::GetStyle().ItemInnerSpacing.x,
      pos.y+(height-label_size.y)*0.5f), label);
    return clicked;
  }

  auto game_input_text(const char* label, char* buffer, std::size_t capacity, ImGuiInputTextFlags flags) -> bool {
    if (ImGui::GetCurrentWindow()->SkipItems) return false;
    const auto pos = ImGui::GetCursorScreenPos();
    native_tile(ext_client::native_ui::resources::background, pos, ImVec2(ImGui::CalcItemWidth(), ImGui::GetFrameHeight()));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0,0,0,0));
    const bool changed = ImGui::InputText(label, buffer, capacity, flags);
    ImGui::PopStyleColor();
    return changed;
  }
  auto game_gauge(const char* label, float ratio, gauge_color color, const ImVec2& size, ImU32 text_color) -> void {
    ImVec2 sz = size;
    if (sz.x <= 0.0f) {
      sz.x = ImGui::GetContentRegionAvail().x;
    }
    if (sz.y <= 0.0f) {
      sz.y = 16.0f;
    }
    const float r = std::clamp(ratio, 0.0f, 1.0f);

    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Recessed track
    dl->AddRectFilled(p0, p1, palette::track_bg, 2.0f);
    dl->AddRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), IM_COL32(0, 0, 0, 140), 1.0f);

    // Gradient fill clipped to ratio
    if (r > 0.0f) {
      const float fill_w = (sz.x - 2.0f) * r;
      if (auto* fill_tex = ui_texture(gauge_texture_path(color))) {
        dl->PushClipRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p0.x + 1.0f + fill_w, p1.y - 1.0f), true);
        dl->AddImage(reinterpret_cast<ImTextureID>(fill_tex),
                     ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f));
        dl->PopClipRect();
      } else {
        dl->AddRectFilled(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p0.x + 1.0f + fill_w, p1.y - 1.0f),
                          gauge_fallback_color(color), 1.0f);
      }
    }

    // Bevel + border
    dl->AddLine(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p0.y + 1.0f), IM_COL32(255, 255, 255, 26), 1.0f);
    dl->AddRect(p0, p1, palette::track_border, 2.0f);

    // Centered outlined label
    if (label && label[0] != '\0') {
      const ImVec2 t_sz = ImGui::CalcTextSize(label);
      draw_outlined_text(dl,
                         ImVec2(p0.x + (sz.x - t_sz.x) * 0.5f, p0.y + (sz.y - t_sz.y) * 0.5f),
                         text_color, label);
    }

    ImGui::Dummy(sz);
  }

  auto game_section_header(const char* label) -> void {
    constexpr float k_height = 22.0f;
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    const ImVec2 p1(p0.x + width, p0.y + k_height);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Diamond ornament
    const ImVec2 c(p0.x + 7.0f, p0.y + k_height * 0.5f);
    dl->AddQuadFilled(ImVec2(c.x, c.y - 4.0f), ImVec2(c.x + 4.0f, c.y), ImVec2(c.x, c.y + 4.0f), ImVec2(c.x - 4.0f, c.y), palette::gold_text);
    dl->AddQuad(ImVec2(c.x, c.y - 4.0f), ImVec2(c.x + 4.0f, c.y), ImVec2(c.x, c.y + 4.0f), ImVec2(c.x - 4.0f, c.y), palette::border_gold);

    // Text
    if (label) {
      const ImVec2 t_sz = ImGui::CalcTextSize(label);
      draw_outlined_text(dl, ImVec2(p0.x + 18.0f, p0.y + (k_height - t_sz.y) * 0.5f), palette::section_text, label);
      const float text_end = p0.x + 18.0f + t_sz.x + 10.0f;
      // Fading gold rule
      dl->AddRectFilledMultiColor(ImVec2(text_end, c.y - 0.5f), ImVec2(p1.x - 4.0f, c.y + 0.5f),
                                  palette::border_gold, palette::border_gold_dim,
                                  IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0));
    }

    ImGui::Dummy(ImVec2(width, k_height));
  }

  auto game_separator() -> void {
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilledMultiColor(ImVec2(p0.x, p0.y), ImVec2(p0.x + width, p0.y + 1.0f),
                                palette::border_gold, palette::border_gold_dim,
                                IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0));
    ImGui::Dummy(ImVec2(width, 1.0f));
  }

  auto game_inset_panel(const ImVec2& size, ImU32 bg) -> void {
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + size.x, p0.y + size.y);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, p1, bg, 3.0f);
    dl->AddRect(p0, p1, palette::inset_border, 3.0f);
    dl->AddRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), IM_COL32(0, 0, 0, 150), 2.0f);
    ImGui::Dummy(size);
  }

  // =========================================================================
  // Item slots
  // =========================================================================
  auto game_equip_slot(equip_slot_kind kind,
                       const char* str_id,
                       const sdk::game::item_tooltip_data* data,
                       const ImVec2& size,
                       bool interactive) -> bool {
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + size.x, p0.y + size.y);

    auto* bg_tex = ui_texture(equip_slot_texture_path(kind));
    if (bg_tex) {
      draw_ui_texture(bg_tex, p0, p1, 0);
    } else {
      draw_generic_slot_frame(p0, p1);
    }

    if (data) {
      draw_item_contents(*data, p0, p1);
    }

    if (interactive) {
      return slot_hit_test(str_id, p0, p1, data);
    }
    ImGui::Dummy(size);
    return false;
  }

  auto game_avatar_slot(std::uint8_t avatar_index,
                        const char* str_id,
                        const sdk::game::item_tooltip_data* data,
                        const ImVec2& size,
                        bool interactive) -> bool {
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + size.x, p0.y + size.y);

    char path[80];
    std::snprintf(path, sizeof(path), "%s%u%s", k_avatar_prefix,
                  static_cast<unsigned>(std::min<std::uint8_t>(avatar_index, 5)) + 1, k_avatar_suffix);
    auto* bg_tex = ui_texture(path);
    if (bg_tex) {
      draw_ui_texture(bg_tex, p0, p1, 0);
    } else {
      // Vector fallback: violet-tinted recessed avatar frame
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(p0, p1, IM_COL32(24, 18, 34, 240), 2.0f);
      dl->AddRect(p0, p1, IM_COL32(150, 120, 190, 220), 2.0f);
      dl->AddRect(ImVec2(p0.x + 1.0f, p0.y + 1.0f), ImVec2(p1.x - 1.0f, p1.y - 1.0f), IM_COL32(0, 0, 0, 160), 1.0f);
    }

    if (data) {
      draw_item_contents(*data, p0, p1);
    }

    if (interactive) {
      return slot_hit_test(str_id, p0, p1, data);
    }
    ImGui::Dummy(size);
    return false;
  }

  auto game_slot(const char* str_id,
                 const sdk::game::item_tooltip_data* data,
                 const ImVec2& size,
                 bool interactive) -> bool {
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + size.x, p0.y + size.y);

    draw_generic_slot_frame(p0, p1);

    if (data) {
      draw_item_contents(*data, p0, p1);
    }

    if (interactive) {
      return slot_hit_test(str_id, p0, p1, data);
    }
    ImGui::Dummy(size);
    return false;
  }

} // namespace ext_client::render::ui_skin
