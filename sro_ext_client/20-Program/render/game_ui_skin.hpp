#pragma once

#include "pch.hpp"

#include "sdk/ui/cif_slot_with_help.hpp"
#include "sdk/game/cic_player.hpp"

#include <d3d9.h>
#include <imgui.h>

#include <cstdint>
#include <string>
#include <optional>
#include <vector>
#include "sdk/game/c_skill_manager.hpp"

// ---------------------------------------------------------------------------
// ui_skin — Silkroad native-UI look for ImGui windows.
//
// Draws window chrome, tabs, buttons, gauges and item slots using the real
// game interface textures loaded through the engine's ddj loader
// (ext_client::render::get_texture), with vector fallbacks when a texture
// cannot be loaded from the pk2 archives.
// ---------------------------------------------------------------------------
namespace ext_client::render::ui_skin {
  // Shared square charcoal/brass theme for remaining standard ImGui widgets.
  auto apply_game_style(ImGuiStyle& style) -> void;

  // ---------------------------------------------------------------------
  // Palette (matches native Silkroad window colors)
  // ---------------------------------------------------------------------
  namespace palette {
    inline constexpr ImU32 panel_bg_top    = IM_COL32(26, 30, 40, 250);
    inline constexpr ImU32 panel_bg_bottom = IM_COL32(12, 15, 22, 252);
    inline constexpr ImU32 border_gold     = IM_COL32(196, 164, 96, 255);
    inline constexpr ImU32 border_gold_dim = IM_COL32(120, 98, 58, 255);
    inline constexpr ImU32 border_inner    = IM_COL32(70, 60, 40, 220);
    inline constexpr ImU32 title_text      = IM_COL32(240, 214, 140, 255);
    inline constexpr ImU32 section_text    = IM_COL32(238, 206, 122, 255);
    inline constexpr ImU32 label_text      = IM_COL32(178, 186, 200, 255);
    inline constexpr ImU32 value_text      = IM_COL32(226, 230, 238, 255);
    inline constexpr ImU32 gold_text       = IM_COL32(255, 216, 108, 255);
    inline constexpr ImU32 track_bg        = IM_COL32(9, 12, 18, 255);
    inline constexpr ImU32 track_border    = IM_COL32(128, 106, 62, 200);
    inline constexpr ImU32 inset_bg        = IM_COL32(8, 11, 17, 220);
    inline constexpr ImU32 inset_border    = IM_COL32(108, 90, 54, 200);
    inline constexpr ImU32 hover_overlay   = IM_COL32(255, 235, 170, 28);
    inline constexpr ImU32 active_overlay  = IM_COL32(255, 215, 120, 40);
    inline constexpr ImU32 text_shadow     = IM_COL32(0, 0, 0, 220);
  } // namespace palette

  // ---------------------------------------------------------------------
  // Gauge fill colors (mapped to native gradient gauge textures)
  // ---------------------------------------------------------------------
  enum class gauge_color {
    red,     // HP
    skyblue, // MP
    green,   // EXP
    orange,  // Job EXP / physical
    yellow,
    purple,
    gray,
  };

  // ---------------------------------------------------------------------
  // Equipment slot art kinds (interface\equipment\equip_slot_*.ddj)
  // ---------------------------------------------------------------------
  enum class equip_slot_kind {
    weapon,
    shield,
    helm,
    mail,
    shoulderguard,
    gauntlet,
    pants,
    boots,
    earring,
    necklace,
    ring_l,
    ring_r,
    specialdress,
    none, // generic slot art
  };

  // Map the 13 engine equipment slot indices to native slot art.
  auto equip_slot_kind_from_index(std::uint8_t equipment_slot) -> equip_slot_kind;
  // Map the 9 engine visual (remote player) slot indices to native slot art.
  auto visual_slot_kind_from_index(std::uint8_t visual_slot) -> equip_slot_kind;

  // ---------------------------------------------------------------------
  // Textures (thin wrapper over the engine ddj loader with caching)
  // ---------------------------------------------------------------------
  auto ui_texture(const char* ddj_path) -> IDirect3DTexture9*;

  // ---------------------------------------------------------------------
  // Window chrome
  // ---------------------------------------------------------------------
  // Begins a borderless ImGui window and draws native-style chrome around it:
  // archive frame, tiled charcoal body, white caption text and a textured
  // close button (top-right).
  //  - *open becomes false when the close button is clicked (window content is
  //    still drawn for this frame, mirroring ImGui::Begin semantics).
  //  - Returns true when content should be rendered this frame.
  auto begin_game_window(const char* str_id,
                         const std::string& title,
                         bool* open,
                         const ImVec2& default_size,
                         const ImVec2& size_min,
                         const ImVec2& size_max,
                         bool native_character = true) -> bool;

  auto end_game_window() -> void;

  // Exact native rectangles and art from resinfo/ifplayerinfo_trijob2.txt.
  auto game_character_overview(const cic_player::s_combat_stats& stats,
                               const std::string& name) -> void;

  auto game_inventory_view(const std::vector<std::optional<sdk::game::item_tooltip_data>>& slots,
                           const std::vector<std::optional<sdk::game::item_tooltip_data>>& equipment,
                           std::size_t capacity, std::uint64_t gold, int& page,
                           const std::vector<std::optional<sdk::game::item_tooltip_data>>& avatars = {},
                           const std::vector<std::optional<sdk::game::item_tooltip_data>>& job_items = {}) -> void;

  struct native_skill_mastery {
    std::uint32_t id{};
    std::string name;
    std::uint8_t level{};
    int rows{};
    bool can_upgrade{};
    std::vector<std::string> row_emblems;
  };
  auto game_skill_view(const std::vector<native_skill_mastery>& masteries,
                       const std::vector<c_skill_manager::s_skill_details>& skills,
                       std::uint32_t sp, std::uint32_t total_level, std::uint32_t cap,
                       std::uint32_t& active_mastery) -> void;

  // ---------------------------------------------------------------------
  // Primitives
  // ---------------------------------------------------------------------
  // Native tab button (com_tab_on / com_tab_off textures). Returns true on click.
  auto game_tab(const char* label, bool active, const ImVec2& size = ImVec2(0.0f, 0.0f)) -> bool;

  // CIFButton artwork (sys_button and separate _focus/_press/_disable DDJs). `active`
  // highlights the button with a gold overlay (toggle/selected state).
  auto game_button(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f), bool active = false) -> bool;
  auto game_checkbox(const char* label, bool* value) -> bool;
  auto game_input_text(const char* label, char* buffer, std::size_t capacity, ImGuiInputTextFlags flags = 0) -> bool;

  // Native gauge bar: recessed track + gradient fill texture clipped to ratio
  // + outlined centered label. Advances the cursor by `size`.
  auto game_gauge(const char* label, float ratio, gauge_color color,
                  const ImVec2& size = ImVec2(-1.0f, 16.0f),
                  ImU32 text_color = palette::value_text) -> void;

  // Gold section header: small diamond ornament + gold text + fading rule.
  auto game_section_header(const char* label) -> void;

  // Thin gold separator line spanning the content width.
  auto game_separator() -> void;

  // Bordered inset panel behind the cursor (does not consume space).
  auto game_inset_panel(const ImVec2& size, ImU32 bg = palette::inset_bg) -> void;

  // Equipment slot drawn with the native character-window slot art
  // (equip_slot_*.ddj). Shows the item icon, SoX / Nasrun animated edges,
  // +opt / stack badges and native item tooltip on hover.
  // Returns true when clicked (only when interactive).
  auto game_equip_slot(equip_slot_kind kind,
                       const char* str_id,
                       const sdk::game::item_tooltip_data* data,
                       const ImVec2& size,
                       bool interactive) -> bool;

  // Avatar slot drawn with native avatar slot art (com_re_avatar01..06).
  auto game_avatar_slot(std::uint8_t avatar_index,
                        const char* str_id,
                        const sdk::game::item_tooltip_data* data,
                        const ImVec2& size,
                        bool interactive) -> bool;

  // Generic inventory-style slot (dark recessed box + gold trim).
  auto game_slot(const char* str_id,
                 const sdk::game::item_tooltip_data* data,
                 const ImVec2& size,
                 bool interactive) -> bool;

} // namespace ext_client::render::ui_skin
