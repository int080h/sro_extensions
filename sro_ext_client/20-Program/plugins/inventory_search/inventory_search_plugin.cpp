#include "pch.hpp"
#include "plugins/inventory_search/search_index.hpp"
#include "plugins/inventory_search/sort_runtime.hpp"
#include "plugins/inventory_search/inventory_utilities.hpp"
#include "plugins/inventory_search/native_input.hpp"
#include "core/config.hpp"
#include "core/event_bus.hpp"
#include "core/plugin_manager.hpp"
#include "render/menu_builder.hpp"
#include "sdk/game/cic_player.hpp"
#include "sdk/game/cso_item.hpp"
#include "sdk/render/cg_interface.hpp"
#include "sdk/ui/cif_builder.hpp"
#include "sdk/ui/cif_edit.hpp"
#include "sdk/ui/cif_inventory.hpp"
#include "sdk/ui/cif_slot_with_help.hpp"
#include "sdk/ui/native_item_preview.hpp"
#include "plugins/inventory_search/item_index.hpp"
#include "plugins/inventory_search/utility_model.hpp"
#include "sdk/ui/cif_main_popup.hpp"
#include "sdk/ui/cif_dragable_area.hpp"
#include "utils/log.hpp"
#include "utils/refresh_gate.hpp"
#include "utils/string.hpp"
#include <algorithm>
#include <array>
#include <cwchar>
#include <chrono>

using namespace ext_client::core::event;
namespace ext_client::plugins::inventory_search {
  namespace {
    constexpr int tools_id = 90202, strip_id = 90200, toggle_id = 90201, edit_id = 3, clear_id = 4, status_id = 5;
    constexpr int minimum_search_height = 324;
    constexpr int dock_toggle_id = 90203, dock_toggle_width = 20;
    constexpr int compact_tools_width = 292, search_tools_width = 340, dock_gap = 4, first_filter_id = 20;
    constexpr std::size_t query_limit = 127;
    cif_inventory* inventory = nullptr;
    cif_main_popup* popup = nullptr;
    cic_player* player = nullptr;
    cgwnd* tools = nullptr;
    cgwnd* tools_background = nullptr;
    cgwnd* tools_title = nullptr;
    cgwnd* tools_divider = nullptr;
    cgwnd* tools_drag = nullptr;
    cgwnd* dock_toggle = nullptr;
    cgwnd* dock_icon = nullptr;
    cgwnd* strip = nullptr;
    cgwnd* toggle = nullptr;
    cgwnd* edit = nullptr;
    cgwnd* status = nullptr;
    cgwnd* capacity_status = nullptr;
    cgwnd* supply_selector = nullptr;
    utilities::page utility_view = utilities::page::none;
    bool inventory_was_open = false;
    unsigned supply_low = ~0u;
    cgwnd* sort_selector = nullptr;
    cgwnd* sort_pane = nullptr;
    cgwnd* sort_progress = nullptr;
    std::array<cgwnd*, 6> sort_actions{};
    bool sort_view = false, all_pages = false, sort_scope_selected = false, sort_mode_selected = false;
    order_mode selected_order = order_mode::type_name;
    std::wstring sort_text;
    std::array<cgwnd*, filter_names.size()> filter_buttons{};
    item_filter selected_filter = item_filter::all;
    bool index_ready = false;
    search_index index;
    utils::refresh_gate refresh;
    std::wstring entered, status_text, capacity_text;
    std::size_t bag_capacity = 0;
    int last_page = -1;
    cgwnd_create_rect strip_rect{}, tools_rect{};
    bool shown = false, failed = false, expanded = false, tools_collapsed = false;
    cgwnd_create_rect dock_toggle_rect{};
    int dock_icon_state = -1;
    bool sort_controls_ready = false, sort_controls_running = false, sort_controls_all_pages = false;
    unsigned previous_mouse_buttons = 0;
    constexpr std::size_t result_rows = 5;
    std::array<cgwnd*, result_rows> result_slots{}, result_names{}, result_details{}, result_select{};
    std::array<std::unique_ptr<sdk::ui::native_item_preview>, result_rows> result_items{};
    std::array<std::size_t, result_rows> result_indices{};
    std::array<std::uint32_t, result_rows> result_refs{};
    cgwnd *result_previous = nullptr, *result_next = nullptr, *result_page_label = nullptr;
    unsigned result_page = 0;
    bool results_dirty = true;
    std::wstring result_query;
    item_filter result_filter = item_filter::all;
    auto detach_results() -> void {
      for (std::size_t i = 0; i < result_rows; ++i) {
        if (cif_builder::is_alive(result_slots[i]))
          sdk::ui::native_item_preview::bind(reinterpret_cast<cif_slot_with_help*>(result_slots[i]), nullptr);
        result_items[i].reset(); result_refs[i] = 0; results_dirty = true;
      }
    }
    auto select_result(cgwnd*, int id, void*) -> void {
      if (id == 100) { if (result_page) --result_page; results_dirty = true; refresh.invalidate(); return; }
      if (id == 101) { ++result_page; results_dirty = true; refresh.invalidate(); return; }
      const auto row = static_cast<std::size_t>(id - 90);
      if (row >= result_rows || !shown || !inventory || !inventory->is_visible() || !result_refs[row]) return;
      reinterpret_cast<cif_edit*>(edit)->release_focus(popup);
      if (!inventory->select_item(result_indices[row], result_refs[row])) {
        refresh.invalidate(); results_dirty = true;
      }
    }

    struct slot_override {
      cif_slot_with_help* slot = nullptr;
      int unique_id = 0;
      std::uint32_t original = 0, ref_id = 0;
    };
    std::array<slot_override, sdk::inventory_ui::max_slots> slot_overrides{};

    auto restore_slot(std::size_t id) -> void {
      auto& saved = slot_overrides[id];
      // Resolve through the live inventory vector; do not dereference a cached
      // slot after inventory rebuilds or native child destruction.
      if (saved.slot && inventory && inventory->slot(id) == saved.slot &&
          saved.slot->get_unique_id() == saved.unique_id && saved.slot->ghost_effect() == 1)
        saved.slot->set_ghost_effect(saved.original);
      saved = {};
    }
    auto restore_slots() -> void {
      for (std::size_t id = 0; id < slot_overrides.size(); ++id) restore_slot(id);
    }
    auto update_slot_effects() -> void {
      for (std::size_t id = 0; id < slot_overrides.size(); ++id) {
        auto* slot = reinterpret_cast<cif_slot_with_help*>(inventory->slot(id));
        auto* item = slot ? inventory->item(id) : nullptr;
        std::uint32_t ref = 0;
        const bool ghost = shown && index.active() && id < bag_capacity &&
          sdk::inventory_ui::read(item, 0x34, ref) && ref == index.items[id].ref_id && !index.matches[id];
        auto& saved = slot_overrides[id];
        if (saved.slot && (!ghost || saved.slot != slot || saved.ref_id != ref ||
                           saved.unique_id != slot->get_unique_id())) restore_slot(id);
        if (!ghost || !slot) continue;
        if (!saved.slot) saved = {slot, slot->get_unique_id(), slot->ghost_effect(), ref};
        else if (slot->ghost_effect() != 1) saved.original = slot->ghost_effect();
        slot->set_ghost_effect(1);
      }
    }
    auto update_filter_buttons() -> void {
      for (std::size_t i = 0; i < filter_buttons.size(); ++i)
        if (cif_builder::is_alive(filter_buttons[i]))
          cif_builder::set_color(filter_buttons[i], i == static_cast<unsigned>(selected_filter) ? 0xFFEFDAA4 : 0xFFFFFFFF);
    }
    auto hide() -> void {
      restore_slots(); detach_results();
      if (cif_builder::is_alive(edit)) reinterpret_cast<cif_edit*>(edit)->release_focus(popup);
      if (cif_builder::is_alive(strip)) cif_builder::set_visible(strip, false);
      shown = false; selected_filter = item_filter::all; update_filter_buttons();
      index.search(L""); refresh.invalidate();
    }
    auto reset(bool destroy) -> void {
      if (cif_builder::is_alive(tools_drag)) reinterpret_cast<cif_dragable_area*>(tools_drag)->release_drag();
      detach_results();
      utilities::reset(destroy);
      ordering::reset();
      restore_slots();
      if (destroy) {
        hide();
        if (cif_builder::is_alive(tools)) cif_builder::destroy(tools);
        if (cif_builder::is_alive(strip)) cif_builder::destroy(strip);
        if (cif_builder::is_alive(sort_pane)) cif_builder::destroy(sort_pane);
        if (cif_builder::is_alive(dock_toggle)) cif_builder::destroy(dock_toggle);
      }
      tools = tools_background = tools_title = tools_divider = tools_drag = dock_toggle = strip = toggle = edit = status = capacity_status = nullptr; inventory = nullptr; popup = nullptr; player = nullptr;
      sort_selector = sort_pane = sort_progress = dock_icon = supply_selector = nullptr;
      utility_view = utilities::page::none; supply_low = ~0u; inventory_was_open = false;
      sort_actions.fill(nullptr); sort_view = all_pages = sort_scope_selected = sort_mode_selected = false; sort_text.clear();
      filter_buttons.fill(nullptr);
      result_slots.fill(nullptr); result_names.fill(nullptr); result_details.fill(nullptr); result_select.fill(nullptr);
      result_previous = result_next = result_page_label = nullptr; result_page = 0; result_query.clear();
      result_filter = item_filter::all;
      selected_filter = item_filter::all; index_ready = false;
      index.clear(); entered.clear(); status_text.clear(); capacity_text.clear();
      tools_collapsed = false; dock_toggle_rect = {}; dock_icon_state = -1; sort_controls_ready = false;
      bag_capacity = 0; last_page = -1; strip_rect = tools_rect = {}; shown = failed = expanded = false; refresh.invalidate();
    }
    auto clear_search(cgwnd*, int, void*) -> void {
      if (cif_builder::is_alive(edit)) cif_builder::set_text(edit, L"");
      if (cif_builder::is_alive(edit)) reinterpret_cast<cif_edit*>(edit)->release_focus(popup);
      entered.clear(); selected_filter = item_filter::all; update_filter_buttons();
      index.search(L""); status_text.clear(); restore_slots();
    }
    auto clear_utility_view() -> void {
      utilities::hide(); utility_view = utilities::page::none;
      cif_builder::set_color(supply_selector, 0xFFFFFFFF);
    }
    auto remember_tools_page() -> void {
      core::config::data().inventory_search.last_tools_page =
        utility_view == utilities::page::supplies ? 3 : sort_view ? 2 : expanded ? 1 : 0;
      core::config::mark_dirty();
    }
    auto restore_tools_page() -> void {
      const auto& settings = core::config::data().inventory_search;
      tools_collapsed = settings.tools_collapsed;
      const int selected = (std::clamp)(settings.last_tools_page, 0, 3);
      expanded = !tools_collapsed && selected == 1;
      sort_view = !tools_collapsed && selected == 2;
      utility_view = !tools_collapsed && selected == 3 ? utilities::page::supplies : utilities::page::none;
      cif_builder::set_color(toggle, expanded ? 0xFFEFDAA4 : 0xFFFFFFFF);
      cif_builder::set_color(sort_selector, sort_view ? 0xFFEFDAA4 : 0xFFFFFFFF);
      cif_builder::set_color(supply_selector, utility_view == utilities::page::supplies ? 0xFFEFDAA4 : 0xFFFFFFFF);
      refresh.invalidate();
    }
    auto toggle_utility(cgwnd*, int id, void*) -> void {
      if (id != 16) return;
      const auto selected = utilities::page::supplies;
      const bool same = utility_view == selected;
      clear_utility_view(); hide(); expanded = sort_view = false; ordering::cancel();
      cif_builder::set_visible(sort_pane, false);
      cif_builder::set_color(toggle, 0xFFFFFFFF); cif_builder::set_color(sort_selector, 0xFFFFFFFF);
      if (!same) utility_view = selected;
      cif_builder::set_color(supply_selector, utility_view == utilities::page::supplies ? 0xFFEFDAA4 : 0xFFFFFFFF);
      remember_tools_page(); refresh.invalidate();
    }
    auto toggle_search(cgwnd*, int, void*) -> void {
      clear_utility_view();
      ordering::cancel(); sort_view = false;
      if (cif_builder::is_alive(sort_pane)) cif_builder::set_visible(sort_pane, false);
      if (cif_builder::is_alive(sort_selector)) cif_builder::set_color(sort_selector, 0xFFFFFFFF);
      expanded = !expanded; refresh.invalidate();
      if (!expanded) hide();
      if (cif_builder::is_alive(toggle)) cif_builder::set_color(toggle, expanded ? 0xFFEFDAA4 : 0xFFFFFFFF);
      remember_tools_page();
    }
    auto toggle_sort(cgwnd*, int, void*) -> void {
      clear_utility_view();
      sort_view = !sort_view; expanded = false; hide();
      if (!sort_view) ordering::cancel();
      if (cif_builder::is_alive(sort_pane)) cif_builder::set_visible(sort_pane, sort_view);
      if (cif_builder::is_alive(toggle)) cif_builder::set_color(toggle, 0xFFFFFFFF);
      if (cif_builder::is_alive(sort_selector)) cif_builder::set_color(sort_selector, sort_view ? 0xFFEFDAA4 : 0xFFFFFFFF);
      remember_tools_page(); refresh.invalidate();
    }
    auto update_index() -> void;
    auto sort_action(cgwnd* control, int id, void*) -> void {
      if (id == 42) { ordering::cancel(); return; }
      if (ordering::running()) return;
      if (id == 43 || id == 44) {
        sort_scope_selected = cif_builder::is_checked(control); all_pages = id == 44;
        return;
      }
      if (id == 40 || id == 41) {
        if (!sort_scope_selected) return;
        sort_mode_selected = cif_builder::is_checked(control);
        selected_order = id == 40 ? order_mode::type_name : order_mode::pack; return;
      }
      if (id != 45 || !sort_view || !sort_scope_selected || !sort_mode_selected || !inventory || !inventory->is_visible()) return;
      update_index();
      if (index_ready) ordering::start(inventory, index, all_pages ? -1 : inventory->page(), selected_order);
    }
    auto select_filter(cgwnd*, int id, void*) -> void {
      const int selected = id - first_filter_id;
      if (selected < 0 || selected >= static_cast<int>(filter_buttons.size())) return;
      selected_filter = static_cast<item_filter>(selected); expanded = true;
      if (cif_builder::is_alive(edit)) reinterpret_cast<cif_edit*>(edit)->release_focus(popup);
      if (cif_builder::is_alive(toggle)) cif_builder::set_color(toggle, 0xFFEFDAA4);
      update_filter_buttons(); refresh.invalidate();
    }
    auto toggle_tools(cgwnd*, int, void*) -> void {
      tools_collapsed = !tools_collapsed;
      core::config::data().inventory_search.tools_collapsed = tools_collapsed;
      core::config::mark_dirty();
      if (tools_collapsed) {
        if (cif_builder::is_alive(tools_drag)) reinterpret_cast<cif_dragable_area*>(tools_drag)->release_drag();
        clear_utility_view(); expanded = sort_view = false; hide(); ordering::cancel();
        if (cif_builder::is_alive(sort_selector)) cif_builder::set_color(sort_selector, 0xFFFFFFFF);
        if (cif_builder::is_alive(toggle)) cif_builder::set_color(toggle, 0xFFFFFFFF);
      }
      if (!tools_collapsed) restore_tools_page();
      refresh.invalidate();
    }
    auto hide_dock() -> void {
      if (cif_builder::is_alive(tools_drag)) reinterpret_cast<cif_dragable_area*>(tools_drag)->release_drag();
      utilities::hide();
      ordering::cancel();
      if (cif_builder::is_alive(tools)) cif_builder::set_visible(tools, false);
      if (cif_builder::is_alive(dock_toggle)) cif_builder::set_visible(dock_toggle, false);
    }
    auto layout_tool_buttons(int width) -> void {
      const int cell = (width - 40) / 3;
      cif_builder::set_bounds(toggle, {14, 44, cell, 24});
      cif_builder::set_bounds(sort_selector, {20 + cell, 44, cell, 24});
      cif_builder::set_bounds(supply_selector, {26 + 2 * cell, 44, cell, 24});
    }
    auto create_tools(cgwnd_create_rect rect) -> bool {
      plugin_owner_scope owner("inventory_search");
      tools = cif_builder::frame(popup, tools_id, rect);
      if (!tools) return false;
      // Keep the body tile below the native caption artwork and its divider.
      tools_background = cif_builder::panel(tools, 10, native_ui::main_frame_metrics::body(rect.width, rect.height));
      tools_title = cif_builder::label(tools, 11,
        {8, native_ui::main_frame_metrics::caption_top, rect.width - 16, native_ui::main_frame_metrics::caption_height}, L"Tools");
      toggle = cif_builder::button(tools, toggle_id, {14, 44, 108, 24}, L"Search", toggle_search);
      sort_selector = cif_builder::button(tools, 14, {130, 44, 104, 24}, L"Sort", toggle_sort);
      supply_selector = cif_builder::button(tools, 16, {14, 74, 108, 24}, L"Supplies", toggle_utility);
      tools_divider = cif_builder::image(tools, 15, {14, 74, rect.width - 28, 4},
        "interface\\ifcommon\\com_grayline.ddj");
      cif_builder::set_enabled(tools_divider, false);
      if (!tools_background || !tools_title || !toggle || !sort_selector || !supply_selector || !tools_divider) {
        cif_builder::destroy(tools); tools = tools_background = tools_title = tools_divider = toggle = sort_selector = supply_selector = nullptr; return false;
      }
      cif_builder::set_alignment(tools_title, 1, 1);
      cif_builder::set_enabled(tools_title, false);
      control_desc drag; drag.class_name = cif_dragable_area::k_class_name; drag.id = 18;
      drag.rect = {8, 8, rect.width - 16, 24}; tools_drag = cif_builder::create(tools, drag);
      if (!tools_drag) { cif_builder::destroy(tools); tools = nullptr; return false; }
      layout_tool_buttons(rect.width);
      restore_tools_page();
      tools_rect = rect;
      return true;
    }
    auto content_page(int id, cgwnd_create_rect rect) -> cgwnd* {
      control_desc desc; desc.class_name = "CIFWnd"; desc.id = id; desc.rect = rect;
      return cif_builder::create(tools, desc);
    }
    auto create_sort_pane(cgwnd_create_rect rect) -> bool {
      plugin_owner_scope owner("inventory_search");
      sort_pane = content_page(90204, rect);
      if (!sort_pane) return false;
      bool complete = true;
      auto label = [&](int id, int y, const wchar_t* text) {
        auto* control = cif_builder::label(sort_pane, id, {14, y, rect.width - 28, 18}, text);
        complete = complete && control; cif_builder::set_enabled(control, false); return control;
      };
      label(11, 14, L"1. Slots to organize");
      const int half=(rect.width-42)/2;
      sort_actions[0] = cif_builder::checkbox(sort_pane,43,{18,44,18,18},false,sort_action);
      sort_actions[1] = cif_builder::checkbox(sort_pane,44,{22+half,44,18,18},false,sort_action);
      auto* current_label=cif_builder::label(sort_pane,20,{44,42,half-28,22},L"Current page");
      auto* all_label=cif_builder::label(sort_pane,21,{48+half,42,half-28,22},L"All pages");
      cif_builder::set_enabled(current_label,false);cif_builder::set_enabled(all_label,false);
      label(12, 94, L"2. Ordering");
      sort_actions[2] = cif_builder::checkbox(sort_pane,40,{18,124,18,18},false,sort_action);
      sort_actions[3] = cif_builder::checkbox(sort_pane,41,{22+half,124,18,18},false,sort_action);
      auto* type_label=cif_builder::label(sort_pane,22,{44,122,half-28,22},L"Type / name");
      auto* pack_label=cif_builder::label(sort_pane,23,{48+half,122,half-28,22},L"Combine / pack");
      cif_builder::set_enabled(type_label,false);cif_builder::set_enabled(pack_label,false);
      auto* divider=cif_builder::image(sort_pane,24,{14,78,rect.width-28,4},"interface\\ifcommon\\com_grayline.ddj");
      cif_builder::set_enabled(divider,false);
      complete=complete && current_label && all_label && type_label && pack_label && divider;
      sort_progress = label(13, 174, L"");
      sort_actions[5] = cif_builder::button(sort_pane,45,{(rect.width-178)/2,rect.height-38,84,24},L"Start",sort_action);
      sort_actions[4] = cif_builder::button(sort_pane,42,{(rect.width-178)/2+94,rect.height-38,84,24},L"Stop",sort_action);
      for (auto* control : sort_actions) complete = complete && control;
      if (!complete) {
        cif_builder::destroy(sort_pane); sort_pane = sort_progress = nullptr; sort_actions.fill(nullptr); return false;
      }
      sort_text = L"Ready"; sort_controls_ready = false; return true;
    }
    auto update_sort_pane() -> void {
      const bool running = ordering::running();
      for(unsigned i=0;i<2;++i) {
        cif_builder::set_checked(sort_actions[i],sort_scope_selected && all_pages==bool(i));
        cif_builder::set_enabled(sort_actions[i],!running);
        cif_builder::set_checked(sort_actions[2+i],sort_scope_selected && sort_mode_selected && selected_order==(i?order_mode::pack:order_mode::type_name));
        cif_builder::set_enabled(sort_actions[2+i],!running && sort_scope_selected);
      }
      cif_builder::set_color(cif_builder::find(sort_pane,22),sort_scope_selected?0xFFFFFFFF:0xFF909090);
      cif_builder::set_color(cif_builder::find(sort_pane,23),sort_scope_selected?0xFFFFFFFF:0xFF909090);
      cif_builder::set_enabled(sort_actions[4],running);
      cif_builder::set_enabled(sort_actions[5],!running && sort_scope_selected && sort_mode_selected && index_ready);
      const auto text = ordering::status();
      if (text != sort_text) { sort_text = text; cif_builder::set_text(sort_progress, text.c_str()); }
    }
    auto create_strip(cgwnd_create_rect rect) -> bool {
      plugin_owner_scope owner("inventory_search");
      strip = content_page(strip_id, rect);
      if (!strip) return false;
      auto* label = cif_builder::label(strip, 11, {14, 13, 46, 24}, L"Find");
      // Main-window frame artwork is too tall for a single-line input. Use the
      // game's recessed field tile here; the content page has no inset frame.
      auto* field = cif_builder::panel(strip, 12, {62, 12, rect.width - 148, 26},
                                       "interface\\ifcommon\\bg_tile\\com_bg_tile_a.ddj");
      edit = cif_builder::edit(strip, edit_id, {68, 14, rect.width - 160, 22});
      auto* clear = cif_builder::button(strip, clear_id, {rect.width - 78, 13, 64, 24}, L"Clear", clear_search);
      if (!label || !field || !edit || !clear) {
        cif_builder::destroy(strip); strip = edit = status = capacity_status = nullptr; return false;
      }
      cif_builder::set_enabled(label, false); cif_builder::set_enabled(status, false);
      cif_builder::set_alignment(status, 1, 1);
      // Two rows leave enough space for full native labels and a dedicated Quest filter.
      constexpr int columns = 3, gap = 6;
      const int width = (rect.width - 28 - gap * (columns - 1)) / columns;
      bool complete = true;
      for (std::size_t i = 0; i < filter_buttons.size(); ++i) {
        filter_buttons[i] = cif_builder::button(strip, first_filter_id + static_cast<int>(i),
          {14 + static_cast<int>(i % columns) * (width + gap), 46 + static_cast<int>(i / columns) * 30,
           width, 24}, filter_names[i], select_filter);
        complete = complete && filter_buttons[i];
      }
      if (!complete) {
        cif_builder::destroy(strip); strip = edit = status = capacity_status = nullptr;
        filter_buttons.fill(nullptr); return false;
      }
      auto* divider=cif_builder::image(strip,30,{14,102,rect.width-28,4},"interface\\ifcommon\\com_grayline.ddj");
      cif_builder::set_enabled(divider,false);complete=complete && divider;
      for (std::size_t i = 0; i < result_rows; ++i) {
        const int y = 110 + static_cast<int>(i) * 36;
        control_desc slot; slot.class_name = "CIFSlotWithHelp"; slot.id = 80 + static_cast<int>(i); slot.rect = {14, y, 32, 32};
        result_slots[i] = cif_builder::create(strip, slot);
        if (result_slots[i]) sdk::ui::native_item_preview::configure(reinterpret_cast<cif_slot_with_help*>(result_slots[i]));
        result_names[i] = cif_builder::label(strip, 60 + static_cast<int>(i), {54, y, 200, 16}, L"");
        result_details[i] = cif_builder::label(strip, 70 + static_cast<int>(i), {54, y + 16, 200, 16}, L"");
        cif_builder::set_enabled(result_names[i], false); cif_builder::set_enabled(result_details[i], false);
        result_select[i] = cif_builder::button(strip, 90 + static_cast<int>(i), {260, y + 4, 66, 24}, L"Select", select_result);
        complete = complete && result_slots[i] && result_names[i] && result_details[i] && result_select[i];
      }
      result_previous = cif_builder::button(strip, 100, {14, rect.height - 34, 76, 24}, L"Previous", select_result);
      result_next = cif_builder::button(strip, 101, {250, rect.height - 34, 76, 24}, L"Next", select_result);
      result_page_label = cif_builder::label(strip, 102, {96, rect.height - 31, 148, 18}, L"");
      cif_builder::set_enabled(result_page_label, false); cif_builder::set_alignment(result_page_label, 1, 1);
      if (!complete || !result_previous || !result_next || !result_page_label) {
        detach_results(); cif_builder::destroy(strip); strip = nullptr; failed = true; return false;
      }
      capacity_text.clear(); update_filter_buttons();
      reinterpret_cast<cif_edit*>(edit)->set_max_length(query_limit);
      strip_rect = rect; return true;
    }
    auto release_finished_input() -> void {
      const auto buttons = mouse_buttons();
      const bool clicked = (buttons & ~previous_mouse_buttons) != 0;
      previous_mouse_buttons = buttons;
      finish_native_input(edit, popup, clicked);
    }
    auto update_index() -> void {
      std::array<cso_item*, sdk::inventory_ui::max_slots> items{};
      std::size_t count = 0;
      index_ready = false; results_dirty = true;
      auto failed_read = [] { index.clear(); index.bag_size = 0; bag_capacity = 0; };
      if (!inventory->items(items, count)) { failed_read(); return; }
      bag_capacity = index.bag_size = count;
      for (std::size_t i = 0; i < index.capacity; ++i) {
        std::uint8_t active = 0; std::uint32_t ref = 0;
        if (i < count) {
          if (!sdk::inventory_ui::read(items[i], 0x28, active) ||
              (active && !sdk::inventory_ui::read(items[i], 0x34, ref))) { failed_read(); return; }
        }
        auto& cached = index.items[i];
        if (ref != cached.ref_id) {
          cached = {}; cached.ref_id = ref;
          // Cache only value data. Unknown templates remain occupied slots.
          if (ref) {
            if (auto* reference = cref_obj_item::get(ref)) {
              cached.name = normalize(utils::string::to_wide(reference->name()));
              sdk::inventory_ui::read(reference, 0, cached.type);
              // Native 76C350 uses CRefObjItem +1C0 as the maximum stack count.
              sdk::inventory_ui::read(reference, 0x1C0, cached.stack_limit);
              cached.category = classify(cached.type);
            }
          }
        }
        if (ref) {
          std::uint32_t quantity = 0;
          if (!sdk::inventory_ui::read(items[i], 0x9C, quantity)) { failed_read(); return; }
          // Refresh counts even when the reference ID has not changed.
          cached.quantity = item_quantity(cached.type, cached.stack_limit, quantity);
        }
      }
      index.search(expanded ? entered : L"", expanded ? selected_filter : item_filter::all);
      index_ready = true;
    }
    auto update_results() -> void {
      if (result_query != index.query || result_filter != index.filter) {
        result_query = index.query; result_filter = index.filter; result_page = 0; results_dirty = true;
      }
      if (!results_dirty) return;
      std::array<std::size_t, search_index::capacity> matches{}; std::size_t count = 0;
      if (index_ready) for (std::size_t i = 0; i < bag_capacity; ++i)
        if (index.items[i].ref_id && (!index.active() || index.matches[i])) matches[count++] = i;
      const auto pages = (std::max)(std::size_t{1}, (count + result_rows - 1) / result_rows);
      result_page = static_cast<unsigned>((std::min)(std::size_t{result_page}, pages - 1));
      cif_builder::set_enabled(result_previous, result_page > 0);
      cif_builder::set_enabled(result_next, result_page + 1 < pages);
      const auto page_text = std::to_wstring(result_page + 1) + L" / " + std::to_wstring(pages);
      cif_builder::set_text(result_page_label, page_text.c_str());
      // A selected native item belongs to the game. Never rebind the result
      // list while its selection/cursor operation is in progress.
      auto* selected = off::as_fn<cgwnd*(__cdecl*)()>(0x00D5DE70)();
      if ((selected && selected != edit) || (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) return;
      results_dirty = false;
      for (std::size_t row = 0; row < result_rows; ++row) {
        const auto at = result_page * result_rows + row;
        auto* source = at < count ? inventory->item(matches[at]) : nullptr;
        indexed_item live;
        const bool present = source && read_indexed_item(source, live) && live.ref_id == index.items[matches[at]].ref_id;
        auto* slot = reinterpret_cast<cif_slot_with_help*>(result_slots[row]);
        if (present && result_items[row] && result_refs[row] == live.ref_id &&
            result_indices[row] == matches[at] && result_items[row]->matches(source)) {
          // Rebinding restarts native SOX/SOS effect frames. Keep the slot and
          // its owned item unchanged until actual item data or source changes.
          continue;
        }
        sdk::ui::native_item_preview::bind(slot, nullptr);
        result_items[row].reset(); result_refs[row] = 0;
        if (present) {
          auto copy = std::make_unique<sdk::ui::native_item_preview>(); copy->copy(source);
          result_indices[row] = matches[at]; result_refs[row] = live.ref_id;
          std::uint8_t selectable = 0, drag_gate = 0;
          auto* original = inventory->slot(matches[at]);
          const bool movable = sdk::inventory_ui::read(original, 0x64, selectable) && selectable &&
            sdk::inventory_ui::read(original, 0x5A4, drag_gate) && drag_gate;
          sdk::ui::native_item_preview::configure_inventory(slot, matches[at], movable);
          cif_builder::set_enabled(result_select[row], movable);
          result_items[row] = std::move(copy); sdk::ui::native_item_preview::bind(slot, result_items[row]->get());
          auto* reference = cref_obj_item::get(live.ref_id);
          const auto name = short_item_name(reference ? utils::string::to_wide(reference->name()) : L"Unknown item", 27);
          const auto info = L"Quantity: " + std::to_wstring(live.quantity) + L" | Page " + std::to_wstring(matches[at] / 32 + 1);
          cif_builder::set_text(result_names[row], name.c_str()); cif_builder::set_text(result_details[row], info.c_str());
        }
        cif_builder::set_visible(result_slots[row], present); cif_builder::set_visible(result_names[row], present);
        cif_builder::set_visible(result_details[row], present); cif_builder::set_visible(result_select[row], present);
      }
    }
    auto tick() -> void {
      // An unowned UI tick is intentional: disabled plugins must release focus and hide controls.
      if (!core::plugin::plugin_manager::get().is_plugin_enabled("inventory_search") ||
          !core::config::data().inventory_search.enabled || !cg_interface::is_ingame_hud_ready()) {
        inventory_was_open = false;
        utilities::suspend();
        if (shown) hide();
        hide_dock();
        return;
      }
      auto* current_player = cic_player::local();
      cif_main_popup* current_popup = nullptr;
      auto* current_inventory = cif_inventory::from_interface(cg_interface::get(), current_popup);
      if (inventory != current_inventory || popup != current_popup || player != current_player ||
          (sort_pane && !cif_builder::is_alive(sort_pane)) ||
          (strip && !cif_builder::is_alive(strip)) || (tools && !cif_builder::is_alive(tools)) ||
          (dock_toggle && !cif_builder::is_alive(dock_toggle))) {
        reset(true); inventory = current_inventory; popup = current_popup; player = current_player;
      }
      utilities::tick();
      if (!inventory || !popup || !player || !inventory->is_visible() || !popup->is_visible() ||
          inventory->page() < 0) {
        if (shown) hide();
        hide_dock();
        inventory_was_open = false; expanded = sort_view = false;
        if (cif_builder::is_alive(sort_selector)) cif_builder::set_color(sort_selector, 0xFFFFFFFF);
        if (cif_builder::is_alive(toggle)) cif_builder::set_color(toggle, 0xFFFFFFFF);
        return;
      }
      if (!inventory_was_open) { restore_tools_page(); inventory_was_open = true; }
      auto bounds = popup->get_bounds();
      if (cif_builder::is_alive(tools) && !tools_collapsed) {
        const auto moved = tools->get_bounds();
        const int dx = moved.x - bounds.x - tools_rect.x;
        const int dy = moved.y - bounds.y - tools_rect.y;
        if (dx || dy) {
          // Native CIFDragableArea moves its parent. Restore the dock offset
          // before moving the native popup, so descendants move exactly once.
          cif_builder::set_bounds(tools, tools_rect);
          popup->set_position(bounds.x + dx, bounds.y + dy);
          bounds = popup->get_bounds();
        }
      }
      if (bounds.w < 240 || bounds.h <= 0) {
        if (shown) hide();
        hide_dock();
        return;
      }
      // A separate dock leaves all native page tabs and item slots untouched.
      const bool content_open = expanded || sort_view || utility_view != utilities::page::none;
      const int tools_width = content_open ? search_tools_width : compact_tools_width;
      int tools_x = -tools_width - dock_gap;
      if (bounds.x + tools_x < 0) tools_x = bounds.w + dock_gap;
      if (bounds.x + tools_x + tools_width > cgwnd::get_screen_width()) {
        // Keep the compact dock recoverable if neither edge can fit Search.
        if (content_open) {
          clear_utility_view(); expanded = sort_view = false; hide(); ordering::cancel();
          if (cif_builder::is_alive(sort_selector)) cif_builder::set_color(sort_selector, 0xFFFFFFFF);
          if (cif_builder::is_alive(toggle)) cif_builder::set_color(toggle, 0xFFFFFFFF);
        } else if (shown) hide();
        hide_dock();
        return;
      }
      const cgwnd_create_rect dock{tools_x, 0, tools_width, (std::max)(bounds.h, 418)};
      if (!cif_builder::is_alive(tools)) {
        if (!create_tools(dock)) return;
      } else if (tools_rect.x != dock.x || tools_rect.y != dock.y || tools_rect.width != dock.width || tools_rect.height != dock.height) {
        cif_builder::set_bounds(tools, dock);
        cif_builder::set_bounds(tools_background, native_ui::main_frame_metrics::body(dock.width, dock.height));
        cif_builder::set_bounds(tools_title,
          {8, native_ui::main_frame_metrics::caption_top, dock.width - 16, native_ui::main_frame_metrics::caption_height});
        cif_builder::set_bounds(tools_divider, {14, 74, dock.width - 28, 4});
        layout_tool_buttons(dock.width);
        cif_builder::set_bounds(tools_drag, {8, 8, dock.width - 16, 24});
        tools_rect = dock;
      }
      // Keep the popup-owned toggle in the inventory caption, independent of
      // Tools width, docking edge and collapsed state. Its center aligns with
      // the native title/close button without occupying the page-tab row.
      // The 20px Craft icon shares the close button's vertical center (18px).
      const cgwnd_create_rect arrow_rect{native_ui::main_frame_metrics::caption_left,
        native_ui::main_frame_metrics::close_top + (native_ui::main_frame_metrics::close_size - dock_toggle_width) / 2,
        dock_toggle_width, dock_toggle_width};
      if (!cif_builder::is_alive(dock_toggle)) {
        plugin_owner_scope owner("inventory_search");
        dock_toggle = cif_builder::button(popup, dock_toggle_id, arrow_rect, L"", toggle_tools);
        if (!dock_toggle) { hide_dock(); return; }
        // Keep the archived icon visible in every button state; it has no
        // focus/press variants. The non-pickable child leaves native input on the button.
        dock_icon = cif_builder::image(dock_toggle, 10, {0, 0, dock_toggle_width, dock_toggle_width},
          "interface\\underbar\\ub_new_icon_making.ddj");
        if (!dock_icon) { cif_builder::destroy(dock_toggle); dock_toggle = nullptr; hide_dock(); return; }
        cif_builder::set_enabled(dock_icon, false);
        dock_toggle_rect = arrow_rect; dock_icon_state = -1;
      } else if (dock_toggle_rect.x != arrow_rect.x || dock_toggle_rect.y != arrow_rect.y) {
        cif_builder::set_bounds(dock_toggle, arrow_rect); dock_toggle_rect = arrow_rect;
      }
      const bool icon_hovered = cgwnd::get_interface_under_cursor() == dock_toggle;
      const int icon_state = icon_hovered ? ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 2 : 1) : 0;
      if (dock_icon_state != icon_state) {
        dock_icon_state = icon_state;
        // Native alpha interpolation supplies hover focus without external icon variants.
        dock_icon->set_anim(icon_state == 1 ? 255 : icon_state == 2 ? 220 : 190, 0.12f, 0.0f, 0);
        cif_builder::set_bounds(dock_icon, {icon_state == 2 ? 1 : 0, icon_state == 2 ? 1 : 0,
                                         dock_toggle_width, dock_toggle_width});
      }
      cif_builder::set_visible(dock_toggle, true);
      cif_builder::set_visible(tools, !tools_collapsed);
      const auto low = utilities::low_supplies();
      if (supply_low != low) {
        supply_low = low;
        const auto title = low ? L"Supplies (" + std::to_wstring(low) + L")" : L"Supplies";
        cif_builder::set_text(supply_selector, title.c_str());
      }
      if (tools_collapsed) return;
      if (utility_view != utilities::page::none) {
        utilities::show(tools, utility_view, {0, 80, search_tools_width, (std::max)(292, dock.height - 94)});
        return;
      }
      utilities::hide();
      const int page = inventory->page();
      if (refresh.ready(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count()), page != last_page)) update_index();
      last_page = page;
      if (sort_view) {
        if (shown) hide();
        const int sort_height=dock.height-94;
        if (!sort_pane && !create_sort_pane({0,80,search_tools_width,sort_height})) return;
        cif_builder::set_bounds(sort_pane,{0,80,search_tools_width,sort_height});
        cif_builder::set_bounds(sort_actions[5],{(search_tools_width-178)/2,sort_height-38,84,24});
        cif_builder::set_bounds(sort_actions[4],{(search_tools_width-178)/2+94,sort_height-38,84,24});
        if (index_ready) ordering::tick(inventory, index); else ordering::cancel();
        update_sort_pane(); cif_builder::set_visible(sort_pane, true); return;
      }
      if (cif_builder::is_alive(sort_pane)) cif_builder::set_visible(sort_pane, false);
      if (!expanded) { if (shown) hide(); return; }
      // A borderless native page keeps the selected content in the Tools body.
      const cgwnd_create_rect rect{0, 80, search_tools_width,
        (std::max)(minimum_search_height, dock.height - 80 - 14)};
      if (!strip) {
        if (failed) return;
        if (!create_strip(rect)) {
          failed = true; utils::log_msg("[inventory_search] native control creation failed"); return;
        }
      } else if (strip_rect.x != rect.x || strip_rect.y != rect.y || strip_rect.width != rect.width || strip_rect.height != rect.height) {
        // Query/filter positions stay fixed; pagination follows the bottom edge.
        cif_builder::set_bounds(strip, rect);
        cif_builder::set_bounds(result_previous, {14, rect.height - 34, 76, 24});
        cif_builder::set_bounds(result_next, {250, rect.height - 34, 76, 24});
        cif_builder::set_bounds(result_page_label, {96, rect.height - 31, 148, 18});
        strip_rect = rect;
      }
      wchar_t input[query_limit + 1]{};
      if (cif_builder::get_text(edit, input, std::size(input)) && entered != input) {
        entered = input; index.search(entered, selected_filter);
      }
      release_finished_input(); update_results();
      if (!shown) cif_builder::set_visible(strip, true);
      shown = true; update_slot_effects();
    }
    auto menu(render::menu::menu_builder& ui) -> void {
      ui.section("Inventory Tools");
      ui.checkbox("Enable native inventory tools", &core::config::data().inventory_search.enabled);
      ui.text_disabled("Open inventory, click Search, then type an item name. Enter, Escape or clicking outside the field returns game input.");
      ui.text_disabled("Supplies tracks exact consumables with saved minimums and includes the floating monitor toggle.");
      ui.text_disabled("Search shows item count and quantity separately. Sort groups items by type/name; Pack combines compatible stacks and fills gaps. Stop keeps completed moves.");
    }
  }
  auto initialize() -> void {
    ADD_EVENT(EVENT_ON_TICK, tick);
    ADD_EVENT(EVENT_ON_PACKET, ordering::on_packet);
    ADD_EVENT(EVENT_ON_PACKET, utilities::on_packet);
    ADD_EVENT(EVENT_ON_PACKET, [](packet_context& packet) {
      if (packet.direction == packet_direction::server_to_client && packet.layer == packet_layer::cmsg &&
          (packet.opcode == 0xB034 || packet.opcode == 0x3040 || packet.opcode == 0xB04C)) {
        refresh.invalidate(); results_dirty = true;
      }
    });
    REGISTER_PLUGIN("inventory_search", "Inventory Search");
    ADD_EVENT(EVENT_ON_MENU, menu);
    ADD_EVENT(EVENT_ON_SET_CHILD_PROCESS, [](set_child_process_context&) { reset(true); });
    ADD_EVENT(EVENT_ON_SHUTDOWN, [] { reset(false); });
  }
  PLUGIN_INIT(initialize);
}
