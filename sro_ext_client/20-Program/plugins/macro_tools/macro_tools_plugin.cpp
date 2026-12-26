#include "pch.hpp"
#include "core/config.hpp"
#include "core/event_bus.hpp"
#include "core/plugin_manager.hpp"
#include "render/menu_builder.hpp"
#include "utils/msvc9_stl.hpp"
#include "sdk/game/c_sro_macro.hpp"
#include "sdk/render/cg_interface.hpp"
#include "sdk/game/cic_player.hpp"
#include "sdk/game/cglobal_data_manager.hpp"
#include "utils/memory.hpp"
#include "sdk/game/c_skill_manager.hpp"
#include "sdk/ui/cui_string_manager.hpp"
#include "sdk/ui/cif_builder.hpp"
#include "sdk/runtime/rtti.hpp"
#include "utils/offsets.hpp"
#include "sdk/ui/cif_inventory.hpp"
#include "sdk/ui/cif_main_popup.hpp"
#include "sdk/ui/native_item_preview.hpp"
#include "sdk/net/cmsg.hpp"
#include "plugins/inventory_search/item_index.hpp"
#include "plugins/inventory_search/native_input.hpp"
#include "utils/refresh_gate.hpp"
#include "utils/string.hpp"
#include <chrono>
#include <cwchar>
#include <cmath>
#include <unordered_map>
using namespace ext_client::core::event;
namespace ext_client::plugins::macro_tools {
  namespace {
    namespace native = sdk::macro;
    using native::macro_profile;
    // Keep optional editing controls dormant while native slot drag/drop is primary.
    constexpr bool show_auxiliary_skill_controls=false;
    cgwnd *root=nullptr,*pane=nullptr,*status=nullptr,*launch=nullptr,*stock=nullptr;
    cgwnd *order_toggle=nullptr,*order_pane=nullptr,*hunt_toggle=nullptr,*hunt_row=nullptr;
    cgwnd *save_button=nullptr,*native_save=nullptr;bool native_save_visible=false;
    std::array<cgwnd*,2> equipment_clear{};
    bool order_mode=false;unsigned order_page=0,order_list=0;std::uint32_t selected_order_skill=0;
    std::array<std::pair<cgwnd*,bool>,24> hidden_slots{};
    std::vector<std::pair<cgwnd*,bool>> hidden_description;
    auto restore_slots() -> void {
      std::array<cgwnd*,24> current{};
      if(native::configured_slots(current)) for(unsigned i=0;i<current.size();++i)
        if(hidden_slots[i].first==current[i]) current[i]->set_visible(hidden_slots[i].second);
      hidden_slots.fill({});
    }
    macro_profile order_snapshot{};
    std::wstring area_state=L"Preview hidden";
    // Separate CIFConsoleObj, using the exact Reg_Draw scene renderer. The
    // debug command's global 117700C remains owned by the native console.
    void* region_preview=nullptr;
    void* region_manager=nullptr;
    std::uint32_t region_id=0;
    vector3f region_center{};
    float region_radius=0;
    std::uint16_t region_key=0;
    auto preview_registered() -> bool {
      void* manager=nullptr;
      if(!region_preview || !utils::memory::safe_read_bytes(reinterpret_cast<void*>(0x13BAE08),&manager,sizeof(manager)) || manager!=region_manager) return false;
      const auto map=msvc9::map_view<std::uint32_t,void*>::from_object(manager,0x24);
      const auto* found=map.find_value(region_id);
      return found && *found==region_preview;
    }
    auto clear_region(bool destroy=true) -> void {
      if(destroy && preview_registered()) off::as_fn<void(__thiscall*)(void*,void*)>(0xD5C410)(region_manager,region_preview);
      region_preview=region_manager=nullptr;region_id=0;region_radius=0;region_key=0;
    }
    auto skill_icon(cgwnd* parent,int id,cgwnd_create_rect bounds,const char* texture,std::uint32_t skill) -> cgwnd* {
      control_desc d;d.class_name="CIFSlotWithHelp";d.id=id;d.rect=bounds;d.ddj=texture;
      auto* icon=cif_builder::create(parent,d);
      if(icon) {
        // Tooltip dispatcher 76CD60 recognizes kind 73; configured kind 216
        // has no help dispatch. Keep this preview independent of native drag.
        off::as_fn<void(__thiscall*)(void*,int)>(0x741680)(icon,73);
        off::as_fn<void(__thiscall*)(void*,char)>(0x7417B0)(icon,0);
        off::as_fn<void(__thiscall*)(void*,char)>(0xD5DE00)(icon,0);
        off::as_fn<void(__thiscall*)(void*,int)>(0x749180)(icon,skill);
        cif_builder::set_enabled(icon,true);
      }
      return icon;
    }
    auto clear_order() -> void {
      if(cif_builder::is_alive(order_pane)) cif_builder::destroy(order_pane);
      order_pane=nullptr;
    }
    auto clear_native_tools(bool destroy=true) -> void {
      if(destroy) {
        for(auto* button:equipment_clear) if(cif_builder::is_alive(button)) cif_builder::destroy(button);
        restore_slots();clear_order();
        if(cif_builder::is_alive(order_toggle)) cif_builder::destroy(order_toggle);
        if(cif_builder::is_alive(hunt_row)) cif_builder::destroy(hunt_row);
        if(cif_builder::is_alive(save_button)) cif_builder::destroy(save_button);
        if(native_save && stock && stock==native::options_window() && native_save==cgwnd::get_child_by_unique_id(stock,3)) native_save->set_visible(native_save_visible);
      }
      equipment_clear.fill(nullptr);
      save_button=native_save=nullptr;
      order_toggle=order_pane=hunt_toggle=hunt_row=nullptr;order_mode=false;order_page=0;order_snapshot={};
    }
    cg_interface* hud=nullptr; cic_player* player=nullptr;
    std::array<cgwnd*,5> tabs{};
    std::array<cgwnd*,8> icons{};
    std::array<std::unique_ptr<sdk::ui::native_item_preview>,8> previews{};
    std::array<std::uint32_t,8> icon_refs{};
    std::array<cgwnd*,16> inputs{};
    std::array<cgwnd*,12> lines{};
    std::array<std::wstring,12> text_cache{};
    std::array<cgwnd*,4> status_lines{};
    std::array<std::wstring,4> status_cache{};
    macro_profile live{},desired{},editor{};
    std::array<inventory_search::indexed_item,sdk::inventory_ui::max_slots> item_cache{};
    std::unordered_map<std::uint32_t,std::uint64_t> quantities;
    bool stock_available=false,snapshot_available=false;
    unsigned previous_modes=0,last_native_page=1,profile_skill_page=0;
    bool embedded_active=false;
    std::array<std::pair<cgwnd*,bool>,5> native_input_gates{};
    unsigned selected_profile=0,skill_page=0,skill_list=0,category=0;
    bool profile_renaming=false;
    std::wstring profile_name_draft;
    std::array<std::uint32_t,4> displayed_skills{};
    std::array<cgwnd*,4> skill_details{};
    std::array<unsigned,4> skill_mp{},skill_base_ms{};
    std::array<bool,4> skill_metadata{};
    int page=-1,waiting=-1; bool saving_native_all=false,apply_profile=false,ack=false,accepted=false,quarantined=false;
    bool failed=false; std::uint64_t started=0; unsigned buttons=0;
    std::wstring feedback=L"Native settings; server confirmation is required.";
    utils::refresh_gate refresh;
    auto now() -> std::uint64_t { return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }
    auto settings() -> core::config::core_config::macro_tools_t& { return core::config::data().macro_tools; }
    auto label(cgwnd* parent,int id,cgwnd_create_rect r,const wchar_t* value) -> cgwnd* {
      auto* w=cif_builder::label(parent,id,r,value); cif_builder::set_enabled(w,false); return w;
    }
    auto text(cgwnd* w,std::wstring& cache,const std::wstring& value) -> void {
      if(cache!=value) { cache=value; cif_builder::set_text(w,value.c_str()); }
    }
    auto release_inputs() -> void {
      for(auto* w:inputs) if(cif_builder::is_alive(w)) reinterpret_cast<cif_edit*>(w)->release_focus(root);
    }
    auto gate_native_editor(bool block) -> void {
      constexpr std::array<int,5> ids{3,4,5,6,7};
      for(unsigned i=0;i<ids.size();++i) {
        auto& saved=native_input_gates[i];
        if(block && !saved.first && stock && stock==native::options_window()) {
          auto* w=cgwnd::get_child_by_unique_id(stock,ids[i]);
          if(w) { saved={w,off::field_at<std::uint8_t>(w,0x60)!=0};off::as_fn<char(__thiscall*)(void*,char)>(0xD5DD80)(w,0); }
        } else if(!block && saved.first) {
          if(stock && stock==native::options_window() && cgwnd::get_child_by_unique_id(stock,ids[i])==saved.first)
            off::as_fn<char(__thiscall*)(void*,char)>(0xD5DD80)(saved.first,saved.second);
          saved={};
        }
      }
    }
    auto select_native_tab(cgwnd* tab,bool selected) -> void {
      if(cif_builder::is_alive(tab)) {
        cif_builder::set_tab_selected(tab,selected);return;
      }
      if(!tab || !gfx_runtime::is_class_name_match(tab,"CNIFTabButton")) return;
      // 424870 changes only tab appearance. 424120 also shows/hides a linked
      // native child, which our custom tab must never control.
      if((off::field_at<std::uint8_t>(tab,0x3D4)!=0)!=selected)
        off::as_fn<void(__thiscall*)(void*,char)>(0x424870)(tab,selected);
    }
    auto tab_button(cgwnd* parent,int id,cgwnd_create_rect bounds,const wchar_t* title,control_click_fn callback) -> cgwnd* {
      return cif_builder::tab(parent,id,bounds,title,callback);
    }
    auto native_chrome(bool visible) -> void {
      if(!stock || stock!=native::options_window()) return;
      for(int id : {3,4,10,11}) if(auto* w=cgwnd::get_child_by_unique_id(stock,id)) w->set_visible(visible);
    }
    auto native_page(unsigned index) -> cgwnd* {
      if(!stock || stock!=native::options_window() || index>2) return nullptr;
      return off::field_at<cgwnd*>(stock,0x79C+index*4);
    }
    auto leave_embedded(bool restore_page) -> void {
      release_inputs(); embedded_active=false; settings().show_window=false;
      if(cif_builder::is_alive(root)) cif_builder::set_visible(root,false);
      native_chrome(true);select_native_tab(launch,false);
      if(restore_page && stock && stock==native::options_window() && stock->is_visible()) native::open_options(last_native_page);
    }
    auto enter_embedded() -> bool {
      if(!stock || stock!=native::options_window()) return false;
      if(!stock->is_visible() && !native::open_options(last_native_page)) return false;
      for(unsigned i=0;i<3;++i) if(auto* w=native_page(i)) {
        if(w->is_visible()) last_native_page=i+1;
        w->set_visible(false);
      }
      native_chrome(false);
      for(int id:{5,6,7}) select_native_tab(cgwnd::get_child_by_unique_id(stock,id),false);
      select_native_tab(launch,true);
      native::capture_editor(editor);
      embedded_active=true; settings().show_window=true;
      refresh.invalidate(); return true;
    }
    auto clear_page(bool destroy=true) -> void {
      if(page==1 && profile_renaming && cif_builder::is_alive(inputs[0])) {
        wchar_t draft[48]{};
        if(cif_builder::get_text(inputs[0],draft,std::size(draft))) profile_name_draft=draft;
      }
      release_inputs();
      for(unsigned i=0;i<8;++i) {
        if(cif_builder::is_alive(icons[i])) sdk::ui::native_item_preview::bind(reinterpret_cast<cif_slot_with_help*>(icons[i]),nullptr);
        previews[i].reset(); icon_refs[i]=0;
      }
      if(destroy && cif_builder::is_alive(pane)) cif_builder::destroy(pane);
      pane=nullptr; page=-1; skill_details.fill(nullptr);displayed_skills.fill(0); skill_metadata.fill(false); icons.fill(nullptr); inputs.fill(nullptr); lines.fill(nullptr); text_cache.fill({});
    }
    auto reset(bool destroy=true) -> void {
      clear_region(destroy);
      gate_native_editor(false);
      clear_native_tools(destroy);
      if(destroy) leave_embedded(true); else embedded_active=false;
      clear_page(destroy);
      if(destroy) { if(cif_builder::is_alive(root)) cif_builder::destroy(root); if(cif_builder::is_alive(status)) cif_builder::destroy(status); if(cif_builder::is_alive(launch)) cif_builder::destroy(launch); }
      quantities.clear();item_cache={};stock_available=snapshot_available=false;previous_modes=0;
      hidden_description.clear();
      root=status=launch=stock=nullptr; tabs.fill(nullptr); status_lines.fill(nullptr); status_cache.fill({});
      hud=nullptr; player=nullptr; waiting=-1; saving_native_all=false;ack=accepted=quarantined=apply_profile=false; failed=false; refresh.invalidate();
      feedback=L"Native settings; server confirmation is required.";
      profile_renaming=false;profile_name_draft.clear();
    }
    auto character() -> std::string { return player ? utils::string::to_utf8(player->character_name()) : std::string{}; }
    struct profile_identity { std::wstring details; std::string portrait,race_icon; };
    auto character_portrait(std::uint32_t ref) -> std::string {
      // A95430 loads usercharvisualdata.txt into CGlobalDataManager +C18.
      // A64730 verifies the tree: key +C, portrait-string pointer +10, nil +15.
      // Use the client's loaded mapping, not generic RefObjCommon item icons.
      std::array<std::uint32_t,3> map{};
      if(!utils::memory::safe_read_bytes(reinterpret_cast<void*>(0x117EE20+0xC18),map.data(),12) || !map[1] || !map[2] || map[2]>256) return {};
      std::uint32_t node=0;
      if(!utils::memory::safe_read_bytes(reinterpret_cast<void*>(map[1]+4),&node,4)) return {};
      for(unsigned depth=0;node && node!=map[1] && depth<32;++depth) {
        std::array<std::uint32_t,6> fields{};
        if(!utils::memory::safe_read_bytes(reinterpret_cast<void*>(node),fields.data(),24) || ((fields[5]>>8)&0xFF)) return {};
        if(fields[3]!=ref) {node=ref<fields[3]?fields[0]:fields[2];continue;}
        std::array<std::uint32_t,7> pod{};
        if(!fields[4] || !utils::memory::safe_read_bytes(reinterpret_cast<void*>(fields[4]),pod.data(),28) || !pod[5] || pod[5]>239 || pod[6]<pod[5]) return {};
        std::string path(pod[5],'\0');
        const void* data=pod[6]<16?static_cast<const void*>(&pod[1]):reinterpret_cast<const void*>(pod[1]);
        if(!utils::memory::safe_read_bytes(data,path.data(),path.size()) || !path.starts_with("interface\\character\\") || !path.ends_with(".ddj") || path.find("..")!=std::string::npos) return {};
        return path;
      }
      return {};
    }
    auto character_identity() -> profile_identity {
      profile_identity result;
      if(!player || !cic_player::is_valid(player)) return result;
      result.details=L"Level "+std::to_wstring(player->level());
      result.portrait=character_portrait(player->get_refobj_id());
      // A7E610 loads the character wrapper; ABE120 returns its common data +8.
      // ABE360 calls ABF7F0 on that common data (race +9C, icon string +15C).
      auto* wrapper=cglobal_data_manager::get_ref_char(player->get_refobj_id());
      if(!wrapper) return result;
      auto* common=reinterpret_cast<const char*>(wrapper)+8;
      std::uint8_t race=255;
      if(utils::memory::safe_read_bytes(common+0x9C,&race,1)) {
        const wchar_t* races[]{L"Chinese",L"European",L"Arabian"};
        if(race<3) result.details+=L"  |  "+std::wstring(races[race]);
        if(race==0) result.race_icon="interface\\ifcommon\\com_kindred_china16.ddj";
        else if(race==1) result.race_icon="interface\\ifcommon\\com_kindred_europe16.ddj";
      }
      return result;
    }
    auto read_stock() -> void {
      quantities.clear();stock_available=false;
      cif_main_popup* popup=nullptr; auto* bag=cif_inventory::from_interface(cg_interface::get(),popup);
      if(!bag) return;
      std::array<cso_item*,sdk::inventory_ui::max_slots> items{};std::size_t count=0;
      if(!bag->items(items,count)) return;
      for(std::size_t i=0;i<count;++i) {
        if(!inventory_search::read_indexed_item(items[i],item_cache[i])) {quantities.clear();return;}
        if(item_cache[i].ref_id) quantities[item_cache[i].ref_id]+=item_cache[i].quantity;
      }
      stock_available=true;
    }
    auto stock_quantity(std::uint32_t ref) -> std::uint64_t { auto at=quantities.find(ref);return at==quantities.end()?0:at->second; }
    auto stock_text(std::uint32_t ref) -> std::wstring {return stock_available?std::to_wstring(stock_quantity(ref)):L"?";}
    auto ref_at(unsigned i) -> std::uint32_t { std::uint32_t ref=0; std::memcpy(&ref,live.potions.data()+i*8,4); return ref; }
    auto set_icon(unsigned i,std::uint32_t ref) -> void {
      if(!cif_builder::is_alive(icons[i])) return;
      cso_item* source=nullptr;
      cif_main_popup* popup=nullptr;auto* bag=cif_inventory::from_interface(cg_interface::get(),popup);
      std::array<cso_item*,sdk::inventory_ui::max_slots> items{};std::size_t count=0;
      if(ref && bag && bag->items(items,count)) for(std::size_t at=0;at<count;++at) {
        inventory_search::indexed_item value;
        if(inventory_search::read_indexed_item(items[at],value) && value.ref_id==ref) {source=items[at];break;}
      }
      if(icon_refs[i]==ref && previews[i] && (!source || previews[i]->matches(source))) return;
      auto* slot=reinterpret_cast<cif_slot_with_help*>(icons[i]);sdk::ui::native_item_preview::bind(slot,nullptr);
      previews[i].reset();icon_refs[i]=ref;
      if(ref && cref_obj_item::get(ref)) {
        previews[i]=std::make_unique<sdk::ui::native_item_preview>();
        if(source) previews[i]->copy(source);else previews[i]->consumable(ref);
        sdk::ui::native_item_preview::bind(slot,previews[i]->get());
      }
    }
    auto save_next() -> void {
      category=native::next_category(live,desired,category);
      if(category==3) { if(saving_native_all) native::refresh_options();saving_native_all=false;feedback=L"Settings confirmed by server."; apply_profile=false; return; }
      waiting=static_cast<int>(category); ack=accepted=false; started=now();
      if(!native::stage_and_save(desired,category,stock && stock==native::options_window() && stock->is_visible())) { waiting=-1; saving_native_all=false;apply_profile=false; feedback=L"Macro capability or save request unavailable."; }
      else feedback=L"Waiting for server confirmation...";
    }
    auto begin_save(macro_profile value,bool profile=false,bool native_editor=false) -> void {
      if(waiting>=0) { feedback=L"A macro request is still awaiting a response."; return; }
      if(!native::capture(live) || (value.mask & live.mask)!=value.mask) { feedback=L"Profile needs macro features unavailable for this character."; return; }
      if(profile && (native::enabled(0)||native::enabled(1)||native::enabled(2))) { feedback=L"Turn native macro modes off before applying a profile."; return; }
      desired=std::move(value); category=0; apply_profile=profile;saving_native_all=native_editor; save_next();
    }
    auto command(cgwnd*,int id,void*) -> void {
      release_inputs();
      if(id==cif_builder::close_button_id) { settings().show_window=false; core::config::mark_dirty(); return; }
      if(id>=20 && id<25) return; // Custom sub-pages are not part of Profiles.
      if(id==30) { leave_embedded(true); return; }
      if(id==31) { settings().show_status=!settings().show_status; core::config::mark_dirty(); return; }
      if(id>=40 && id<44) { profile_renaming=false;selected_profile=id-40; profile_skill_page=0;clear_page(); return; }
      if(id==44) {
        auto& saved=settings().profiles[selected_profile];
        if(!profile_renaming) {
          profile_name_draft=saved.name[0]?utils::string::to_wide(saved.name):L"Slot "+std::to_wstring(selected_profile+1);
          profile_renaming=true;clear_page();return;
        }
        wchar_t buffer[48]{};
        if(!cif_builder::get_text(inputs[0],buffer,std::size(buffer))) return;
        std::wstring name=buffer;
        const auto first=name.find_first_not_of(L" \t\r\n"),last=name.find_last_not_of(L" \t\r\n");
        if(first==std::wstring::npos) {feedback=L"Enter a profile name.";return;}
        const auto title=utils::string::to_utf8(name.substr(first,last-first+1));
        if(title.size()>=sizeof(saved.name)) {feedback=L"Profile name is too long.";return;}
        strcpy_s(saved.name,title.c_str());core::config::mark_dirty();
        profile_renaming=false;feedback=L"Profile renamed.";clear_page();return;
      }
      if(id==52 || id==53) { if(id==52 && profile_skill_page) --profile_skill_page;else if(id==53) ++profile_skill_page;clear_page();return; }
      if(id==50) {
        if(profile_renaming) {feedback=L"Save the profile name first.";return;}
        if(!native::capture(live)) {feedback=L"Native settings must be available.";return;}
        const auto encoded=native::encode(live),owner=character();
        auto& saved=settings().profiles[selected_profile];
        const auto title=saved.name[0]?std::string(saved.name):"Slot "+std::to_string(selected_profile+1);
        if(encoded.empty()) { feedback=L"No native macro capabilities are available for this profile."; return; }
        if(title.size()>=sizeof(saved.name) || owner.size()>=sizeof(saved.character)) { feedback=L"Profile name is too long."; return; }
        strcpy_s(saved.name,title.c_str()); strcpy_s(saved.character,owner.c_str()); strcpy_s(saved.settings,encoded.c_str());
        core::config::mark_dirty(); feedback=L"Profile captured from confirmed native settings."; clear_page(); return;
      }
      if(id==51) {
        const auto& saved=settings().profiles[selected_profile]; macro_profile value;
        if(character()!=saved.character || !native::decode(saved.settings,value)) { feedback=L"Choose a valid profile saved for this character."; return; }
        for(const auto& list:value.skills) for(const auto& skill:list) if(!c_skill_manager::is_skill_learned(skill.id)) { feedback=L"A profile skill is no longer learned. Update the profile."; return; }
        if(native::capture(live)) { value.skill_flags[2]=live.skill_flags[2];value.skill_flags[3]=live.skill_flags[3]; }
        begin_save(std::move(value),true); return;
      }
      if(id==60) {
        if(!native::capture(live)) return; auto value=live; value.mask=1;
        constexpr std::array<int,4> percent{4,12,28,36};
        constexpr std::array<int,8> enable{5,13,20,29,37,44,52,60};
        for(unsigned i=0;i<8;++i) value.potions[enable[i]]=cif_builder::is_checked(cif_builder::find(pane,100+i));
        for(unsigned i=0;i<4;++i) { wchar_t b[8]{}; wchar_t* end=nullptr; cif_builder::get_text(inputs[i],b,std::size(b)); auto n=std::wcstoul(b,&end,10); if(!b[0] || !end || *end || n>100) { feedback=L"Thresholds must be whole percentages from 0 to 100."; return; } value.potions[percent[i]]=static_cast<std::uint8_t>(n); }
        begin_save(std::move(value)); return;
      }
      if(id==61) { clear_page(); return; }
      if(id==70 || id==71) { skill_list=id-70; skill_page=0; clear_page(); return; }
      if(id==72 || id==73) { if(id==72 && skill_page) --skill_page; if(id==73 && (skill_page+1)*4<editor.skills[skill_list].size()) ++skill_page; clear_page(); return; }
      if(id==74) {
        macro_profile value;
        if(native::enabled(1)||native::enabled(2)) {feedback=L"Stop skills/hunting before saving skill order.";return;}
        if(!native::capture_editor(value)) {feedback=L"Native skill editor unavailable.";return;}
        value.mask=2;begin_save(std::move(value));return;
      }
      if(id>=80 && id<88) {
        if(waiting>=0 || native::enabled(1)||native::enabled(2)) { feedback=L"Stop skills/hunting before changing skill order."; return; }
        const auto i=skill_page*4+(id-80)/2;const bool down=(id-80)%2!=0;
        if(i>=editor.skills[skill_list].size() || (!down && !i) || (down && i+1==editor.skills[skill_list].size())) return;
        if(!native::reorder_editor(skill_list,i,down?i+1:i-1,editor.skills[skill_list])) {
          feedback=L"Native skills changed. Review the refreshed list.";
        } else feedback=L"Order updated in native editor. Save order to apply.";
        native::capture_editor(editor);clear_page();return;
      }
      if(id==90) { settings().show_area=!settings().show_area; core::config::mark_dirty(); return; }
    }
    auto native_tool_command(cgwnd*,int id,void*) -> void {
      if(id==90450 || id==90451) {
        if(native::clear_equipment(unsigned(id-90450))) feedback=L"Equipment assignment cleared. Save to apply.";
        refresh.invalidate();return;
      }
      if(id==90401) {order_mode=!order_mode;order_page=0;clear_order();if(!order_mode) restore_slots();return;}
      if(id==90405) {macro_profile value;if(waiting<0 && native::gather_editor(value)) begin_save(std::move(value),false,true);return;}
      if(id==90402) {settings().show_area=cif_builder::is_checked(hunt_toggle);core::config::mark_dirty();refresh.invalidate();return;}
      if(id==90403 || id==90404) {
        if(id==90403 && order_page) --order_page;
        if(id==90404 && (order_page+1)*3<order_snapshot.skills[order_list].size()) ++order_page;
        clear_order();return;
      }
      if(id>=90430 && id<90433) {
        const auto at=order_page*3+id-90430;
        if(at<order_snapshot.skills[order_list].size()) selected_order_skill=order_snapshot.skills[order_list][at].id;
        clear_order();return;
      }
      if(id>=90410 && id<90419) {
        const auto at=order_page*3+(id-90410)/3;const auto action=(id-90410)%3;
        const auto& expected=order_snapshot.skills[order_list];
        if(waiting>=0 || native::enabled(1) || native::enabled(2) || at>=expected.size()) return;
        bool changed=false;
        if(action==2) changed=native::remove_editor(order_list,at,expected);
        else if((action==0 && at>0) || (action==1 && at+1<expected.size()))
          changed=native::reorder_editor(order_list,at,action==0?at-1:at+1,expected);
        feedback=changed?L"Unsaved skill edits. Use native Save or Cancel.":L"Native list changed; refreshed before editing.";
        clear_order();refresh.invalidate();
      }
    }
    auto native_tools_tick() -> void {
      native::refresh_equipment_bindings();
      if(!stock || !stock->is_visible()) {restore_slots();clear_order();return;}
      const bool skills=!embedded_active && native_page(1) && native_page(1)->is_visible();
      const bool hunting=!embedded_active && native_page(2) && native_page(2)->is_visible();
      plugin_owner_scope owner("macro_tools");cgwnd_create_rect grid{};
      std::array<cgwnd*,2> equipment{};
      const bool have_equipment=show_auxiliary_skill_controls && skills && native::equipment_slots(equipment);
      for(unsigned i=0;i<2;++i) {
        if(have_equipment) {
          const auto b=equipment[i]->get_bounds(),parent=stock->get_bounds();
          const cgwnd_create_rect position{b.x-parent.x+b.w+76,b.y-parent.y+10,16,16};
          if(!cif_builder::is_alive(equipment_clear[i])) {
            equipment_clear[i]=cif_builder::button(stock,90450+i,position,L"",native_tool_command);
            cif_builder::set_texture(equipment_clear[i],ext_client::native_ui::resources::close);
          }
          cif_builder::set_bounds(equipment_clear[i],position);
          cif_builder::set_enabled(equipment_clear[i],waiting<0 && !native::enabled(1) && !native::enabled(2) &&
            off::as_fn<void*(__thiscall*)(void*)>(0x741760)(equipment[i]));
        }
        cif_builder::set_visible(equipment_clear[i],have_equipment);
      }
      if(show_auxiliary_skill_controls && skills && native::skill_grid_bounds(grid)) {
        // Equipment controls occupy the row immediately above assigned skills.
        // Align with the native Skills to Use title bar, above equipment.
        const cgwnd_create_rect toggle_bounds{grid.x+grid.width-34,grid.y-100,30,20};
        if(!cif_builder::is_alive(order_toggle)) {
          order_toggle=cif_builder::button(stock,90401,toggle_bounds,L"",native_tool_command);
          auto* up=cif_builder::image(order_toggle,10,{2,5,12,10},"interface\\underbar\\ub_up_arrow.ddj");cif_builder::set_enabled(up,false);
          auto* down=cif_builder::image(order_toggle,11,{16,5,12,10},"interface\\underbar\\ub_down_arrow.ddj");cif_builder::set_enabled(down,false);
        }
        if(order_toggle) {
          cif_builder::set_visible(order_toggle,true);cif_builder::set_bounds(order_toggle,toggle_bounds);
          cif_builder::set_color(order_toggle,order_mode?0xFFFFDA69:0xFFFFFFFF);
        }
        macro_profile current;
        const auto selected=native::editor_selected_list();
        if(order_mode && native::capture_editor(current)) {
          std::array<cgwnd*,24> slots{};
          if(native::configured_slots(slots)) for(unsigned i=0;i<slots.size();++i) {
            if(!hidden_slots[i].first) hidden_slots[i]={slots[i],slots[i]->is_visible()};
            if(hidden_slots[i].first==slots[i]) slots[i]->set_visible(false);
          }
          if(selected!=order_list || current.skills!=order_snapshot.skills) {clear_order();if(selected!=order_list) order_page=0;}
          order_list=selected;order_snapshot=std::move(current);
          const auto& entries=order_snapshot.skills[order_list];
          order_page=(std::min)(order_page,entries.empty()?0u:unsigned((entries.size()-1)/3));
          if(!cif_builder::is_alive(order_pane)) {
            control_desc d;d.class_name="CIFWnd";d.id=90400;d.rect=grid;
            order_pane=cif_builder::create(stock,d);
            if(order_pane) {
              auto* bg=cif_builder::panel(order_pane,1,{0,0,grid.width,grid.height});cif_builder::set_enabled(bg,false);
              const int row_height=(grid.height-24)/3;
              for(unsigned row=0;row<3;++row) {
                const auto at=order_page*3+row;if(at>=entries.size()) break;
                const int y=int(row)*row_height;
                c_skill_manager::s_raw_skill_data data{};
                c_skill_manager::query_runtime_skill_data(reinterpret_cast<void*>(c_skill_manager::k_global_ref_mgr_addr),entries[at].id,&data);
                std::wstring name=data.localized_name;if(name.empty() && data.name_key[0]) name=sdk::ui::get_string(data.name_key);
                if(name.empty()) name=L"Skill #"+std::to_wstring(entries[at].id);
                if(data.icon_buf[0]) {auto path=std::string(data.icon_buf);if(path.rfind("icon\\",0)!=0) path="icon\\"+path;skill_icon(order_pane,30+row,{2,y+2,24,24},path.c_str(),entries[at].id);}
                auto* select=cif_builder::button(order_pane,90430+row,{29,y+2,grid.width-150,22},name.c_str(),native_tool_command);
                if(entries[at].id==selected_order_skill) cif_builder::set_color(select,0xFFFFDA69);
                for(unsigned action=0;action<3;++action) {
                  const wchar_t* title[]{L"Up",L"Down",L"X"};
                  auto* b=cif_builder::button(order_pane,90410+row*3+action,{grid.width-118+int(action)*39,y+2,37,22},title[action],native_tool_command);
                  cif_builder::set_enabled(b,waiting<0 && !native::enabled(1) && !native::enabled(2) && (action==2 || (action==0?at>0:at+1<entries.size())));
                }
              }
              if(entries.empty()) label(order_pane,60,{6,6,grid.width-12,22},L"Add skills from Acquired Skills.");
              auto* prev=cif_builder::button(order_pane,90403,{2,grid.height-23,54,22},L"Prev",native_tool_command);
              auto* next=cif_builder::button(order_pane,90404,{grid.width-56,grid.height-23,54,22},L"Next",native_tool_command);
              cif_builder::set_enabled(prev,order_page>0);cif_builder::set_enabled(next,(order_page+1)*3<entries.size());
              label(order_pane,61,{60,grid.height-23,grid.width-120,22},(L"Page "+std::to_wstring(order_page+1)+L" | X: remove").c_str());
            }
          } else cif_builder::set_bounds(order_pane,grid);
          if(order_pane) for(unsigned row=0;row<3;++row) {
            const auto at=order_page*3+row;
            for(unsigned action=0;action<3;++action) cif_builder::set_enabled(cif_builder::find(order_pane,90410+row*3+action),
              at<entries.size() && waiting<0 && !native::enabled(1) && !native::enabled(2) &&
              (action==2 || (action==0?at>0:at+1<entries.size())));
          }
          // Native Save/Cancel stay visible and own gathering, acknowledgement and discard.
        }
      } else {restore_slots();clear_order();if(cif_builder::is_alive(order_toggle)) cif_builder::set_visible(order_toggle,false);}
      if(hunting && !cif_builder::is_alive(hunt_toggle)) {
        auto* page=native_page(2);
        // 61F8F0: unused right-hand fourth row, native label +38C,
        // hidden checkbox +390. Attach to the actual scrolling row parent.
        auto* anchor=off::field_at<cgwnd*>(page,0x390);
        auto* caption=off::field_at<cgwnd*>(page,0x38C);
        if(utils::memory::is_readable_ptr(anchor) && utils::memory::is_readable_ptr(caption)) {
          auto* row=anchor->get_parent();
          if(utils::memory::is_readable_ptr(row)) {
            const auto cb=anchor->get_bounds(),rb=row->get_bounds(),lb=caption->get_bounds();
            control_desc d;d.class_name="CIFWnd";d.id=90406;d.rect={0,0,rb.w,rb.h};
            hunt_row=cif_builder::create(row,d);
            if(hunt_row) {
              hunt_toggle=cif_builder::checkbox(hunt_row,90402,{cb.x-rb.x,cb.y-rb.y,cb.w,cb.h},settings().show_area,native_tool_command);
              label(hunt_row,10,{lb.x-rb.x,lb.y-rb.y,lb.w,lb.h},L"Show hunting area");
              if(!hunt_toggle) {cif_builder::destroy(hunt_row);hunt_row=nullptr;}
            }
          }
        }
      }
      if(cif_builder::is_alive(hunt_toggle)) cif_builder::set_checked(hunt_toggle,settings().show_area);
      if(!native_save) {native_save=cgwnd::get_child_by_unique_id(stock,3);if(native_save) native_save_visible=native_save->is_visible();}
      if(native_save && !embedded_active) {
        const auto b=native_save->get_bounds(),h=stock->get_bounds();
        const cgwnd_create_rect r{b.x-h.x,b.y-h.y,b.w,b.h};
        if(!cif_builder::is_alive(save_button)) save_button=cif_builder::button(stock,90405,r,L"Save",native_tool_command);
        if(save_button) {native_save->set_visible(false);cif_builder::set_visible(save_button,true);cif_builder::set_bounds(save_button,r);cif_builder::set_enabled(save_button,waiting<0);}
      } else if(cif_builder::is_alive(save_button)) cif_builder::set_visible(save_button,false);
    }
    auto make_root() -> bool {
      if(!stock || stock!=native::options_window()) return false;
      plugin_owner_scope owner("macro_tools");
      const auto bounds=stock->get_bounds();
      const int width=bounds.w-28,height=bounds.h-90;
      if(width<520 || height<412) return false;
      control_desc d; d.class_name="CIFWnd"; d.id=90300;d.rect={14,76,width,height};
      // CIFWnd::Render (731AF0) checks style 32 before drawing its own
      // surface. This node groups children only; never paint over native UI.
      d.style=32;
      root=cif_builder::create(stock,d); if(!root) return false;
      // Profiles owns this page directly. Additional tools can get their own
      // top-level Settings entry later, without a second navigation row here.
      return true;
    }
    auto make_page(int selected) -> bool {
      clear_page(); plugin_owner_scope owner("macro_tools"); control_desc d; d.class_name="CIFWnd"; d.id=27; d.rect={(root->get_bounds().w-520)/2,44,520,386};
      d.style=32; // Child container only, with no rectangular surface of its own.
      pane=cif_builder::create(root,d); if(!pane) return false; page=selected;
      for(unsigned i=0;i<5;++i) select_native_tab(tabs[i],i==unsigned(page));
      lines[11]=label(pane,99,{14,354,492,24},L"");
      if(page>=2 && !snapshot_available) {
        label(pane,10,{14,24,492,24},L"Native macro settings are not available yet.");
        label(pane,11,{14,60,492,24},L"Open native Options to check the character's macro setup.");
        cif_builder::button(pane,30,{14,108,148,24},L"Native settings",command);
        return lines[11]!=nullptr;
      }
      if(page==0) {
        label(pane,10,{14,10,492,24},L"Native automation status");
        for(unsigned i=0;i<3;++i) lines[i]=label(pane,110+i,{14,44+int(i)*30,492,22},L"");
        lines[3]=label(pane,113,{14,144,492,22},L""); lines[4]=label(pane,114,{14,174,492,22},L"");
        cif_builder::button(pane,30,{14,222,148,24},L"Native settings",command);
        cif_builder::button(pane,31,{170,222,148,24},L"Status monitor",command);
        label(pane,115,{14,270,492,20},L"Potion stock and thresholds are separate; the game controls actions.");
      } else if(page==1) {
        const auto base=root->get_bounds();
        const int width=base.w,height=base.h;
        cif_builder::set_bounds(pane,{0,0,width,height});
        // Use the existing native heading and description frame geometry.
        for(int id:{10,11}) if(auto* native_label=cgwnd::get_child_by_unique_id(stock,id)) {
          const auto b=native_label->get_bounds();
          auto* text=label(pane,id,{b.x-base.x,b.y-base.y,b.w,b.h},id==10?L"Configure Profiles":L"Save your macro settings in a profile slot. Select a slot to review or apply its settings.");
          if(id==10) {cif_builder::set_alignment(text,1,1);cif_builder::set_color(text,0xFFEFDAA4);}
          else cif_builder::set_alignment(text,0,0);
        }
        auto* hunt=native_page(2);
        auto* native_section=hunt?cgwnd::get_child_by_unique_id(hunt,0x2E):nullptr;
        int slot_y=114,slot_height=26;
        if(native_section) {const auto b=native_section->get_bounds();slot_y=b.y-base.y;slot_height=b.h;}
        const int inset=10,gap=4,slot_width=(width-inset*2-gap*3)/4;
        for(unsigned i=0;i<4;++i) {
          const auto& saved=settings().profiles[i];
          const auto name=saved.name[0]?utils::string::to_wide(saved.name):L"Slot "+std::to_wstring(i+1);
          const int x=inset+int(i)*(slot_width+gap);
          auto* tab=tab_button(pane,40+i,{x,slot_y,slot_width,slot_height},name.c_str(),command);
          if(native_section) cif_builder::match_tab_artwork(tab,native_section);
          cif_builder::set_alignment(tab,1,1);
          select_native_tab(tab,i==selected_profile);
        }
        const int top=slot_y+slot_height,body_height=height-top-52;
        // Own this frame for the lifetime of each profile page. Reuse the
        // exact macro_3.2dt skins, but never toggle Auto-Hunt's live children.
        // One native Auto-Hunt interior (macro_3.2dt record 99), with its
        // original borders. The transparent root/pane add no surface on top.
        auto* body_fill=cif_builder::panel(pane,222,{18,top+14,width-36,body_height-28},"interface\\ifcommon\\bg_tile\\com_bg_tile_a.ddj");
        auto* body_outer=cif_builder::frame(pane,220,{4,top,width-8,body_height},"interface\\inventory\\int_window_");
        // One enclosing frame only. A second CIFFrame with com_blacksquare_
        // draws the unwanted inset rectangle over the native-style interior.
        if(!body_fill || !body_outer) return false;
        cif_builder::set_enabled(body_fill,false);
        cif_builder::set_enabled(body_outer,false);
        const int left=30,content=width-60;
        const auto& saved=settings().profiles[selected_profile];
        // Keep slot tabs intact; naming occupies the top-right identity row.
        const int rename_width=(std::min)(260,content/2-8);
        const int rename_x=width-left-rename_width,field_width=rename_width-58;
        auto* name_heading=label(pane,273,{rename_x,top+20,rename_width,18},L"Profile name");
        cif_builder::set_color(name_heading,0xFFBDBDBD);
        auto* name_border=cif_builder::image(pane,12,{rename_x,top+40,field_width,28},"interface\\option\\opt_key2_long.ddj");
        cif_builder::set_enabled(name_border,false);
        if(profile_renaming) {
          inputs[0]=cif_builder::edit(pane,13,{rename_x+8,top+43,field_width-16,22},profile_name_draft.c_str());
          if(inputs[0]) reinterpret_cast<cif_edit*>(inputs[0])->set_max_length(40);
        } else {
          const auto name=saved.name[0]?utils::string::to_wide(saved.name):L"Slot "+std::to_wstring(selected_profile+1);
          label(pane,13,{rename_x+8,top+43,field_width-16,22},name.c_str());
        }
        cif_builder::button(pane,44,{rename_x+field_width+6,top+42,52,24},profile_renaming?L"Save":L"Edit",command);
        macro_profile value;
        const bool filled=saved.settings[0] && native::decode(saved.settings,value);
        const auto identity=filled && character()==saved.character?character_identity():profile_identity{};
        const bool portrait=!identity.portrait.empty();
        if(portrait) {
          auto* pic=cif_builder::image(pane,270,{left,top+20,40,40},identity.portrait.c_str());
          cif_builder::set_enabled(pic,false);
        }
        const int identity_left=left+(portrait?50:0);
        const int identity_width=rename_x-identity_left-16;
        auto* owner_label=label(pane,14,{identity_left,top+20,identity_width,20},filled?(L"Saved for: "+utils::string::to_wide(saved.character)).c_str():L"This profile slot is empty.");
        cif_builder::set_color(owner_label,filled?0xFFEFDAA4:0xFFBDBDBD);
        const int badge_width=identity.race_icon.empty()?0:22;
        if(badge_width) {
          auto* badge=cif_builder::image(pane,272,{identity_left,top+42,16,16},identity.race_icon.c_str());
          cif_builder::set_enabled(badge,false);
        }
        if(!identity.details.empty()) label(pane,271,{identity_left+badge_width,top+40,identity_width-badge_width,20},identity.details.c_str());
        if(filled) {
          const auto hp=(value.potions[5]?std::to_wstring(value.potions[4])+L"%":L"Off");
          const auto mp=(value.potions[13]?std::to_wstring(value.potions[12])+L"%":L"Off");
          const int summary_width=228,preview_left=left+summary_width+24,preview_width=content-summary_width-24;
          auto* heading=label(pane,280,{left,top+94,summary_width,20},L"Saved settings");cif_builder::set_color(heading,0xFFEFDAA4);
          heading=label(pane,281,{preview_left,top+94,preview_width-62,20},L"Skill preview");cif_builder::set_color(heading,0xFFEFDAA4);
          auto* divider=cif_builder::image(pane,282,{preview_left-12,top+96,1,110},"interface\\ifcommon\\com_grayline.ddj");cif_builder::set_enabled(divider,false);
          const wchar_t* titles[]{L"Potions",L"Skills",L"Hunting"};
          const std::wstring values[]{L"HP "+hp+L" / MP "+mp,std::to_wstring(value.skills[0].size())+L" attack / "+std::to_wstring(value.skills[1].size())+L" support",std::to_wstring(native::hunting_radius_metres(value.hunt[0]))+L" m range"};
          for(unsigned i=0;i<3;++i) {
            const int y=top+120+int(i)*26;
            label(pane,250+i,{left+8,y+4,64,20},titles[i]);
            label(pane,260+i,{left+78,y+4,summary_width-86,20},values[i].c_str());
          }
          // Preview the saved IDs, not the current editor. Both lists keep
          // their saved order; paging exposes every entry up to the native limit.
          const unsigned capacity=(std::max)(1,preview_width/32);
          const unsigned count=unsigned((std::max)(value.skills[0].size(),value.skills[1].size()));
          const unsigned pages=(std::max)(1u,(count+capacity-1)/capacity);
          profile_skill_page=(std::min)(profile_skill_page,pages-1);
          if(pages>1) {
            auto* prev=cif_builder::button(pane,52,{preview_left+preview_width-58,top+92,26,22},L"<",command);
            auto* next=cif_builder::button(pane,53,{preview_left+preview_width-28,top+92,26,22},L">",command);
            cif_builder::set_enabled(prev,profile_skill_page>0);cif_builder::set_enabled(next,profile_skill_page+1<pages);
          }
          for(unsigned list=0;list<2;++list) {
            const int y=top+118+int(list)*44;
            const auto title=std::wstring(list?L"Support":L"Attack")+L" ("+std::to_wstring(value.skills[list].size())+L")";
            label(pane,290+list,{preview_left,y,preview_width,18},title.c_str());
            const auto begin=profile_skill_page*capacity;
            const auto end=(std::min)(unsigned(value.skills[list].size()),begin+capacity);
            if(begin>=end) {label(pane,292+list,{preview_left,y+20,preview_width,20},value.skills[list].empty()?L"None configured":L"No skills on this page");continue;}
            for(unsigned at=begin;at<end;++at) {
              const auto id=value.skills[list][at].id;
              c_skill_manager::s_raw_skill_data data{};
              const int x=preview_left+int(at-begin)*32;
              if(c_skill_manager::query_runtime_skill_data(reinterpret_cast<void*>(c_skill_manager::k_global_ref_mgr_addr),id,&data) && data.icon_buf[0]) {
                auto path=std::string(data.icon_buf);if(path.rfind("icon\\",0)!=0) path="icon\\"+path;
                skill_icon(pane,300+int(list)*32+int(at-begin),{x,y+20,28,28},path.c_str(),id);
              } else label(pane,300+int(list)*32+int(at-begin),{x,y+20,28,28},L"?");
            }
          }
        } else {
          label(pane,16,{left,top+100,content,22},L"Configure Auto-Potion, Auto-Skills and Auto-Hunt, then capture your settings.");
          label(pane,17,{left,top+132,content,22},L"The saved settings will appear here when you select this slot.");
        }
        const int action_y=height-30;
        cgwnd_create_rect capture_bounds{width/2-154,action_y,148,26},apply_bounds{width/2+6,action_y,148,26};
        if(auto* save=cgwnd::get_child_by_unique_id(stock,3)) {
          const auto b=save->get_bounds();capture_bounds={b.x-base.x,b.y-base.y,b.w,b.h};
        }
        if(auto* cancel=cgwnd::get_child_by_unique_id(stock,4)) {
          const auto b=cancel->get_bounds();apply_bounds={b.x-base.x,b.y-base.y,b.w,b.h};
        }
        auto* capture=cif_builder::button(pane,50,capture_bounds,L"Capture current",command);
        cif_builder::set_enabled(capture,!profile_renaming);
        auto* apply=cif_builder::button(pane,51,apply_bounds,L"Apply profile",command);
        cif_builder::set_enabled(apply,filled && !profile_renaming);
        // Create last so feedback draws above the section fill and borders.
        cif_builder::destroy(lines[11]);
        lines[11]=label(pane,99,{left,top+body_height-32,content,18},L"");
        cif_builder::set_color(lines[11],0xFFBDBDBD);
      } else if(page==2) {
        const wchar_t* names[]{L"Character HP",L"Character MP",L"Character cure",L"Pet HP",L"Pet hunger",L"Pet cure",L"Pet resurrect",L"Pet summon"};
        constexpr std::array<int,8> enabled{5,13,20,29,37,44,52,60}; unsigned field=0;
        for(unsigned i=0;i<8;++i) {
          int y=8+int(i)*37; auto* check=cif_builder::checkbox(pane,100+i,{14,y+8,16,16},live.potions[enabled[i]]!=0);
          control_desc slot;slot.class_name="CIFSlotWithHelp";slot.id=120+i;slot.rect={38,y,32,32};icons[i]=cif_builder::create(pane,slot); if(icons[i]) {sdk::ui::native_item_preview::configure(reinterpret_cast<cif_slot_with_help*>(icons[i]));cif_builder::set_enabled(icons[i],true);}
          label(pane,140+i,{80,y+4,158,20},names[i]); lines[i]=label(pane,160+i,{318,y+4,186,20},L"");
          if(i==0||i==1||i==3||i==4) { auto percent=std::to_wstring(live.potions[i*8+4]); cif_builder::panel(pane,180+i,{242,y+2,50,26},"interface\\ifcommon\\bg_tile\\com_bg_tile_a.ddj"); inputs[field]=cif_builder::edit(pane,200+i,{248,y+4,38,22},percent.c_str()); if(inputs[field]) reinterpret_cast<cif_edit*>(inputs[field])->set_max_length(3); ++field; label(pane,220+i,{294,y+4,18,20},L"%"); }
          if(!check || !icons[i]) return false;
        }
        cif_builder::button(pane,60,{14,310,148,24},L"Save thresholds",command); cif_builder::button(pane,61,{170,310,148,24},L"Reload native",command);
      } else if(page==3) {
        cif_builder::button(pane,70,{14,8,148,24},L"Attack skills",command); cif_builder::button(pane,71,{170,8,148,24},L"Support skills",command);
        const auto& list=editor.skills[skill_list]; skill_page=(std::min)(skill_page,list.empty()?0u:unsigned((list.size()-1)/4));
        for(unsigned row=0;row<4;++row) {
          auto at=skill_page*4+row; if(at>=list.size()) break; auto id=list[at].id; displayed_skills[row]=id; int y=50+int(row)*64;
          c_skill_manager::s_raw_skill_data data{};
          // The metadata lookup A93BD0 needs CGlobalDataManager, not the
          // learned-skill manager returned by 85E7C0.
          skill_metadata[row]=c_skill_manager::query_runtime_skill_data(reinterpret_cast<void*>(c_skill_manager::k_global_ref_mgr_addr),id,&data);
          std::wstring name=data.localized_name;
          if(name.empty() && data.name_key[0]) name=sdk::ui::get_string(data.name_key);
          if(name.empty()) name=L"Skill #"+std::to_wstring(id);
          if(skill_metadata[row]) { skill_mp[row]=data.mp_cost; skill_base_ms[row]=data.cooldown_ms; }
          if(skill_metadata[row] && data.icon_buf[0]) { auto path=std::string(data.icon_buf);if(path.rfind("icon\\",0)!=0) path="icon\\"+path; skill_icon(pane,120+row,{14,y,32,32},path.c_str(),id); }
          label(pane,130+row,{54,y,328,20},(std::to_wstring(at+1)+L". "+name).c_str());
          auto info=skill_metadata[row]?(L"MP: "+std::to_wstring(skill_mp[row])+L" | Base cooldown: "+std::to_wstring(skill_base_ms[row]/1000.0f)+L"s"):L"Reference data unavailable";
          if(!c_skill_manager::is_skill_learned(id)) info=L"Not learned: update this entry in native Options.";
          skill_details[row]=label(pane,140+row,{54,y+22,328,20},info.c_str());
          auto* up=cif_builder::button(pane,80+row*2,{394,y,44,24},L"Up",command); auto* down=cif_builder::button(pane,81+row*2,{446,y,60,24},L"Down",command);
          cif_builder::set_enabled(up,at>0 && waiting<0); cif_builder::set_enabled(down,at+1<list.size() && waiting<0);
        }
        if(list.empty()) label(pane,150,{14,72,492,20},L"No configured skills. Add skills through native Options.");
        cif_builder::button(pane,72,{14,316,76,24},L"Previous",command); cif_builder::button(pane,73,{430,316,76,24},L"Next",command);
        auto* save=cif_builder::button(pane,74,{208,316,104,24},L"Save order",command);
        cif_builder::set_enabled(save,waiting<0);
        label(pane,151,{100,344,320,20},L"Native edits: Save applies; Cancel discards.");
        cif_builder::set_bounds(lines[11],{14,366,492,20});
      } else {
        label(pane,10,{14,10,492,24},L"Hunting area preview");
        lines[0]=label(pane,11,{14,50,492,22},L""); lines[1]=label(pane,12,{14,86,492,22},L"");
        cif_builder::button(pane,90,{14,130,180,24},L"Show / hide area",command);
        label(pane,13,{14,180,492,20},L"Before hunting, the circle previews your current position.");
        label(pane,14,{14,210,492,20},L"While hunting, it uses the native stored hunting center.");
        label(pane,15,{14,256,492,20},L"Radius and return/repair/revival options stay in native Settings.");
        cif_builder::button(pane,30,{14,298,148,24},L"Native settings",command);
      }
      return lines[11]!=nullptr;
    }
    auto refresh_ui() -> void {
      if(page==0) {
        const wchar_t* names[]{L"Auto-Potion",L"Auto-Skills",L"Auto-Hunt"};
        for(unsigned i=0;i<3;++i) text(lines[i],text_cache[i],std::wstring(names[i])+L": "+(!(live.mask&(1u<<i))?L"Unavailable":native::enabled(i)?L"On":L"Off"));
        text(lines[3],text_cache[3],snapshot_available?L"Hunting radius: "+std::to_wstring(native::hunting_radius_metres(live.hunt[0]))+L" m":L"Hunting radius: unavailable");
        text(lines[4],text_cache[4],L"HP stock: "+stock_text(ref_at(0))+L" | MP stock: "+stock_text(ref_at(1)));
      }
      if(page==2 && snapshot_available) for(unsigned i=0;i<8;++i) { auto ref=ref_at(i); set_icon(i,ref); auto count=stock_quantity(ref); text(lines[i],text_cache[i],ref?L"Stock: "+stock_text(ref):L"No item selected"); cif_builder::set_color(lines[i],stock_available && ref && !count?0xFFFF8980:0xFFFFFFFF); }
      if(page==3) for(unsigned i=0;i<4;++i) {
        auto id=displayed_skills[i];if(!id || !skill_details[i]) continue;
        std::wstring info;
        if(!c_skill_manager::is_skill_learned(id)) info=L"Not learned: update this entry in native Options.";
        else if(skill_metadata[i]) {
          const double remaining=native::skill_cooldown(id);wchar_t formatted[128]{};
          swprintf_s(formatted,L"MP: %u | %s %.1fs",skill_mp[i],remaining>0?L"Cooldown:":L"Base cooldown:",remaining>0?remaining:skill_base_ms[i]/1000.0);
          info=formatted;
        } else info=L"Reference data unavailable";
        text(skill_details[i],text_cache[i],info);
      }
      if(page==4 && snapshot_available) { text(lines[0],text_cache[0],L"Configured radius: "+std::to_wstring(native::hunting_radius_metres(live.hunt[0]))+L" m"); text(lines[1],text_cache[1],settings().show_area?area_state:L"Area preview hidden"); }
      text(lines[11],text_cache[11],feedback);
      if(status) {
        text(status_lines[0],status_cache[0],L"Potion: "+std::wstring(native::enabled(0)?L"On":L"Off")+L" | Skills: "+(native::enabled(1)?L"On":L"Off")+L" | Hunt: "+(native::enabled(2)?L"On":L"Off"));
        text(status_lines[1],status_cache[1],L"HP stock: "+stock_text(ref_at(0))+L" | MP stock: "+stock_text(ref_at(1)));
        text(status_lines[2],status_cache[2],snapshot_available?L"Radius: "+std::to_wstring(native::hunting_radius_metres(live.hunt[0]))+L" m":L"Radius: unavailable");
        text(status_lines[3],status_cache[3],feedback.size()>48?feedback.substr(0,45)+L"...":feedback);
      }
    }
    auto update_position(cgwnd* w,int& x,int& y) -> void { if(!cif_builder::is_alive(w)) return; auto r=w->get_bounds(); if(x!=r.x || y!=r.y) { x=r.x;y=r.y;core::config::mark_dirty(); } }
    auto update_region_preview() -> void;
    auto tick() -> void {
      const bool ready=cg_interface::is_ingame_hud_ready(); auto* current=ready?cic_player::local():nullptr; auto* iface=cg_interface::get();
      if(iface!=hud || current!=player || (root && !cif_builder::is_alive(root))) { reset(); hud=iface;player=current; }
      if(!ready || !player || !settings().enabled || !core::plugin::plugin_manager::get().is_plugin_enabled("macro_tools")) {
        if(ack) {ack=false;waiting=-1;apply_profile=false;quarantined=false;feedback=L"Macro Tools disabled; no further profile categories sent.";}
        if(waiting<0) gate_native_editor(false);
        clear_region();clear_native_tools();
        if(cif_builder::is_alive(order_toggle)) cif_builder::set_visible(order_toggle,false);
        if(cif_builder::is_alive(hunt_toggle)) cif_builder::set_visible(hunt_toggle,false);
        if(embedded_active) leave_embedded(true);
        release_inputs(); if(root) cif_builder::set_visible(root,false); if(status) cif_builder::set_visible(status,false); if(launch) cif_builder::set_visible(launch,false); return;
      }
      if(waiting>=0 && ack) {
        ack=false;
        if(!accepted || !native::capture(live) || !native::category_equal(live,desired,waiting)) { feedback=accepted?L"Reply received but saved native settings differ. Review native Options.":L"Server rejected macro settings. Native edits remain available."; waiting=-1; saving_native_all=false;apply_profile=false; }
        else if(quarantined) { feedback=L"Late reply received. Review native settings."; waiting=-1;quarantined=false;apply_profile=false; }
        else { const auto saved_category=waiting;waiting=-1; ++category; if(!saving_native_all && (apply_profile || saved_category!=1)) native::refresh_options(); save_next(); if(page==3) clear_page(); }
        refresh.invalidate();
      }
      if(waiting>=0 && !quarantined && now()-started>10000) { quarantined=true; feedback=L"Request timed out. Waiting for a reply; no further saves sent."; }
      auto* native_window=native::options_window();
      if(stock!=native_window) {
        gate_native_editor(false);
        clear_native_tools();
        if(cif_builder::is_alive(launch)) cif_builder::destroy(launch);
        clear_page(); if(cif_builder::is_alive(root)) cif_builder::destroy(root);
        root=launch=nullptr; tabs.fill(nullptr); stock=native_window; embedded_active=false;failed=false;
      }
      if(launch && !cif_builder::is_alive(launch)) launch=nullptr;
      if(stock && stock->is_visible() && !launch) {
        auto* hunt_tab=cgwnd::get_child_by_unique_id(stock,7);
        if(hunt_tab) {
          const auto tab=hunt_tab->get_bounds(),host=stock->get_bounds();
          plugin_owner_scope owner("macro_tools");
          launch=tab_button(stock,90302,{host.w-tab.w-30,tab.y-host.y,tab.w,tab.h},L"Profiles",[](cgwnd*,int,void*) {
            if(embedded_active) { settings().last_page=1;clear_page(); }
            else { settings().last_page=1;enter_embedded(); }
            core::config::mark_dirty();
          });
          if(launch) cif_builder::match_tab_artwork(launch,hunt_tab);
        }
      }
      if(stock && stock->is_visible() && !embedded_active)
        for(unsigned i=0;i<3;++i) if(auto* w=native_page(i);w && w->is_visible()) last_native_page=i+1;
      if(launch) cif_builder::set_visible(launch,stock && stock->is_visible());
      if(embedded_active && stock) {
        if(!stock->is_visible()) leave_embedded(false);
        else for(unsigned i=0;i<3;++i) if(auto* w=native_page(i);w && w->is_visible()) {
          last_native_page=i+1;leave_embedded(false);break;
        }
      }
      if(settings().show_window && !embedded_active && !failed) enter_embedded();
      if(embedded_active && !cif_builder::is_alive(root) && !failed) {
        if(!make_root()) { leave_embedded(true);failed=true;feedback=L"Native macro profiles page creation failed."; }
      }
      if(root) {
        cif_builder::set_visible(root,embedded_active && stock && stock->is_visible());
        if(!embedded_active) release_inputs();
        else if(page!=1) {
          snapshot_available=native::capture(live);
          if(snapshot_available && !native::capture_editor(editor)) {editor={};feedback=L"Native skill editor unavailable.";}
          if(!snapshot_available) { live={}; feedback=L"Waiting for readable native macro settings."; }
          if(!make_page(1)) { clear_page(); feedback=L"Unable to create macro page."; }
        }
      }
      native_tools_tick();
      update_region_preview();
      // Native Save gathers all page models. Block navigation while our staged
      // category awaits confirmation, so it cannot race another native save.
      gate_native_editor(waiting>=0);
      if(page==3 && pane) cif_builder::set_enabled(cif_builder::find(pane,74),waiting<0 && !native::enabled(1) && !native::enabled(2));
      if(page==3 && pane) for(unsigned row=0;row<4;++row) {
        const auto at=skill_page*4+row;
        cif_builder::set_enabled(cif_builder::find(pane,80+row*2),waiting<0 && at>0);
        cif_builder::set_enabled(cif_builder::find(pane,81+row*2),waiting<0 && at+1<editor.skills[skill_list].size());
      }
      if(settings().show_status && !status) {
        plugin_owner_scope owner("macro_tools"); auto& cfg=settings(); status=cif_builder::window(reinterpret_cast<cgwnd*>(hud),90301,{cfg.status_x,cfg.status_y,360,160},L"Macro Status");
        if(status) { cif_builder::on_click(cif_builder::find(status,cif_builder::close_button_id),[](cgwnd*,int,void*){settings().show_status=false;core::config::mark_dirty();}); for(unsigned i=0;i<4;++i) status_lines[i]=label(status,10+i,{14,42+int(i)*26,332,22},L""); }
      }
      if(status) cif_builder::set_visible(status,settings().show_status);
      const auto pressed=inventory_search::mouse_buttons(); bool clicked=(pressed & ~buttons)!=0;buttons=pressed;
      if(settings().show_window) for(auto* w:inputs) inventory_search::finish_native_input(w,root,clicked);
      if(refresh.ready(now()) && (waiting>=0 || settings().show_window || settings().show_status || settings().show_area || (stock && stock->is_visible()))) {
        const bool captured=native::capture(live);
        if(captured!=snapshot_available) {
          snapshot_available=captured;
          clear_page();
          if(captured) feedback=L"Native settings loaded.";
        }
        if(captured) {
          macro_profile current_editor;
          if(embedded_active && native::capture_editor(current_editor)) {
            const bool changed=editor.skills!=current_editor.skills;
            editor=std::move(current_editor);
            if(page==3 && changed) clear_page();
          }
          if(settings().show_window || settings().show_status) read_stock();
          unsigned modes=0;for(unsigned i=0;i<3;++i) if(native::enabled(i)) modes|=1u<<i;
          if((previous_modes & ~modes) && waiting<0) feedback=L"Native macro stopped; check the game's system message.";
          previous_modes=modes;
        } else { live={}; stock_available=false; feedback=L"Waiting for readable native macro settings."; }
        refresh_ui();
        update_position(status,settings().status_x,settings().status_y); }
    }
    auto packet(packet_context& ctx) -> void {
      if(ctx.direction==packet_direction::server_to_client && (ctx.opcode==0xB034 || ctx.opcode==0x3040 || ctx.opcode==0xB04C)) refresh.invalidate();
      if(ctx.direction!=packet_direction::server_to_client || ctx.layer!=packet_layer::cmsg || ctx.opcode!=0xB554 || !ctx.cmsg_msg) return;
      auto b=ctx.cmsg_msg->extract_payload(8);auto reply=native::parse_reply(b);if(!reply || ctx.blocked) return;
      if(reply->save && waiting==int(reply->category)) {
        accepted=reply->result==1;
        // Native B554 copies the edited blocks into active settings. Restore only our
        // acknowledged category before that handler, in case Options was reopened.
        if(accepted && !native::restore_staged_category(desired,reply->category)) accepted=false;
        ack=true;
      } else if(waiting<0) feedback=reply->result==1 ? L"Server confirmed native macro change." : L"Server rejected native macro change.";
      refresh.invalidate();
    }
    auto update_region_preview() -> void {
      if(!settings().enabled || !settings().show_area || !snapshot_available || !cg_interface::is_ingame_hud_ready() || !player || live.hunt[0]>3 || !core::plugin::plugin_manager::get().is_plugin_enabled("macro_tools")) {
        clear_region();area_state=L"Area preview hidden";return;
      }
      const auto p=player->get_coords();
      if(!p.region_x() || !p.region_y()) {clear_region();area_state=L"Preview unavailable in this region";return;}
      vector3f center{(int(p.region_x())-128)*1920.0f+p.x,p.z,(int(p.region_y())-128)*1920.0f+p.y};
      const bool hunting=native::hunting_center(center.x,center.y,center.z);
      // CIFConsoleObj is attached to a region and consumes region-local X/Z.
      center.x-=(int(p.region_x())-128)*1920.0f;
      center.z-=(int(p.region_y())-128)*1920.0f;center.y=10.0f;
      if(!std::isfinite(center.x) || !std::isfinite(center.z)) {clear_region();return;}
      const auto key=std::uint16_t(std::uint16_t(p.region_x()) | (std::uint16_t(p.region_y())<<8));
      const float radius=float(native::hunting_radius_metres(live.hunt[0]))*10.0f;
      if(region_preview && !preview_registered()) clear_region(false);
      if(!region_preview) {
        utils::memory::safe_read_bytes(reinterpret_cast<void*>(0x13BAE08),&region_manager,sizeof(region_manager));
        if(!region_manager) return;
        region_preview=off::as_fn<void*(__thiscall*)(void*,void*,int)>(0xD5C8D0)(region_manager,reinterpret_cast<void*>(0x1176FC8),0);
        if(!region_preview) {region_manager=nullptr;area_state=L"Region preview unavailable";return;}
        region_id=off::field_at<std::uint32_t>(region_preview,0x30);
      }
      if(region_key!=key || region_radius!=radius || std::fabs(center.x-region_center.x)>1.0f || std::fabs(center.z-region_center.z)>1.0f) {
        off::field_at<std::uint16_t>(region_preview,0x164)=key;
        // 524D60 calls 521A60 with ECX=this, &center, float radius; RET 8.
        off::as_fn<void(__thiscall*)(void*,const vector3f*,float)>(0x521A60)(region_preview,&center,radius);
        region_center=center;region_radius=radius;region_key=key;
      }
      area_state=hunting?L"Hunting bounds shown with native gradient walls":L"Preview bounds shown with native gradient walls";
    }
    auto menu(render::menu::menu_builder& ui) -> void {
      ui.section("Native Macro Tools"); ui.checkbox("Enable macro tools",&settings().enabled);ui.checkbox("Open native Profiles page",&settings().show_window);ui.checkbox("Show floating macro status",&settings().show_status);ui.checkbox("Preview hunting area",&settings().show_area);
      ui.text_disabled("Profiles is beside Auto-Hunt in native SRO Macro. Settings require server acknowledgement.");
    }
  }
  auto initialize() -> void {
    native::install_drag_hooks([] {return waiting<0 && settings().enabled && core::plugin::plugin_manager::get().is_plugin_enabled("macro_tools");});
    // Cleanup and pending acknowledgement observation must also run while disabled.
    ADD_EVENT(EVENT_ON_TICK,tick);ADD_EVENT(EVENT_ON_PACKET,packet);
    ADD_EVENT(EVENT_ON_SET_CHILD_PROCESS,[](set_child_process_context&){reset();});ADD_EVENT(EVENT_ON_SHUTDOWN,[]{native::uninstall_drag_hooks();reset(false);});
    REGISTER_PLUGIN("macro_tools","Macro Tools");ADD_EVENT(EVENT_ON_MENU,menu);
    ADD_EVENT(EVENT_ON_D3D_PRE_RESET,[]{clear_region();});
  }
  PLUGIN_INIT(initialize);
}
