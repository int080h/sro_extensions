#include "pch.hpp"
#include "plugins/target_window/native_inspector.hpp"
#include "render/game_ui_skin.hpp"
#include "sdk/game/cic_player.hpp"
#include "utils/refresh_gate.hpp"
#include <unordered_set>
#include <chrono>

namespace ext_client::plugins::target_window {
  namespace {
    std::uint64_t snapshot_time() {
      return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    }

    struct inspector_state {
      cic_player* owner{}; // identity only; never dereferenced from a snapshot
      utils::refresh_gate inventory_refresh, skill_refresh;
      int bag_page{}, cached_page{-1}, last_view{-1};
      std::size_t capacity{};
      std::uint32_t active_mastery{}, cached_mastery{}, sp{}, total{}, cap{};
      std::uint8_t level{};
      using item = std::optional<sdk::game::item_tooltip_data>;
      std::vector<item> bag, equipment, avatars, jobs;
      std::vector<render::ui_skin::native_skill_mastery> native_masteries;
      std::vector<c_skill_manager::s_skill_details> skills;
    } state;

    void select_owner(cic_player& player) {
      if (state.owner == &player) return;
      state = inspector_state{};
      state.owner = &player;
    }

    template<class Getter>
    void collect_items(std::vector<inspector_state::item>& output, std::size_t count, Getter get) {
      output.clear();
      output.resize(count);
      for (std::size_t i = 0; i < count; ++i)
        if (auto* item = get(i); item && item->is_valid()) output[i] = sdk::game::extract_tooltip_data(item);
    }
  }

  void reset_native_inspector() {
    if (state.owner) state = inspector_state{};
    reset_skill_details();
  }

  void invalidate_native_inspector() {
    state.inventory_refresh.invalidate();
    state.skill_refresh.invalidate();
  }

  void render_native_inventory(cic_player& player) {
    select_owner(player);
    const bool changed_view = state.last_view != 2;
    state.last_view = 2;
    const auto capacity = player.get_bag_item_count();
    const int pages = std::max(1, static_cast<int>((capacity + 31) / 32));
    state.bag_page = std::clamp(state.bag_page, 0, pages - 1);
    if (state.inventory_refresh.ready(snapshot_time(), changed_view || state.cached_page != state.bag_page || state.capacity != capacity)) {
      collect_items(state.bag, 32, [&](std::size_t i) {
        const auto index = static_cast<std::size_t>(state.bag_page)*32+i;
        return index < capacity ? player.get_bag_item(index) : nullptr;
      });
      collect_items(state.equipment, 13, [&](std::size_t i) { return player.get_equipped_item(static_cast<std::uint8_t>(i)); });
      collect_items(state.avatars, 5, [&](std::size_t i) { return player.get_avatar_item(static_cast<std::uint8_t>(i)); });
      collect_items(state.jobs, 11, [&](std::size_t i) { return player.get_job_equipped_item(static_cast<std::uint8_t>(i)); });
      state.cached_page = state.bag_page;
      state.capacity = capacity;
    }
    render::ui_skin::game_inventory_view(state.bag, state.equipment, capacity, player.gold(),
                                        state.bag_page, state.avatars, state.jobs);
  }

  void render_native_skills(cic_player& player) {
    select_owner(player);
    const bool changed_view = state.last_view != 3;
    state.last_view = 3;
    auto& native_masteries = state.native_masteries;
    auto& skills = state.skills;
    auto& active_mastery = state.active_mastery;
    auto& cap = state.cap;
    auto& total = state.total;
    const auto current_sp = player.sp();
    const auto current_level = player.level();
    if (state.skill_refresh.ready(snapshot_time(), changed_view || state.cached_mastery != active_mastery ||
                                  state.sp != current_sp || state.level != current_level)) {
      native_masteries.clear();
      skills.clear();
      const auto learned_ids = c_skill_manager::get_learned_skill_ids();
      skills.reserve(learned_ids.size() + 256);
      std::unordered_set<std::uint32_t> series_ids, mastery_ids;
      series_ids.reserve(learned_ids.size()+256);
      for (const auto id : learned_ids) {
        skills.push_back(c_skill_manager::get_skill_details(id));
        series_ids.insert(skills.back().series_id);
      }
      const auto learned_masteries = c_skill_manager::get_learned_masteries();
      auto add_mastery = [&](std::uint32_t id, const std::string& name, std::uint8_t level) {
        if (!mastery_ids.insert(id).second) return;
        ext_client::render::ui_skin::native_skill_mastery view;
        view.id = id; view.name = name; view.level = level;
        view.rows = std::clamp(c_skill_manager::get_mastery_row_count(id), 0, 64);
        view.row_emblems.reserve(view.rows);
        for (int row = 0; row < view.rows; ++row) {
          std::string emblem;
          c_skill_manager::get_mastery_row_emblem(id, row, &emblem);
          view.row_emblems.push_back(std::move(emblem));
        }
        native_masteries.push_back(std::move(view));
      };
      bool european = false;
      for (const auto& m : learned_masteries) {
        add_mastery(m.id, m.name.empty() ? c_skill_manager::get_mastery_name_by_id(m.id) : m.name, m.level);
        european |= m.id >= 513 && m.id <= 518;
      }
      for (const auto& sk : skills) {
        const auto id = sk.mastery_id > 0xffff ? sk.mastery_id >> 16 : sk.mastery_id;
        if (id) add_mastery(id, c_skill_manager::get_mastery_name_by_id(id), 0);
      }
      if (active_mastery == 0 && !native_masteries.empty()) {
        active_mastery = std::max_element(native_masteries.begin(), native_masteries.end(),
          [](const auto& a, const auto& b) { return a.level < b.level; })->id;
      }
      for (const auto& mastery : native_masteries) {
        if (mastery.id != active_mastery) continue;
        std::uint32_t base_ids[256]{};
        const auto count = c_skill_manager::copy_mastery_base_skill_ids(mastery.id, base_ids, 256);
        for (std::size_t i = 0; i < count; ++i) {
          auto base = c_skill_manager::get_skill_details(base_ids[i]);
          if (series_ids.insert(base.series_id).second) skills.push_back(std::move(base));
        }
      }
      cap = c_skill_manager::get_max_mastery_cap(european, player.level());
      total = c_skill_manager::get_total_mastery_level();
      for (auto& mastery : native_masteries)
        mastery.can_upgrade = c_skill_manager::mastery_upgrade_available(mastery.level, player.level(),
          player.sp(), total, cap);
      state.cached_mastery = active_mastery;
      state.sp = current_sp;
      state.level = current_level;
    }
    render::ui_skin::game_skill_view(native_masteries, skills, current_sp, total, cap, active_mastery);
  }
}
