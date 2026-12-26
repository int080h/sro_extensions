#include "pch.hpp"
#include "plugins/inventory_search/inventory_utilities.hpp"
#include "plugins/inventory_search/utility_model.hpp"
#include "plugins/inventory_search/item_index.hpp"
#include "plugins/inventory_search/native_input.hpp"
#include "core/config.hpp"
#include "core/event_bus.hpp"
#include "core/plugin_manager.hpp"
#include "sdk/game/cic_player.hpp"
#include "sdk/ui/cif_inventory.hpp"
#include "sdk/ui/cif_main_popup.hpp"
#include "sdk/ui/native_item_preview.hpp"
#include "sdk/render/cg_interface.hpp"
#include "sdk/net/cmsg.hpp"
#include "utils/refresh_gate.hpp"
#include <chrono>
#include <cwchar>

namespace ext_client::plugins::inventory_search::utilities {
  namespace {
    constexpr std::size_t watch_count = core::config::core_config::inventory_search_t::max_supplies;
    constexpr unsigned loot_rows = 3;
    using sdk::ui::native_item_preview;
    cgwnd *pane = nullptr, *parent = nullptr, *query = nullptr, *minimum = nullptr, *message = nullptr, *footer = nullptr;
    std::array<cgwnd*, loot_rows> rows{};
    std::array<std::wstring, loot_rows> row_text{}, detail_text{};
    std::array<cgwnd*, loot_rows> details{}, item_slots{};
    std::array<std::unique_ptr<native_item_preview>, loot_rows> row_items{};
    std::array<std::unique_ptr<native_item_preview>, loot_session::capacity> loot_items{};
    std::array<std::uint32_t, loot_rows> row_refs{};
    std::array<std::uint64_t, loot_rows> row_quantities{};
    std::array<std::size_t, loot_rows> row_sources{};
    std::array<cso_item*, loot_rows> bound_items{};
    std::array<std::size_t, loot_rows> watch_indices{};
    cgwnd *choose = nullptr, *track = nullptr, *previous = nullptr, *next = nullptr, *monitor_toggle = nullptr;
    std::wstring monitor_text;
    bool picking = false;
    std::wstring picker_query;
    std::uint32_t chosen_ref = 0;
    unsigned supply_page = 0;
    std::vector<std::uint32_t> choices;
    std::array<std::uint32_t, loot_rows> row_color{};
    std::array<cgwnd*, loot_rows> removes{};
    std::wstring message_text, footer_text;
    page visible = page::none;
    cgwnd_create_rect pane_rect{};
    cif_inventory* bag = nullptr;
    cic_player* player = nullptr;
    search_index names;
    bool available = false, display_dirty = true;
    utils::refresh_gate refresh;
    loot_session session;
    returned_loot returns;
    cgwnd* tracker = nullptr;
    cgwnd* tracker_footer = nullptr;
    cg_interface* tracker_hud = nullptr;
    std::array<cgwnd*, watch_count> tracker_slots{}, tracker_names{}, tracker_counts{};
    std::array<std::unique_ptr<native_item_preview>, watch_count> tracker_items{};
    std::array<std::uint32_t, watch_count> tracker_refs{};
    auto destroy_tracker(bool destroy = true) -> void {
      for (std::size_t i = 0; i < watch_count; ++i) {
        if (cif_builder::is_alive(tracker_slots[i]))
          native_item_preview::bind(reinterpret_cast<cif_slot_with_help*>(tracker_slots[i]), nullptr);
        tracker_items[i].reset(); tracker_refs[i] = 0;
      }
      if (destroy && cif_builder::is_alive(tracker)) cif_builder::destroy(tracker);
      tracker = tracker_footer = nullptr; tracker_hud = nullptr;
      tracker_slots.fill(nullptr); tracker_names.fill(nullptr); tracker_counts.fill(nullptr);
    }
    auto tracker_command(cgwnd*, int, void*) -> void {
      core::config::data().inventory_search.show_supply_tracker = false;
      core::config::mark_dirty();
    }
    auto identity(cso_item* item) -> loot_identity {
      loot_identity result;
      indexed_item indexed;
      if (!item || !read_indexed_item(item, indexed)) return result;
      result.ref = indexed.ref_id;
      if (indexed.category == item_filter::equipment || indexed.category == item_filter::pets) {
        if (!sdk::inventory_ui::read(item, 0x90, result.variance) ||
            !sdk::inventory_ui::read(item, 0x8C, result.plus)) return {};
      }
      return result;
    }
    struct pending_pickup { pickup_marker marker; indexed_item before; std::uint64_t at = 0; } pending;
    unsigned loot_page = 0, previous_buttons = 0, low = 0;
    auto now() -> std::uint64_t { return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }
    auto text(cgwnd* control, std::wstring& cache, const std::wstring& value) -> void {
      if (cache != value) { cache = value; cif_builder::set_text(control, value.c_str()); }
    }
    auto release() -> void {
      auto* popup = cif_builder::is_alive(parent) ? parent->get_parent() : nullptr;
      if (cif_builder::is_alive(query)) reinterpret_cast<cif_edit*>(query)->release_focus(popup);
      if (cif_builder::is_alive(minimum)) reinterpret_cast<cif_edit*>(minimum)->release_focus(popup);
    }
    auto unbind_rows() -> void {
      for (std::size_t i = 0; i < item_slots.size(); ++i) {
        if (cif_builder::is_alive(item_slots[i]))
          native_item_preview::bind(reinterpret_cast<cif_slot_with_help*>(item_slots[i]), nullptr);
        bound_items[i] = nullptr;
      }
    }
    auto clear_loot() -> void {
      unbind_rows(); session.clear(); returns.clear(); for (auto& item : loot_items) item.reset();
      pending = {}; loot_page = 0; display_dirty = true;
    }
    auto destroy_pane() -> void {
      release(); unbind_rows(); if (cif_builder::is_alive(pane)) cif_builder::destroy(pane);
      for (auto& item : row_items) item.reset();
      details.fill(nullptr); item_slots.fill(nullptr); row_refs.fill(0); row_quantities.fill(0); detail_text.fill(L"");
      choose = track = previous = next = monitor_toggle = nullptr; monitor_text.clear(); chosen_ref = 0; picking = false; supply_page = 0; picker_query.clear();
      pane = parent = query = minimum = message = footer = nullptr;
      rows.fill(nullptr); removes.fill(nullptr); row_text.fill(L""); row_color.fill(0);
      message_text.clear(); footer_text.clear(); visible = page::none; pane_rect = {}; display_dirty = true;
    }
    auto read_bag() -> bool {
      std::array<cso_item*, search_index::capacity> items{}; std::size_t count = 0;
      if (!bag || !bag->items(items, count) || !count) return false;
      names.bag_size = count;
      for (std::size_t i = 0; i < names.capacity; ++i) {
        if (i >= count) { names.items[i] = {}; continue; }
        if (!read_indexed_item(items[i], names.items[i])) return false;
      }
      names.search(L""); return true;
    }
    auto finish_pickup(bool discard_unchanged = false) -> void {
      if (!pending.marker.valid) return;
      indexed_item after;
      auto* item = bag ? bag->item(pending.marker.slot) : nullptr;
      if (item && read_indexed_item(item, after)) {
        const auto amount = pickup_increase(pending.before, after);
        if (amount) {
          session.add(after, returns.fresh(identity(item), amount));
          for (std::size_t i = 0; i < session.entries.size(); ++i) if (session.entries[i].ref == after.ref_id) {
            auto copy = std::make_unique<native_item_preview>(); copy->copy(item);
            // Preserve a representative native instance for hover even after it
            // is sold or moved. Detach visible slots before replacing an old copy.
            for (std::size_t row = 0; row < bound_items.size(); ++row)
              if (loot_items[i] && bound_items[row] == loot_items[i]->get()) {
                native_item_preview::bind(reinterpret_cast<cif_slot_with_help*>(item_slots[row]), nullptr); bound_items[row] = nullptr;
              }
            loot_items[i] = std::move(copy); break;
          }
          display_dirty = true; pending = {}; return;
        }
      }
      if (discard_unchanged || now() - pending.at > 500) pending = {};
    }
    auto supply_action(cgwnd*, int id, void*) -> void {
      release();
      auto& settings = core::config::data().inventory_search;
      if (id == 183) { toggle_tracker(); return; }
      if (id == 19) {
        picking = !picking; chosen_ref = 0; supply_page = 0; refresh.invalidate(); display_dirty = true; return;
      }
      if (id == 181 || id == 182) {
        const auto size = picking ? choices.size() : watch_count;
        const auto pages = (std::max)(1u, static_cast<unsigned>((size + loot_rows - 1) / loot_rows));
        if (id == 181 && supply_page) --supply_page;
        if (id == 182 && supply_page + 1 < pages) ++supply_page;
        display_dirty = true; return;
      }
      if (id >= 160 && id < 160 + static_cast<int>(loot_rows)) {
        const auto row = static_cast<std::size_t>(id - 160);
        if (picking) {
          chosen_ref = row_refs[row];
          if (!chosen_ref) return;
          if (auto* reference = cref_obj_item::get(chosen_ref)) {
            picker_query = utils::string::to_wide(reference->name()); cif_builder::set_text(query, picker_query.c_str());
          }
          picking = false; supply_page = 0; display_dirty = true;
          text(message, message_text, L"Item selected. Set the minimum, then Track."); return;
        }
        if (watch_indices[row] < watch_count) {
          settings.supplies[watch_indices[row]] = {}; core::config::mark_dirty(); refresh.invalidate(); display_dirty = true;
        }
        return;
      }
      available = read_bag();
      wchar_t value[128]{}, threshold[8]{};
      if (!available || !cif_builder::get_text(query, value, std::size(value)) ||
          !cif_builder::get_text(minimum, threshold, std::size(threshold))) {
        text(message, message_text, L"Inventory data unavailable"); return;
      }
      if (picker_query != value) chosen_ref = 0;
      const auto ref = chosen_ref ? chosen_ref : unique_supply(names, value);
      if (!ref) { text(message, message_text, L"Choose an item or use a more specific name."); return; }
      wchar_t* end = nullptr;
      const auto limit = std::wcstoul(threshold, &end, 10);
      if (!threshold[0] || !end || *end || limit < 1 || limit > 65535) {
        text(message, message_text, L"Minimum must be between 1 and 65535."); return;
      }
      auto* entry = static_cast<core::config::core_config::inventory_search_t::supply_t*>(nullptr);
      for (auto& watch : settings.supplies) if (watch.ref == ref) { entry = &watch; break; }
      if (!entry) for (auto& watch : settings.supplies) if (!watch.ref) { entry = &watch; break; }
      if (!entry) { text(message, message_text, L"Remove an item before adding another."); return; }
      entry->ref = ref; entry->minimum = static_cast<int>(limit);
      picking = false; supply_page = static_cast<unsigned>((entry - settings.supplies.data()) / loot_rows);
      core::config::mark_dirty(); refresh.invalidate(); display_dirty = true;
      text(message, message_text, L"Tracking item. Hover its icon for details.");
    }
    auto loot_action(cgwnd*, int id, void*) -> void {
      if (id == 180) clear_loot();
      else if (id == 181 && loot_page) --loot_page;
      else if (id == 182 && (loot_page + 1) * loot_rows < session.entries.size()) ++loot_page;
      display_dirty = true;
    }
    auto make_page(cgwnd* host, page selected, cgwnd_create_rect rect) -> bool {
      core::event::plugin_owner_scope owner("inventory_search");
      control_desc desc; desc.class_name = "CIFWnd"; desc.id = 90205; desc.rect = rect;
      pane = cif_builder::create(host, desc); parent = host; visible = selected; pane_rect = rect;
      if (!pane) return false;
      bool complete = true;
      auto label = [&](int id, cgwnd_create_rect bounds, const wchar_t* value) {
        auto* result = cif_builder::label(pane, id, bounds, value);
        complete = complete && result; cif_builder::set_enabled(result, false); return result;
      };
      footer = label(10, {14, rect.height - 22, rect.width - 28, 18}, L"");
      cif_builder::set_alignment(footer, 1, 1);
      if (selected == page::supplies) {
        label(20, {14, 12, 174, 18}, L"Supply monitor");
        monitor_toggle = cif_builder::button(pane, 183, {198, 8, 128, 24}, L"", supply_action);
        complete = complete && monitor_toggle;
        label(11, {14, 42, 208, 18}, L"Item name");
        cif_builder::panel(pane, 12, {14, 64, 206, 26}, "interface\\ifcommon\\bg_tile\\com_bg_tile_a.ddj");
        query = cif_builder::edit(pane, 13, {20, 66, 194, 22});
        label(14, {228, 42, 84, 18}, L"Minimum");
        cif_builder::panel(pane, 15, {228, 64, 84, 26}, "interface\\ifcommon\\bg_tile\\com_bg_tile_a.ddj");
        minimum = cif_builder::edit(pane, 16, {234, 66, 72, 22}, L"50");
        complete = complete && query && minimum;
        if (query) reinterpret_cast<cif_edit*>(query)->set_max_length(127);
        if (minimum) reinterpret_cast<cif_edit*>(minimum)->set_max_length(5);
        track = cif_builder::button(pane, 17, {14, 100, 98, 24}, L"Track", supply_action);
        choose = cif_builder::button(pane, 19, {120, 100, 98, 24}, L"Choose", supply_action);
        previous = cif_builder::button(pane, 181, {14, rect.height - 52, 76, 24}, L"Previous", supply_action);
        next = cif_builder::button(pane, 182, {250, rect.height - 52, 76, 24}, L"Next", supply_action);
        complete = complete && track && choose && previous && next;
        message = label(18, {14, 130, 312, 18}, L"");
        text(message, message_text, L"Search by name or Choose an inventory item.");
        for (std::size_t i = 0; i < loot_rows; ++i) {
          const int y = 154 + static_cast<int>(i) * 36;
          rows[i] = label(30 + static_cast<int>(i), {54, y, 224, 16}, L"");
          details[i] = label(40 + static_cast<int>(i), {54, y + 16, 224, 16}, L"");
          removes[i] = cif_builder::button(pane, 160 + static_cast<int>(i), {282, y + 4, 44, 24}, L"X", supply_action);
          control_desc slot; slot.class_name = "CIFSlotWithHelp"; slot.id = 50 + static_cast<int>(i); slot.rect = {14, y, 32, 32};
          item_slots[i] = cif_builder::create(pane, slot);
          if (item_slots[i]) native_item_preview::configure(reinterpret_cast<cif_slot_with_help*>(item_slots[i]));
          complete = complete && removes[i] && item_slots[i];
        }
      } else {
        label(11, {14, 12, 210, 18}, L"Ground loot this world session");
        complete = complete && cif_builder::button(pane, 180, {236, 8, 76, 24}, L"Reset", loot_action);
        message = label(12, {14, 46, 312, 18}, L"");
        for (unsigned i = 0; i < loot_rows; ++i) {
          const int y = 80 + static_cast<int>(i) * 38;
          rows[i] = label(30 + i, {54, y, 258, 16}, L"");
          details[i] = label(40 + i, {54, y + 16, 258, 16}, L"");
          control_desc slot; slot.class_name = "CIFSlotWithHelp"; slot.id = 50 + i; slot.rect = {14, y, 32, 32};
          item_slots[i] = cif_builder::create(pane, slot);
          if (item_slots[i]) native_item_preview::configure(reinterpret_cast<cif_slot_with_help*>(item_slots[i]));
          complete = complete && item_slots[i];
        }
        previous = cif_builder::button(pane, 181, {14, 238, 76, 24}, L"Previous", loot_action);
        next = cif_builder::button(pane, 182, {236, 238, 76, 24}, L"Next", loot_action);
        complete = complete && previous && next;
      }
      if (!complete) { destroy_pane(); return false; }
      return true;
    }
    auto bind_row(std::size_t row, cso_item* item) -> void {
      if (bound_items[row] != item) {
        native_item_preview::bind(reinterpret_cast<cif_slot_with_help*>(item_slots[row]), item);
        bound_items[row] = item;
      }
      cif_builder::set_visible(item_slots[row], item != nullptr);
    }
    auto item_name(std::uint32_t ref) -> std::wstring {
      if (auto* reference = cref_obj_item::get(ref)) return utils::string::to_wide(reference->name());
      return L"Item " + std::to_wstring(ref);
    }
    auto supply_preview(std::size_t row, std::uint32_t ref, std::uint64_t count) -> void {
      auto* slot = reinterpret_cast<cif_slot_with_help*>(item_slots[row]);
      if (!ref) { bind_row(row, nullptr); native_item_preview::configure(slot); row_refs[row] = 0; return; }
      cso_item* source = nullptr; std::size_t source_index = search_index::capacity;
      for (std::size_t i = 0; available && i < names.bag_size; ++i) {
        if (names.items[i].ref_id != ref) continue;
        auto* candidate = bag->item(i); indexed_item current;
        if (candidate && read_indexed_item(candidate, current) && current.ref_id == ref) {
          source = candidate; source_index = i; break;
        }
      }
      if (!row_items[row] || row_refs[row] != ref || row_quantities[row] != count || row_sources[row] != source_index || (source && !row_items[row]->matches(source))) {
        bind_row(row, nullptr);
        auto copy = std::make_unique<native_item_preview>();
        if (source) copy->copy(source); else copy->consumable(ref);
        row_items[row] = std::move(copy); row_refs[row] = ref; row_quantities[row] = count; row_sources[row] = source_index;
      }
      // A stock row represents the first live stack. Storage kind 19 would
      // dispatch a storage transfer using a missing storage page, not a bag move.
      if (source) {
        auto* original = bag->slot(source_index); std::uint8_t selectable = 0, drag_gate = 0;
        const bool movable = sdk::inventory_ui::read(original, 0x64, selectable) && selectable &&
          sdk::inventory_ui::read(original, 0x5A4, drag_gate) && drag_gate;
        native_item_preview::configure_inventory(slot, source_index, movable);
      } else native_item_preview::configure(slot);
      bind_row(row, row_items[row]->get());
    }
    auto update_tracker() -> void {
      auto& settings = core::config::data().inventory_search;
      auto* hud = cg_interface::get();
      if (tracker_hud != hud || (tracker && !cif_builder::is_alive(tracker))) destroy_tracker();
      if (!settings.show_supply_tracker || !player || !bag) {
        if (cif_builder::is_alive(tracker)) cif_builder::set_visible(tracker, false);
        return;
      }
      std::size_t count = 0;
      for (const auto& watch : settings.supplies) if (watch.ref) ++count;
      const int height = (std::max)(124, 64 + static_cast<int>(count) * 38);
      const int screen_w = cgwnd::get_screen_width(), screen_h = cgwnd::get_screen_height();
      if (!cif_builder::is_alive(tracker)) {
        core::event::plugin_owner_scope owner("inventory_search");
        const int x = settings.tracker_x < 0 ? (std::max)(0, screen_w - 316) : (std::clamp)(settings.tracker_x, 0, (std::max)(0, screen_w - 300));
        const int y = settings.tracker_y < 0 ? 80 : (std::clamp)(settings.tracker_y, 0, (std::max)(0, screen_h - height));
        tracker = cif_builder::window(reinterpret_cast<cgwnd*>(hud), 90206, {x, y, 300, height}, L"Supplies");
        tracker_hud = hud;
        if (!tracker) return;
        cif_builder::on_click(cif_builder::find(tracker, cif_builder::close_button_id), tracker_command);
        bool complete = true;
        for (std::size_t i = 0; i < watch_count; ++i) {
          const int row_y = 42 + static_cast<int>(i) * 38;
          control_desc slot; slot.class_name = "CIFSlotWithHelp"; slot.id = 40 + static_cast<int>(i); slot.rect = {14, row_y, 32, 32};
          tracker_slots[i] = cif_builder::create(tracker, slot);
          if (tracker_slots[i]) native_item_preview::configure(reinterpret_cast<cif_slot_with_help*>(tracker_slots[i]));
          tracker_names[i] = cif_builder::label(tracker, 50 + static_cast<int>(i), {54, row_y, 232, 16}, L"");
          tracker_counts[i] = cif_builder::label(tracker, 60 + static_cast<int>(i), {54, row_y + 16, 232, 16}, L"");
          cif_builder::set_enabled(tracker_names[i], false); cif_builder::set_enabled(tracker_counts[i], false);
          complete = complete && tracker_slots[i] && tracker_names[i] && tracker_counts[i];
        }
        tracker_footer = cif_builder::label(tracker, 70, {14, height - 20, 272, 18}, L"");
        cif_builder::set_enabled(tracker_footer, false); cif_builder::set_alignment(tracker_footer, 1, 1);
        if (!complete || !tracker_footer) { destroy_tracker(); return; }
      }
      const auto bounds = tracker->get_bounds();
      const int x = (std::clamp)(bounds.x, 0, (std::max)(0, screen_w - 300));
      const int y = (std::clamp)(bounds.y, 0, (std::max)(0, screen_h - height));
      if (bounds.h != height || bounds.x != x || bounds.y != y) cif_builder::set_bounds(tracker, {x, y, 300, height});
      if (settings.tracker_x != x || settings.tracker_y != y) {
        settings.tracker_x = x; settings.tracker_y = y; core::config::mark_dirty();
      }
      std::size_t row = 0;
      for (const auto& watch : settings.supplies) {
        if (!watch.ref) continue;
        auto* slot = reinterpret_cast<cif_slot_with_help*>(tracker_slots[row]);
        if (tracker_refs[row] != watch.ref) {
          native_item_preview::bind(slot, nullptr);
          auto copy = std::make_unique<native_item_preview>(); copy->consumable(watch.ref);
          tracker_items[row] = std::move(copy); tracker_refs[row] = watch.ref;
          native_item_preview::bind(slot, tracker_items[row]->get());
        }
        const auto name = short_item_name(item_name(watch.ref), 30);
        const auto quantity = supply_quantity(names, watch.ref);
        const auto minimum_count = (std::clamp)(watch.minimum, 1, 65535);
        const auto info = L"Quantity: " + (available ? std::to_wstring(quantity) : L"?") + L" | Min: " + std::to_wstring(minimum_count);
        const auto color = available && quantity < minimum_count ? 0xFFFF8980u : 0xFFFFFFFFu;
        cif_builder::set_text(tracker_names[row], name.c_str()); cif_builder::set_text(tracker_counts[row], info.c_str());
        cif_builder::set_color(tracker_names[row], color); cif_builder::set_color(tracker_counts[row], color);
        ++row;
      }
      for (std::size_t i = 0; i < watch_count; ++i) {
        cif_builder::set_visible(tracker_slots[i], i < row); cif_builder::set_visible(tracker_names[i], i < row);
        cif_builder::set_visible(tracker_counts[i], i < row);
      }
      cif_builder::set_bounds(tracker_footer, {14, height - 20, 272, 18});
      const auto info = count ? (available ? std::to_wstring(low) + L" below minimum | Inventory only" : L"Inventory data unavailable") : L"Add items from Tools > Supplies";
      cif_builder::set_text(tracker_footer, info.c_str());
      cif_builder::set_visible(tracker, true);
    }
    auto loot_preview(std::size_t row, std::size_t entry) -> bool {
      auto* slot = reinterpret_cast<cif_slot_with_help*>(item_slots[row]);
      auto* representative = entry < loot_items.size() && loot_items[entry] ? loot_items[entry]->get() : nullptr;
      const auto key = identity(representative);
      for (std::size_t i = 0; available && key.ref && i < names.bag_size; ++i) {
        if (names.items[i].ref_id != key.ref) continue;
        auto* candidate = bag->item(i);
        if (!candidate || identity(candidate) != key) continue;
        const auto quantity = names.items[i].quantity;
        if (!row_items[row] || row_refs[row] != key.ref || row_sources[row] != i || row_quantities[row] != quantity || !row_items[row]->matches(candidate)) {
          bind_row(row, nullptr);
          auto copy = std::make_unique<native_item_preview>(); copy->copy(candidate);
          row_items[row] = std::move(copy); row_refs[row] = key.ref; row_sources[row] = i; row_quantities[row] = quantity;
        }
        auto* original = bag->slot(i); std::uint8_t selectable = 0, drag_gate = 0;
        const bool movable = sdk::inventory_ui::read(original, 0x64, selectable) && selectable &&
          sdk::inventory_ui::read(original, 0x5A4, drag_gate) && drag_gate;
        native_item_preview::configure_inventory(slot, i, movable); bind_row(row, row_items[row]->get());
        return true;
      }
      bind_row(row, representative); native_item_preview::configure(slot);
      row_items[row].reset(); row_refs[row] = 0; return false;
    }
    auto render_rows() -> void {
      if (visible == page::supplies) {
        choices = available ? supply_choices(names, picker_query) : std::vector<std::uint32_t>{};
        const auto& watches = core::config::data().inventory_search.supplies;
        const auto size = picking ? choices.size() : watches.size();
        const auto pages = (std::max)(1u, static_cast<unsigned>((size + loot_rows - 1) / loot_rows));
        supply_page = (std::min)(supply_page, pages - 1);
        cif_builder::set_text(choose, picking ? L"Back" : L"Choose"); cif_builder::set_enabled(track, !picking);
        cif_builder::set_enabled(previous, supply_page > 0); cif_builder::set_enabled(next, supply_page + 1 < pages);
        if (picking) text(message, message_text, L"Select an item. Hover its icon for details.");
        for (std::size_t i = 0; i < loot_rows; ++i) {
          const auto at = supply_page * loot_rows + i;
          const auto ref = picking ? (at < choices.size() ? choices[at] : 0) : (at < watch_count ? watches[at].ref : 0);
          const auto count = available ? supply_quantity(names, ref) : 0;
          watch_indices[i] = at;
          supply_preview(i, ref, count);
          text(rows[i], row_text[i], ref ? short_item_name(item_name(ref), 29) : L"");
          const auto info = !ref ? L"" : L"Quantity: " + (available ? std::to_wstring(count) : L"?") +
            (picking ? L"" : L" | Min: " + std::to_wstring((std::clamp)(watches[at].minimum, 1, 65535)));
          text(details[i], detail_text[i], info);
          const auto color = !picking && available && ref && count < (std::clamp)(watches[at].minimum, 1, 65535) ? 0xFFFF8980u : 0xFFFFFFFFu;
          if (color != row_color[i]) {
            row_color[i] = color; cif_builder::set_color(rows[i], color); cif_builder::set_color(details[i], color);
          }
          cif_builder::set_visible(removes[i], ref != 0); cif_builder::set_text(removes[i], picking ? L"Select" : L"X");
        }
        text(footer, footer_text, picking ? std::to_wstring(choices.size()) + L" item types | Page " +
          std::to_wstring(supply_page + 1) + L" / " + std::to_wstring(pages) :
          (available ? std::to_wstring(low) + L" low supplies | Page " + std::to_wstring(supply_page + 1) + L" / " + std::to_wstring(pages) : L"Inventory data unavailable"));
      } else {
        text(message, message_text, L"Quantity: " + std::to_wstring(session.quantity) + L" | Gold: " + std::to_wstring(session.gold));
        const auto pages = (std::max)(1u, static_cast<unsigned>((session.entries.size() + loot_rows - 1) / loot_rows));
        loot_page = (std::min)(loot_page, pages - 1);
        cif_builder::set_enabled(previous, loot_page > 0); cif_builder::set_enabled(next, loot_page + 1 < pages);
        for (unsigned i = 0; i < loot_rows; ++i) {
          const auto at = loot_page * loot_rows + i;
          const bool present = at < session.entries.size();
          text(rows[i], row_text[i], present ? short_item_name(item_name(session.entries[at].ref), 36) :
            (session.entries.empty() && i == 0 ? L"No ground items picked up yet." : L""));
          const bool in_bag = loot_preview(i, present ? at : loot_items.size());
          text(details[i], detail_text[i], present ? L"Quantity: " + std::to_wstring(session.entries[at].quantity) +
            (in_bag ? L" | In inventory" : L" | Not in inventory") : L"");
        }
        text(footer, footer_text, L"Pickups: " + std::to_wstring(session.pickups) + L" | Page " +
          std::to_wstring(loot_page + 1) + L" / " + std::to_wstring(pages) + (session.limited ? L" | List limit reached" : L""));
      }
    }

  }
  auto reset(bool destroy) -> void {
    destroy_tracker(destroy);
    if (destroy) destroy_pane();
    else {
      release(); unbind_rows();
      for (auto& item : row_items) item.reset();
      pane = parent = query = minimum = message = footer = nullptr; visible = page::none;
      rows.fill(nullptr); removes.fill(nullptr); details.fill(nullptr); item_slots.fill(nullptr);
      row_refs.fill(0); row_quantities.fill(0);
      choose = track = previous = next = monitor_toggle = nullptr; monitor_text.clear(); chosen_ref = 0; picking = false;
      supply_page = 0; picker_query.clear(); choices.clear();
    }
    clear_loot(); bag = nullptr; player = nullptr; names.clear(); available = false; low = 0; loot_page = 0; refresh.invalidate();
  }
  auto hide() -> void { release(); if (cif_builder::is_alive(pane)) cif_builder::set_visible(pane, false); }
  auto suspend() -> void { pending = {}; available = false; low = 0; refresh.invalidate(); hide();
    if (cif_builder::is_alive(tracker)) cif_builder::set_visible(tracker, false);
  }
  auto tick() -> void {
    auto* current = cg_interface::is_ingame_hud_ready() ? cic_player::local() : nullptr;
    cif_main_popup* popup = nullptr;
    auto* inventory = current ? cif_inventory::from_interface(cg_interface::get(), popup) : nullptr;
    if (current != player || inventory != bag) {
      clear_loot(); names.clear(); refresh.invalidate(); available = false; low = 0;
      player = current; bag = inventory;
    }
    if (!player || !bag) { hide(); update_tracker(); return; }
    if (refresh.ready(now())) {
      available = read_bag(); low = 0; display_dirty = true;
      if (available) for (const auto& watch : core::config::data().inventory_search.supplies)
        if (watch.ref && supply_quantity(names, watch.ref) < (std::clamp)(watch.minimum, 1, 65535)) ++low;
      update_tracker();
    }
  }
  auto on_packet(core::event::packet_context& packet) -> void {
    // Loot accounting is paused until ground and pickup-pet paths are reliable.
    if (packet.direction == packet_direction::server_to_client && packet.layer == core::event::packet_layer::cmsg &&
        (packet.opcode == 0xB034 || packet.opcode == 0x3040 || packet.opcode == 0xB04C)) refresh.invalidate();
  }
  auto show(cgwnd* host, page selected, cgwnd_create_rect rect) -> bool {
    if (pane && (!cif_builder::is_alive(pane) || parent != host || visible != selected)) destroy_pane();
    if (!pane && !make_page(host, selected, rect)) return false;
    if (pane_rect.height != rect.height) {
      cif_builder::set_bounds(pane, rect); pane_rect = rect;
      cif_builder::set_bounds(footer, {14, rect.height - 22, rect.width - 28, 18});
      if (selected == page::supplies) {
        cif_builder::set_bounds(previous, {14, rect.height - 52, 76, 24});
        cif_builder::set_bounds(next, {250, rect.height - 52, 76, 24});
      }
    }
    const auto buttons = mouse_buttons(); const bool clicked = (buttons & ~previous_buttons) != 0; previous_buttons = buttons;
    finish_native_input(query, host->get_parent(), clicked); finish_native_input(minimum, host->get_parent(), clicked);
    if (selected == page::supplies) {
      text(monitor_toggle, monitor_text, core::config::data().inventory_search.show_supply_tracker ? L"Hide monitor" : L"Show monitor");
      wchar_t input[128]{};
      if (cif_builder::get_text(query, input, std::size(input)) && picker_query != input) {
        picker_query = input; chosen_ref = 0; supply_page = 0; display_dirty = true;
      }
    }
    auto* carried = off::as_fn<cgwnd*(__cdecl*)()>(0x00D5DE70)();
    const bool selecting = carried && carried != query && carried != minimum;
    if (display_dirty && !selecting && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
      render_rows(); display_dirty = false;
    }
    cif_builder::set_visible(pane, true); return true;
  }
  auto low_supplies() -> unsigned { return low; }
  auto toggle_tracker() -> void {
    auto& setting = core::config::data().inventory_search.show_supply_tracker;
    setting = !setting; core::config::mark_dirty();
    update_tracker();
  }
}
