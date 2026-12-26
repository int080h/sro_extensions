#include "pch.hpp"
#include "sdk/game/c_sro_macro.hpp"
#include "sdk/game/c_skill_manager.hpp"
#include "sdk/render/cg_interface.hpp"
#include "sdk/ui/cgwnd.hpp"
#include "sdk/types/cgwnd_create_rect.hpp"
#include "sdk/runtime/rtti.hpp"
#include "utils/memory.hpp"
#include "utils/hooks.hpp"
#include "utils/msvc9_stl.hpp"
#include "utils/offsets.hpp"
#include <cstring>
#include <cmath>
#include <atomic>
namespace ext_client::sdk::macro {
  namespace {
    constexpr std::uintptr_t potion=0x11766C0, flags=0x1176704, hunt=0x117673A;
    constexpr std::uintptr_t edit_potion=0x1176748, edit_flags=0x1176788, edit_hunt=0x113516C;
    constexpr std::array<std::uintptr_t,3> allowed{0x1176701,0x1176739,0x1176744};
    constexpr std::array<std::uintptr_t,3> running{0x1176700,0x1176738,0x1176743};
    auto copy(std::uintptr_t address, void* out, std::size_t size) -> bool {
      return utils::memory::safe_read_bytes(reinterpret_cast<void*>(address),out,size);
    }
    struct native_vector { std::uintptr_t proxy,begin,end,capacity; };
    static_assert(sizeof(native_vector)==16);
    auto list(std::uintptr_t address, std::vector<skill_entry>& out) -> bool {
      native_vector v{}; if(!copy(address,&v,sizeof(v))) return false;
      if(!v.begin) return !v.end && !v.capacity;
      if(v.end<v.begin || v.capacity<v.end || (v.end-v.begin)%8 || (v.end-v.begin)/8>32) return false;
      out.resize((v.end-v.begin)/8);
      if(!out.empty() && !copy(v.begin,out.data(),out.size()*8)) return false;
      canonicalize_native_slots(out);
      return true;
    }
  }
  auto capture(profile& out) -> bool {
    if(!cg_interface::is_ingame_hud_ready()) return false;
    profile p;
    for(unsigned i=0;i<3;++i) { std::uint8_t a=0; if(!copy(allowed[i],&a,1)) return false; if(a) p.mask|=1u<<i; }
    if(!copy(potion,p.potions.data(),64) || !copy(flags,p.skill_flags.data(),4) || !copy(hunt,p.hunt.data(),9)) return false;
    for(unsigned i=0;i<2;++i) if(!list(flags+4+i*16,p.skills[i])) return false;
    if(!valid_settings(p)) return false; out=std::move(p); return true;
  }
  auto enabled(unsigned c) -> bool { std::uint8_t v=0; return c<3 && copy(running[c],&v,1) && v!=0; }
  auto main_window() -> cgwnd* {
    if(!cg_interface::is_ingame_hud_ready()) return nullptr;
    auto* w=off::as_fn<cgwnd*(__thiscall*)(void*)>(0x883C20)(cg_interface::get());
    return utils::memory::is_readable_ptr(w) &&
      gfx_runtime::is_class_name_match(w,"CNIFMacroMenuWnd") ? w : nullptr;
  }
  auto options_window() -> cgwnd* {
    if(!cg_interface::is_ingame_hud_ready()) return nullptr;
    auto* w=off::as_fn<cgwnd*(__cdecl*)()>(0x883C40)();
    return utils::memory::is_readable_ptr(w) && gfx_runtime::is_class_name_match(w,"CNIFMacroWnd") ? w : nullptr;
  }
  auto options_open() -> bool { auto* w=options_window(); return w && w->is_visible(); }
  auto open_options(unsigned page) -> bool {
    auto* w=options_window(); if(!w || page<1 || page>3) return false;
    // CNIFMacroWnd::Show (629840), vtable +CC, refreshes native page models
    // before showing a previously closed editor. Two stack arguments; ret 8.
    off::as_fn<char(__thiscall*)(cgwnd*,unsigned char,char)>(w->get_vftable()[0xCC/4])(w,1,static_cast<char>(page));
    return w->is_visible();
  }
  auto refresh_options() -> void {
    auto* w=options_window(); if(!w) return;
    // 629500 calls potion 628D80, skill 626390 and hunting 61F790.
    // The B554 skill branch updates globals, but never refreshes its UI maps.
    for(auto offset : {0x79C,0x7A0,0x7A4}) if(!utils::memory::is_readable_ptr(off::field_at<cgwnd*>(w,offset))) return;
    off::as_fn<void(__thiscall*)(void*)>(0x629500)(w);
  }
  namespace {
    auto skill_editor(bool require_open=true) -> cgwnd* {
      auto* w=options_window(); if(!w || (require_open && !w->is_visible())) return nullptr;
      cgwnd* page=nullptr;
      if(!copy(reinterpret_cast<std::uintptr_t>(w)+0x7A0,&page,4) ||
         !utils::memory::is_readable_ptr(page) || !gfx_runtime::is_class_name_match(page,"CNIFMacroAutoSkillWnd")) return nullptr;
      return page;
    }
    // MSVC native map: proxy/head/count, node left/parent/right/key/id/color/nil.
    // Layout and ordering verified in 626610 and removal 626300 -> 625900.
    auto editor_list(cgwnd* page,unsigned index,std::vector<skill_entry>& out,std::vector<std::uintptr_t>* nodes=nullptr) -> bool {
      std::array<std::uint32_t,3> map{};
      if(index>1 || !copy(reinterpret_cast<std::uintptr_t>(page)+0x3A4+12*index,map.data(),12)) return false;
      return read_editor_skills(map[1],map[2],[](std::uint32_t address,editor_skill_node& node) {
        return copy(address,&node,sizeof(node));
      },out,nodes);
    }
  }
  namespace {
    utils::hook_group drag_hooks;
    utils::make_hook<utils::convention_type::thiscall_t,char,void*,void*,cgwnd*,cgwnd*,int> drop_hook;
    utils::make_hook<utils::convention_type::thiscall_t,void,void*,void*,cgwnd*> remove_hook;
    utils::make_hook<utils::convention_type::thiscall_t,int,void*,void*> render_hook;
    utils::make_hook<utils::convention_type::thiscall_t,int,void*,void*> equipment_render_hook;
    bool (*drag_available)()=nullptr;
    utils::make_hook<utils::convention_type::thiscall_t,void,void*,void*,char,unsigned char,char,unsigned char,int> equipment_move_hook;
    std::atomic<bool> equipment_binding_dirty{false};
    cgwnd* preserved_source=nullptr;
    cgwnd* preserved_page=nullptr;
    auto drag_active() -> bool {return !utils::hook_stopping() && drag_available && drag_available();}
    auto slot_kind(cgwnd* slot) -> int {
      return utils::memory::is_readable_ptr(slot) ? off::as_fn<int(__thiscall*)(void*)>(0x741690)(slot) : -1;
    }
    auto visible_grid(cgwnd* page,std::array<cgwnd*,24>& wrappers,unsigned& first) -> bool {
      cgwnd* scroll=nullptr;unsigned row=0;
      if(page!=skill_editor() || !configured_slots(wrappers) ||
         !copy(reinterpret_cast<std::uintptr_t>(page)+0x3CC,&scroll,4) || !scroll ||
         !copy(reinterpret_cast<std::uintptr_t>(scroll)+0x384,&row,4) || row>29) return false;
      first=row*8;return first+23<=255;
    }
    auto grid_key(const std::array<cgwnd*,24>& wrappers,unsigned first,cgwnd* slot) -> int {
      for(unsigned i=0;i<wrappers.size();++i) {
        cgwnd* child=nullptr;
        if(copy(reinterpret_cast<std::uintptr_t>(wrappers[i])+0x34C,&child,4) && child==slot) return int(first+i);
      }
      return -1;
    }
    auto __fastcall render_drag_grid(void* self,void*) -> int {
      utils::hook_call_scope scope;
      const auto result=render_hook.call_original(self,nullptr);
      if(!drag_active()) return result;
      auto* page=static_cast<cgwnd*>(self);std::array<cgwnd*,24> wrappers{};unsigned first=0;
      std::vector<skill_entry> entries;
      if(!visible_grid(page,wrappers,first) || !editor_list(page,editor_selected_list(),entries)) return result;
      // Macro equipment is an item reference, never a skill. Ensure the help
      // family cannot select 76CD60's skill branch before its kind217 branch.
      std::array<cgwnd*,2> equipment{};
      if(equipment_slots(equipment)) for(auto* slot:equipment)
        off::as_fn<void(__thiscall*)(void*,int)>(0x7416A0)(slot,19);
      // 6249A0 mistakenly gates rendering by map count rather than slot key.
      // Fill sparse slots as well, using the same native slot ID/icon setters.
      for(const auto& entry:entries) if(entry.slot>=first && entry.slot-first<wrappers.size()) {
        c_skill_manager::s_raw_skill_data data{};
        if(!c_skill_manager::query_runtime_skill_data(reinterpret_cast<void*>(c_skill_manager::k_global_ref_mgr_addr),entry.id,&data) || !data.icon_buf[0]) continue;
        cgwnd* slot=nullptr;
        if(!copy(reinterpret_cast<std::uintptr_t>(wrappers[entry.slot-first])+0x34C,&slot,4) || !utils::memory::is_readable_ptr(slot)) continue;
        auto path=std::string(data.icon_buf);if(path.rfind("icon\\",0)!=0) path="icon\\"+path;
        off::as_fn<void(__thiscall*)(void*,int)>(0x7416A0)(slot,73);
        off::as_fn<void(__thiscall*)(void*,int)>(0x749180)(slot,entry.id);
        // Builder setters only accept builder-owned controls; this is a native slot.
        msvc9::string texture(path.c_str());
        auto* board=reinterpret_cast<char*>(slot)+0x84;
        const auto* vtable=*reinterpret_cast<const std::uintptr_t**>(board);
        msvc9::string_pod value{};std::memcpy(&value,texture.raw(),sizeof(value));
        msvc9::string empty;std::memcpy(texture.raw(),empty.raw(),sizeof(value));
        off::as_fn<void(__thiscall*)(void*,msvc9::string_pod,int,int)>(vtable[13])(board,value,0,0);
      }
      return result;
    }
    auto move_grid_skill(cgwnd* page,cgwnd* source,cgwnd* target) -> bool {
      std::array<cgwnd*,24> wrappers{};unsigned first=0;
      if(enabled(1) || enabled(2) || !visible_grid(page,wrappers,first)) return false;
      const auto from=grid_key(wrappers,first,source),to=grid_key(wrappers,first,target);
      if(from<0 || to<0) return false;
      const auto index=editor_selected_list();std::vector<skill_entry> entries;std::vector<std::uintptr_t> nodes;
      if(!editor_list(page,index,entries,&nodes)) return false;
      auto src=std::find_if(entries.begin(),entries.end(),[&](const auto& e){return e.slot==unsigned(from);});
      auto dst=std::find_if(entries.begin(),entries.end(),[&](const auto& e){return e.slot==unsigned(to);});
      if(src==entries.end() || !c_skill_manager::is_skill_learned(src->id) ||
         (dst!=entries.end() && !c_skill_manager::is_skill_learned(dst->id))) return false;
      auto expected=entries;if(!drop_skill(expected,unsigned(from),unsigned(to))) return false;
      if(from!=to) {
        if(dst!=entries.end()) {
          std::swap(off::field_at<std::uint32_t>(reinterpret_cast<void*>(nodes[src-entries.begin()]),0x10),
                    off::field_at<std::uint32_t>(reinterpret_cast<void*>(nodes[dst-entries.begin()]),0x10));
        } else {
          const auto id=src->id;
          // Erase first: native insertion refuses a full 24-entry map.
          off::as_fn<int(__thiscall*)(void*,unsigned char,unsigned char)>(0x625900)(page,index,from);
          off::as_fn<char(__thiscall*)(void*,unsigned char,unsigned char,int)>(0x625840)(page,index,to,id);
          std::vector<skill_entry> updated;
          if(!editor_list(page,index,updated) || std::find(updated.begin(),updated.end(),skill_entry{unsigned(to),id})==updated.end()) {
            off::as_fn<char(__thiscall*)(void*,unsigned char,unsigned char,int)>(0x625840)(page,index,from,id);
            return false;
          }
        }
      }
      std::vector<skill_entry> updated;
      return editor_list(page,index,updated) && updated==expected;
    }
    auto bind_equipped(cgwnd* page,cgwnd* source,cgwnd* target) -> bool {
      if(enabled(1) || enabled(2)) return false;
      unsigned index=0;
      if(!copy(reinterpret_cast<std::uintptr_t>(source)+0x37C,&index,4) || index>=13) return false;
      auto* inventory=off::as_fn<void*(__thiscall*)(void*)>(0x8831F0)(cg_interface::get());
      if(!utils::memory::is_readable_ptr(inventory)) return false;
      auto* equipment=off::as_fn<void*(__thiscall*)(void*)>(0x781E50)(inventory);
      if(!utils::memory::is_readable_ptr(equipment) ||
         off::as_fn<cgwnd*(__thiscall*)(void*,int)>(0x78BD10)(equipment,index)!=source) return false;
      auto* item=off::as_fn<void*(__thiscall*)(void*,int)>(0x78BAD0)(equipment,index);
      auto* ref=item ? off::as_fn<void*(__thiscall*)(void*)>(0x9D5BF0)(item) : nullptr;
      if(!utils::memory::is_readable_ptr(ref)) return false;
      for(unsigned binding=0;binding<2;++binding) {
        cgwnd* wrapper=nullptr; cgwnd* slot=nullptr;
        if(!copy(reinterpret_cast<std::uintptr_t>(page)+0x470+4*binding,&wrapper,4) || !wrapper ||
           !copy(reinterpret_cast<std::uintptr_t>(wrapper)+0x34C,&slot,4) || slot!=target) continue;
        if(!off::as_fn<char(__thiscall*)(void*)>(binding?0x499310:0x4992D0)(ref)) return false;
        cgwnd* other_wrapper=nullptr;cgwnd* other_slot=nullptr;
        if(!copy(reinterpret_cast<std::uintptr_t>(page)+0x470+4*(1-binding),&other_wrapper,4) || !other_wrapper ||
           !copy(reinterpret_cast<std::uintptr_t>(other_wrapper)+0x34C,&other_slot,4) || !other_slot) return false;
        auto* other=off::as_fn<void*(__thiscall*)(void*)>(0x741760)(other_slot);
        auto* other_ref=other ? off::as_fn<void*(__thiscall*)(void*)>(0x9D5BF0)(other) : nullptr;
        unsigned two_handed=0;
        auto* handedness_ref=binding?other_ref:ref;
        if(handedness_ref && !copy(reinterpret_cast<std::uintptr_t>(handedness_ref)+0x250,&two_handed,4)) return false;
        if(two_handed && (binding || other_ref)) return false;
        off::as_fn<int(__thiscall*)(void*,unsigned char,unsigned char,int)>(0x6203B0)(page,editor_selected_list(),binding,index);
        return true;
      }
      return false;
    }
    auto __fastcall drop_native(void* self,void*,cgwnd* source,cgwnd* target,int depth) -> char {
      utils::hook_call_scope scope;
      auto* page=static_cast<cgwnd*>(self);
      if(!drag_active() || page!=skill_editor()) return drop_hook.call_original(self,nullptr,source,target,depth);
      const auto kind=slot_kind(source),target_kind=slot_kind(target);
      if(kind==216 && target_kind==216) {
        // D5DE20 clears drag capture AFTER drop and calls source +68 (626300).
        // Consuming that exact callback prevents a successful swap being erased.
        preserved_source=source;preserved_page=page;
        move_grid_skill(page,source,target);
        off::as_fn<void(__thiscall*)(void*)>(0x6249A0)(page);
        return 1;
      }
      if(kind==71 && target_kind==217) {
        if(bind_equipped(page,source,target)) off::as_fn<void(__thiscall*)(void*)>(0x6249A0)(page);
        return 1;
      }
      return drop_hook.call_original(self,nullptr,source,target,depth);
    }
    auto __fastcall render_equipment(void* self,void*) -> int {
      utils::hook_call_scope scope;
      auto* slot=static_cast<cgwnd*>(self);
      std::array<cgwnd*,2> equipment{};
      if(slot_kind(slot)!=217 || !drag_active() || !equipment_slots(equipment) ||
         std::find(equipment.begin(),equipment.end(),slot)==equipment.end())
        return equipment_render_hook.call_original(self,nullptr);
      // 766AC0 -> 760AC0 draws rarity only for item container kinds, not217.
      // This override lasts for drawing only; drag/drop always sees kind217.
      struct restore_kind {cgwnd* slot;~restore_kind(){off::field_at<int>(slot,0x374)=217;}} restore{slot};
      off::field_at<int>(slot,0x374)=19;
      return equipment_render_hook.call_original(self,nullptr);
    }
    auto __fastcall equipment_moved(void* self,void*,char from_kind,unsigned char from,char to_kind,unsigned char to,int flags) -> void {
      utils::hook_call_scope scope;
      // 626830 owns equipment reference remapping, native gather and save.
      // It does not call 6249A0, leaving the visible slot bound to the old item.
      equipment_move_hook.call_original(self,nullptr,from_kind,from,to_kind,to,flags);
      if(drag_active() && self==skill_editor()) equipment_binding_dirty.store(true);
    }
    auto __fastcall remove_native(void* self,void*,cgwnd* source) -> void {
      utils::hook_call_scope scope;
      if(!utils::hook_stopping() && self==preserved_page && source==preserved_source) {
        preserved_page=preserved_source=nullptr;return;
      }
      if(drag_active() && self==skill_editor() && slot_kind(source)==217) {
        std::array<cgwnd*,2> equipment{};
        if(equipment_slots(equipment) && std::find(equipment.begin(),equipment.end(),source)!=equipment.end()) return;
      }
      remove_hook.call_original(self,nullptr,source);
    }
  }
  auto install_drag_hooks(bool (*available)()) -> bool {
    drag_available=available;
    return drag_hooks.install_all(drop_hook,0x626020,drop_native,"macro_tools","native skill/equipment drop",
      remove_hook,0x626300,remove_native,"macro_tools","native drag cleanup",
      render_hook,0x6249A0,render_drag_grid,"macro_tools","sparse skill grid rendering",
      equipment_move_hook,0x626830,equipment_moved,"macro_tools","equipment reference refresh",
      equipment_render_hook,0x766AC0,render_equipment,"macro_tools","macro equipment rarity rendering");
  }
  auto uninstall_drag_hooks() -> void {
    drag_hooks.uninstall();drag_available=nullptr;preserved_page=preserved_source=nullptr;equipment_binding_dirty.store(false);
  }
  auto refresh_equipment_bindings() -> void {
    if(!equipment_binding_dirty.load()) return;
    auto* page=skill_editor();
    if(!drag_active() || !page) {equipment_binding_dirty.store(false);return;}
    // 76C350 clears selection when rebinding a selected slot. Wait until the
    // native drop/quantity flow has finished; never cancel a live drag.
    if(off::as_fn<cgwnd*(__cdecl*)()>(0xD5DE70)()) return;
    equipment_binding_dirty.store(false);
    off::as_fn<void(__thiscall*)(void*)>(0x6249A0)(page);
  }
  auto equipment_slots(std::array<cgwnd*,2>& out) -> bool {
    out.fill(nullptr);auto* page=skill_editor();if(!page) return false;
    for(unsigned i=0;i<2;++i) {
      cgwnd* wrapper=nullptr;
      if(!copy(reinterpret_cast<std::uintptr_t>(page)+0x470+4*i,&wrapper,4) || !wrapper ||
         !copy(reinterpret_cast<std::uintptr_t>(wrapper)+0x34C,&out[i],4) || slot_kind(out[i])!=217) {out.fill(nullptr);return false;}
    }
    return true;
  }
  auto clear_equipment(unsigned binding) -> bool {
    auto* page=skill_editor();std::array<cgwnd*,2> slots{};
    if(binding>1 || !drag_active() || enabled(1) || enabled(2) || !equipment_slots(slots) ||
       off::as_fn<cgwnd*(__cdecl*)()>(0xD5DE70)()) return false;
    off::as_fn<int(__thiscall*)(void*,unsigned char,unsigned char)>(0x6203E0)(page,editor_selected_list(),binding);
    off::as_fn<void(__thiscall*)(void*)>(0x6249A0)(page);
    return true;
  }
  auto capture_editor(profile& out) -> bool {
    auto* page=skill_editor(); profile value;
    if(!page || !capture(value) || !copy(reinterpret_cast<std::uintptr_t>(page)+0x480,value.skill_flags.data(),4)) return false;
    for(unsigned i=0;i<2;++i) if(!editor_list(page,i,value.skills[i])) return false;
    if(!valid_settings(value)) return false; out=std::move(value);return true;
  }
  auto reorder_editor(unsigned index,std::size_t from,std::size_t to,const std::vector<skill_entry>& expected) -> bool {
    auto* page=skill_editor();std::vector<skill_entry> entries;std::vector<std::uintptr_t> nodes;
    if(!page || enabled(1) || enabled(2) || !editor_list(page,index,entries,&nodes) || entries!=expected ||
       !move_skill(entries,from,to)) return false;
    // Change values in existing nodes only. No erase/insert/drag callback: native
    // dragging configured slots invokes removal, not a slot swap.
    for(auto i:{from,to}) if(!c_skill_manager::is_skill_learned(entries[i].id)) return false;
    off::field_at<std::uint32_t>(reinterpret_cast<void*>(nodes[from]),0x10)=entries[from].id;
    off::field_at<std::uint32_t>(reinterpret_cast<void*>(nodes[to]),0x10)=entries[to].id;
    off::as_fn<void(__thiscall*)(void*)>(0x6249A0)(page); // Render current model, never reload active settings.
    return true;
  }
  auto editor_selected_list() -> unsigned {
    auto* page=skill_editor();std::uint8_t value=0;
    return page && copy(reinterpret_cast<std::uintptr_t>(page)+0x484,&value,1) && value<2 ? value : 0;
  }
  auto remove_editor(unsigned index,std::size_t at,const std::vector<skill_entry>& expected) -> bool {
    auto* page=skill_editor();std::vector<skill_entry> entries;
    if(!page || enabled(1) || enabled(2) || !editor_list(page,index,entries) || entries!=expected || at>=entries.size()) return false;
    // Native configured-slot removal 626300 calls this map erase (thiscall, ret 8).
    off::as_fn<int(__thiscall*)(void*,unsigned char,unsigned char)>(0x625900)(page,static_cast<unsigned char>(index),static_cast<unsigned char>(entries[at].slot));
    off::as_fn<void(__thiscall*)(void*)>(0x6249A0)(page);
    return true;
  }
  auto configured_slots(std::array<cgwnd*,24>& out) -> bool {
    auto* page=skill_editor(false);native_vector slots{};
    if(!page || !copy(reinterpret_cast<std::uintptr_t>(page)+0x37C,&slots,sizeof(slots)) || !slots.begin ||
       slots.end<slots.begin || slots.capacity<slots.end || (slots.end-slots.begin)!=out.size()*4) return false;
    std::array<cgwnd*,24> value{};if(!copy(slots.begin,value.data(),sizeof(value))) return false;
    for(auto* slot:value) if(!utils::memory::is_readable_ptr(slot)) return false;
    out=value;return true;
  }
  auto skill_grid_bounds(cgwnd_create_rect& out) -> bool {
    auto* page=skill_editor();auto* host=options_window();native_vector slots{};
    if(!page || !host || !copy(reinterpret_cast<std::uintptr_t>(page)+0x37C,&slots,sizeof(slots)) ||
       !slots.begin || slots.end<slots.begin || slots.capacity<slots.end || (slots.end-slots.begin)%4 ||
       (slots.end-slots.begin)/4!=24) return false;
    auto h=host->get_bounds();int left=h.x+h.w,top=h.y+h.h,right=h.x,bottom=h.y;
    for(auto at=slots.begin;at<slots.end;at+=4) {
      cgwnd* slot=nullptr;if(!copy(at,&slot,4) || !utils::memory::is_readable_ptr(slot)) return false;
      auto b=slot->get_bounds();
      if(b.w<16 || b.w>80 || b.h<16 || b.h>80 || b.x<h.x || b.y<h.y || b.x+b.w>h.x+h.w || b.y+b.h>h.y+h.h) return false;
      left=(std::min)(left,b.x);top=(std::min)(top,b.y);right=(std::max)(right,b.x+b.w);bottom=(std::max)(bottom,b.y+b.h);
    }
    out={left-h.x,top-h.y,right-left,bottom-top};return out.width>=240 && out.height>=90;
  }
  auto gather_editor(profile& out) -> bool {
    auto* w=options_window();profile value;
    if(!w || !w->is_visible() || !capture_editor(value)) return false;
    // Same three gathers as native Save (629450), without its Show(0,0).
    // Validate IDs before 626610's unchecked reference lookup.
    for(const auto& entries:value.skills) for(const auto& entry:entries)
      if(!off::as_fn<void*(__thiscall*)(void*,std::uint32_t)>(0xA93DE0)(reinterpret_cast<void*>(0x117EE20),entry.id)) return false;
    auto* potion_page=off::field_at<cgwnd*>(w,0x79C);
    auto* hunt_page=off::field_at<cgwnd*>(w,0x7A4);
    if(!utils::memory::is_readable_ptr(potion_page) || !utils::memory::is_readable_ptr(hunt_page)) return false;
    off::as_fn<void(__thiscall*)(void*)>(0x6289D0)(potion_page);
    off::as_fn<void(__thiscall*)(void*)>(0x626610)(skill_editor());
    off::as_fn<void(__thiscall*)(void*)>(0x61F6E0)(hunt_page);
    if(!copy(edit_potion,value.potions.data(),64) || !copy(edit_hunt,value.hunt.data(),9) || !valid(value)) return false;
    out=std::move(value);return true;
  }
  auto stage_and_save(const profile& p,unsigned c,bool owns_editor) -> bool {
    profile live; if(c>2 || !valid(p) || !capture(live) || !(p.mask & live.mask & (1u<<c)) || (options_open() && !owns_editor)) return false;
    if(!off::as_fn<char(__cdecl*)(int,int)>(0x93FE20)(0x7554,0)) return false;
    profile editor;
    if(c==1 && owns_editor && capture_editor(editor) && category_equal(editor,p,1)) {
      // Same gather as native Save; rebuilds all three native vectors and flags.
      // Its reference lookup is unchecked: establish every ID before entering it.
      for(const auto& entries:p.skills) for(const auto& item:entries)
        if(!off::as_fn<void*(__thiscall*)(void*,std::uint32_t)>(0xA93DE0)(reinterpret_cast<void*>(0x117EE20),item.id)) return false;
      off::as_fn<void(__thiscall*)(void*)>(0x626610)(skill_editor());
    } else if(!restore_staged_category(p,c)) return false;
    // Native save serializer, cdecl verified at 4A3050; enablement is deliberately separate.
    off::as_fn<void(__cdecl*)(int,int)>(0x4A3050)(c,1); return true;
  }
  auto restore_staged_category(const profile& p,unsigned c) -> bool {
    profile current; if(c>2 || !valid(p) || !capture(current) || !(p.mask & current.mask & (1u<<c))) return false;
    if(c==0) std::memcpy(reinterpret_cast<void*>(edit_potion),p.potions.data(),64);
    if(c==2) std::memcpy(reinterpret_cast<void*>(edit_hunt),p.hunt.data(),9);
    if(c==1) {
      // 626610 derives the third scheduler list from reference +88 == 1.
      // Keeping its previous contents would resurrect removed/moved entries on ACK.
      std::vector<skill_entry> derived;
      for(const auto& entries:p.skills) for(const auto& item:entries) {
        auto* ref=off::as_fn<void*(__thiscall*)(void*,std::uint32_t)>(0xA93DE0)(reinterpret_cast<void*>(0x117EE20),item.id);
        std::uint32_t kind=0;
        if(!ref || !copy(reinterpret_cast<std::uintptr_t>(ref)+0x88,&kind,4)) return false;
        if(kind==1) derived.push_back(item);
      }
      std::memcpy(reinterpret_cast<void*>(edit_flags),p.skill_flags.data(),4);
      auto begin_derived=reinterpret_cast<std::uintptr_t>(derived.data());
      native_vector third{0,begin_derived,begin_derived+derived.size()*8,begin_derived+derived.size()*8};
      off::as_fn<void*(__thiscall*)(void*,const void*)>(0x625B40)(reinterpret_cast<void*>(edit_flags+36),&third);
      for(unsigned i=0;i<2;++i) {
        const auto& items=p.skills[i]; auto begin=reinterpret_cast<std::uintptr_t>(items.data());
        native_vector source{0,begin,begin+items.size()*8,begin+items.size()*8};
        off::as_fn<void*(__thiscall*)(void*,const void*)>(0x625B40)(reinterpret_cast<void*>(edit_flags+4+i*16),&source);
      }
    }
    return true;
  }
  auto skill_cooldown(std::uint32_t id) -> double {
    if(!cg_interface::is_ingame_hud_ready() || !id) return -1;
    // Match B0C2B0's own lookup; A75BD0 queries a different reference map
    // and cannot establish that the cooldown manager accepts this skill.
    auto* ref=off::as_fn<void*(__thiscall*)(void*,std::uint32_t)>(0xA93DE0)(reinterpret_cast<void*>(c_skill_manager::k_global_ref_mgr_addr),id);
    if(!utils::memory::is_game_ptr(ref)) return -1;
    auto* manager=off::as_fn<void*(__thiscall*)(void*)>(0x85E7A0)(cg_interface::get());
    if(!utils::memory::is_game_ptr(manager)) return -1;
    // B0C1E0 returns a fraction; B0C2B0 returns remaining milliseconds.
    const int remaining=off::as_fn<int(__thiscall*)(void*,std::uint32_t)>(0xB0C2B0)(manager,id);
    return (std::max)(0,remaining)/1000.0;
  }
  auto hunting_center(float& x,float& y,float& z) -> bool {
    std::uintptr_t manager=0; if(!copy(0x11765C8,&manager,4) || !manager || !enabled(2)) return false;
    std::uint16_t region=0;
    if(!copy(manager+0xC,&region,2) || !copy(manager+0x10,&x,4) || !copy(manager+0x14,&y,4) || !copy(manager+0x18,&z,4)) return false;
    if(!(region & 255) || !(region >> 8)) return false;
    x += (int(region & 255)-128)*1920.0f; z += (int(region >> 8)-128)*1920.0f;
    return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
  }
}
