#include "pch.hpp"
#include "plugins/target_window/native_inspector.hpp"
#include "plugins/target_window/target_window_plugin.hpp"

#include "core/config.hpp"
#include "core/event_bus.hpp"
#include "core/plugin_manager.hpp"
#include "render/menu_builder.hpp"
#include "sdk/game/ccompound_obj.hpp"
#include "sdk/game/ccontroler.hpp"
#include "sdk/game/centity_manager.hpp"
#include "sdk/game/ci_charactor.hpp"
#include "sdk/game/cic_user.hpp"
#include "sdk/game/cic_player.hpp"
#include "sdk/game/cso_item.hpp"
#include "sdk/game/c_skill_manager.hpp"
#include "sdk/game/cref_skill.hpp"
#include "sdk/ui/cif_slot_with_help.hpp"
#include "render/item_tooltip_renderer.hpp"
#include "render/item_icon_renderer.hpp"
#include "render/game_ui_skin.hpp"
#include "sdk/ui/cui_string_manager.hpp"
#include "sdk/render/cg_interface.hpp"
#include "sdk/ui/cgwnd.hpp"
#include "sdk/ui/cif_gauge.hpp"
#include "sdk/ui/cif_static.hpp"
#include "sdk/ui/cif_target_window.hpp"
#include "utils/log.hpp"
#include "utils/memory.hpp"
#include "utils/offsets.hpp"
#include "utils/string.hpp"

#include <Windows.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <type_traits>

using ext_client::render::menu::menu_builder;
using ext_client::utils::log_msg;
using ext_client::utils::memory::is_game_ptr;
using ext_client::utils::memory::is_readable_ptr;
using namespace ext_client::core::event;

namespace ext_client::plugins::target_window {

  // Shared by the inspector's context menu and its client-panel launchers.
  static int s_request_tab = -1;

  namespace {
    bool s_inspect_window_open = false;
    std::uint32_t s_inspect_target_uid = 0;

    using ext_client::utils::string::format_thousands;

    auto is_in_world() -> bool {
      auto* local_player = cic_user::get_local_player();
      if (!local_player || !is_game_ptr(local_player)) {
        return false;
      }
      const char* proc_name = ccontroler::active_child_process_name();
      if (proc_name) {
        if (std::strcmp(proc_name, "CPSTitle") == 0 ||
            std::strcmp(proc_name, "CPSCharacterSelect") == 0 ||
            std::strcmp(proc_name, "CPSCharacterCreateEurope") == 0 ||
            std::strcmp(proc_name, "CPSCharacterCreateChina") == 0 ||
            std::strcmp(proc_name, "CPSLogo") == 0 ||
            std::strcmp(proc_name, "CPSVersionCheck") == 0 ||
            std::strcmp(proc_name, "CPSRestart") == 0 ||
            std::strcmp(proc_name, "CPSQuit") == 0) {
          return false;
        }
      }
      return true;
    }

    auto position_is_usable(const vector3f& pos) -> bool {
      return std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z) &&
             (pos.x != 0.0f || pos.y != 0.0f || pos.z != 0.0f);
    }

    auto get_entity_world_pos(ci_charactor* ent, vector3f& out_pos) -> bool {
      if (!ent || !is_readable_ptr(ent)) {
        return false;
      }

      // 1. Direct render position at CIObject+0x90 (continuous world coordinates)
      const auto* pos = &ext_client::off::field_at<float>(ent, 0x90);
      if (is_readable_ptr(pos) && is_readable_ptr(pos + 2)) {
        out_pos.x = pos[0];
        out_pos.y = pos[1];
        out_pos.z = pos[2];
        if (position_is_usable(out_pos)) {
          return true;
        }
      }

      // 2. Compound object world transform matrix (_41, _42, _43)
      auto* cobj = ent->get_compound_obj();
      if (cobj && is_game_ptr(cobj)) {
        const auto* mat = cobj->world_matrix();
        if (mat && is_game_ptr(mat)) {
          out_pos.x = mat->_41;
          out_pos.y = mat->_42;
          out_pos.z = mat->_43;
          if (position_is_usable(out_pos)) {
            return true;
          }
        }
      }

      // 3. Fallback: Regional position at CICharactor+0x7C
      const auto* spos = ent->get_position();
      if (spos && is_readable_ptr(spos)) {
        const int rx = static_cast<int>(spos->region_x());
        const int ry = static_cast<int>(spos->region_y());
        if (rx > 0 && ry > 0) {
          out_pos.x = (static_cast<float>(rx) - 128.0f) * 1920.0f + spos->x;
          out_pos.y = spos->z;
          out_pos.z = (static_cast<float>(ry) - 128.0f) * 1920.0f + spos->y;
          if (position_is_usable(out_pos)) {
            return true;
          }
        }
      }

      return false;
    }
  } // namespace

  // =========================================================================
  // 1. Helper Functions
  // =========================================================================
  auto hp_percent_from_gauge(const cif_gauge* gauge) -> int {
    if (!gauge) {
      return -1;
    }
    return gauge->get_current_percent();
  }

  auto draw_outlined_text(ImDrawList* draw_list, ImVec2 pos, ImU32 color, const char* text) -> void {
    if (!draw_list || !text) {
      return;
    }
    const ImU32 shadow = IM_COL32(0, 0, 0, 220);
    draw_list->AddText(ImVec2(pos.x + 1.f, pos.y + 1.f), shadow, text);
    draw_list->AddText(ImVec2(pos.x - 1.f, pos.y + 1.f), shadow, text);
    draw_list->AddText(ImVec2(pos.x + 1.f, pos.y - 1.f), shadow, text);
    draw_list->AddText(ImVec2(pos.x - 1.f, pos.y - 1.f), shadow, text);
    draw_list->AddText(pos, color, text);
  }

  // =========================================================================
  // 2. Target HUD Overlay & Enhancements (Feature 8)
  // =========================================================================
  auto render_target_overlay() -> void {
    const auto& cfg = ext_client::core::config::data().target_window;
    if (!cfg.enabled) {
      return;
    }

    if (!is_in_world()) {
      return;
    }

    cif_target_window* panel = cif_target_window::active();
    if (!panel) {
      return;
    }

    cif_gauge* gauge = panel->hp_gauge();
    if (!gauge) {
      return;
    }

    const cgwnd_bounds bar = gauge->get_bounds();
    if (bar.w <= 0 || bar.h <= 0) {
      return;
    }

    ImDrawList* draw_list = ImGui::GetForegroundDrawList();
    if (!draw_list) {
      return;
    }

    // -----------------------------------------------------------------------
    // A. Native HP Percentage Overlay inside HP bar
    // -----------------------------------------------------------------------
    if (cfg.show_hp_percent) {
      const int percent = hp_percent_from_gauge(gauge);
      if (percent >= 0) {
        char text[16]{};
        std::snprintf(text, sizeof(text), "%d%%", percent);
        const ImVec2 text_size = ImGui::CalcTextSize(text);
        const ImVec2 pos(static_cast<float>(bar.x) + (static_cast<float>(bar.w) - text_size.x) * 0.5f,
                         static_cast<float>(bar.y) + (static_cast<float>(bar.h) - text_size.y) * 0.5f);
        draw_outlined_text(draw_list, pos, IM_COL32(255, 255, 255, 255), text);
      }
    }

    if (!cfg.show_distance) {
      return;
    }

    // Resolve target entity for the distance overlay.
    ci_charactor* target_ent = nullptr;
    const std::uint32_t slot_id = panel->target_slot_id();
    if (slot_id > 0) {
      target_ent = centity_manager::resolve_by_uid_or_slot(slot_id);
    }
    if (!target_ent) {
      if (auto* iface = ::cg_interface::get()) {
        target_ent = iface->target_entity();
      }
    }
    if (!target_ent || !ext_client::utils::memory::is_game_ptr(target_ent)) {
      return;
    }

    auto* local_player = cic_user::get_local_player();

    // -----------------------------------------------------------------------
    // B. Exact 3D Distance in Meters
    // -----------------------------------------------------------------------
    float dist_meters = -1.0f;
    if (local_player) {
      vector3f p_pos{}, t_pos{};
      if (get_entity_world_pos(local_player, p_pos) && get_entity_world_pos(target_ent, t_pos)) {
        const float dx = t_pos.x - p_pos.x;
        const float dy = t_pos.y - p_pos.y;
        const float dz = t_pos.z - p_pos.z;
        dist_meters = std::sqrt(dx * dx + dy * dy + dz * dz) * 0.1f;
      }
    }

    if (std::isfinite(dist_meters) && dist_meters >= 0.0f) {
      char dist_str[32]{};
      std::snprintf(dist_str, sizeof(dist_str), "%.1fm", dist_meters);

      // Color code by combat range
      ImU32 dist_col = IM_COL32(100, 255, 120, 255); // Green (Melee / close)
      if (dist_meters > 30.0f) {
        dist_col = IM_COL32(255, 70, 70, 255);       // Red (Out of skill range)
      } else if (dist_meters > 18.0f) {
        dist_col = IM_COL32(255, 160, 40, 255);      // Orange (Long range)
      } else if (dist_meters > 6.0f) {
        dist_col = IM_COL32(255, 230, 60, 255);      // Yellow (Mid range)
      }

      // Keep distance inside the native frame's level/rarity row.
      // Native screen bounds make the label follow the window when dragged.
      const cgwnd_bounds frame = panel->get_bounds();
      const ImVec2 text_size = ImGui::CalcTextSize(dist_str);
      constexpr float inset = 8.0f;
      const float right = static_cast<float>(frame.x) + static_cast<float>(frame.w) - inset;
      const float bottom = static_cast<float>(frame.y) + static_cast<float>(frame.h) - 6.0f;
      const float row_top = static_cast<float>(bar.y) + static_cast<float>(bar.h) + 4.0f;
      if (frame.w > 0 && frame.h > 0 && bottom - row_top >= text_size.y &&
          right - text_size.x >= static_cast<float>(frame.x) + inset) {
        const ImVec2 dist_pos(std::floor(right - text_size.x),
                              std::floor(row_top + (bottom - row_top - text_size.y) * 0.5f));
        draw_outlined_text(draw_list, dist_pos, dist_col, dist_str);
      }
    }

  }

  // =========================================================================
  // Equipment Inspector Window with Live Hover Tooltips
  // =========================================================================
  auto render_equipment_inspector() -> void {
    if (!is_in_world()) {
      reset_native_inspector();
      s_inspect_window_open = false;
      s_inspect_target_uid = 0;
      return;
    }

    auto& cfg = ext_client::core::config::data().target_window;
    if (!s_inspect_window_open && !cfg.show_equipment_inspector) {
      invalidate_native_inspector();
      return;
    }

    auto* local_player = cic_player::local();

    // Resolve target entity: prioritize s_inspect_target_uid, fallback to native target entity or active target panel
    ci_charactor* target_ent = nullptr;
    if (s_inspect_target_uid != 0) {
      target_ent = centity_manager::find_entity_by_uid(s_inspect_target_uid);
    }
    if (!target_ent) {
      auto* target_panel = cif_target_window::active();
      const std::uint32_t target_slot = target_panel ? target_panel->target_slot_id() : 0;
      if (target_slot > 0) {
        target_ent = centity_manager::resolve_by_uid_or_slot(target_slot);
      }
      if (!target_ent) {
        if (auto* iface = ::cg_interface::get()) {
          target_ent = iface->target_entity();
        }
      }
    }

    // Auto-close check if inspector was opened for a target
    if (s_inspect_window_open) {
      bool should_close = false;
      if (!target_ent || !target_ent->is_player()) {
        should_close = true;
      } else if (local_player) {
        vector3f p_pos{}, t_pos{};
        if (get_entity_world_pos(local_player, p_pos) && get_entity_world_pos(target_ent, t_pos)) {
          const float dx = t_pos.x - p_pos.x;
          const float dy = t_pos.y - p_pos.y;
          const float dz = t_pos.z - p_pos.z;
          const float dist_meters = std::sqrt(dx * dx + dy * dy + dz * dz) * 0.1f;
          if (dist_meters > 15.0f) {
            should_close = true;
          }
        }
      }

      if (should_close) {
        s_inspect_window_open = false;
        s_inspect_target_uid = 0;
        if (!cfg.show_equipment_inspector) {
          return;
        }
      }
    }

    if (!s_inspect_window_open && !cfg.show_equipment_inspector) {
      invalidate_native_inspector();
      return;
    }

    cic_user* target_player = (target_ent && target_ent->is_player()) ? static_cast<cic_user*>(target_ent) : nullptr;

    static int current_main_tab = 0;
    if (s_request_tab >= 0) { current_main_tab = s_request_tab; s_request_tab = -1; }
    static std::uint32_t s_last_inspected_uid = 0;
    const bool has_target_tab = target_player && target_player != local_player;
    if (s_inspect_window_open && s_inspect_target_uid != 0 && s_inspect_target_uid != s_last_inspected_uid) {
      s_last_inspected_uid = s_inspect_target_uid;
      current_main_tab = has_target_tab ? 4 : 0;
    }
    if (current_main_tab == 4 && !has_target_tab) current_main_tab = 0;
    const bool native_overview = current_main_tab == 0;
    const bool compact_window = native_overview || current_main_tab == 2 || current_main_tab == 3;
    const char* native_title = native_overview ? "Character" : current_main_tab == 2 ? "Inventory" : "Skill";
    static int previous_tab = -1;
    if (previous_tab != current_main_tab) {
      ImGui::SetNextWindowSize(compact_window ? ImVec2(390, 414) : ImVec2(620, 640), ImGuiCond_Always);
      previous_tab = current_main_tab;
    }

    std::string win_title = "Character Inspector";
    if (s_inspect_window_open && target_player && target_player != local_player) {
      const wchar_t* raw_tname = target_player->user_name();
      const auto t_name = (raw_tname && ext_client::utils::memory::is_readable_ptr(raw_tname))
                            ? ext_client::utils::string::to_utf8(raw_tname)
                            : std::string{};
      win_title = "Character Inspector - " + (t_name.empty() ? "Target Player" : t_name) + " (Lv." + std::to_string(target_player->get_level()) + ")";
    } else if (local_player) {
      const auto p_name = ext_client::utils::string::to_utf8(local_player->name());
      win_title = "Character Inspector - " + (p_name.empty() ? "My Character" : p_name) + " (Lv." + std::to_string(local_player->level()) + ")";
    }

    bool is_open = true;
    const bool window_drawn = ext_client::render::ui_skin::begin_game_window(
      "##CharInspector", compact_window ? native_title : win_title, &is_open,
      compact_window ? ImVec2(390, 414) : ImVec2(620, 640),
      compact_window ? ImVec2(390, 414) : ImVec2(520, 480),
      compact_window ? ImVec2(390, 414) : ImVec2(1200, 1000), true);
    if (!is_open) {
      s_inspect_window_open = false;
      cfg.show_equipment_inspector = false;
      s_inspect_target_uid = 0;
    }

    if (window_drawn) {
      if (!local_player) {
        ImGui::TextDisabled("No character data available. Enter the game world first.");
      } else {

      // Right-click keeps inspector navigation available without altering
      // the native Character overview's geometry.
      if (ImGui::BeginPopupContextWindow("##InspectorViews")) {
        const char* views[] = {"Character", "Equipments", "Inventory (Bag)", "Skills & Masteries", "Target Player", "Skill details"};
        for (int tab = 0; tab < 6; ++tab) {
          if (tab == 4 && !has_target_tab) continue;
          if (ImGui::MenuItem(views[tab], nullptr, current_main_tab == tab)) s_request_tab = tab;
        }
        ImGui::Separator();
        const auto extra_stats = local_player->get_combat_stats();
        ImGui::Text("SP: %s", format_thousands(extra_stats.sp).c_str());
        ImGui::Text("Gold: %s", format_thousands(extra_stats.gold).c_str());
        ImGui::Text("Berserk: Lv.%u", extra_stats.hwan_level);
        ImGui::EndPopup();
      }
      if (!compact_window) {
      // ---------------------------------------------------------------------
      // Top Identity Banner
      // ---------------------------------------------------------------------
      const auto p_name = ext_client::utils::string::to_utf8(local_player->name());
      const auto g_name = ext_client::utils::string::to_utf8(local_player->guild_name());
      const auto player_lbl = ext_client::sdk::ui::get_string_utf8(L"UIIT_CTL_PARTYMATCH_PSEARCH_OBJECTCOMBAT", "Player");

      ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "%s", p_name.empty() ? player_lbl.c_str() : p_name.c_str());
      ImGui::SameLine();
      ImGui::TextColored(ImVec4(0.85f, 0.85f, 0.85f, 1.0f), "Lv.%u", local_player->level());

      if (!g_name.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.40f, 0.82f, 1.0f, 1.0f), "<%s>", g_name.c_str());
      }

      if (local_player->is_in_job_mode()) {
        const auto j_name = local_player->job_name_loc();
        if (!j_name.empty()) {
          ImGui::SameLine();
          ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.40f, 1.0f), "[%s Lv.%u]", j_name.c_str(), local_player->job_level());
        }
      }

      if (local_player->is_in_pvp()) {
        const auto cape_name = local_player->pvp_cape_name_loc();
        if (!cape_name.empty()) {
          ImGui::SameLine();
          ImGui::TextColored(ImVec4(1.0f, 0.40f, 0.40f, 1.0f), "[%s]", cape_name.c_str());
        }
      }

      if (target_player && target_player != local_player) {
        ImGui::SameLine(ImGui::GetWindowWidth() - 180.0f);
        const auto t_name = ext_client::utils::string::to_utf8(target_player->user_name());
        std::string switch_label = current_main_tab == 4 ? "View Self" : ("Inspect " + (t_name.empty() ? "Target" : t_name));
        if (ext_client::render::ui_skin::game_button(switch_label.c_str(), ImVec2(160.0f, 22.0f))) {
          s_request_tab = current_main_tab == 4 ? 0 : 4;
        }
      }

      ext_client::render::ui_skin::game_separator();

      // ---------------------------------------------------------------------
      // Navigation tabs (native game style)
      // ---------------------------------------------------------------------
      if (current_main_tab == 4 && !has_target_tab) {
        s_request_tab = 0;
      }
      if (ext_client::render::ui_skin::game_tab("Overview & Stats", current_main_tab == 0)) {
        s_request_tab = 0;
      }
      ImGui::SameLine(0.0f, 2.0f);
      if (ext_client::render::ui_skin::game_tab("Equipments", current_main_tab == 1)) {
        s_request_tab = 1;
      }
      ImGui::SameLine(0.0f, 2.0f);
      if (ext_client::render::ui_skin::game_tab("Inventory (Bag)", current_main_tab == 2)) {
        s_request_tab = 2;
      }
      ImGui::SameLine(0.0f, 2.0f);
      if (ext_client::render::ui_skin::game_tab("Skills & Masteries", current_main_tab == 3)) {
        s_request_tab = 3;
      }
      if (has_target_tab) {
        ImGui::SameLine(0.0f, 2.0f);
        if (ext_client::render::ui_skin::game_tab("Target Player", current_main_tab == 4)) {
          s_request_tab = 4;
        }
      }
      }
        // ---------------------------------------------------------------------
        // TAB 0: Overview & Stats
        // ---------------------------------------------------------------------
        if (current_main_tab == 0) {
          const auto stats = local_player->get_combat_stats();

          const auto overview_name = ext_client::utils::string::to_utf8(local_player->name());
          ext_client::render::ui_skin::game_character_overview(stats, overview_name);
        }

        // ---------------------------------------------------------------------
        // TAB 1: Equipments
        // ---------------------------------------------------------------------
        if (current_main_tab == 1) {
        static int equip_sub_tab = 0;
        const auto tab_normal = ext_client::sdk::ui::get_string_utf8(L"UIIT_STT_AVATAR_VIEW_EQUIPSLOT", "Equipment");
        const auto tab_avatar = ext_client::sdk::ui::get_string_utf8(L"UIIT_STT_AVATAR_VIEW_AVATARSLOT", "Avatar");
        const auto tab_job    = ext_client::sdk::ui::get_string_utf8(L"UIIT_STT_CONFLICT_JOB_SLOT_VIEW", "Job Equipment");

        if (ext_client::render::ui_skin::game_tab(tab_normal.c_str(), equip_sub_tab == 0)) {
          equip_sub_tab = 0;
        }
        ImGui::SameLine(0.0f, 2.0f);
        if (ext_client::render::ui_skin::game_tab(tab_avatar.c_str(), equip_sub_tab == 1)) {
          equip_sub_tab = 1;
        }
        ImGui::SameLine(0.0f, 2.0f);
        if (ext_client::render::ui_skin::game_tab(tab_job.c_str(), equip_sub_tab == 2)) {
          equip_sub_tab = 2;
        }

        ImGui::Spacing();
        ImGui::TextDisabled("Hover any equipped slot to view complete item attributes & blues:");
        ImGui::Spacing();

        constexpr float k_slot_sz = 44.0f;
        constexpr float k_cell_w = k_slot_sz + 20.0f;
        constexpr float k_slot_gap = 8.0f;
        constexpr float k_label_pad = 3.0f;

        // Small centered label under a slot, clipped to the cell width.
        auto draw_slot_label = [&](const std::string& name, float cell_w) -> void {
          std::string text = name;
          ImVec2 t_sz = ImGui::CalcTextSize(text.c_str());
          if (t_sz.x > cell_w) {
            // Ellipsize long names (e.g. localized strings that do not fit)
            while (text.size() > 3 && ImGui::CalcTextSize((text + "...").c_str()).x > cell_w) {
              text.resize(text.size() - 1);
            }
            text += "...";
            t_sz = ImGui::CalcTextSize(text.c_str());
          }
          const ImVec2 p0 = ImGui::GetCursorScreenPos();
          ImDrawList* dl = ImGui::GetWindowDrawList();
          dl->PushClipRect(ImVec2(p0.x, p0.y), ImVec2(p0.x + cell_w, p0.y + t_sz.y + k_label_pad + 2.0f), true);
          dl->AddText(ImVec2(p0.x + (cell_w - t_sz.x) * 0.5f, p0.y + k_label_pad),
                      ext_client::render::ui_skin::palette::label_text, text.c_str());
          dl->PopClipRect();
          ImGui::Dummy(ImVec2(cell_w, t_sz.y + k_label_pad));
        };

        if (equip_sub_tab == 0) {
          // Equipment — native character window arrangement
          auto draw_equip_cell = [&](std::uint8_t slot_idx) -> void {
            auto* item = local_player->get_equipped_item(slot_idx);
            char id_str[32];
            std::snprintf(id_str, sizeof(id_str), "##eq_slot_%u", slot_idx);
            const auto kind = ext_client::render::ui_skin::equip_slot_kind_from_index(slot_idx);
            if (item && item->is_valid()) {
              const auto data = ext_client::sdk::game::extract_tooltip_data(item);
              ext_client::render::ui_skin::game_equip_slot(kind, id_str, &data, ImVec2(k_slot_sz, k_slot_sz), true);
            } else {
              ext_client::render::ui_skin::game_equip_slot(kind, id_str, nullptr, ImVec2(k_slot_sz, k_slot_sz), false);
            }
          };

          // Top row: weapon | shield (native window places these flanking
          // the character, per resinfo/ifequipment.txt slots 6/7 at the top)
          {
            const float avail_w = ImGui::GetContentRegionAvail().x;
            const float pair_w = k_cell_w * 2.0f + k_slot_gap;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail_w - pair_w) * 0.5f));
            ImGui::BeginGroup();
            draw_equip_cell(6);
            draw_slot_label(cic_player::equipment_slot_name_loc(6), k_cell_w);
            ImGui::EndGroup();
            ImGui::SameLine(0.0f, k_slot_gap);
            ImGui::BeginGroup();
            draw_equip_cell(7);
            draw_slot_label(cic_player::equipment_slot_name_loc(7), k_cell_w);
            ImGui::EndGroup();
          }
          ImGui::Spacing();

          if (ImGui::BeginTable("EquipNativeGrid", 3, ImGuiTableFlags_None)) {
            ImGui::TableSetupColumn("eqcol_weapon", ImGuiTableColumnFlags_WidthFixed, k_cell_w);
            ImGui::TableSetupColumn("eqcol_info", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("eqcol_armor", ImGuiTableColumnFlags_WidthFixed, k_cell_w);

            ImGui::TableNextRow();

            // Left column: helm, breast, leg, earring, ring 1
            // (native left column of the character window)
            ImGui::TableSetColumnIndex(0);
            for (const std::uint8_t slot : {0, 1, 4, 9, 11}) {
              ImGui::BeginGroup();
              draw_equip_cell(slot);
              draw_slot_label(cic_player::equipment_slot_name_loc(slot), k_cell_w);
              ImGui::EndGroup();
            }

            // Center: character identity panel
            ImGui::TableSetColumnIndex(1);
            {
              const ImVec2 ip0 = ImGui::GetCursorScreenPos();
              const float ip_w = ImGui::GetContentRegionAvail().x;
              const float label_h = ImGui::GetTextLineHeight() + k_label_pad;
              const float ip_h = (k_slot_sz + label_h) * 5.0f;
              ext_client::render::ui_skin::game_inset_panel(ImVec2(ip_w, ip_h));

              const auto p_name = ext_client::utils::string::to_utf8(local_player->name());
              const auto g_name = ext_client::utils::string::to_utf8(local_player->guild_name());
              const auto player_lbl = ext_client::sdk::ui::get_string_utf8(L"UIIT_CTL_PARTYMATCH_PSEARCH_OBJECTCOMBAT", "Player");

              auto draw_centered = [&](const std::string& text, ImU32 col) -> void {
                if (text.empty()) {
                  return;
                }
                const ImVec2 t_sz = ImGui::CalcTextSize(text.c_str());
                const float cy = ImGui::GetCursorScreenPos().y;
                ImDrawList* cdl = ImGui::GetWindowDrawList();
                cdl->AddText(ImVec2(ip0.x + (ip_w - t_sz.x) * 0.5f, cy), col, text.c_str());
                ImGui::Dummy(ImVec2(ip_w, ImGui::GetTextLineHeight()));
              };

              ImGui::SetCursorScreenPos(ImVec2(ip0.x, ip0.y + std::max(14.0f, ip_h * 0.5f - 40.0f)));
              draw_centered(!p_name.empty() ? p_name : std::string(player_lbl), ext_client::render::ui_skin::palette::gold_text);
              char lvl_buf[32];
              std::snprintf(lvl_buf, sizeof(lvl_buf), "Lv. %u", local_player->level());
              draw_centered(lvl_buf, ext_client::render::ui_skin::palette::value_text);
              draw_centered(g_name.empty() ? std::string() : ("<" + g_name + ">"), ext_client::render::ui_skin::palette::label_text);
              if (local_player->is_in_job_mode()) {
                const auto j_name = local_player->job_name_loc();
                if (!j_name.empty()) {
                  char job_buf[96];
                  std::snprintf(job_buf, sizeof(job_buf), "[%s Lv.%u]", j_name.c_str(), local_player->job_level());
                  draw_centered(job_buf, ext_client::render::ui_skin::palette::gold_text);
                }
              }
              if (local_player->is_in_pvp()) {
                const auto cape_name = local_player->pvp_cape_name_loc();
                if (!cape_name.empty()) {
                  draw_centered("[" + cape_name + "]", IM_COL32(230, 110, 110, 255));
                }
              }

              ImGui::SetCursorScreenPos(ImVec2(ip0.x, ip0.y + ip_h));
            }

            // Right column: shoulder, hand, foot, necklace, ring 2
            // (native right column of the character window)
            ImGui::TableSetColumnIndex(2);
            for (const std::uint8_t slot : {2, 3, 5, 10, 12}) {
              ImGui::BeginGroup();
              draw_equip_cell(slot);
              draw_slot_label(cic_player::equipment_slot_name_loc(slot), k_cell_w);
              ImGui::EndGroup();
            }

            ImGui::EndTable();
          }

          // Bottom-right: job dress (native bottom-right slot, below ring 2)
          ImGui::Spacing();
          {
            const float avail_w = ImGui::GetContentRegionAvail().x;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, avail_w - k_cell_w));
            ImGui::BeginGroup();
            draw_equip_cell(8);
            draw_slot_label(cic_player::equipment_slot_name_loc(8), k_cell_w);
            ImGui::EndGroup();
          }
        } else if (equip_sub_tab == 1) {
          // Avatar — native avatar slot arrangement (resinfo/ifequipment.txt:
          // dress/hat on the first row, attachment/flag on the second,
          // devil's spirit bottom-left)
          constexpr float k_av_sz = 52.0f;
          constexpr float k_av_gap = 10.0f;
          constexpr float k_av_cell = k_av_sz + 10.0f;

          auto draw_avatar_cell = [&](std::uint8_t slot_idx) -> void {
            auto* item = local_player->get_avatar_item(slot_idx);
            char id_str[32];
            std::snprintf(id_str, sizeof(id_str), "##av_slot_%u", slot_idx);
            ImGui::BeginGroup();
            if (item && item->is_valid()) {
              const auto data = ext_client::sdk::game::extract_tooltip_data(item);
              ext_client::render::ui_skin::game_avatar_slot(slot_idx, id_str, &data, ImVec2(k_av_sz, k_av_sz), true);
            } else {
              ext_client::render::ui_skin::game_avatar_slot(slot_idx, id_str, nullptr, ImVec2(k_av_sz, k_av_sz), false);
            }
            draw_slot_label(cic_player::avatar_slot_name_loc(slot_idx), k_av_cell);
            ImGui::EndGroup();
          };

          const float av_avail = ImGui::GetContentRegionAvail().x;
          const float av_pair_w = k_av_cell * 2.0f + k_av_gap;
          const float av_x_off = std::max(0.0f, (av_avail - av_pair_w) * 0.5f);

          ImGui::Spacing();
          ImGui::SetCursorPosX(ImGui::GetCursorPosX() + av_x_off);
          draw_avatar_cell(0);
          ImGui::SameLine(0.0f, k_av_gap);
          draw_avatar_cell(2);

          ImGui::Spacing();
          ImGui::SetCursorPosX(ImGui::GetCursorPosX() + av_x_off);
          draw_avatar_cell(1);
          ImGui::SameLine(0.0f, k_av_gap);
          draw_avatar_cell(3);

          ImGui::Spacing();
          ImGui::SetCursorPosX(ImGui::GetCursorPosX() + av_x_off);
          draw_avatar_cell(4);
        } else if (equip_sub_tab == 2) {
          // Job Equipment — compact centered slot grid (4 / 4 / 3)
          constexpr float k_job_sz = 40.0f;
          constexpr float k_job_gap = 8.0f;
          constexpr float k_job_cell = k_job_sz + 8.0f;
          constexpr int k_job_rows[3] = {4, 4, 3};

          ImGui::Spacing();
          std::uint8_t job_slot_idx = 0;
          const float job_avail = ImGui::GetContentRegionAvail().x;
          for (int r = 0; r < 3; ++r) {
            const float row_w = k_job_cell * static_cast<float>(k_job_rows[r]) + k_job_gap * static_cast<float>(k_job_rows[r] - 1);
            const float job_x_off = std::max(0.0f, (job_avail - row_w) * 0.5f);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + job_x_off);
            for (int c = 0; c < k_job_rows[r]; ++c) {
              if (c > 0) {
                ImGui::SameLine(0.0f, k_job_gap);
              }
              auto* item = local_player->get_job_equipped_item(job_slot_idx);
              char id_str[32];
              std::snprintf(id_str, sizeof(id_str), "##job_slot_%u", job_slot_idx);

              ImGui::BeginGroup();
              if (item && item->is_valid()) {
                const auto data = ext_client::sdk::game::extract_tooltip_data(item);
                ext_client::render::ui_skin::game_slot(id_str, &data, ImVec2(k_job_sz, k_job_sz), true);
              } else {
                ext_client::render::ui_skin::game_slot(id_str, nullptr, ImVec2(k_job_sz, k_job_sz), false);
              }
              draw_slot_label(cic_player::job_slot_name_loc(job_slot_idx), k_job_cell);
              ImGui::EndGroup();
              ++job_slot_idx;
            }
            ImGui::Spacing();
          }
        }
      }

      // ---------------------------------------------------------------------
      // TAB 2: Native inventory artwork with 32-slot bag pages and equipment.
      // ---------------------------------------------------------------------
      if (current_main_tab == 2) render_native_inventory(*local_player);
      if (current_main_tab == 3) render_native_skills(*local_player);

      // ---------------------------------------------------------------------
      // Skill details: searchable tree and table inspector.
      // ---------------------------------------------------------------------
      if (current_main_tab == 5) render_skill_details(local_player);

      // ---------------------------------------------------------------------
      // TAB 4: Target Player
      // ---------------------------------------------------------------------
      if (has_target_tab && current_main_tab == 4) {
        const wchar_t* raw_tname = target_player->user_name();
        const auto t_name = (raw_tname && ext_client::utils::memory::is_readable_ptr(raw_tname))
                              ? ext_client::utils::string::to_utf8(raw_tname)
                              : std::string{};
        const wchar_t* raw_gname = target_player->user_guild_name();
        const auto g_name = (raw_gname && ext_client::utils::memory::is_readable_ptr(raw_gname))
                              ? ext_client::utils::string::to_utf8(raw_gname)
                              : std::string{};
        const auto target_lbl = ext_client::sdk::ui::get_string_utf8(L"UIIT_CTL_PARTYMATCH_PSEARCH_OBJECTCOMBAT", "Target");
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "%s (Lv.%u)", t_name.empty() ? target_lbl.c_str() : t_name.c_str(), target_player->get_level());
        if (!g_name.empty()) {
          ImGui::SameLine();
          ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "<%s>", g_name.c_str());
        }
        if (target_player->is_in_job_mode()) {
          const auto j_name = target_player->job_name_loc();
          if (!j_name.empty()) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.4f, 1.0f), "[%s Lv.%u]", j_name.c_str(), target_player->job_level());
          }
        }
        if (target_player->is_in_pvp()) {
          const auto cape_name = target_player->pvp_cape_name_loc();
          if (!cape_name.empty()) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "[%s]", cape_name.c_str());
          }
        }
        ext_client::render::ui_skin::game_separator();

        const auto col_slot = ext_client::sdk::ui::get_string_utf8(L"UIIT_STT_ARMOR_POSITION", "Slot");
        const auto col_item = ext_client::sdk::ui::get_string_utf8(L"UIIT_STT_ITEM_TYPE", "Item");
        const auto empty_str = "<" + ext_client::sdk::ui::get_string_utf8(L"UIIT_STT_SOCKET_EMPTY_SLOT", "Empty") + ">";

        if (ImGui::BeginTable("TargetEquipGrid", 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchProp)) {
          ImGui::TableSetupColumn(col_slot.c_str(), ImGuiTableColumnFlags_WidthFixed, 80.0f);
          ImGui::TableSetupColumn(col_item.c_str(), ImGuiTableColumnFlags_WidthStretch);
          ImGui::TableSetupColumn("Plus", ImGuiTableColumnFlags_WidthFixed, 50.0f);
          ImGui::TableHeadersRow();

          for (std::uint8_t vs = 0; vs < 9; ++vs) {
            const auto eq = target_player->get_visual_equip(vs);
            auto* ref = eq.ref_item_id ? cref_obj_item::get(eq.ref_item_id) : nullptr;

            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);
            ImGui::TextColored(ImVec4(0.7f, 0.8f, 0.9f, 1.0f), "%s", cic_user::visual_slot_name_loc(vs).c_str());

            ImGui::TableSetColumnIndex(1);
            char id_str[32];
            std::snprintf(id_str, sizeof(id_str), "##tgt_slot_%u", vs);

            if (ref) {
              const auto title = ref->name();
              const auto display_title = !title.empty() ? title : ext_client::utils::string::to_utf8(ref->code_name().c_str());
              auto data = ext_client::sdk::game::extract_tooltip_data_from_ref(ref, eq.plus_opt);
              if (data.title.empty()) data.title = display_title;

              ext_client::render::ui_skin::game_equip_slot(ext_client::render::ui_skin::visual_slot_kind_from_index(vs), id_str, &data, ImVec2(36.0f, 36.0f), true);
              ImGui::SameLine(0.0f, 6.0f);
              ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);

              ImVec4 text_col = ref->is_sox() ? ImVec4(1.0f, 0.82f, 0.15f, 1.0f) :
                                ((eq.plus_opt > 0) ? ImVec4(1.0f, 0.85f, 0.25f, 1.0f) : ImVec4(0.95f, 0.95f, 0.95f, 1.0f));
              ImGui::PushStyleColor(ImGuiCol_Text, text_col);
              char sel_id[36];
              std::snprintf(sel_id, sizeof(sel_id), "##tgt_sel_%u", vs);
              ImGui::Selectable((display_title + sel_id).c_str(), false, ImGuiSelectableFlags_None);
              ImGui::PopStyleColor();
              if (ImGui::IsItemHovered()) {
                ext_client::render::render_item_tooltip_from_data(data);
              }
            } else {
              ext_client::render::ui_skin::game_equip_slot(ext_client::render::ui_skin::visual_slot_kind_from_index(vs), id_str, nullptr, ImVec2(36.0f, 36.0f), false);
              ImGui::SameLine(0.0f, 6.0f);
              ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);
              ImGui::TextDisabled("%s", empty_str.c_str());
            }

            ImGui::TableSetColumnIndex(2);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 2.0f);
            if (ref && eq.plus_opt > 0) {
              ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f), "+%u", eq.plus_opt);
            } else if (ref) {
              ImGui::TextDisabled("+0");
            } else {
              ImGui::TextDisabled("-");
            }
          }
          ImGui::EndTable();
        }
        ImGui::Spacing();
        ext_client::render::ui_skin::game_separator();
        ImGui::Spacing();
        ImGui::TextDisabled("Note: Silkroad server network protocol only sends visual equipment and basic identity (Level, HP, Guild, Job) for other players. Combat stats (Attack/Defense/Balance) are computed locally by each client.");
      }
    }
  }

    ext_client::render::ui_skin::end_game_window();
  }

  auto handle_menu(menu_builder& ui) -> void {
    ui.section("Target HUD Enhancements");

    auto& tw = ext_client::core::config::data().target_window;
    ui.checkbox("Enable Target Window Enhancements", &tw.enabled);
    ui.checkbox("Display HP Percent on Gauge", &tw.show_hp_percent);
    ui.checkbox("Display Exact 3D Distance in Meters", &tw.show_distance);

  }

  auto handle_inspector_menu(menu_builder& ui) -> void {
    auto& tw = ext_client::core::config::data().target_window;
    ui.spacing();
    ui.section("Equipment Inspector");
    ui.checkbox("Show Equipment Inspector Window", &tw.show_equipment_inspector);
    auto open_view = [&](int tab) {
      s_request_tab = tab;
      s_inspect_window_open = false;
      s_inspect_target_uid = 0;
      if (!tw.show_equipment_inspector) {
        tw.show_equipment_inspector = true;
        ui.note_dirty();
      }
    };
    if (ui.button("Character##inspector_open")) open_view(0);
    ui.same_line();
    if (ui.button("Inventory##inspector_open")) open_view(2);
    ui.same_line();
    if (ui.button("Skill##inspector_open")) open_view(3);
    auto* iface = cg_interface::get();
    auto* selected = iface ? iface->target_entity() : nullptr;
    if (selected && selected->is_player()) {
      if (ui.button("Inspect Selected Player")) {
        s_request_tab = 4;
        s_inspect_target_uid = selected->get_unique_id();
        s_inspect_window_open = true;
      }
    } else {
      ui.text_disabled("Select a player to inspect their visible equipment.");
    }
    ui.text_disabled("You can also right-click inside the inspector to switch views.");
  }

  auto reset_inspector() -> void {
    s_inspect_window_open = false;
    s_inspect_target_uid = 0;
    reset_native_inspector();
  }

  auto initialize() -> void {
    {
      REGISTER_PLUGIN("target_hp", "Target HUD");
      ADD_EVENT(EVENT_ON_MENU, handle_menu);
      ADD_EVENT(EVENT_ON_MENU_OVERLAY, [](menu_draw_context&) { render_target_overlay(); });
    }
    {
      REGISTER_PLUGIN("equipment_inspector", "Equipment Inspector");
      ADD_EVENT(EVENT_ON_MENU, handle_inspector_menu);
      ADD_EVENT(EVENT_ON_SET_CHILD_PROCESS, [](set_child_process_context&) { reset_inspector(); });
      ADD_EVENT(EVENT_ON_CHAR_SELECT_ENTER, [](char_select_enter_context&) { reset_inspector(); });
      ADD_EVENT(EVENT_ON_MENU_OVERLAY, [](menu_draw_context&) { render_equipment_inspector(); });
    }
  }

  PLUGIN_INIT(initialize);
} // namespace ext_client::plugins::target_window
