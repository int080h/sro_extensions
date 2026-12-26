#include "pch.hpp"
#include "plugins/target_window/native_inspector.hpp"
#include "render/game_ui_skin.hpp"
#include "render/item_icon_renderer.hpp"
#include "sdk/game/c_skill_manager.hpp"
#include "sdk/game/cref_skill.hpp"
#include "sdk/game/cic_player.hpp"
#include "sdk/ui/cui_string_manager.hpp"
#include "utils/string.hpp"
#include "utils/refresh_gate.hpp"
#include <chrono>
#include <algorithm>
#include <unordered_map>
#include <vector>

namespace ext_client::plugins::target_window {
  namespace {
    struct skill_snapshot {
      utils::refresh_gate refresh;
      cic_player* owner{};
      std::uint32_t sp{};
      std::uint8_t level{};
      std::uint32_t total_mastery{}, mastery_cap{};
      bool has_europe{}, has_china{};
      std::vector<c_skill_manager::s_learned_mastery> masteries;
      std::vector<std::uint32_t> skill_ids;
      std::vector<c_skill_manager::s_skill_details> details;
    } snapshot;
  }
  void reset_skill_details() { snapshot = skill_snapshot{}; }

  void render_skill_details(cic_player* local_player) {
    using utils::string::format_thousands;

    const auto now = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count());
    const auto sp = local_player ? local_player->sp() : 0;
    const auto level = local_player ? local_player->level() : 0;
    if (snapshot.refresh.ready(now, snapshot.owner != local_player || snapshot.sp != sp || snapshot.level != level)) {
      snapshot.masteries = c_skill_manager::get_learned_masteries();
      snapshot.skill_ids = c_skill_manager::get_learned_skill_ids();
      snapshot.details.clear();
      snapshot.details.reserve(snapshot.skill_ids.size());
      for (const auto id : snapshot.skill_ids) snapshot.details.push_back(c_skill_manager::get_skill_details(id));
      snapshot.owner = local_player;
      snapshot.sp = sp;
      snapshot.level = level;
      snapshot.has_europe = false;
      snapshot.has_china = false;
      for (const auto& mastery : snapshot.masteries) {
        snapshot.has_europe |= mastery.id >= 513 && mastery.id <= 518;
        snapshot.has_china |= (mastery.id >= 1 && mastery.id <= 7) ||
          (mastery.id >= 257 && mastery.id <= 263) || mastery.id == 276;
      }
      if (!snapshot.has_europe && !snapshot.has_china) snapshot.has_europe = true;
      snapshot.total_mastery = c_skill_manager::get_total_mastery_level();
      snapshot.mastery_cap = c_skill_manager::get_max_mastery_cap(snapshot.has_europe, level);
    }
    const auto& masteries = snapshot.masteries;
    const auto& skill_ids = snapshot.skill_ids;
    const auto& detailed_skills = snapshot.details;

    static int skill_category = 0; // 0=All, 1=Attack, 2=Buff, 3=Passive
    static int s_skill_view_mode = 0; // 0 = Native Tree (8 slots/series), 1 = Table View
    static int s_active_archetype = -1; // 0=Melee/Weapon, 1=Caster/Force, 2=Buff, 3=Job, 4=All
    static std::uint32_t s_active_mastery_id = 0;
    static char skill_search[64] = "";

    // Search string lowercase
    const std::string s_search = skill_search;
    std::string search_lower = s_search;
    std::transform(search_lower.begin(), search_lower.end(), search_lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    // Total mastery levels (calculated natively via sub_B10010)
    const std::uint32_t total_mastery_lvl = snapshot.total_mastery;

    // Local player Skill Points (SP)
    const std::uint32_t player_sp = sp;

    // Check if character has European or Chinese masteries
    const bool has_europe = snapshot.has_europe;
    const bool has_china = snapshot.has_china;

    const std::uint32_t max_mastery_cap = snapshot.mastery_cap;

    // Define Archetypes
    struct s_archetype_def {
      int id;
      std::string label;
      std::vector<std::uint32_t> mastery_ids;
    };

    std::vector<s_archetype_def> archetypes;
    if (has_europe) {
      archetypes.push_back({0, ext_client::sdk::ui::get_string_utf8(L"UIIT_CTL_WARRIOR_SKILL", "Melee"), {513, 515}});
      archetypes.push_back({1, ext_client::sdk::ui::get_string_utf8(L"UIIT_CTL_WIZARD_SKILL", "Caster"), {514, 516}});
      archetypes.push_back({2, ext_client::sdk::ui::get_string_utf8(L"UIIT_CTL_BARD_SKILL", "Buff"), {517, 518}});
      archetypes.push_back({3, ext_client::sdk::ui::get_string_utf8(L"UIIT_CTL_CONFLICT_MERCHANT", "Job"), {1000, 277, 264, 255, 115, 101, 102, 103}});
      archetypes.push_back({4, ext_client::sdk::ui::get_string_utf8(L"UIIT_CTL_PARTYMATCH_PSEARCH_OBJECTALL", "All"), {}});
    } else {
      archetypes.push_back({0, ext_client::sdk::ui::get_string_utf8(L"SN_TAB_WEAPON", "Weapon"), {1, 2, 3, 257, 258, 259}});
      archetypes.push_back({1, ext_client::sdk::ui::get_string_utf8(L"UIIT_CTL_FORCE_SKILL", "Force"), {4, 5, 6, 7, 260, 261, 262, 276}});
      archetypes.push_back({2, ext_client::sdk::ui::get_string_utf8(L"UIIT_CTL_CONFLICT_MERCHANT", "Job"), {1000, 277, 264, 255, 115, 101, 102, 103}});
      archetypes.push_back({3, ext_client::sdk::ui::get_string_utf8(L"UIIT_CTL_PARTYMATCH_PSEARCH_OBJECTALL", "All"), {}});
    }

    // Auto-select initial archetype & mastery
    if (s_active_archetype == -1) {
      std::uint32_t best_mid = 0;
      std::uint8_t best_lvl = 0;
      for (const auto& m : masteries) {
        if (m.id == 1000 || m.id == 255 || m.id == 277 || m.id == 264) continue;
        if (m.level > best_lvl) {
          best_lvl = m.level;
          best_mid = m.id;
        }
      }
      if (best_mid == 0 && !masteries.empty()) {
        best_mid = masteries.front().id;
      }

      s_active_mastery_id = best_mid;
      s_active_archetype = 0;
      for (const auto& arch : archetypes) {
        for (const auto mid : arch.mastery_ids) {
          if (mid == best_mid) {
            s_active_archetype = arch.id;
            break;
          }
        }
      }
    }

    const bool is_job_archetype = (has_europe && s_active_archetype == 3) || (!has_europe && s_active_archetype == 2);
    const bool is_job_active = is_job_archetype || (s_active_mastery_id == 1000 || s_active_mastery_id == 277 ||
                                                    s_active_mastery_id == 264 || s_active_mastery_id == 255 ||
                                                    s_active_mastery_id == 115);

    // =====================================================================
    // 1. TOP ARCHETYPE TABS (Native Silkroad Style)
    // =====================================================================
    ImGui::Spacing();
    for (std::size_t ai = 0; ai < archetypes.size(); ++ai) {
      const auto& arch = archetypes[ai];
      const bool is_arch_active = (s_active_archetype == arch.id);

      char arch_btn_id[64];
      std::snprintf(arch_btn_id, sizeof(arch_btn_id), "%s##arch_%d", arch.label.c_str(), arch.id);
      if (ext_client::render::ui_skin::game_button(arch_btn_id, ImVec2(76.0f, 26.0f), is_arch_active)) {
        s_active_archetype = arch.id;
        if (!arch.mastery_ids.empty()) {
          s_active_mastery_id = arch.mastery_ids.front();
          for (const auto mid : arch.mastery_ids) {
            for (const auto& m : masteries) {
              if (m.id == mid && m.level > 0) {
                s_active_mastery_id = mid;
                break;
              }
            }
          }
        } else {
          s_active_mastery_id = 0; // All
        }
      }

      if (ai + 1 < archetypes.size()) {
        ImGui::SameLine(0.0f, 4.0f);
      }
    }

    // View mode toggle on the far right of archetype bar
    ImGui::SameLine(ImGui::GetWindowWidth() - 170.0f);
    if (ext_client::render::ui_skin::game_button("Skill Tree##skl_view", ImVec2(0.0f, 0.0f), s_skill_view_mode == 0)) s_skill_view_mode = 0;
    ImGui::SameLine(0.0f, 4.0f);
    if (ext_client::render::ui_skin::game_button("Table##skl_view", ImVec2(0.0f, 0.0f), s_skill_view_mode == 1)) s_skill_view_mode = 1;

    // =====================================================================
    // 2. MASTERY SUB-TABS (Under Active Archetype)
    // =====================================================================
    ImGui::Spacing();
    std::vector<std::uint32_t> sub_tab_mids;
    if (is_job_archetype) {
      sub_tab_mids = {1000};
    } else {
      for (const auto& arch : archetypes) {
        if (arch.id == s_active_archetype) {
          sub_tab_mids = arch.mastery_ids;
          break;
        }
      }
    }

    if (sub_tab_mids.empty()) {
      // When 'All' archetype is active:
      sub_tab_mids.push_back(0);
      for (const auto& m : masteries) {
        if (m.level > 0 || m.id == 1000) {
          sub_tab_mids.push_back(m.id);
        }
      }
      if (sub_tab_mids.size() == 1) {
        for (const auto& m : masteries) {
          sub_tab_mids.push_back(m.id);
        }
      }
      bool has_job_sub = false;
      for (const auto mid : sub_tab_mids) {
        if (mid == 1000) { has_job_sub = true; break; }
      }
      if (!has_job_sub) {
        for (const auto& sk : detailed_skills) {
          if (sk.is_job_skill || sk.mastery_id == 1000) {
            sub_tab_mids.push_back(1000);
            break;
          }
        }
      }
    } else if (!has_europe && !is_job_archetype) {
      // For Chinese archetypes, filter duplicate IDs that aren't in masteries
      std::vector<std::uint32_t> filtered_mids;
      for (const auto mid : sub_tab_mids) {
        bool in_masteries = false;
        for (const auto& m : masteries) {
          if (m.id == mid) {
            in_masteries = true;
            break;
          }
        }
        if (in_masteries) {
          filtered_mids.push_back(mid);
        }
      }
      if (!filtered_mids.empty()) {
        sub_tab_mids = filtered_mids;
      }
    }

    // Safety sync: ensure s_active_mastery_id is valid within sub_tab_mids
    bool is_mid_in_subtabs = false;
    for (const auto mid : sub_tab_mids) {
      if (mid == s_active_mastery_id) {
        is_mid_in_subtabs = true;
        break;
      }
    }
    if (!is_mid_in_subtabs && !sub_tab_mids.empty()) {
      s_active_mastery_id = sub_tab_mids.front();
      for (const auto mid : sub_tab_mids) {
        for (const auto& m : masteries) {
          if (m.id == mid && m.level > 0) {
            s_active_mastery_id = mid;
            break;
          }
        }
      }
    }

    if (!sub_tab_mids.empty()) {
      ImGui::BeginGroup();
      for (std::size_t mi = 0; mi < sub_tab_mids.size(); ++mi) {
        const auto mid = sub_tab_mids[mi];
        const std::string m_name = (mid == 0) ? "All" : c_skill_manager::get_mastery_name_by_id(mid);
        std::uint8_t m_lvl = 0;
        if (is_job_active || mid == 1000 || mid == 277 || mid == 264 || mid == 255) {
          m_lvl = local_player ? local_player->job_level() : 0;
        } else if (mid > 0) {
          for (const auto& m : masteries) {
            if (m.id == mid) {
              m_lvl = m.level;
              break;
            }
          }
        }

        const bool is_this_m_active = (s_active_mastery_id == mid);

        char sub_label[64];
        if (mid == 0) {
          std::snprintf(sub_label, sizeof(sub_label), "All Skills##sub_m_0");
        } else if (m_lvl > 0) {
          std::snprintf(sub_label, sizeof(sub_label), "%s (Lv.%u)##sub_m_%u", m_name.c_str(), m_lvl, mid);
        } else {
          std::snprintf(sub_label, sizeof(sub_label), "%s##sub_m_%u", m_name.c_str(), mid);
        }

        if (ext_client::render::ui_skin::game_button(sub_label, ImVec2(0.0f, 22.0f), is_this_m_active)) {
          s_active_mastery_id = mid;
        }

        if (mi + 1 < sub_tab_mids.size()) {
          ImGui::SameLine(0.0f, 6.0f);
        }
      }
      ImGui::EndGroup();
    }

    // =====================================================================
    // 3. MASTERY HEADER BANNER (Emblem + Name + Level Badge)
    // =====================================================================
    ImGui::Spacing();
    std::string active_m_name = (s_active_mastery_id > 0)
                                    ? c_skill_manager::get_mastery_name_by_id(s_active_mastery_id)
                                    : "All";
    std::uint8_t active_m_level = 0;
    if (is_job_active || s_active_mastery_id == 1000 || s_active_mastery_id == 277 || s_active_mastery_id == 264 || s_active_mastery_id == 255) {
      active_m_name = ext_client::sdk::ui::get_string_utf8(L"UIIT_STT_CONFLICT_JOB_SKILL", "Job Skills");
      active_m_level = local_player ? local_player->job_level() : 0;
    } else {
      for (const auto& m : masteries) {
        if (m.id == s_active_mastery_id) {
          active_m_level = m.level;
          break;
        }
      }
    }

    const ImVec2 head_p0 = ImGui::GetCursorScreenPos();
    const float head_w = ImGui::GetContentRegionAvail().x;
    const float head_h = 36.0f;
    const ImVec2 head_p1(head_p0.x + head_w, head_p0.y + head_h);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Background: Silkroad dark metallic recessed bar
    dl->AddRectFilled(head_p0, head_p1, IM_COL32(12, 18, 28, 240), 4.0f);
    dl->AddRect(head_p0, head_p1, IM_COL32(40, 60, 88, 200), 4.0f, 0, 1.5f);

    // Circular Emblem disc on left
    const ImVec2 emblem_center(head_p0.x + 18.0f, head_p0.y + 18.0f);
    dl->AddCircleFilled(emblem_center, 12.0f, IM_COL32(20, 45, 75, 255));
    dl->AddCircle(emblem_center, 12.0f, IM_COL32(80, 160, 240, 255), 0, 1.5f);

    const char emblem_glyph[2] = {active_m_name.empty() ? 'A' : active_m_name[0], '\0'};
    const ImVec2 g_sz = ImGui::CalcTextSize(emblem_glyph);
    dl->AddText(ImVec2(emblem_center.x - g_sz.x * 0.5f, emblem_center.y - g_sz.y * 0.5f),
                IM_COL32(200, 235, 255, 255), emblem_glyph);

    // Mastery Name text
    char title_buf[128];
    if (is_job_active || s_active_mastery_id == 1000 || s_active_mastery_id == 277 || s_active_mastery_id == 264 || s_active_mastery_id == 255) {
      std::snprintf(title_buf, sizeof(title_buf), "%s", active_m_name.c_str());
    } else if (s_active_mastery_id > 0) {
      if (active_m_name.find("Mastery") == std::string::npos &&
          active_m_name.find("mastery") == std::string::npos &&
          active_m_name.find("Skills") == std::string::npos &&
          active_m_name.find("skills") == std::string::npos) {
        std::snprintf(title_buf, sizeof(title_buf), "%s Mastery", active_m_name.c_str());
      } else {
        std::snprintf(title_buf, sizeof(title_buf), "%s", active_m_name.c_str());
      }
    } else {
      std::snprintf(title_buf, sizeof(title_buf), "All Learned Skills");
    }
    dl->AddText(ImVec2(head_p0.x + 36.0f, head_p0.y + 9.0f), IM_COL32(230, 240, 255, 255), title_buf);

    // Level Badge on right
    if (s_active_mastery_id > 0 || is_job_active) {
      char lvl_box_buf[32];
      std::snprintf(lvl_box_buf, sizeof(lvl_box_buf), "Lv %u", active_m_level);
      const ImVec2 lvl_text_sz = ImGui::CalcTextSize(lvl_box_buf);
      const float badge_w = lvl_text_sz.x + 16.0f;
      const ImVec2 b0(head_p1.x - badge_w - 8.0f, head_p0.y + 6.0f);
      const ImVec2 b1(head_p1.x - 8.0f, head_p0.y + head_h - 6.0f);
      dl->AddRectFilled(b0, b1, IM_COL32(8, 12, 18, 220), 3.0f);
      dl->AddRect(b0, b1, IM_COL32(60, 90, 130, 180), 3.0f);
      dl->AddText(ImVec2(b0.x + 8.0f, b0.y + 4.0f), IM_COL32(80, 220, 255, 255), lvl_box_buf);
    } else {
      char total_buf[64];
      std::snprintf(total_buf, sizeof(total_buf), "%zu Skills", detailed_skills.size());
      const ImVec2 lvl_text_sz = ImGui::CalcTextSize(total_buf);
      const float badge_w = lvl_text_sz.x + 16.0f;
      const ImVec2 b0(head_p1.x - badge_w - 8.0f, head_p0.y + 6.0f);
      const ImVec2 b1(head_p1.x - 8.0f, head_p0.y + head_h - 6.0f);
      dl->AddRectFilled(b0, b1, IM_COL32(8, 12, 18, 220), 3.0f);
      dl->AddRect(b0, b1, IM_COL32(60, 90, 130, 180), 3.0f);
      dl->AddText(ImVec2(b0.x + 8.0f, b0.y + 4.0f), IM_COL32(80, 220, 255, 255), total_buf);
    }

    ImGui::Dummy(ImVec2(head_w, head_h));
    ImGui::Spacing();

    // Filter / Search Row
    ImGui::SetNextItemWidth(130.0f);
    ImGui::InputTextWithHint("##SkillTreeSearch", "Search Skill...", skill_search, sizeof(skill_search));
    ImGui::SameLine(0.0f, 12.0f);

    if (ext_client::render::ui_skin::game_button("All##cat", ImVec2(0.0f, 0.0f), skill_category == 0)) skill_category = 0;
    ImGui::SameLine(0.0f, 4.0f);
    if (ext_client::render::ui_skin::game_button("Attack##cat", ImVec2(0.0f, 0.0f), skill_category == 1)) skill_category = 1;
    ImGui::SameLine(0.0f, 4.0f);
    if (ext_client::render::ui_skin::game_button("Buff##cat", ImVec2(0.0f, 0.0f), skill_category == 2)) skill_category = 2;
    ImGui::SameLine(0.0f, 4.0f);
    if (ext_client::render::ui_skin::game_button("Passive##cat", ImVec2(0.0f, 0.0f), skill_category == 3)) skill_category = 3;

    ImGui::Spacing();

    // =====================================================================
    // 4. SKILL TREE / BRANCH ROWS (View Mode 0) or TABLE VIEW (View Mode 1)
    // =====================================================================
    if (s_skill_view_mode == 0) {
      ImGui::BeginChild("NativeSkillTreeScroll", ImVec2(0.0f, 320.0f), true, ImGuiWindowFlags_None);

      // 1. Filter active skills for the current view
      std::vector<c_skill_manager::s_skill_details> active_skills;
      active_skills.reserve(detailed_skills.size());

      for (const auto& sk : detailed_skills) {
        const bool is_this_skill_job = sk.is_job_skill || sk.mastery_id == 1000 || sk.mastery_id == 277 ||
                                       sk.mastery_id == 264 || sk.mastery_id == 255 || sk.mastery_id == 115 ||
                                       ((sk.mastery_id > 0xFFFF) && ((sk.mastery_id >> 16) == 1000 || (sk.mastery_id >> 16) == 277 || (sk.mastery_id >> 16) == 264 || (sk.mastery_id >> 16) == 255 || (sk.mastery_id >> 16) == 115));

        if (is_job_active) {
          if (!is_this_skill_job) {
            continue;
          }
        } else if (s_active_mastery_id != 0) {
          const std::uint32_t sk_mid = (sk.mastery_id > 0xFFFF) ? (sk.mastery_id >> 16) : sk.mastery_id;
          if (is_this_skill_job || sk_mid != s_active_mastery_id) {
            continue;
          }
        }
        if (skill_category == 1 && sk.skill_type != 1) continue;
        if (skill_category == 2 && sk.skill_type != 2) continue;
        if (skill_category == 3 && sk.skill_type != 0) continue;
        if (!search_lower.empty()) {
          std::string name_l = sk.name;
          std::transform(name_l.begin(), name_l.end(), name_l.begin(),
                         [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
          if (name_l.find(search_lower) == std::string::npos && sk.code_name.find(search_lower) == std::string::npos) {
            continue;
          }
        }
        active_skills.push_back(sk);
      }

      if (active_skills.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("No skills match the selected mastery and filter.");
      } else {
        // Silkroad Native Skill Board Layout:
        // Query exact mastery row count from game engine (e.g. Wizard = 9 rows, Bicheon = 8 rows)
        int engine_rows = (s_active_mastery_id > 0) ? c_skill_manager::get_mastery_row_count(s_active_mastery_id) : 0;
        int max_skill_row = -1;
        for (const auto& sk : active_skills) {
          if (sk.branch_index > max_skill_row) {
            max_skill_row = sk.branch_index;
          }
        }
        int num_rows = std::max(engine_rows, max_skill_row + 1);
        if (num_rows <= 0) {
          num_rows = active_skills.empty() ? 0 : 1;
        }

        const float slot_sz = 36.0f;
        const float gap = 4.0f;

        for (int b = 0; b < num_rows; ++b) {
          // Determine number of slots in this row (standard Silkroad bar has 8 slots: 0..7)
          int row_max_slot = 7;
          for (const auto& sk : active_skills) {
            if (sk.branch_index == b && sk.slot_index > row_max_slot) {
              row_max_slot = std::min(sk.slot_index, 11);
            }
          }
          const int num_slots_in_row = row_max_slot + 1;

          // Collect the slots for row b
          std::vector<const c_skill_manager::s_skill_details*> chain_slots(num_slots_in_row, nullptr);
          const c_skill_manager::s_skill_details* branch_rep = nullptr;

          for (const auto& sk : active_skills) {
            if (sk.branch_index == b) {
              if (!branch_rep && !sk.icon_path.empty()) {
                branch_rep = &sk;
              }
              if (sk.slot_index >= 0 && sk.slot_index < num_slots_in_row) {
                const auto* cur = chain_slots[sk.slot_index];
                if (!cur || sk.level > cur->level) {
                  chain_slots[sk.slot_index] = &sk;
                }
              }
            }
          }

          // Fallback for any skill in this row with unmapped slot_index
          for (const auto& sk : active_skills) {
            if (sk.branch_index == b && (sk.slot_index < 0 || sk.slot_index >= num_slots_in_row)) {
              for (int c = 0; c < num_slots_in_row; ++c) {
                if (!chain_slots[c]) {
                  chain_slots[c] = &sk;
                  break;
                }
              }
            }
          }

          ImGui::PushID(b);

          const ImVec2 row_p0 = ImGui::GetCursorScreenPos();
          const float row_w = ImGui::GetContentRegionAvail().x;
          const float row_h = slot_sz + 6.0f;
          const ImVec2 row_p1(row_p0.x + row_w, row_p0.y + row_h);
          ImDrawList* row_dl = ImGui::GetWindowDrawList();

          auto* bar_tex = ext_client::render::get_texture("interface\\skill\\skl_mastery_bar.ddj");
          if (bar_tex) {
            row_dl->AddImage(reinterpret_cast<ImTextureID>(bar_tex), row_p0, row_p1);
          } else {
            row_dl->AddRectFilled(row_p0, row_p1, IM_COL32(14, 18, 26, 140), 2.0f);
            row_dl->AddRect(row_p0, row_p1, IM_COL32(28, 38, 52, 100), 2.0f);
          }

          ImGui::SetCursorScreenPos(ImVec2(row_p0.x + 4.0f, row_p0.y + 3.0f));

          // 1. Series Emblem on Left (Native Silkroad emblem or representative skill icon)
          const ImVec2 emb_p0 = ImGui::GetCursorScreenPos();
          const ImVec2 emb_p1(emb_p0.x + slot_sz, emb_p0.y + slot_sz);

          row_dl->AddRectFilled(emb_p0, emb_p1, IM_COL32(40, 32, 16, 220), 3.0f);
          row_dl->AddRect(emb_p0, emb_p1, IM_COL32(212, 175, 55, 230), 3.0f, 0, 1.5f);

          std::string emblem_icon_path;
          if (s_active_mastery_id > 0) {
            c_skill_manager::get_mastery_row_emblem(s_active_mastery_id, b, &emblem_icon_path);
          }
          if (emblem_icon_path.empty() && branch_rep && !branch_rep->icon_path.empty()) {
            emblem_icon_path = branch_rep->icon_path;
          }

          auto* emb_tex = !emblem_icon_path.empty()
                              ? ext_client::render::get_texture(emblem_icon_path)
                              : nullptr;
          if (emb_tex) {
            row_dl->AddImage(reinterpret_cast<ImTextureID>(emb_tex),
                             ImVec2(emb_p0.x + 2.0f, emb_p0.y + 2.0f),
                             ImVec2(emb_p1.x - 2.0f, emb_p1.y - 2.0f));
          } else {
            char s_num[8];
            std::snprintf(s_num, sizeof(s_num), "%d", b + 1);
            const ImVec2 sn_sz = ImGui::CalcTextSize(s_num);
            row_dl->AddText(ImVec2(emb_p0.x + (slot_sz - sn_sz.x) * 0.5f, emb_p0.y + (slot_sz - sn_sz.y) * 0.5f),
                            IM_COL32(255, 220, 120, 255), s_num);
          }

          ImGui::InvisibleButton("##branch_emb", ImVec2(slot_sz, slot_sz));
          if (ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.35f, 1.0f), "Series %d", b + 1);
            if (branch_rep) {
              ImGui::TextDisabled("Skill Chain: %s", branch_rep->name.c_str());
            }
            ImGui::EndTooltip();
          }

          ImGui::SameLine(0.0f, 8.0f);

          // 2. Horizontal Slots for this Series (Native Silkroad Layout)
          for (int slot_idx = 0; slot_idx < num_slots_in_row; ++slot_idx) {
            const auto* sk_ptr = chain_slots[slot_idx];
            if (sk_ptr) {
              char slot_str_id[32];
              std::snprintf(slot_str_id, sizeof(slot_str_id), "##sk_t_%u_%d_%d", sk_ptr->id, b, slot_idx);
              ext_client::render::render_skill_slot(slot_str_id, *sk_ptr, ImVec2(slot_sz, slot_sz), true);
            } else {
              ext_client::render::render_empty_skill_slot(ImVec2(slot_sz, slot_sz));
            }

            if (slot_idx + 1 < num_slots_in_row) {
              ImGui::SameLine(0.0f, gap);
            }
          }

          ImGui::SetCursorScreenPos(ImVec2(row_p0.x, row_p1.y + 4.0f));
          ImGui::PopID();
        }

        // Fallback: If any active skills were outside [0, num_rows), render them in an extra series row
        std::vector<const c_skill_manager::s_skill_details*> orphan_skills;
        for (const auto& sk : active_skills) {
          if (sk.branch_index < 0 || sk.branch_index >= num_rows) {
            orphan_skills.push_back(&sk);
          }
        }
        if (!orphan_skills.empty()) {
          const int extra_b = num_rows;
          ImGui::PushID(extra_b);

          const ImVec2 row_p0 = ImGui::GetCursorScreenPos();
          const float row_w = ImGui::GetContentRegionAvail().x;
          const float row_h = slot_sz + 6.0f;
          const ImVec2 row_p1(row_p0.x + row_w, row_p0.y + row_h);
          ImDrawList* row_dl = ImGui::GetWindowDrawList();

          auto* bar_tex = ext_client::render::get_texture("interface\\skill\\skl_mastery_bar.ddj");
          if (bar_tex) {
            row_dl->AddImage(reinterpret_cast<ImTextureID>(bar_tex), row_p0, row_p1);
          } else {
            row_dl->AddRectFilled(row_p0, row_p1, IM_COL32(14, 18, 26, 140), 2.0f);
          }

          ImGui::SetCursorScreenPos(ImVec2(row_p0.x + 4.0f, row_p0.y + 3.0f));

          const ImVec2 emb_p0 = ImGui::GetCursorScreenPos();
          const ImVec2 emb_p1(emb_p0.x + slot_sz, emb_p0.y + slot_sz);
          row_dl->AddRectFilled(emb_p0, emb_p1, IM_COL32(40, 32, 16, 220), 3.0f);
          row_dl->AddRect(emb_p0, emb_p1, IM_COL32(212, 175, 55, 230), 3.0f, 0, 1.5f);

          auto* extra_emb_tex = !orphan_skills.front()->icon_path.empty()
                                    ? ext_client::render::get_texture(orphan_skills.front()->icon_path)
                                    : nullptr;
          if (extra_emb_tex) {
            row_dl->AddImage(reinterpret_cast<ImTextureID>(extra_emb_tex),
                             ImVec2(emb_p0.x + 2.0f, emb_p0.y + 2.0f),
                             ImVec2(emb_p1.x - 2.0f, emb_p1.y - 2.0f));
          }

          ImGui::InvisibleButton("##orphan_emb", ImVec2(slot_sz, slot_sz));
          ImGui::SameLine(0.0f, 8.0f);

          const int orphan_slots = std::max(8, static_cast<int>(orphan_skills.size()));
          for (int slot_idx = 0; slot_idx < orphan_slots; ++slot_idx) {
            if (slot_idx < static_cast<int>(orphan_skills.size())) {
              const auto* sk_ptr = orphan_skills[slot_idx];
              char slot_str_id[32];
              std::snprintf(slot_str_id, sizeof(slot_str_id), "##sk_orph_%u_%d", sk_ptr->id, slot_idx);
              ext_client::render::render_skill_slot(slot_str_id, *sk_ptr, ImVec2(slot_sz, slot_sz), true);
            } else {
              ext_client::render::render_empty_skill_slot(ImVec2(slot_sz, slot_sz));
            }
            if (slot_idx + 1 < orphan_slots) {
              ImGui::SameLine(0.0f, gap);
            }
          }

          ImGui::SetCursorScreenPos(ImVec2(row_p0.x, row_p1.y + 4.0f));
          ImGui::PopID();
        }
      }

      ImGui::EndChild();
    } else {
      // Table View (View Mode 1) - Consolidates to highest learned level per chain
      if (ImGui::BeginTable("LearnedSkillsTable", 6, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0.0f, 320.0f))) {
        ImGui::TableSetupColumn("Icon", ImGuiTableColumnFlags_WidthFixed, 36.0f);
        ImGui::TableSetupColumn("Skill Name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 65.0f);
        ImGui::TableSetupColumn("MP", ImGuiTableColumnFlags_WidthFixed, 50.0f);
        ImGui::TableSetupColumn("Cast / CD", ImGuiTableColumnFlags_WidthFixed, 90.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableHeadersRow();

        // Consolidate skills to highest learned level per series / chain
        std::vector<c_skill_manager::s_skill_details> table_skills;
        for (const auto& sk : detailed_skills) {
          const bool is_this_skill_job = sk.is_job_skill || sk.mastery_id == 1000 || sk.mastery_id == 277 ||
                                         sk.mastery_id == 264 || sk.mastery_id == 255 || sk.mastery_id == 115 ||
                                         ((sk.mastery_id > 0xFFFF) && ((sk.mastery_id >> 16) == 1000 || (sk.mastery_id >> 16) == 277 || (sk.mastery_id >> 16) == 264 || (sk.mastery_id >> 16) == 255 || (sk.mastery_id >> 16) == 115));

          if (is_job_active) {
            if (!is_this_skill_job) continue;
          } else if (s_active_mastery_id != 0) {
            const std::uint32_t sk_mid = (sk.mastery_id > 0xFFFF) ? (sk.mastery_id >> 16) : sk.mastery_id;
            if (is_this_skill_job || sk_mid != s_active_mastery_id) continue;
          }
          if (skill_category == 1 && sk.skill_type != 1) continue;
          if (skill_category == 2 && sk.skill_type != 2) continue;
          if (skill_category == 3 && sk.skill_type != 0) continue;
          if (!search_lower.empty()) {
            std::string name_l = sk.name;
            std::transform(name_l.begin(), name_l.end(), name_l.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (name_l.find(search_lower) == std::string::npos && sk.code_name.find(search_lower) == std::string::npos) continue;
          }

          auto it = std::find_if(table_skills.begin(), table_skills.end(), [&sk](const auto& item) {
            return (sk.series_id != 0 && item.series_id == sk.series_id) ||
                   (sk.branch_index == item.branch_index && sk.slot_index == item.slot_index);
          });
          if (it != table_skills.end()) {
            if (sk.level > it->level) {
              *it = sk;
            }
          } else {
            table_skills.push_back(sk);
          }
        }

        std::sort(table_skills.begin(), table_skills.end(), [](const auto& a, const auto& b) {
          if (a.branch_index != b.branch_index) return a.branch_index < b.branch_index;
          if (a.slot_index != b.slot_index) return a.slot_index < b.slot_index;
          return a.level > b.level;
        });

        for (const auto& sk : table_skills) {
          ImGui::TableNextRow();

          // Col 0: Icon
          ImGui::TableSetColumnIndex(0);
          char slot_id_str[32];
          std::snprintf(slot_id_str, sizeof(slot_id_str), "##sk_tbl_%u", sk.id);
          ext_client::render::render_skill_slot(slot_id_str, sk, ImVec2(28.0f, 28.0f), true);

          // Col 1: Skill Name
          ImGui::TableSetColumnIndex(1);
          ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.0f);
          ImGui::TextColored(ImVec4(0.95f, 0.95f, 0.95f, 1.0f), "%s", sk.name.c_str());
          if (ImGui::IsItemHovered()) {
            ext_client::render::render_skill_tooltip(sk);
          }

          // Col 2: Type badge
          ImGui::TableSetColumnIndex(2);
          ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.0f);
          if (sk.is_active) {
            ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "Active");
          } else {
            ImGui::TextColored(ImVec4(0.75f, 0.50f, 1.0f, 1.0f), "Passive");
          }

          // Col 3: MP Cost
          ImGui::TableSetColumnIndex(3);
          ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.0f);
          if (sk.mp_cost > 0) {
            ImGui::Text("%u", sk.mp_cost);
          } else {
            ImGui::TextDisabled("-");
          }

          // Col 4: Cast / CD
          ImGui::TableSetColumnIndex(4);
          ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.0f);
          char time_buf[32];
          std::snprintf(time_buf, sizeof(time_buf), "%.1fs / %.1fs",
                        sk.cast_time_sec,
                        sk.cooldown_sec);
          ImGui::TextDisabled("%s", time_buf);

          // Col 5: Cooldown status
          ImGui::TableSetColumnIndex(5);
          ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 4.0f);
          const int cd_ms = c_skill_manager::get_cooldown_remaining_ms(sk.id);
          if (cd_ms > 0) {
            ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.2f, 1.0f), "%.1fs", cd_ms / 1000.0f);
          } else {
            ImGui::TextColored(ImVec4(0.35f, 0.95f, 0.35f, 1.0f), "READY");
          }
        }

        ImGui::EndTable();
      }
    }

    // =====================================================================
    // 5. NATIVE FOOTER (Skill Point + Mastery Level Total)
    // =====================================================================
    ImGui::Spacing();
    const ImVec2 foot_p0 = ImGui::GetCursorScreenPos();
    const float foot_w = ImGui::GetContentRegionAvail().x;
    const float foot_h = 28.0f;
    const ImVec2 foot_p1(foot_p0.x + foot_w, foot_p0.y + foot_h);
    ImDrawList* foot_dl = ImGui::GetWindowDrawList();

    foot_dl->AddRectFilled(foot_p0, foot_p1, IM_COL32(10, 14, 22, 230), 4.0f);
    foot_dl->AddRect(foot_p0, foot_p1, IM_COL32(32, 45, 65, 180), 4.0f);

    ImGui::SetCursorScreenPos(ImVec2(foot_p0.x + 10.0f, foot_p0.y + 5.0f));

    // Skill point label & value in Gold
    ImGui::TextColored(ImVec4(0.85f, 0.72f, 0.38f, 1.0f), "Skill point :");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1.0f, 0.92f, 0.50f, 1.0f), "%s", format_thousands(player_sp).c_str());

    // Mastery level total label & value in Cyan (Aligned to right)
    ImGui::SameLine(foot_p1.x - 220.0f);
    ImGui::TextColored(ImVec4(0.40f, 0.70f, 0.95f, 1.0f), "Mastery level total :");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.82f, 0.94f, 1.0f, 1.0f), "%u / %u", total_mastery_lvl, max_mastery_cap);

    ImGui::SetCursorScreenPos(ImVec2(foot_p0.x, foot_p1.y + 4.0f));
  
  }
}
