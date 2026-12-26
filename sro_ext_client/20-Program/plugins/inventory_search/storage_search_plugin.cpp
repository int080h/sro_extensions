#include "pch.hpp"
#include "plugins/inventory_search/search_index.hpp"
#include "plugins/inventory_search/item_index.hpp"
#include "plugins/inventory_search/utility_model.hpp"
#include "plugins/inventory_search/native_input.hpp"
#include "core/config.hpp"
#include "core/event_bus.hpp"
#include "core/plugin_manager.hpp"
#include "sdk/ui/cif_storage_room.hpp"
#include "sdk/ui/cif_builder.hpp"
#include "sdk/ui/cif_slot_with_help.hpp"
#include "sdk/ui/native_item_preview.hpp"
#include "utils/string.hpp"
#include "sdk/game/cic_player.hpp"
#include "utils/refresh_gate.hpp"
#include <chrono>

using namespace ext_client::core::event;
namespace ext_client::plugins::inventory_search::storage {
  namespace {
    cif_storage_room* storage = nullptr;
    cic_player* player = nullptr;
    cgwnd *frame = nullptr, *background = nullptr, *title = nullptr, *toggle = nullptr, *icon = nullptr,
      *input = nullptr, *status = nullptr, *pages = nullptr, *previous = nullptr, *next = nullptr;
    constexpr unsigned result_rows=5;
    unsigned result_page=0;
    std::array<cgwnd*,result_rows> row_slots{},row_names{},row_details{},row_select{};
    std::array<std::unique_ptr<sdk::ui::native_item_preview>,result_rows> row_items{};
    std::array<std::size_t,result_rows> row_indices{};
    std::array<std::uint32_t,result_rows> row_refs{};
    std::array<cgwnd*, filter_names.size()> filters{};
    storage_search_index index;
    utils::refresh_gate refresh;
    std::wstring query, status_text, pages_text;
    item_filter filter = item_filter::all;
    bool expanded = false, ready = false;
    int last_page = -1, icon_state = -1;
    unsigned previous_buttons = 0;
    cgwnd_create_rect frame_rect{};
    struct effect { cif_slot_with_help* slot = nullptr; int uid = 0; std::uint32_t original = 0; };
    std::array<effect, cif_storage_room::slots_per_page> effects{};
    auto restore() -> void {
      for (std::size_t i = 0; i < effects.size(); ++i) {
        auto& saved = effects[i];
        // Storage reuses 30 controls as pages change. Resolve through the live
        // native table, never through a stale cached pointer after destruction.
        if (saved.slot && storage && storage->slot(i) == saved.slot &&
            saved.slot->get_unique_id() == saved.uid && saved.slot->ghost_effect() == 1)
          saved.slot->set_ghost_effect(saved.original);
        saved = {};
      }
    }
    auto release() -> void {
      if (cif_builder::is_alive(input)) reinterpret_cast<cif_edit*>(input)->release_focus(storage);
    }
    auto detach_rows() -> void {
      for(unsigned i=0;i<result_rows;++i) {
        if(cif_builder::is_alive(row_slots[i])) sdk::ui::native_item_preview::bind(reinterpret_cast<cif_slot_with_help*>(row_slots[i]),nullptr);
        row_items[i].reset();row_refs[i]=0;
      }
    }
    auto reset(bool destroy) -> void {
      restore(); detach_rows();
      if (destroy) {
        release(); if (cif_builder::is_alive(frame)) cif_builder::destroy(frame);
        if (cif_builder::is_alive(toggle)) cif_builder::destroy(toggle);
      }
      frame = background = title = toggle = icon = input = status = pages = nullptr; filters.fill(nullptr);
      previous=next=nullptr;row_slots.fill(nullptr);row_names.fill(nullptr);row_details.fill(nullptr);row_select.fill(nullptr);result_page=0;
      storage = nullptr; player = nullptr; frame_rect = {}; index.clear();
      query.clear(); status_text.clear(); pages_text.clear(); filter = item_filter::all;
      expanded = ready = false; last_page = icon_state = -1; refresh.invalidate();
    }
    auto colors() -> void {
      for (std::size_t i = 0; i < filters.size(); ++i)
        cif_builder::set_color(filters[i], i == static_cast<unsigned>(filter) ? 0xFFEFDAA4 : 0xFFFFFFFF);
    }
    auto begin_result_drag(cgwnd* control, void*) -> bool {
      unsigned row=0;
      while(row<result_rows && row_slots[row]!=control) ++row;
      std::array<cso_item*,cif_storage_room::max_slots> items{};std::size_t count=0;
      if(row==result_rows || !expanded || !storage || !storage->is_visible() ||
         cif_storage_room::from_interface(cg_interface::get())!=storage ||
         !row_refs[row] || !storage->items(items,count) || row_indices[row]>=count) return false;
      indexed_item live;
      if(!read_indexed_item(items[row_indices[row]],live) || live.ref_id!=row_refs[row] ||
         !row_items[row] || !row_items[row]->matches(items[row_indices[row]])) {refresh.invalidate();return false;}
      release();restore();
      cgwnd* pager=nullptr;
      if(!sdk::inventory_ui::read(storage,0x7D4,pager) || !utils::memory::is_readable_ptr(pager)) return false;
      const auto page=int(row_indices[row]/cif_storage_room::slots_per_page);
      off::as_fn<int(__thiscall*)(void*,int)>(0x734B00)(pager,page);
      off::as_fn<char(__thiscall*)(void*)>(0x7ACE10)(storage);
      auto* source=storage->slot(row_indices[row]%cif_storage_room::slots_per_page);
      std::uint8_t selectable=0,movable=0;
      if(storage->page()!=page || !sdk::inventory_ui::read(source,0x64,selectable) || !selectable ||
         !sdk::inventory_ui::read(source,0x5A4,movable) || !movable) return false;
      // CIFStorageRoom::drag_begin captures +7E4/+7E8 and selects the native
      // drag wrapper. Its source is the real storage slot, never our preview.
      refresh.invalidate();
      return off::as_fn<char(__thiscall*)(void*,cgwnd*)>(0x7AC570)(storage,source)!=0;
    }
    auto action(cgwnd*, int id, void*) -> void {
      if(id==100 || id==101) {if(id==100 && result_page) --result_page;else if(id==101) ++result_page;refresh.invalidate();return;}
      if(id>=90 && id<90+int(result_rows)) {
        const unsigned row=id-90;std::array<cso_item*,cif_storage_room::max_slots> items{};std::size_t count=0;
        if(!storage || !storage->is_visible() || !row_refs[row] || !storage->items(items,count) || row_indices[row]>=count) return;
        indexed_item live;if(!read_indexed_item(items[row_indices[row]],live) || live.ref_id!=row_refs[row]) {refresh.invalidate();return;}
        release();restore();
        cgwnd* pager=nullptr;
        if(!sdk::inventory_ui::read(storage,0x7D4,pager) || !utils::memory::is_readable_ptr(pager)) return;
        // Native CIFPageControl selected page +388, setter 734B00 (RET 4).
        off::as_fn<int(__thiscall*)(void*,int)>(0x734B00)(pager,int(row_indices[row]/30));
        off::as_fn<char(__thiscall*)(void*)>(0x7ACE10)(storage);
        auto* slot=storage->slot(row_indices[row]%30);std::uint8_t selectable=0,movable=0;
        if(storage->page()==int(row_indices[row]/30) && sdk::inventory_ui::read(slot,0x64,selectable) && selectable &&
           sdk::inventory_ui::read(slot,0x5A4,movable) && movable) off::as_fn<void(__cdecl*)(cgwnd*)>(0xD5DE20)(slot);
        refresh.invalidate();return;
      }
      if (id == 90301) { expanded = !expanded; if (!expanded) { restore(); release(); } }
      else if (id == 4) {
        cif_builder::set_text(input, L""); query.clear(); filter = item_filter::all; result_page=0;release(); colors();
      } else if (id >= 20 && id < 20 + static_cast<int>(filters.size())) {
        filter = static_cast<item_filter>(id - 20); result_page=0;release(); colors();
      }
      refresh.invalidate();
    }
    auto create(cgwnd_create_rect rect) -> bool {
      plugin_owner_scope owner("storage_search");
      frame = cif_builder::frame(storage, 90300, rect);
      if (!frame) return false;
      bool complete = true;
      background = cif_builder::panel(frame, 10, native_ui::main_frame_metrics::body(rect.width, rect.height));
      title = cif_builder::label(frame, 11, {8, 12, rect.width - 16, 12}, L"Storage Search");
      cif_builder::set_alignment(title, 1, 1); cif_builder::set_enabled(title, false);
      auto label = [&](int id, cgwnd_create_rect bounds, const wchar_t* text) {
        auto* result = cif_builder::label(frame, id, bounds, text);
        complete = complete && result; cif_builder::set_enabled(result, false); return result;
      };
      label(12, {14, 49, 42, 24}, L"Find");
      complete = complete && cif_builder::panel(frame, 13, {62, 48, 194, 26}, "interface\\ifcommon\\bg_tile\\com_bg_tile_a.ddj");
      input = cif_builder::edit(frame, 3, {68, 50, 182, 22});
      complete = complete && cif_builder::button(frame, 4, {264, 49, 62, 24}, L"Clear", action);
      if (input) reinterpret_cast<cif_edit*>(input)->set_max_length(127);
      for (std::size_t i = 0; i < filters.size(); ++i) {
        filters[i] = cif_builder::button(frame, 20 + static_cast<int>(i),
          {14 + static_cast<int>(i % 3) * 106, 82 + static_cast<int>(i / 3) * 30, 100, 24}, filter_names[i], action);
        complete = complete && filters[i];
      }
      auto* divider = cif_builder::image(frame, 14, {14, 138, 312, 4}, "interface\\ifcommon\\com_grayline.ddj");
      cif_builder::set_enabled(divider, false); complete = complete && divider;
      for(unsigned i=0;i<result_rows;++i) {
        const int y=146+int(i)*36;
        control_desc d;d.class_name="CIFSlotWithHelp";d.id=80+i;d.rect={14,y,32,32};
        row_slots[i]=cif_builder::create(frame,d);
        if(row_slots[i]) {
          auto* slot=reinterpret_cast<cif_slot_with_help*>(row_slots[i]);
          sdk::ui::native_item_preview::configure(slot);
          off::as_fn<void(__thiscall*)(void*,char)>(0x7417B0)(slot,1);
          off::as_fn<void(__thiscall*)(void*,char)>(0xD5DE00)(slot,1);
          complete=complete && cif_builder::on_drag_begin(slot,begin_result_drag);
        }
        row_names[i]=label(60+i,{54,y,200,16},L"");
        row_details[i]=label(70+i,{54,y+16,200,16},L"");
        row_select[i]=cif_builder::button(frame,90+i,{260,y+4,66,24},L"Select",action);
        complete=complete && row_slots[i] && row_names[i] && row_details[i] && row_select[i];
      }
      previous=cif_builder::button(frame,100,{14,rect.height-34,76,24},L"Previous",action);
      next=cif_builder::button(frame,101,{250,rect.height-34,76,24},L"Next",action);
      pages=label(102,{96,rect.height-31,148,18},L"");
      cif_builder::set_alignment(pages,1,1);complete=complete && previous && next && pages;
      if (!complete || !background || !title || !input) {
        cif_builder::destroy(frame); frame = background = title = input = status = pages = nullptr;
        filters.fill(nullptr); return false;
      }
      frame_rect = rect; colors(); return true;
    }
    auto read_items() -> bool {
      std::array<cso_item*, cif_storage_room::max_slots> items{}; std::size_t count = 0;
      if (!storage->items(items, count)) return false;
      index.bag_size = count;
      for (std::size_t i = 0; i < index.capacity; ++i) {
        if (i >= count) { index.items[i] = {}; continue; }
        if (!read_indexed_item(items[i], index.items[i])) return false;
      }
      index.search(query, filter); return true;
    }
    auto update_rows() -> void {
      auto* selected=off::as_fn<cgwnd*(__cdecl*)()>(0xD5DE70)();
      if((selected && selected!=input) || (GetAsyncKeyState(VK_LBUTTON)&0x8000)) return;
      std::array<std::size_t,storage_search_index::capacity> matches{};unsigned count=0;
      if(ready) for(std::size_t i=0;i<index.bag_size;++i) if(index.items[i].ref_id && (!index.active() || index.matches[i])) matches[count++]=i;
      const unsigned page_count=(std::max)(1u,(count+result_rows-1)/result_rows);
      result_page=(std::min)(result_page,page_count-1);
      cif_builder::set_enabled(previous,result_page>0);cif_builder::set_enabled(next,result_page+1<page_count);
      const auto page_text=std::to_wstring(result_page+1)+L" / "+std::to_wstring(page_count);
      cif_builder::set_text(pages,page_text.c_str());
      std::array<cso_item*,cif_storage_room::max_slots> items{};std::size_t capacity=0;
      const bool available=storage->items(items,capacity);
      for(unsigned row=0;row<result_rows;++row) {
        const auto at=result_page*result_rows+row;
        auto* source=available && at<count && matches[at]<capacity ? items[matches[at]] : nullptr;
        indexed_item live;const bool present=source && read_indexed_item(source,live) && live.ref_id==index.items[matches[at]].ref_id;
        auto* slot=reinterpret_cast<cif_slot_with_help*>(row_slots[row]);
        if(present && row_items[row] && row_refs[row]==live.ref_id && row_indices[row]==matches[at] && row_items[row]->matches(source)) continue;
        sdk::ui::native_item_preview::bind(slot,nullptr);row_items[row].reset();row_refs[row]=0;
        if(present) {
          auto preview=std::make_unique<sdk::ui::native_item_preview>();preview->copy(source);
          row_indices[row]=matches[at];row_refs[row]=live.ref_id;row_items[row]=std::move(preview);
          sdk::ui::native_item_preview::bind(slot,row_items[row]->get());
          auto* ref=cref_obj_item::get(live.ref_id);
          const auto name=short_item_name(ref?utils::string::to_wide(ref->name()):L"Unknown item",27);
          const auto details=L"Quantity: "+std::to_wstring(live.quantity)+L" | Page "+std::to_wstring(matches[at]/30+1);
          cif_builder::set_text(row_names[row],name.c_str());cif_builder::set_text(row_details[row],details.c_str());
        }
        cif_builder::set_visible(row_slots[row],present);cif_builder::set_visible(row_names[row],present);
        cif_builder::set_visible(row_details[row],present);cif_builder::set_visible(row_select[row],present);
      }
    }
    auto update_effects(int page) -> void {
      for (std::size_t i = 0; i < effects.size(); ++i) {
        auto* slot = reinterpret_cast<cif_slot_with_help*>(storage->slot(i));
        const auto at = static_cast<std::size_t>(page) * 30 + i;
        const bool ghost = slot && ready && index.active() && at < index.bag_size &&
          index.items[at].ref_id && !index.matches[at];
        auto& saved = effects[i];
        if (!ghost || (saved.slot && (saved.slot != slot || saved.uid != slot->get_unique_id()))) {
          if (saved.slot && storage->slot(i) == saved.slot && saved.uid == saved.slot->get_unique_id() &&
              saved.slot->ghost_effect() == 1) saved.slot->set_ghost_effect(saved.original);
          saved = {};
        }
        if (!ghost) continue;
        if (!saved.slot) saved = {slot, slot->get_unique_id(), slot->ghost_effect()};
        else if (slot->ghost_effect() != 1) saved.original = slot->ghost_effect();
        if (slot->ghost_effect() != 1) slot->set_ghost_effect(1);
      }
    }
    auto tick() -> void {
      if (!core::plugin::plugin_manager::get().is_plugin_enabled("storage_search") ||
          !core::config::data().inventory_search.enabled || !cg_interface::is_ingame_hud_ready()) {
        restore(); release(); cif_builder::set_visible(frame, false); cif_builder::set_visible(toggle, false); return;
      }
      auto* current = cif_storage_room::from_interface(cg_interface::get());
      auto* local = cic_player::local();
      if (current != storage || local != player || (frame && !cif_builder::is_alive(frame)) ||
          (toggle && !cif_builder::is_alive(toggle))) {
        reset(true); storage = current; player = local;
      }
      if (!storage || !player || !storage->is_visible() || storage->page() < 0) {
        restore(); release(); cif_builder::set_visible(frame, false); cif_builder::set_visible(toggle, false); return;
      }
      if (!toggle) {
        plugin_owner_scope owner("storage_search");
        toggle = cif_builder::button(storage, 90301, {10, 8, 20, 20}, L"", action);
        if (!toggle) return;
        icon = cif_builder::image(toggle, 10, {0, 0, 20, 20}, "interface\\underbar\\ub_new_icon_making.ddj");
        if (!icon) { cif_builder::destroy(toggle); toggle = nullptr; return; }
        cif_builder::set_enabled(icon, false); icon_state = -1;
      }
      const bool hovered = cgwnd::get_interface_under_cursor() == toggle;
      const int state = hovered ? ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 2 : 1) : 0;
      if (state != icon_state) {
        icon_state = state; icon->set_anim(state == 1 ? 255 : state == 2 ? 220 : 190, 0.12f, 0.0f, 0);
        cif_builder::set_bounds(icon, {state == 2 ? 1 : 0, state == 2 ? 1 : 0, 20, 20});
      }
      cif_builder::set_visible(toggle, true);
      if (!expanded) { cif_builder::set_visible(frame, false); return; }
      const auto bounds = storage->get_bounds();
      int x = -344;
      if (bounds.x + x < 0) x = bounds.w + 4;
      if (bounds.x + x + 340 > cgwnd::get_screen_width()) { restore(); release(); cif_builder::set_visible(frame, false); return; }
      const cgwnd_create_rect rect{x, 0, 340, (std::max)(bounds.h, 360)};
      if (!frame && !create(rect)) return;
      if (frame_rect.x != rect.x || frame_rect.height != rect.height) {
        cif_builder::set_bounds(frame, rect);
        cif_builder::set_bounds(background, native_ui::main_frame_metrics::body(rect.width, rect.height));
        cif_builder::set_bounds(previous,{14,rect.height-34,76,24});cif_builder::set_bounds(next,{250,rect.height-34,76,24});
        cif_builder::set_bounds(pages,{96,rect.height-31,148,18});frame_rect=rect;
      }
      wchar_t value[128]{};
      if (cif_builder::get_text(input, value, std::size(value)) && query != value) { query = value; result_page=0;refresh.invalidate(); }
      const int page = storage->page();
      if (page != last_page) restore();
      const bool data_changed = refresh.ready(static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()), page != last_page);
      if (data_changed) ready = read_items();
      last_page = page;
      if(data_changed) {update_effects(page);update_rows();}
      const auto buttons = mouse_buttons(); const bool clicked = (buttons & ~previous_buttons) != 0; previous_buttons = buttons;
      finish_native_input(input, storage, clicked);
      cif_builder::set_visible(frame, true);
    }
  }
  auto initialize() -> void {
    ADD_EVENT(EVENT_ON_TICK, tick);
    REGISTER_PLUGIN("storage_search", "Storage Search");
    ADD_EVENT(EVENT_ON_SET_CHILD_PROCESS, [](set_child_process_context&) { reset(true); });
    ADD_EVENT(EVENT_ON_SHUTDOWN, [] { reset(false); });
  }
  PLUGIN_INIT(initialize);
}
