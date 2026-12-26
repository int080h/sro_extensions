#include "pch.hpp"
#include "plugins/map_navigation/navigation_model.hpp"
#include "plugins/map_navigation/map_navigation_plugin.hpp"
#include "core/plugin_manager.hpp"
#include "sdk/render/cg_interface.hpp"
#include "sdk/game/cic_player.hpp"
#include "sdk/game/c_sro_macro.hpp"
#include "sdk/net/cmsg.hpp"
#include "sdk/net/cmsg_stream_buffer.hpp"
#include "sdk/ui/cif_builder.hpp"
#include "sdk/runtime/object_probe.hpp"
#include "utils/memory.hpp"
#include "utils/offsets.hpp"
#include "utils/log.hpp"
#include "utils/hooks.hpp"
#include "utils/msvc9_stl.hpp"
#include "render/render_system.hpp"
#include <cstring>

namespace ext_client::plugins::map_navigation {
  namespace {
    // CCF6A0/CCB1B0 use six dwords; do not use the SDK's differently named s_position axes.
    struct nav_position {void* cell=nullptr;void* instance=nullptr;std::uint16_t region=0,pad=0;float x=0,y=0,z=0;};
    static_assert(sizeof(nav_position)==24);
    // Fixed-size flight record, independent of the console/logger locks. Every
    // call has a matching return record; a frozen client leaves the exact
    // outstanding call and its positions readable from another process.
    HANDLE navigation_trace=INVALID_HANDLE_VALUE;
    unsigned long trace_sequence=0;
    struct native_trace {
      DWORD started=GetTickCount();unsigned long sequence=++trace_sequence;
      native_trace(const char* stage,const nav_position* a,const nav_position* b) {
        if(navigation_trace==INVALID_HANDLE_VALUE) return;
        char record[768]{};DWORD written=0;
        std::snprintf(record,512,"call=%lu stage=%s thread=%lu tick=%lu\r\nfrom=%04X %.3f %.3f %.3f cell=%p instance=%p\r\nto=%04X %.3f %.3f %.3f cell=%p instance=%p\r\n",
          sequence,stage,GetCurrentThreadId(),started,a?a->region:0,a?a->x:0,a?a->y:0,a?a->z:0,a?a->cell:nullptr,a?a->instance:nullptr,
          b?b->region:0,b?b->x:0,b?b->y:0,b?b->z:0,b?b->cell:nullptr,b?b->instance:nullptr);
        // Spaces make the record readable as text and erase the previous return.
        for(auto& c:record) if(!c) c=' ';
        SetFilePointer(navigation_trace,0,nullptr,FILE_BEGIN);
        WriteFile(navigation_trace,record,sizeof(record),&written,nullptr);
      }
      ~native_trace() {
        if(navigation_trace==INVALID_HANDLE_VALUE) return;
        char record[256]{};DWORD written=0;
        std::snprintf(record,sizeof(record),"\r\nreturned call=%lu elapsed=%lu ms\r\n",sequence,GetTickCount()-started);
        for(auto& c:record) if(!c) c=' ';
        SetFilePointer(navigation_trace,512,nullptr,FILE_BEGIN);
        WriteFile(navigation_trace,record,sizeof(record),&written,nullptr);
      }
    };
    template<class Call> auto traced_native(const char* stage,const nav_position* a,const nav_position* b,Call&& call) -> decltype(call()) {
      native_trace trace(stage,a,b);return call();
    }
    cgwnd *map=nullptr,*context=nullptr,*status=nullptr,*stop=nullptr,*menu=nullptr,*menu_distance=nullptr,*menu_eta=nullptr,*map_marker=nullptr;
    const map_layout* layout=nullptr;
    std::uint32_t map_uid=0,map_vtable=0;
    cg_interface* hud=nullptr;cic_player* owner=nullptr;void* nav=nullptr;
    point destination{},sample{};route_planner planner;std::vector<point> route;std::size_t waypoint=0;
    bool active=false,planning=false,issued=false,left_down=false;
    bool route_extension=false,extension_failed=false,fine_search=false,wide_search=false,wide_attempted=false;
    point plan_origin{};
    bool route_partial=false;
    point frontier_probe{};
    float route_end_y=0.f;
    DWORD unloaded_retry_at=0;unsigned unloaded_retries=0;
    failed_approaches failed_edges,recent_rejections;unsigned rejection_cache_hits=0;
    point recovery_origin{},issued_origin{},issued_target{};
    right_click_tracker right_click;
    struct observed_map {cgwnd* window=nullptr;std::uint32_t uid=0,vtable=0;cg_interface* hud=nullptr;cic_player* player=nullptr;int x=0,y=0;};
    observed_map observed{},pressed_map{},released_map{};
    DWORD release_time=0;
    using input_hook=utils::make_hook<utils::convention_type::thiscall_t,char,cgwnd*,void*,std::uint32_t*>;
    input_hook classic_input,current_input;utils::hook_group input_hooks;
    DWORD progress_at=0,command_at=0,plan_at=0,plan_started=0;unsigned replans=0;
    bool command_moving_seen=false;DWORD blend_probe_at=0;
    std::vector<point> guard_positions;DWORD guards_at=0;
    struct guide_entity {void* entity=nullptr;std::uint32_t id=0,vt=0;};
    std::vector<guide_entity> guides;std::vector<guide_sample> guide_queue;
    void* guide_manager=nullptr;point guide_origin{};DWORD guide_at=0,guide_spawn_at=0,guide_move_at=0;std::size_t guide_next=0;
    std::vector<point> guide_path;bool guide_extending=false;unsigned guide_extensions=0;DWORD guide_query_at=0;
    std::wstring message;point pending{};bool pending_valid=false;
    int ferry_index=-1;
    std::vector<ferry_link> transfer_links{huang_he_ferries.begin(),huang_he_ferries.end()};
    std::vector<int> trip_transfers,preview_transfers;
    struct ferry_transfer {
      bool waiting=false,rejected=false;point final{},landing{},origin{};
      std::uint32_t player_id=0,npc_uid=0,gate=0;DWORD sent=0,ready_at=0,diagnostic_at=0;std::wstring character;
      transfer_arrival_gate arrival;unsigned error=0;
      observed_map source_map;
    };
    ferry_transfer transfer;
    npc_selection_gate npc_selection;
    DWORD ferry_lookup_at=0;
    bool navigation_slow=false;DWORD navigation_log_at=0,cell_log_at=0,head_height_at=0,rejection_log_at=0;
    auto leg_destination() -> point {return ferry_index>=0?transfer_links[ferry_index].source:destination;}
    point speed_position{};DWORD speed_time=0;float measured_speed=0;
    auto qpc_us() -> std::uint64_t {
      static const std::uint64_t freq=[]{
        LARGE_INTEGER f{};
        return QueryPerformanceFrequency(&f)&&f.QuadPart>0?std::uint64_t(f.QuadPart):0ULL;
      }();
      LARGE_INTEGER now{};
      if(freq&&QueryPerformanceCounter(&now)) {
        const auto q=std::uint64_t(now.QuadPart);
        return (q/freq)*1000000ULL+((q%freq)*1000000ULL)/freq;
      }
      return std::uint64_t(GetTickCount())*1000ULL;
    }
    struct cell_cache_key {
      std::int32_t x=0,z=0,y=0;
      auto operator==(const cell_cache_key&) const -> bool =default;
    };
    struct cell_cache_entry {
      cell_cache_key key{};
      bool valid=false,ok=false;
      nav_position pos{};
    };
    std::array<cell_cache_entry,128> slice_cell_cache{};
    bool slice_cache_enabled=false;
    struct slice_cache_scope {
      slice_cache_scope() {slice_cell_cache={};slice_cache_enabled=true;}
      ~slice_cache_scope() {slice_cache_enabled=false;slice_cell_cache={};}
      slice_cache_scope(const slice_cache_scope&)=delete;
      auto operator=(const slice_cache_scope&) -> slice_cache_scope& =delete;
    };
    auto hide_menu() -> void {pending_valid=false;message.clear();cif_builder::set_visible(menu,false);cif_builder::set_visible(map_marker,false);}
    template<class T> auto read(const void* p,std::size_t offset,T& out) -> bool {
      return p&&utils::memory::safe_read_bytes(static_cast<const std::byte*>(p)+offset,&out,sizeof(out));
    }
    auto reference_entries(std::uintptr_t header) -> std::vector<std::pair<unsigned,void*>> {
      std::vector<std::pair<unsigned,void*>> values;std::uint32_t head=0;
      if(!read(reinterpret_cast<void*>(header),4,head)) return values;
      registry_node sentinel;if(!read(reinterpret_cast<void*>(head),0,sentinel)||!sentinel.isnil) return values;
      std::array<std::uint32_t,64> stack{};unsigned count=0,visited=0;
      if(sentinel.parent&&sentinel.parent!=head) stack[count++]=sentinel.parent;
      while(count&&visited++<2048) {
        registry_node node;if(!read(reinterpret_cast<void*>(stack[--count]),0,node)) return {};
        if(node.isnil) continue;values.emplace_back(node.key,reinterpret_cast<void*>(node.value));
        for(auto child:{node.left,node.right}) if(child&&child!=head) {if(count==64) return {};stack[count++]=child;}
      }
      if(count) return {};return values;
    }
    auto reference_value(std::uintptr_t header,unsigned key) -> void* {
      std::uint32_t head=0,node=0;
      if(!read(reinterpret_cast<void*>(header),4,head)||!read(reinterpret_cast<void*>(head),4,node)) return nullptr;
      for(unsigned depth=0;node&&node!=head&&depth<64;++depth) {
        registry_node value;if(!read(reinterpret_cast<void*>(node),0,value)||value.isnil) return nullptr;
        if(value.key==key) return reinterpret_cast<void*>(value.value);node=key<value.key?value.left:value.right;
      }
      return nullptr;
    }
    auto world_uid(void* object) -> std::uint32_t {
      // B24030 looks up this registry by key. CICharactor +10 is not a UID.
      for(auto [uid,value]:reference_entries(0x1199120)) if(value==object) return uid;
      // Native B24100 uses character +30 as the manager UID. The local
      // actor need not be present in the currently copied world registry.
      std::uint32_t uid=0;
      if(object==cic_player::local()&&cic_player::is_valid(static_cast<cic_player*>(object))&&read(object,0x30,uid)) return uid;
      return 0;
    }
    auto character_identity(cic_player* player) -> std::wstring {
      if(!player||!cic_player::is_valid(player)) return {};
      return character_identity_name([&](std::size_t offset) -> std::wstring {
        // Copy the header via safe reads; never dereference a guessed string
        // pointer or use a stale/invalid capacity as an inline-buffer selector.
        std::array<std::uint32_t,7> words{};
        if(!read(player,offset,words)) return {};
        const auto length=words[5],capacity=words[6];wchar_t text[65]{};
        if(!length||length>=std::size(text)||length>capacity||capacity>4096) return {};
        auto* source=capacity<8?reinterpret_cast<const std::byte*>(player)+offset+4:
          reinterpret_cast<const std::byte*>(words[1]);
        if(!utils::memory::safe_read_bytes(source,text,length*sizeof(wchar_t))) return {};
        return {text,length};
      });
    }
    auto refresh_transfers() -> void {
      // IDA: GlobalDataManager+434 owns CTeleportData, +440 CTeleportLink.
      // AC4090/AC44D0 field offsets; copy metadata, never call native loaders.
      auto gates=reference_entries(0x117EE20+0x434);auto links=reference_entries(0x117EE20+0x440);
      std::vector<ferry_link> available;const auto level=owner?owner->get_level():0;
      for(auto [key,link]:links) {
        std::uint32_t vt=0,from=0,to=0,fee=0,flag_a=0,flag_b=0,category=0;
        if(!read(link,0,vt)||vt!=0x103FD10||!read(link,8,from)||!read(link,12,to)||!read(link,16,fee)||
           !read(link,20,flag_a)||!read(link,24,flag_b)||flag_a||flag_b||!read(link,88,category)||category!=1) continue;
        bool eligible=true;
        for(unsigned i=0;i<5;++i) {
          unsigned type=0,low=0,high=0;
          if(!read(link,28+i*4,type)||!read(link,48+i*4,low)||!read(link,68+i*4,high)) {eligible=false;break;}
          if(!transfer_condition_allowed(type,low,high,level)) {eligible=false;break;}
        }
        if(!eligible) continue;
        void* source=nullptr;void* landing=nullptr;
        for(auto [id,gate]:gates) {if(id==from) source=gate;if(id==to) landing=gate;}
        unsigned ref=0;std::uint16_t source_region=0,landing_region=0;std::array<int,3> a{},b{};
        if(!read(source,0,vt)||vt!=0x103FD08||!read(source,0x28,ref)||!ref||!read(source,0x48,source_region)||
           !read(landing,0x48,landing_region)||(source_region&0x8000)||(landing_region&0x8000)||
           !read(source,0x4C,a)||!read(landing,0x4C,b)) continue;
        point approach=outdoor_point(source_region,float(a[0]),float(a[2]));
        if(auto* spawn=reference_value(0x117EE20+0x4B0,ref)) {
          nav_position pos;if(read(spawn,8,pos)&&!(pos.region&0x8000)) approach=outdoor_point(pos.region,pos.x,pos.z);
        }
        if(available.size()>=512) break;
        available.push_back({ref,to,approach,outdoor_point(landing_region,float(b[0]),float(b[2])),0,fee});
      }
      if(!available.empty()) transfer_links=std::move(available);
      utils::log_msg("[map_navigation] eligible outdoor transfer catalog: %zu links",transfer_links.size());
    }
    constexpr std::uint32_t viewer_vtable=0xFEEF34;
    auto remove_guide(guide_entity& item) -> void {
      void* manager=nullptr;read(reinterpret_cast<void*>(0x13BAE08),0,manager);
      std::uint32_t id=0,vt=0;std::uint8_t removed=1;
      if(manager&&manager==guide_manager&&read(item.entity,0x30,id)&&id==item.id&&
         read(item.entity,0,vt)&&vt==item.vt&&read(item.entity,0x44,removed)&&!removed)
        traced_native("guide remove D5C970",nullptr,nullptr,[&]{off::as_fn<void(__thiscall*)(void*,void*)>(0xD5C970)(manager,item.entity);});
      item={};
    }
    auto lift_head(float height) -> void {
      if(guides.size()<=guide_limit) return;
      auto& head=guides[guide_limit];std::uint32_t id=0,vt=0;void* wrapper=nullptr;void* model=nullptr;std::uintptr_t* table=nullptr;
      if(!read(head.entity,0x30,id)||id!=head.id||!read(head.entity,0,vt)||vt!=head.vt||
         !read(head.entity,0x9C,wrapper)||!read(wrapper,4,model)||!read(model,0,table)) return;
      std::uintptr_t get=0,set=0;if(!read(table,0x50,get)||!read(table,0x28,set)||!get||!set) return;
      std::array<float,3> xyz{};
      traced_native("head model get",nullptr,nullptr,[&]{off::as_fn<void(__thiscall*)(void*,float*)>(get)(model,xyz.data());});
      if(std::isfinite(xyz[0])&&std::isfinite(xyz[2])&&std::isfinite(height)) {
        xyz[1]=height;
        traced_native("head model set",nullptr,nullptr,[&]{off::as_fn<void(__thiscall*)(void*,const float*)>(set)(model,xyz.data());});
      }
    }
    auto clear_guides(bool destroy=true) -> void {
      void* manager=nullptr;read(reinterpret_cast<void*>(0x13BAE08),0,manager);
      if(destroy&&manager&&manager==guide_manager) for(auto& item:guides) {
        std::uint32_t id=0,vt=0;std::uint8_t removed=1;
        if(read(item.entity,0x30,id)&&id==item.id&&read(item.entity,0,vt)&&vt==item.vt&&
           read(item.entity,0x44,removed)&&!removed)
          traced_native("guide clear D5C970",nullptr,nullptr,[&]{off::as_fn<void(__thiscall*)(void*,void*)>(0xD5C970)(manager,item.entity);});
      }
      guides.clear();guide_queue.clear();guide_next=0;guide_manager=nullptr;guide_at=0;guide_move_at=0;
      guide_path.clear();guide_extending=false;
    }
    auto supported_map(std::uint32_t vt) -> bool {return vt==viewer_vtable||layout_for(vt);}
    auto cursor_map(int x,int y,bool diagnostic) -> observed_map {
      observed_map value;
      // The engine has already picked this control. Never walk the UI registry
      // or invoke a picker: only copy the bounded parent chain on an actual click.
      auto* hit=cgwnd::get_interface_under_cursor();
      for(unsigned depth=0;hit&&depth<16;++depth) {
        std::uint32_t vt=0;if(!read(hit,0,vt)) break;
        if(diagnostic) {
          auto probe=sdk::inspection::probe_address(reinterpret_cast<std::uintptr_t>(hit));
          utils::log_msg("[map_navigation] cursor parent[%u]=%p vtable=%08X class=%s",depth,hit,vt,probe.class_name.c_str());
        }
        if(supported_map(vt)&&read(hit,0x2C,value.uid)&&value.uid) {
          value.window=hit;value.vtable=vt;value.x=x;value.y=y;
          read(reinterpret_cast<void*>(0x13BAE3C),0,value.hud);
          read(reinterpret_cast<void*>(0x1199114),0,value.player);
          return value;
        }
        cgwnd* parent=nullptr;if(!read(hit,0x30,parent)||parent==hit) break;hit=parent;
      }
      return {};
    }
    auto observe_input(cgwnd* self,std::uint32_t* message) -> void {
      std::array<std::uint32_t,7> msg{};observed_map value;
      if(!message||!utils::memory::safe_read_bytes(message,msg.data(),sizeof(msg))||
         (msg[1]!=WM_MOUSEMOVE&&msg[1]!=WM_RBUTTONDOWN&&msg[1]!=WM_RBUTTONUP)||
         !read(self,0,value.vtable)||!layout_for(value.vtable)||!read(self,0x2C,value.uid)||!value.uid) return;
      utils::memory::safe_read_bytes(reinterpret_cast<void*>(0x13BAE3C),&value.hud,sizeof(value.hud));
      utils::memory::safe_read_bytes(reinterpret_cast<void*>(0x1199114),&value.player,sizeof(value.player));
      if(!value.hud||!value.player) return;
      value.window=self;value.x=int(msg[5]);value.y=int(msg[6]);observed=value;
      if(msg[1]==WM_RBUTTONDOWN) {pressed_map=value;right_click.down(value.x,value.y);}
      if(msg[1]==WM_RBUTTONUP) {
        released_map=value;
        if(!right_click.pending()) right_click.up(value.x,value.y);
      }
      click_point release;
      if(right_click.peek(release)&&std::abs(release.x-value.x)<5&&std::abs(release.y-value.y)<5) released_map=value;
    }
    auto __fastcall classic_mouse(cgwnd* self,void* edx,std::uint32_t* msg) -> char {
      utils::hook_call_scope call;std::lock_guard lock(core::event::dispatch_mutex());
      auto result=classic_input.call_original(self,edx,msg);
      if(!utils::hook_stopping()&&!core::event::dispatch_stopping()) observe_input(self,msg);
      return result;
    }
    auto __fastcall current_mouse(cgwnd* self,void* edx,std::uint32_t* msg) -> char {
      utils::hook_call_scope call;std::lock_guard lock(core::event::dispatch_mutex());
      auto result=current_input.call_original(self,edx,msg);
      if(!utils::hook_stopping()&&!core::event::dispatch_stopping()) observe_input(self,msg);
      return result;
    }
    auto movement_actor() -> void* {
      void* mover=nullptr;
      read(reinterpret_cast<void*>(0x1199118),0,mover);
      if(mover&&mover!=owner) {
        nav_position mp{};
        if(read(mover,0x74,mp)&&mp.cell&&!(mp.region&0x8000)&&
           std::isfinite(mp.x)&&std::isfinite(mp.y)&&std::isfinite(mp.z))
          return mover;
      }
      return owner;
    }
    auto position(nav_position& out) -> bool {
      if(!owner||owner!=cic_player::local()||!cic_player::is_valid(owner)||owner->get_hp()==0) return false;
      void* actor=movement_actor();
      if(!actor||!read(actor,0x74,out)) return false;
      return out.cell&&!(out.region&0x8000)&&std::isfinite(out.x)&&std::isfinite(out.y)&&std::isfinite(out.z);
    }
    auto actor_moving() -> bool {
      std::uint32_t moving=0;std::uint8_t queued=0;
      void* actor=movement_actor();
      return (actor&&read(actor,0x820,moving)&&moving!=0)||
        (hud&&cg_interface::get()==hud&&read(reinterpret_cast<std::byte*>(hud)+0x6B0,0x1C,queued)&&queued!=0);
    }
    auto refresh_guards(DWORD now) -> void {
      if(now-guards_at<200) return;
      guards_at=now;guard_positions.clear();
      std::uint32_t link=0;
      if(!read(reinterpret_cast<void*>(0x1154B30),0,link)) return;
      for(unsigned steps=0;link>0x10000&&guard_positions.size()<64&&steps<256;++steps) {
        std::uint32_t link_vt=0;
        if(!read(reinterpret_cast<void*>(link),0,link_vt)||link_vt!=0x104185C) break;
        const auto entity=link-0x8BC;
        std::uint32_t vt=0;float radius=0;nav_position gp{};
        if(read(reinterpret_cast<void*>(entity),0,vt)&&vt==0x10411AC&&
           read(reinterpret_cast<void*>(entity),0xC4,radius)&&radius!=0.f&&
           read(reinterpret_cast<void*>(entity),0x74,gp)&&gp.cell&&!(gp.region&0x8000)&&
           std::isfinite(gp.x)&&std::isfinite(gp.z)) {
          guard_positions.push_back(outdoor_point(gp.region,gp.x,gp.z));
        }
        std::uint32_t next=0;
        if(!read(reinterpret_cast<void*>(link),0xC,next)||next==link) break;
        link=next;
      }
    }
    auto guard_blocks(point p) -> bool {
      for(const auto& g:guard_positions) if(distance(p,g)<22.f) return true;
      return false;
    }
    auto set_message(const wchar_t* value) -> void {
      message=value;std::wstring display=value;
      for(const auto* prefix:{L"Travel stopped: ",L"Travel ended: "}) if(display.starts_with(prefix)) display.erase(0,wcslen(prefix));
      if(display==L"No reachable route to this destination.") display=L"No reachable route.";
      if(display==L"Travelling to destination...") display=L"Travelling...";
      if(display==L"Destination region is unavailable.") display=L"Region unavailable.";
      cif_builder::set_text(status,display.c_str());cif_builder::set_visible(status,true);
      utils::log_msg("[map_navigation] %ls",value);
    }
    auto send(nav_position pos) -> bool {
      // B50BF0: ECX=CGInterface+6B0, stack region pointer and XYZ pointer, RET 8.
      if(!hud||cg_interface::get()!=hud||owner!=cic_player::local()) return false;
      traced_native("move B50BF0",&pos,nullptr,[&]{off::as_fn<void(__thiscall*)(void*,const std::uint16_t*,const float*)>(0xB50BF0)(
        reinterpret_cast<std::byte*>(hud)+0x6B0,&pos.region,&pos.x);});
      std::uint16_t accepted_region=0;std::array<float,3> accepted_xyz{};
      auto* mgr=reinterpret_cast<std::byte*>(hud)+0x6B0;
      return read(mgr,0xC,accepted_region)&&read(mgr,0x10,accepted_xyz)&&
        accepted_region==pos.region&&std::abs(accepted_xyz[0]-pos.x)<0.05f&&std::abs(accepted_xyz[2]-pos.z)<0.05f;
    }
    auto hold_position(nav_position pos) -> void {
      // B50690 sends through B50390 without B508C0's zero-distance suppression.
      // Otherwise Stop can merely clear the pending flag and leave the old server move running.
      if(hud&&cg_interface::get()==hud&&owner==cic_player::local())
        traced_native("stop B50690",&pos,nullptr,[&]{return off::as_fn<int(__thiscall*)(void*,const std::uint16_t*,const float*)>(0xB50690)(
          reinterpret_cast<std::byte*>(hud)+0x6B0,&pos.region,&pos.x);});
    }
    auto cancel(const wchar_t* reason,bool halt=true) -> void {
      transfer={};ferry_index=-1;trip_transfers.clear();
      npc_selection={};
      failed_edges.clear();
      recent_rejections.clear();rejection_cache_hits=0;
      guard_positions.clear();guards_at=0;command_moving_seen=false;blend_probe_at=0;
      clear_guides();
      const bool was_active=active;active=planning=issued=route_extension=false;route.clear();waypoint=0;
      route_partial=false;frontier_probe={};route_end_y=0.f;unloaded_retry_at=0;unloaded_retries=0;
      cif_builder::set_visible(stop,false);
      if(was_active&&halt) {nav_position current;if(position(current)) hold_position(current);}
      pending_valid=false;cif_builder::set_visible(map_marker,false);
      if(reason) {set_message(reason);cif_builder::set_visible(menu,true);}else hide_menu();
    }
    auto clear(bool destroy=true) -> void {
      clear_guides(destroy);
      npc_selection={};
      failed_edges.clear();
      recent_rejections.clear();rejection_cache_hits=0;
      guard_positions.clear();guards_at=0;command_moving_seen=false;blend_probe_at=0;
      active=planning=issued=route_extension=false;route.clear();pending_valid=false;right_click.reset();left_down=false;
      route_partial=false;frontier_probe={};route_end_y=0.f;unloaded_retry_at=0;unloaded_retries=0;
      if(destroy) for(auto* control:{menu,map_marker}) if(cif_builder::is_alive(control)) cif_builder::destroy(control);
      context=status=stop=map=nullptr;layout=nullptr;map_uid=map_vtable=0;hud=nullptr;owner=nullptr;nav=nullptr;message.clear();
      menu=menu_distance=menu_eta=map_marker=nullptr;speed_time=0;measured_speed=0;
      observed=pressed_map=released_map={};
      ferry_index=-1;
    }
    auto region_loaded_id(std::uint16_t region) -> bool {
      std::uintptr_t table=0;
      if(!read(nav,0,table)||table!=0x105A5EC) return false;
      return loaded_region_body(static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(nav)),region,
        [](std::uint32_t address,std::size_t offset,auto& value){return read(reinterpret_cast<void*>(address),offset,value);})!=0;
    }
    auto is_region_loaded(point p) -> bool {
      std::uint16_t region=0;float x=0,z=0;
      return region_point(p,region,x,z)&&region_loaded_id(region);
    }
    auto resolve(point p,float height,nav_position& out) -> bool {
      out={};if(!std::isfinite(height)||!region_point(p,out.region,out.x,out.z)) return false;out.y=height;
      // Match CRegionManagerBody before calling its verified native interface.
      std::uintptr_t table=0;if(!read(nav,0,table)||table!=0x105A5EC) return false;
      // Search nodes can lie beyond the old follower lookahead radius. The
      // loaded-region check below determines availability; distance from the
      // stationary actor must not silently cut off the reachable graph.
      nav_position player;if(!position(player)) return false;
      const cell_cache_key cache_key{
        static_cast<std::int32_t>(std::lround(p.x*2.f)),
        static_cast<std::int32_t>(std::lround(p.z*2.f)),
        static_cast<std::int32_t>(std::lround(std::clamp(height,-1e6f,1e6f)/25.f))
      };
      const std::size_t slot=(std::uint32_t(cache_key.x)*73856093u^
        std::uint32_t(cache_key.z)*19349663u^std::uint32_t(cache_key.y)*83492791u)&127u;
      if(slice_cache_enabled) {
        const auto& cached=slice_cell_cache[slot];
        if(cached.valid&&cached.key==cache_key) {out=cached.pos;return cached.ok;}
      }
      // CCE030 / CCECF0: validate a loaded region through bounded tree reads
      // before entering native cell resolution. Node nil is +21, key +0C,
      // region body pointer +14. CCF6A0 adjusts this by +8 before
      // CCECF0, so the head is manager +18, not manager +10.
      if(!region_loaded_id(out.region)) {
        const auto now=GetTickCount();
        if(now-cell_log_at>1000) {cell_log_at=now;utils::log_msg("[map_navigation] region guard rejected manager=%p region=%04X",nav,out.region);}
        if(slice_cache_enabled&&!navigation_slow) slice_cell_cache[slot]={cache_key,true,false,{}};
        return false;
      }
      const auto started=GetTickCount();
      if(started-cell_log_at>1000) {cell_log_at=started;utils::log_msg("[map_navigation] cell query begin region=%04X x=%.1f z=%.1f",out.region,out.x,out.z);}
      bool result=traced_native("cell CCF6A0",&out,nullptr,[&]{return off::as_fn<int(__thiscall*)(void*,nav_position*,int)>(0xCCF6A0)(nav,&out,0);})!=0&&out.cell;
      if(GetTickCount()-started>50) {navigation_slow=true;utils::log_msg("[map_navigation] slow cell resolution region=%04X",out.region);}
      if(!result&&!navigation_slow) {
        // An elevated bridge or ramp deck over impassable water/terrain can lose
        // the nearest-Y check when queried from y=0. Retry above terrain and
        // accept only an elevated placed object cell (out.instance != nullptr).
        nav_position elevated{};
        if(region_point(p,elevated.region,elevated.x,elevated.z)) {
          elevated.y=height+60.f;
          const auto retry_started=GetTickCount();
          const bool ok=traced_native("cell CCF6A0",&elevated,nullptr,[&]{return off::as_fn<int(__thiscall*)(void*,nav_position*,int)>(0xCCF6A0)(nav,&elevated,0);})!=0&&elevated.cell;
          if(GetTickCount()-retry_started>50) {navigation_slow=true;utils::log_msg("[map_navigation] slow cell resolution region=%04X",elevated.region);}
          if(ok&&elevated.instance) {out=elevated;result=true;}
        }
      }
      if(slice_cache_enabled&&!navigation_slow) slice_cell_cache[slot]={cache_key,true,result,result?out:nav_position{}};
      return result;
    }
    auto checked_edge(point from,point to,nav_position* endpoint,float from_height=std::numeric_limits<float>::quiet_NaN()) -> bool {
      if(navigation_slow||distance(from,to)>350||guard_blocks(to)) return false;
      if(failed_edges.blocks(from,to,GetTickCount())) return false;
      // Cache only negative results briefly. Never reuse a successful/native
      // cell result across ticks or assume a dynamic obstacle stayed clear.
      if(recent_rejections.blocks(from,to,GetTickCount(),100,2.f)) {++rejection_cache_hits;return false;}
      nav_position player,a,b;if(!position(player)) return false;
      // 49A390 passes the live player +74 navigation position directly. Do
      // not rediscover a different floor/instance for the actor's own location.
      if(distance(from,outdoor_point(player.region,player.x,player.z))<1.f) a=player;
      else if(!resolve(from,std::isfinite(from_height)?from_height:player.y,a)) return false;
      if(!resolve(to,a.y,b)) return false;
      if(navigation_slow) return false;
      const auto started=GetTickCount();
      if(started-navigation_log_at>1000) {
        navigation_log_at=started;utils::log_msg("[map_navigation] collision query begin %04X %.1f,%.1f -> %04X %.1f,%.1f",a.region,a.x,a.z,b.region,b.x,b.z);
      }
      unsigned traversal_limit=collision_traversal_limit;
      const auto result=traced_native("collision CCB1B0 limit=32",&a,&b,[&]{return off::as_fn<int(__thiscall*)(void*,int,int,nav_position*,nav_position*,unsigned*,void*)>(0xCCB1B0)(nav,1,1,&a,&b,&traversal_limit,movement_actor());});
      if(GetTickCount()-started>50) {navigation_slow=true;utils::log_msg("[map_navigation] slow collision query: %u ms",GetTickCount()-started);}
      const auto delta=distance(outdoor_point(b.region,b.x,b.z),to);
      const bool clear=collision_result_clear(result)&&b.cell&&delta<5;
      if(clear) {if(endpoint) *endpoint=b;}else recent_rejections.add(from,to,GetTickCount());
      if(!clear&&started-rejection_log_at>250) {
        rejection_log_at=started;utils::log_msg("[map_navigation] collision rejected result=%08X endpoint_delta=%.1f",unsigned(result),delta);
      }
      return clear;
    }
    auto edge(point from,point to) -> bool {return checked_edge(from,to,nullptr);}
    auto planner_edge(point from,float from_y,point to,float& out_to_y) -> bool {
      nav_position end{};
      if(!checked_edge(from,to,&end,from_y)) return false;
      out_to_y=end.y;
      return true;
    }
    auto update_guides(point here) -> void {
      auto now=GetTickCount();
      if((planning&&!route_extension)||!active) return;
      if(!guide_extending&&(!guide_at||(guide_next>=guide_queue.size()+1&&now-guide_at>=600&&distance(here,guide_origin)>=50))) {
        guide_origin=here;guide_at=now;
        guide_path.assign(route.begin()+std::min(waypoint,route.size()),route.end());
        guide_extending=true;guide_extensions=0;
      }
      if(guide_extending&&now-guide_query_at>=50) {
        guide_query_at=now;
        auto frontier=guide_path.empty()?guide_origin:guide_path.back();
        const auto goal=leg_destination();const auto gap=distance(frontier,goal);
        bool done=gap<5||guide_extensions>=8||distance(guide_origin,frontier)>=guide_horizon;
        if(!done) {
          const auto step=std::min(300.f,gap);
          point next{frontier.x+(goal.x-frontier.x)*step/gap,frontier.z+(goal.z-frontier.z)*step/gap};
          ++guide_extensions;
          // Extend visuals only along freshly verified walkable segments.
          // One query per 50ms, independent of incremental movement planning.
          if(edge(frontier,next)) guide_path.push_back(next);else done=true;
        }
        if(done) {
          guide_extending=false;guide_next=0;guide_queue=guide_samples(guide_origin,guide_path,0);
          for(auto i=guide_queue.size();i<guides.size()&&i<guide_limit;++i) remove_guide(guides[i]);
          if(distance(here,leg_destination())>guide_horizon&&guides.size()>guide_limit) remove_guide(guides[guide_limit]);
        }
      }
      if(guides.size()>guide_limit&&guides[guide_limit].entity&&now-head_height_at>=250) {
        head_height_at=now;
        nav_position player,goal;float height=0;
        if(position(player)&&resolve(leg_destination(),player.y,goal)) {
          read(owner,0x2E0,height);lift_head(goal.y+std::clamp(height+20.f,30.f,500.f));
        }
      }
      if(guide_extending||guide_next>=guide_queue.size()+1||now-guide_move_at<16) return;
      guide_move_at=now;
      nav_position player;if(!position(player)) return;
      void* manager=nullptr;std::uint8_t closing=1;
      if(!read(reinterpret_cast<void*>(0x13BAE08),0,manager)||!read(manager,0x3C,closing)||closing) return;
      if(guide_manager&&guide_manager!=manager) {clear_guides(false);return;}
      guide_manager=manager;
      float character_height=0;read(owner,0x2E0,character_height);
      for(unsigned moved=0;moved<6&&guide_next<guide_queue.size()+1;) {
        const bool head=guide_next==guide_queue.size();
        guide_sample item=head?guide_sample{leg_destination(),0}:guide_queue[guide_next];
        if(head&&distance(here,leg_destination())>guide_horizon) {++guide_next;break;}
        nav_position pos{};
        if(!resolve(item.position,player.y,pos)) {++guide_next;continue;}
        // 6CEB90/6CF290 lift the head above the NPC's model height +20,
        // and require at least 30 units above its base. Use our character's
        // validated model height for a location without an NPC.
        pos.y+=head?(std::isfinite(character_height)?std::max(30.f,character_height+20.f):30.f):5.f;
        const auto slot=head?guide_limit:guide_next;
        if(slot<guides.size()) {
          auto& old=guides[slot];std::uint32_t id=0,vt=0;std::uint8_t removed=1;
          if(read(old.entity,0x30,id)&&id==old.id&&read(old.entity,0,vt)&&vt==old.vt&&read(old.entity,0x44,removed)&&!removed) {
            // Same relocation used by the native tutorial on every update.
            traced_native("guide move B45300",&pos,nullptr,[&]{off::as_fn<void(__thiscall*)(void*,const nav_position*)>(0xB45300)(static_cast<std::byte*>(old.entity)+0x774,&pos);});
            traced_native("guide yaw B25160",&pos,nullptr,[&]{off::as_fn<void(__thiscall*)(void*,float)>(0xB25160)(old.entity,item.yaw);});
            ++guide_next;++moved;continue;
          }
        }
        if(now-guide_spawn_at<40) break;
        guide_spawn_at=now;
        // C17000 is stdcall(resource string, 24-byte position, yaw), RET 0C.
        // Separate entities preserve all native quest-assistant state.
        msvc9::string resource(head?"res\\etc\\tuto_arrow_head.bsr":
          (guide_next==0?"res\\etc\\tuto_arrow_way.bsr":"res\\etc\\tuto_waypoint.bsr"));
        auto* entity=traced_native("guide create C17000",&pos,nullptr,[&]{return off::as_fn<void*(__stdcall*)(void*,const nav_position*,float)>(0xC17000)(resource.raw(),&pos,item.yaw);});
        guide_entity record;record.entity=entity;
        if(read(entity,0x30,record.id)&&read(entity,0,record.vt)) {
          if(slot<guides.size()) guides[slot]=record;else {guides.resize(slot+1);guides[slot]=record;}
        }
        ++guide_next;break;
      }
    }
    auto begin_plan(point start,bool recovery=false) -> void {
      guide_at=0;guide_extending=false;plan_origin=start;
      float start_y=0.f;
      if(nav_position cur{};position(cur)) {
        nav_position res{};
        start_y=distance(start,outdoor_point(cur.region,cur.x,cur.z))<1.f?cur.y:(resolve(start,cur.y,res)?res.y:cur.y);
      }
      planner.begin(start,leg_destination(),recovery?50.f:75.f,ferry_index>=0?100.f:0.f,!recovery,start_y);
      planning=true;route_extension=extension_failed=false;fine_search=recovery;wide_search=wide_attempted=!recovery;
      route_partial=false;frontier_probe={};
      issued=false;command_moving_seen=false;blend_probe_at=0;route.clear();waypoint=0;plan_at=plan_started=GetTickCount();
    }
    auto recover(point here,point target,const char* reason) -> void {
      failed_edges.add_stalled(here,target,GetTickCount());
      utils::log_msg("[map_navigation] recovery %u reason=%s from=%.1f,%.1f target=%.1f,%.1f",replans+1,reason,here.x,here.z,target.x,target.z);
      if(++replans>6) {cancel(L"Travel stopped: route blocked.");return;}
      if(actor_moving()) {
        nav_position cur;if(position(cur)) hold_position(cur);
      }
      // Keep a usable suffix only when the live actor can freshly reach a
      // later waypoint with corridor clearance. Never keep following the segment that just failed.
      if(waypoint+1<route.size()) {
        auto corridor_rejoin=[&](point a,point b){
          if(!edge(a,b)) return false;
          if(distance(a,b)<40.f) return true;
          const auto rays=corridor_rays(a,b,15.f);
          return edge(rays[0].first,rays[0].second)&&edge(rays[1].first,rays[1].second);
        };
        auto rejoin=route_lookahead(here,route,waypoint+1,corridor_rejoin,3);
        if(!rejoin.checked&&distance(here,route[rejoin.index])<350)
          rejoin.checked=corridor_rejoin(here,route[rejoin.index]);
        if(rejoin.checked) {
          waypoint=rejoin.index;issued=false;command_moving_seen=false;sample=here;progress_at=GetTickCount();
          utils::log_msg("[map_navigation] rejoining checked route suffix waypoint=%u",unsigned(waypoint));
          set_message(L"Rejoining route...");return;
        }
      }
      begin_plan(here,true);set_message(L"Finding another way around...");
    }
    auto extend_plan() -> void {
      // Retain the live movement target while planning from the frontier.
      // Prune passed points so long journeys do not accumulate a giant route.
      route.erase(route.begin(),route.begin()+std::min(waypoint,route.size()));waypoint=0;
      plan_origin=route.back();
      float start_y=route_end_y;
      if(nav_position res{};resolve(plan_origin,route_end_y,res)) start_y=res.y;
      else if(nav_position cur{};position(cur)) start_y=resolve(plan_origin,cur.y,res)?res.y:cur.y;
      planner.begin(plan_origin,leg_destination(),75.f,ferry_index>=0?100.f:0.f,true,start_y);
      planning=route_extension=true;fine_search=false;wide_search=wide_attempted=true;plan_at=plan_started=GetTickCount();
    }
    auto ferry_npc_uid(const ferry_link& ferry,point here,point& npc_position) -> std::uint32_t {
      // Bounded copies of the world GID tree only, while standing at a ferry.
      // Never traverse UI registries or call an arbitrary object's virtual API.
      std::uint32_t head=0;if(!read(reinterpret_cast<void*>(0x1199124),0,head)) return 0;
      registry_node root;if(!read(reinterpret_cast<void*>(head),0,root)||!root.isnil) return 0;
      std::array<std::uint32_t,64> stack{};unsigned count=0,visited=0;
      if(root.parent&&root.parent!=head) stack[count++]=root.parent;
      while(count&&visited++<2048) {
        auto address=stack[--count];registry_node node;
        if(!read(reinterpret_cast<void*>(address),0,node)) return 0;
        if(node.isnil) continue;
        auto* npc=reinterpret_cast<void*>(node.value);std::uint32_t ref=0;nav_position pos;
        if(node.key&&read(npc,0x2D4,ref)&&ref==ferry.npc_ref&&
           read(npc,0x74,pos)&&pos.cell&&!(pos.region&0x8000)&&distance(here,outdoor_point(pos.region,pos.x,pos.z))<800) {
          npc_position=outdoor_point(pos.region,pos.x,pos.z);return node.key;
        }
        for(auto child:{node.left,node.right}) if(child&&child!=head) {
          if(count==stack.size()) return 0;stack[count++]=child;
        }
      }
      return 0;
    }
    auto cross_ferry(nav_position current,point here) -> void {
      if(GetTickCount()-ferry_lookup_at<1000) return;ferry_lookup_at=GetTickCount();
      auto& ferry=transfer_links[ferry_index];
      if(owner->gold()<ferry.fee) {cancel(L"Not enough gold for transfer.");return;}
      point npc_position;auto uid=ferry_npc_uid(ferry,here,npc_position);
      if(!uid) {cancel(L"Transfer NPC is unavailable.");return;}
      if(distance(here,npc_position)>=150) {ferry.source=npc_position;begin_plan(here);return;}
      // Native 878EA0 selects the NPC (7045); 99C7A0 handles its B045
      // acknowledgement and establishes the NPC dialog/session. Do not issue
      // 705A just because geometry says that the NPC is nearby.
      if(npc_selection.uid!=uid) {
        npc_selection.begin(uid,GetTickCount());
        void* talk=traced_native("NPC dialog 883230",nullptr,nullptr,[&]{return off::as_fn<void*(__thiscall*)(void*)>(0x883230)(hud);});
        std::uint8_t visible=0;std::uint32_t selected=0;
        if(read(talk,0x61,visible)&&visible&&read(talk,0x7CC,selected)&&selected==uid) {
          npc_selection.accepted=true;npc_selection.accepted_at=GetTickCount();
          utils::log_msg("[map_navigation] using existing NPC session uid=%u",uid);
        } else {
          hold_position(current);
          set_message(L"Speaking to transfer NPC...");
          utils::log_msg("[map_navigation] NPC selection request uid=%u ref=%u",uid,ferry.npc_ref);
          traced_native("NPC select 878EA0",&current,nullptr,[&]{off::as_fn<void(__thiscall*)(void*,std::uint32_t)>(0x878EA0)(hud,uid);});
        }
        return;
      }
      if(npc_selection.rejected||npc_selection.timed_out(GetTickCount())) {
        utils::log_msg("[map_navigation] NPC session failed uid=%u rejected=%d error=%04X",uid,int(npc_selection.rejected),npc_selection.error);
        cancel(npc_selection.rejected?L"Transfer NPC refused interaction.":L"Transfer NPC did not respond.");return;
      }
      if(!npc_selection.ready(uid,GetTickCount())) return;
      void* game=nullptr;void* loading=nullptr;
      if(!read(reinterpret_cast<void*>(0x117E7B8),0,game)||!read(game,0x154,loading)||!loading) {cancel(L"Ferry is unavailable.");return;}
      // Movement was stopped before opening the NPC session. Do not inject
      // another movement command between accepted interaction and teleport.
      clear_guides();
      const auto player_id=world_uid(owner);
      auto character=character_identity(owner);
      if(!player_id||character.empty()) {
        utils::log_msg("[map_navigation] transfer identity unavailable player=%p uid=%u name_length=%u",owner,player_id,unsigned(character.size()));
        cancel(!player_id?L"Character identity unavailable.":L"Character name unavailable.");return;
      }
      transfer={};transfer.waiting=true;transfer.final=destination;transfer.landing=ferry.landing;transfer.origin=here;
      transfer.player_id=player_id;transfer.npc_uid=uid;transfer.gate=ferry.gate;transfer.sent=GetTickCount();transfer.character=std::move(character);planning=issued=false;
      transfer.source_map={map,map_uid,map_vtable,hud,owner,0,0};
      utils::log_msg("[map_navigation] ferry request NPC=%u ref=%u gate=%u player=%u",uid,ferry.npc_ref,ferry.gate,player_id);
      set_message(L"Using teleport...");
      // Retain only the value-only transfer record across loading. Remove UI
      // and scene entities while the current world is still valid.
      clear();
      // Native ferry dialog 7E241D -> 915A20, stdcall/RET 0C:
      // 705A payload u32 NPC UID, u8 type=2, u32 destination gate ID.
      traced_native("teleport 915A20",&current,nullptr,[&]{off::as_fn<void(__stdcall*)(std::uint32_t,unsigned,unsigned char)>(0x915A20)(uid,ferry.gate,2);});
    }
    auto click(cgwnd*,int id,void*) -> void {
      if(id==0x6A03) {cancel(L"Travel stopped.");return;}
      if(id==cif_builder::close_button_id) {if(active) cancel(nullptr);else hide_menu();return;}
      if(active&&!pending_valid) {cancel(L"Travel stopped.");return;}
      nav_position current;
      if(!pending_valid||!position(current)) {set_message(L"This destination is unavailable.");return;}
      if(sdk::macro::enabled(2)) {set_message(L"Stop Auto-Hunt before travelling.");return;}
      destination=pending;sample=outdoor_point(current.region,current.x,current.z);
      failed_edges.clear();recovery_origin=sample;
      transfer={};refresh_transfers();trip_transfers=transfer_route(sample,destination,transfer_links);
      ferry_index=trip_transfers.empty()?-1:trip_transfers.front();
      utils::log_msg("[map_navigation] route selected distance=%.1f m transfers=%u",distance(sample,destination)/10.f,unsigned(trip_transfers.size()));
      if(ferry_index>=0) {const auto& link=transfer_links[ferry_index];utils::log_msg("[map_navigation] first transfer ref=%u gate=%u approach=%.1f m",link.npc_ref,link.gate,distance(sample,link.source)/10.f);}
      if(!trip_transfers.empty()) trip_transfers.erase(trip_transfers.begin());
      navigation_slow=false;
      unloaded_retry_at=0;unloaded_retries=0;
      pending_valid=false;
      clear_guides();if(active||actor_moving()) hold_position(current);active=true;replans=0;progress_at=GetTickCount();begin_plan(sample);
      cif_builder::set_visible(stop,true);set_message(ferry_index>=0?L"Route via teleport.":L"Finding a route...");
    }
    auto map_click(int x,int y,point& out) -> bool {
      std::array<int,4> viewport{};std::array<float,2> origin{},scale{};unsigned map_id=0,type=0;
      int min_x=0,max_z=0,height=0;void* metadata=nullptr;
      if(!map||!map->is_visible()) return false;
      if(map_vtable==viewer_vtable) {
        // 6E5280: render panel publishes LTRB into controller+20.
        // 6FD470: viewer(+18) maps outdoor coords; 6FCD80 adds viewport
        // origin and integer-truncated pan. Invert that exact projection.
        void* controller=nullptr;std::uint32_t vt=0;std::uint8_t kind=0;
        std::array<float,2> pan{};cgwnd* panel=nullptr;std::uint32_t panel_vt=0;
        if(!read(map,0x7C0,panel)||!read(panel,0,panel_vt)||panel_vt!=0xFEEE0C||
           !read(reinterpret_cast<void*>(0x1179638),0,controller)||!read(controller,0,vt)||vt!=0xFEF7C4||
           !read(controller,0x20,viewport)||!read(controller,0x30,kind)||kind!=1||
           !read(controller,0x38,map_id)||map_id>=1000||!read(controller,0x80,pan)||
           !read(controller,0x78,scale)||!read(controller,0x68,min_x)||!read(controller,0x74,max_z)||
           !read(controller,0x34,metadata)||!read(metadata,0x50,height)) return false;
        return viewer_map_point(viewport,pan,scale,min_x,max_z,height,x,y,out);
      }
      if(!layout) return false;
      if(!read(map,layout->viewport,viewport)||
         !read(map,layout->origin,origin)||!read(map,layout->scale,scale)||!read(map,layout->map_id,map_id)||
         !read(map,layout->type,type)||type>1||map_id>=1000||!read(map,layout->min_x,min_x)||
         !read(map,layout->max_z,max_z)||!read(map,layout->metadata,metadata)||!read(metadata,0x54,height)) return false;
      if(viewport[2]<=0||viewport[3]<=0||x<viewport[0]+4||y<viewport[1]+4||
         x>=viewport[0]+viewport[2]-4||y>=viewport[1]+viewport[3]-4) return false;
      return native_map_point(origin[0],origin[1],scale[0],scale[1],min_x,max_z,height,x,y,out);
    }
    auto belongs_to_map(cgwnd* hit) -> bool {
      for(int depth=0;hit&&depth<16;++depth,hit=hit->get_parent()) if(hit==map) return true;
      return false;
    }
    auto window_input(core::event::window_input_context& input) -> void {
      const bool enabled=core::plugin::plugin_manager::get().is_plugin_enabled("map_navigation");
      if(input.message==WM_RBUTTONUP)
        utils::log_msg("[map_navigation] window right release (%d,%d) focused=%d enabled=%d",input.x,input.y,int(input.focused),int(enabled));
      if(!input.focused||!enabled) {right_click.reset();return;}
      if(input.message==WM_RBUTTONDOWN) {
        pressed_map=cursor_map(input.x,input.y,false);
        if(!pressed_map.window) pressed_map=observed;
        if(pressed_map.window&&std::abs(input.x-pressed_map.x)<5&&std::abs(input.y-pressed_map.y)<5)
          right_click.down(input.x,input.y);
        else right_click.reset();
      }
      else if(input.message==WM_RBUTTONUP) {
        auto recipient=cursor_map(input.x,input.y,true);
        right_click.up(input.x,input.y);released_map=pressed_map;release_time=GetTickCount();
        if(recipient.window!=pressed_map.window) {right_click.reset();released_map={};}
      }
    }
    auto create_controls() -> void {
      if(!map||context) return;
      // Stock caption, opaque body tile and com_windowclose.ddj chrome.
      // A separate panel/frame pair used the translucent panel tile and made
      // map artwork bleed through the text rows.
      menu=cif_builder::window(reinterpret_cast<cgwnd*>(hud),0x6A04,{20,80,260,174},L"Destination");
      cif_builder::set_draggable(menu,false);
      auto* close=cif_builder::find(menu,cif_builder::close_button_id);
      cif_builder::on_click(close,click);
      cif_builder::set_alignment(cif_builder::find(menu,cif_builder::caption_id),1,1);
      menu_distance=cif_builder::label(menu,0x6A05,{12,40,236,22},L"Distance: --");
      menu_eta=cif_builder::label(menu,0x6A06,{12,66,236,22},L"Est. Arrival: --");
      status=cif_builder::label(menu,0x6A02,{12,94,236,22},L"");
      context=cif_builder::button(menu,0x6A01,{12,136,236,26},L"Go to destination",click);
      stop=cif_builder::button(menu,0x6A03,{12,136,236,26},L"Stop",click);
      map_marker=cif_builder::image(map,0x6A0A,{0,0,32,32},"interface\\worldmap\\wmap_sign_location.ddj");
      cif_builder::set_enabled(map_marker,false);
      for(auto* control:{menu,status,stop,map_marker}) cif_builder::set_visible(control,false);
      cif_builder::set_enabled(status,false);
      cif_builder::set_enabled(menu_distance,false);cif_builder::set_enabled(menu_eta,false);
    }
    auto update_estimate() -> void {
      nav_position pos;if(!position(pos)) return;
      const auto here=outdoor_point(pos.region,pos.x,pos.z);auto now=GetTickCount();
      if(!speed_time) {speed_time=now;speed_position=here;}
      if(now-speed_time>=1000) {
        float velocity=distance(here,speed_position)*1000.f/float(now-speed_time);
        if(velocity>1&&velocity<2000) measured_speed=measured_speed?measured_speed*.7f+velocity*.3f:velocity;
        speed_position=here;speed_time=now;
      }
      if(!menu||!menu->is_visible()) return;
      float units=distance(here,pending_valid?pending:destination);wchar_t text[96]{};
      const int shown_ferry=pending_valid?(preview_transfers.empty()?-1:preview_transfers.front()):ferry_index;
      if(shown_ferry>=0) {
        const auto& ferry=transfer_links[shown_ferry];
        units=distance(here,ferry.source)+distance(ferry.landing,pending_valid?pending:destination);
      }
      if(active&&!pending_valid&&shown_ferry<0&&!planning&&waypoint<route.size()) {
        units=distance(here,route[waypoint]);
        for(auto i=waypoint+1;i<route.size();++i) units+=distance(route[i-1],route[i]);
        units+=distance(route.back(),destination);
      }
      cif_builder::set_visible(context,!active||pending_valid);
      cif_builder::set_enabled(context,pending_valid);
      cif_builder::set_visible(stop,active);
      cif_builder::set_bounds(context,{12,136,active?140:236,26});
      cif_builder::set_bounds(stop,{active&&pending_valid?164:12,136,active&&pending_valid?84:236,26});
      swprintf_s(text,L"Distance: %.0f m",units/10.f);cif_builder::set_text(menu_distance,text);
      if(transfer.waiting||shown_ferry>=0) wcscpy_s(text,L"Est. Arrival: via teleport");
      else if(active&&planning&&!route_extension) wcscpy_s(text,L"Est. Arrival: finding route...");
      else if(active&&now-progress_at>1500) wcscpy_s(text,L"Est. Arrival: paused");
      else if(measured_speed>1) {
        const auto seconds=unsigned(std::ceil(units/measured_speed));
        swprintf_s(text,L"Est. Arrival: ~%um %us",seconds/60,seconds%60);
      } else wcscpy_s(text,L"Est. Arrival: --");
      cif_builder::set_text(menu_eta,text);
    }
    auto update_map_marker() -> void {
      if(!map_marker) return;
      cif_builder::set_visible(map_marker,false);
      if(!map||!map->is_visible()||(!pending_valid&&!active)) return;
      // Invert the existing read-only projection using two adjacent pixels.
      // This keeps the chosen world point attached to map pan/resize changes.
      auto bounds=map->get_bounds();int cx=bounds.x+bounds.w/2,cy=bounds.y+bounds.h/2;
      point origin,diagonal;
      if(!map_click(cx,cy,origin)||!map_click(cx+1,cy+1,diagonal)) return;
      float sx=diagonal.x-origin.x,sz=diagonal.z-origin.z;
      if(!std::isfinite(sx)||!std::isfinite(sz)||std::abs(sx)<.001f||std::abs(sz)<.001f) return;
      auto target=pending_valid?pending:destination;
      float px=cx+(target.x-origin.x)/sx,py=cy+(target.z-origin.z)/sz;
      if(!std::isfinite(px)||!std::isfinite(py)||px<bounds.x||px>=bounds.x+bounds.w||py<bounds.y||py>=bounds.y+bounds.h) return;
      point verified;if(!map_click(int(px),int(py),verified)) return;
      cif_builder::set_bounds(map_marker,{int(px)-bounds.x-16,int(py)-bounds.y-16,32,32});
      // wmap_sign_location is a horizontal twelve-frame animation strip.
      const auto frame=(GetTickCount()/80)%12;
      cif_builder::set_image_uv(map_marker,float(frame)/12.f,0,float(frame+1)/12.f,1);
      cif_builder::set_visible(map_marker,true);
    }
    auto travel() -> void {
      if(!active) return;
      if(navigation_slow) {cancel(L"Navigation busy; travel stopped.");return;}
      nav_position current;if(!position(current)) {cancel(L"Travel ended: character unavailable.",false);return;}
      if(sdk::macro::enabled(2)) {cancel(L"Travel stopped: Auto-Hunt enabled.");return;}
      point here=outdoor_point(current.region,current.x,current.z);DWORD now=GetTickCount();
      refresh_guards(now);
      if(distance(here,recovery_origin)>=80) {recovery_origin=here;replans=0;}
      if(ferry_index>=0&&distance(here,leg_destination())<150) {cross_ferry(current,here);return;}
      if(distance(here,leg_destination())<25) {cancel(L"Destination reached.",false);return;}
      if(distance(here,sample)>=15) {sample=here;progress_at=now;}
      else if((!planning||route_extension)&&now-progress_at>10000) {cancel(L"Travel stopped: no progress.");return;}
      if(!planning&&route.empty()&&unloaded_retry_at) {
        progress_at=now;
        if(now-unloaded_retry_at<350) return;
        unloaded_retry_at=0;begin_plan(here);
      }
      if(planning) {
        // Run a bounded high-resolution query slice every tick using an
        // intra-slice cell cache whose scope ends before this function returns.
        {
          slice_cache_scope cache;
          const unsigned budget=route_extension?24u:64u;
          const std::uint64_t deadline_us=route_extension?1000ULL:2200ULL;
          const auto slice_start=qpc_us();
          planner.step_queries_3d(planner_edge,budget,[&]{return !navigation_slow&&(qpc_us()-slice_start)<deadline_us;},is_region_loaded);
        }
        if(planner.done()) {
          utils::log_msg("[map_navigation] plan complete fine=%d wide=%d extension=%d success=%d partial=%d refine=%d nodes=%u queries=%u elapsed=%u open_comparisons=%u cached_rejections=%u",int(fine_search),int(wide_search),int(route_extension),int(planner.successful()),int(planner.partial()),int(planner.requested_refinement()),planner.expansions(),planner.query_count(),unsigned(GetTickCount()-plan_started),planner.open_comparisons(),rejection_cache_hits);
          const bool continuation=route_extension;
          if(!planner.successful()&&!planner.resource_limited()&&!fine_search&&!continuation&&planner.expansions()<2048) {
            fine_search=true;wide_search=false;
            nav_position res{};
            const float start_y=distance(plan_origin,here)<1.f?current.y:(resolve(plan_origin,current.y,res)?res.y:current.y);
            planner.begin(plan_origin,leg_destination(),50.f,ferry_index>=0?100.f:0.f,false,start_y);
            return;
          }
          planning=route_extension=false;
          if(!planner.successful()) {
            if(continuation) extension_failed=true; // Finish the existing route, then search from the actual position.
            else if(planner.touched_unloaded()&&unloaded_retries<8) {
              ++unloaded_retries;unloaded_retry_at=now;
              set_message(L"Waiting for map region data...");
              return;
            } else {
              cancel(planner.resource_limited()?L"Route search limit reached.":L"No reachable route in loaded navigation data.");return;
            }
          } else if(continuation) {
            const auto& tail=planner.path();
            if(tail.empty()||distance(route.back(),tail.back())<5.f) {
              extension_failed=true;
            } else {
              route.insert(route.end(),tail.begin(),tail.end());
              route_partial=planner.partial();frontier_probe=planner.blocked_frontier();
              route_end_y=planner.endpoint_height();unloaded_retries=0;guide_at=0;
            }
          } else {
            route=planner.path();route_partial=planner.partial();frontier_probe=planner.blocked_frontier();
            route_end_y=planner.endpoint_height();unloaded_retries=0;
            waypoint=0;issued=false;command_moving_seen=false;sample=here;progress_at=now;
            set_message(L"Travelling to destination...");
          }
        }
        if(planning&&!route_extension) return;
      }
      if(waypoint>=route.size()) {if(!planning) begin_plan(here);return;}
      if(!planning&&!extension_failed&&distance(route.back(),leg_destination())>=(ferry_index>=0?125.f:25.f)&&
         (!route_partial||is_region_loaded(frontier_probe))&&
         distance(here,route.back())<=std::clamp(measured_speed*2.5f,900.f,1800.f)) extend_plan();
      // Blend across intermediate waypoints only after verifying turn clearance
      // so the server smoothly chains moves without clipping gate/wall corners.
      nav_position blended_next{};bool have_blended_next=false;
      for(unsigned advanced=0;advanced<2&&waypoint<route.size();++advanced) {
        const auto wp=route[waypoint];
        const float dist_wp=distance(here,wp);
        bool in_blend=false;
        float cos_turn=1.f;
        if(waypoint+1<route.size()) {
          const auto seg_origin=issued?issued_origin:here;
          const float seg_len=distance(seg_origin,wp);
          const auto next_wp=route[waypoint+1];
          const float len1=distance(seg_origin,wp),len2=distance(wp,next_wp);
          if(len1>=1.f&&len2>=1.f) {
            cos_turn=((wp.x-seg_origin.x)*(next_wp.x-wp.x)+(wp.z-seg_origin.z)*(next_wp.z-wp.z))/(len1*len2);
          }
          float blend=std::clamp(measured_speed*0.45f,45.f,95.f);
          if(cos_turn<0.75f) blend=std::min(blend,45.f);
          if(issued&&seg_len>1.f) blend=std::min(blend,std::max(28.f,seg_len*0.45f));
          in_blend=dist_wp<blend||(issued&&distance(wp,issued_target)<1.f&&passed_waypoint(here,issued_origin,wp,45.f));
        } else {
          in_blend=dist_wp<25.f;
        }
        if(!in_blend) break;
        if(waypoint+1==route.size()) {++waypoint;issued=false;command_moving_seen=false;break;}
        if(dist_wp>=28.f&&now-blend_probe_at<120) break;
        blend_probe_at=now;
        nav_position cand{};
        bool ok=checked_edge(here,route[waypoint+1],&cand);
        if(ok&&cos_turn<0.92f&&dist_wp>=28.f&&distance(here,route[waypoint+1])>=40.f) {
          const auto rays=corridor_rays(here,route[waypoint+1],15.f);
          ok=edge(rays[0].first,rays[0].second)&&edge(rays[1].first,rays[1].second);
        }
        if(!ok) {
          if(dist_wp<8.f) {++waypoint;issued=false;command_moving_seen=false;}
          break;
        }
        ++waypoint;issued=false;command_moving_seen=false;
        blended_next=cand;have_blended_next=true;
      }
      if(waypoint>=route.size()) {if(!planning) begin_plan(here);return;}
      const bool moving_now=actor_moving();
      if(issued&&now-command_at>=120&&moving_now) command_moving_seen=true;
      if(issued&&!command_stalled(now,command_at,progress_at,moving_now,command_moving_seen)) return;
      if(issued) {
        if(waypoint<route.size()&&distance(here,route[waypoint])<8.f) {
          // 0x7021 truncates target X/Z to integers, so arriving within a couple
          // of units already reached this waypoint even after the actor stops.
          ++waypoint;issued=false;command_moving_seen=false;
        } else if(command_moving_seen&&!moving_now&&waypoint+1<route.size()&&distance(here,route[waypoint])<32.f) {
          nav_position cand{};
          if(checked_edge(here,route[waypoint+1],&cand)) {
            ++waypoint;issued=false;command_moving_seen=false;
            blended_next=cand;have_blended_next=true;
          }
        }
        if(issued) {
          // Remember the actual failed command, including a partially travelled
          // approach, so recovery cannot immediately resend the same segment.
          failed_edges.add(issued_origin,issued_target,now);
          recover(here,issued_target,(command_moving_seen&&!moving_now)?"stopped short of waypoint":"no movement progress");
          return;
        }
      }
      if(waypoint>=route.size()) {if(!planning) begin_plan(here);return;}
      nav_position next=blended_next;bool ready=have_blended_next;
      if(!ready) {
        if(waypoint+1<route.size()) {
          auto corridor_command_edge=[&](point a,point b){
            nav_position cand{};
            if(!checked_edge(a,b,&cand)) return false;
            const float len=distance(a,b);
            bool straight=len<40.f;
            if(!straight) {
              std::size_t match=waypoint;
              while(match<route.size()&&distance(route[match],b)>0.1f) ++match;
              straight=match<route.size()&&collinear_span(a,route,waypoint,match);
            }
            if(!straight) {
              const auto rays=corridor_rays(a,b,15.f);
              if(!edge(rays[0].first,rays[0].second)||!edge(rays[1].first,rays[1].second)) return false;
            }
            next=cand;
            return true;
          };
          auto lookahead=route_lookahead(here,route,waypoint,corridor_command_edge,3);
          waypoint=lookahead.index;
          ready=lookahead.checked;
        }
        if(!ready&&!checked_edge(here,route[waypoint],&next)) {
          recover(here,route[waypoint],"native collision rejection");return;
        }
      }
      auto target=route[waypoint];
      if(!send(next)) {recover(here,target,"movement command rejected");return;}
      issued=true;command_moving_seen=false;command_at=now;issued_origin=here;issued_target=target;
    }
    auto tick() -> void {
      if(transfer.waiting) {
        const auto elapsed=GetTickCount()-transfer.sent;
        // Sample only after native HUD readiness; never dereference the old
        // source actor across a loading cycle.
        const bool ready=cg_interface::is_ingame_hud_ready();transfer.arrival.observe_ready(ready);
        auto* player=ready?cic_player::local():nullptr;nav_position arrived{};
        const bool landing_ready=player&&read(player,0x74,arrived)&&arrived.cell&&!(arrived.region&0x8000)&&
          transfer.arrival.arrived(transfer.origin,transfer.landing,outdoor_point(arrived.region,arrived.x,arrived.z),ready);
        // Do not let an uncorrelated B05A refusal discard a completed short
        // transfer. Check settled landing evidence before making it terminal.
        if((transfer.rejected&&!landing_ready&&transfer.arrival.refusal_final(elapsed))||elapsed>45000||(GetAsyncKeyState(VK_ESCAPE)&0x8000)||
           !core::plugin::plugin_manager::get().is_plugin_enabled("map_navigation")) {
          utils::log_msg("[map_navigation] transfer ended rejected=%d error=%04X elapsed=%u",int(transfer.rejected),transfer.error,unsigned(GetTickCount()-transfer.sent));
          auto failed=std::move(transfer);transfer={};trip_transfers.clear();
          // A refusal did not change worlds. Restore the destination/error
          // pane only when its exact original native map and HUD still exist.
          const auto& previous=failed.source_map;std::uint32_t id=0,vt=0;
          if(failed.rejected&&cg_interface::is_ingame_hud_ready()&&previous.hud==cg_interface::get()&&previous.player==cic_player::local()&&
             read(previous.window,0x2C,id)&&id==previous.uid&&read(previous.window,0,vt)&&vt==previous.vtable) {
            map=previous.window;map_uid=id;map_vtable=vt;layout=layout_for(vt);hud=previous.hud;owner=previous.player;
            read(reinterpret_cast<void*>(0x13B7390),0,nav);pending=destination=failed.final;pending_valid=true;
            create_controls();wchar_t text[80]{};swprintf_s(text,L"Teleport refused (0x%04X).",failed.error);set_message(text);
            cif_builder::set_visible(menu,true);
          }
          return;
        }
        // No object/navigation/UI calls until the native in-game HUD is ready.
        if(!ready) {transfer.ready_at=0;return;}
        if(!read(player,0x74,arrived)||!arrived.cell||(arrived.region&0x8000)) return;
        auto here=outdoor_point(arrived.region,arrived.x,arrived.z);
        if(!landing_ready) {
          transfer.ready_at=0;
          if(elapsed-transfer.diagnostic_at>=1000) {
            transfer.diagnostic_at=elapsed;
            utils::log_msg("[map_navigation] transfer awaiting landing npc=%u gate=%u moved=%.1f landing_gap=%.1f rejected=%d elapsed=%u",transfer.npc_uid,transfer.gate,distance(transfer.origin,here),distance(transfer.landing,here),int(transfer.rejected),unsigned(elapsed));
          }
          return;
        }
        if(!transfer.ready_at) transfer.ready_at=GetTickCount();
        if(GetTickCount()-transfer.ready_at<300) return; // Let native post-load activation finish.
        const auto uid=world_uid(player);if(!uid) return;
        const auto character=character_identity(player);if(character.empty()) return;
        if(character!=transfer.character) {
          utils::log_msg("[map_navigation] transfer cancelled: character changed");transfer={};trip_transfers.clear();return;
        }
        utils::log_msg("[map_navigation] landing confirmed uid=%u previous_uid=%u remaining_transfers=%u gate=%u response_rejected=%d",uid,transfer.player_id,unsigned(trip_transfers.size()),transfer.gate,int(transfer.rejected));
        destination=transfer.final;transfer={};ferry_index=trip_transfers.empty()?-1:trip_transfers.front();
        if(!trip_transfers.empty()) trip_transfers.erase(trip_transfers.begin());
        navigation_slow=false;
        unloaded_retry_at=0;unloaded_retries=0;
        hud=cg_interface::get();owner=player;read(reinterpret_cast<void*>(0x13B7390),0,nav);
        active=true;sample=recovery_origin=here;progress_at=GetTickCount();replans=0;begin_plan(here);
        utils::log_msg("[map_navigation] transfer continuation: next=%d final=%.1f,%.1f",ferry_index,destination.x,destination.z);
      }
      // No discovery or native UI calls during startup/loading. A map must first
      // identify itself by receiving input through its actual native handler.
      if(!map&&!active&&!right_click.pending()) return;
      if(!map&&!active&&!released_map.window) {
        if(GetTickCount()-release_time>500) right_click.reset();
        return;
      }
      auto* current_hud=cg_interface::get();auto* current_player=cic_player::local();
      void* current_nav=nullptr;utils::memory::safe_read_bytes(reinterpret_cast<void*>(0x13B7390),&current_nav,sizeof(current_nav));
      if(!cg_interface::is_ingame_hud_ready()||!current_player||
         !core::plugin::plugin_manager::get().is_plugin_enabled("map_navigation")) {
        if(active&&cg_interface::is_ingame_hud_ready()) cancel(nullptr);clear(false);return;
      }
      if((hud&&hud!=current_hud)||(owner&&owner!=current_player)||(nav&&nav!=current_nav)) {clear(false);return;}
      if(active&&!map) {
        // Reattach a reopened map after ferry loading using only the cached
        // native input recipient. No registry or UI discovery is involved.
        POINT mouse{};auto window=render::render_system::get().game_hwnd();
        if(window&&GetCursorPos(&mouse)&&ScreenToClient(window,&mouse)) {
          auto recipient=cursor_map(mouse.x,mouse.y,false);
          if(recipient.window&&recipient.hud==current_hud&&recipient.player==current_player) {
            map=recipient.window;map_uid=recipient.uid;map_vtable=recipient.vtable;layout=layout_for(map_vtable);
            create_controls();set_message((planning&&!route_extension)?L"Finding a route...":L"Travelling...");
          }
        }
      }
      if(right_click.pending()) {
        std::uint32_t uid=0,vt=0;
        auto recipient=released_map;
        const bool valid=recipient.window&&recipient.hud==current_hud&&recipient.player==current_player&&
          read(recipient.window,0x2C,uid)&&uid==recipient.uid&&read(recipient.window,0,vt)&&
          vt==recipient.vtable&&supported_map(vt);
        if(valid) {
          if(map!=recipient.window) {
            const bool resume=active;auto final=destination;int ferry=ferry_index;
            auto queued=right_click;clear();right_click=queued;observed=released_map=recipient;
            active=resume;destination=final;ferry_index=ferry;
            map=recipient.window;layout=layout_for(vt);map_uid=uid;map_vtable=vt;
            utils::log_msg("[map_navigation] native recipient=%p uid=%u vtable=%08X",map,uid,vt);
          }
          hud=current_hud;owner=current_player;nav=current_nav;
          if(active&&route.empty()) {nav_position current;if(position(current)) begin_plan(outdoor_point(current.region,current.x,current.z));}
        } else if(GetTickCount()-release_time>500) {
          right_click.reset();utils::log_msg("[map_navigation] right click had no matching native map recipient");
        }
      }
      if(!map) {
        travel();nav_position current;if(active&&position(current)) update_guides(outdoor_point(current.region,current.x,current.z));
        return;
      }
      std::uint32_t uid=0,vt=0;
      if(!read(map,0x2C,uid)||uid!=map_uid||!read(map,0,vt)||vt!=map_vtable) {clear(false);return;}
      const bool left=(GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0;
      HWND window=render::render_system::get().game_hwnd();
      POINT cursor{};bool focus=window&&GetForegroundWindow()==window&&GetCursorPos(&cursor)&&ScreenToClient(window,&cursor);
      if(focus) {
        click_point release;
        if(released_map.window==map&&right_click.take(release)) {
          create_controls();pending_valid=map_click(release.x,release.y,pending);
          utils::log_msg("[map_navigation] native right release (%d,%d): map=%p destination=%d controls=%p",
            release.x,release.y,map,int(pending_valid),context);
          if(pending_valid&&context) {
            if(!active) refresh_transfers();
            nav_position current;preview_transfers=position(current)?transfer_route(outdoor_point(current.region,current.x,current.z),pending,transfer_links):std::vector<int>{};
            set_message(active?L"New destination selected.":L"Choose Go to begin.");
            cif_builder::set_visible(menu,true);
          } else set_message(L"This map location is unavailable.");
        }
        if(!active&&left&&!left_down&&menu&&menu->is_visible()&&!menu->is_hit_test_contains(cursor.x,cursor.y)) hide_menu();
        if(active&&(GetAsyncKeyState(VK_ESCAPE)&0x8000)) cancel(L"Travel cancelled.");
        if(active&&((left&&!left_down&&!belongs_to_map(cgwnd::get_interface_under_cursor())&&
            !(menu&&menu->is_visible()&&menu->is_hit_test_contains(cursor.x,cursor.y)))||
            (GetAsyncKeyState('W')&0x8000)||
            (GetAsyncKeyState('A')&0x8000)||(GetAsyncKeyState('S')&0x8000)||(GetAsyncKeyState('D')&0x8000))) cancel(L"Travel cancelled.",false);
      } else right_click.reset();
      left_down=left;
      if(map&&map->is_visible()) {
        if(menu&&(active||pending_valid||!message.empty())) {
          auto bounds=map->get_bounds();auto parent=reinterpret_cast<cgwnd*>(hud)->get_bounds();RECT screen{};
          GetClientRect(window,&screen);
          int x=bounds.x+bounds.w+8;
          if(x+260>screen.right) x=std::max(0,bounds.x-268);
          int y=std::clamp(bounds.y,0,std::max(0,int(screen.bottom)-174));
          cif_builder::set_bounds(menu,{x-parent.x,y-parent.y,260,174});cif_builder::set_visible(menu,true);
        }
      } else {cif_builder::set_visible(menu,false);cif_builder::set_visible(map_marker,false);if(!active) pending_valid=false;}
      travel();
      update_estimate();
      update_map_marker();
      nav_position current;if(active&&position(current)) update_guides(outdoor_point(current.region,current.x,current.z));
    }
    auto initialize() -> void {
      navigation_trace=CreateFileA("ext_client.navigation.trace.log",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
      ADD_EVENT(EVENT_ON_TICK,tick);
      ADD_EVENT(EVENT_ON_WINDOW_INPUT,window_input);
      ADD_EVENT(EVENT_ON_SET_CHILD_PROCESS,[](core::event::set_child_process_context&){clear(false);});
      ADD_EVENT(EVENT_ON_PACKET,[](core::event::packet_context& packet) {
        if(packet.blocked||packet.direction!=packet_direction::server_to_client) return;
        if(packet.opcode==0xB045&&npc_selection.uid) {
          auto bytes=packet.cmsg_msg?packet.cmsg_msg->extract_payload(5):
            packet.stream_msg?packet.stream_msg->extract_payload(5):std::vector<std::uint8_t>{};
          npc_selection.observe(bytes.data(),bytes.size(),GetTickCount());
          utils::log_msg("[map_navigation] NPC selection response uid=%u accepted=%d rejected=%d error=%04X",npc_selection.uid,int(npc_selection.accepted),int(npc_selection.rejected),npc_selection.error);
          return;
        }
        if(!transfer.waiting) return;
        // 97B100 handles 34B5 and calls 979500 to reset the world. Observe it
        // without consuming or duplicating the native handshake.
        if(packet.opcode==0x34B5) {transfer.ready_at=0;transfer.arrival.observe_reset();utils::log_msg("[map_navigation] transfer world reset observed");return;}
        if(packet.opcode!=0xB05A) return;
        auto bytes=packet.cmsg_msg?packet.cmsg_msg->extract_payload(3):
          packet.stream_msg?packet.stream_msg->extract_payload(3):std::vector<std::uint8_t>{};
        if(bytes.size()>=3&&bytes[0]==2) {transfer.rejected=true;transfer.error=unsigned(bytes[1])|(unsigned(bytes[2])<<8);}
        utils::log_msg("[map_navigation] transfer response npc=%u gate=%u bytes=%u status=%u error=%04X elapsed=%u",transfer.npc_uid,transfer.gate,unsigned(bytes.size()),bytes.empty()?0u:unsigned(bytes[0]),transfer.error,unsigned(GetTickCount()-transfer.sent));
      });
      ADD_EVENT(EVENT_ON_SHUTDOWN,[]{transfer={};clear_guides();clear(false);if(navigation_trace!=INVALID_HANDLE_VALUE) {CloseHandle(navigation_trace);navigation_trace=INVALID_HANDLE_VALUE;}});
      REGISTER_PLUGIN("map_navigation","Map Navigation");
      utils::log_msg("[map_navigation] input ready: classic, CNIF and WorldMapView cursor recipients");
    }
    PLUGIN_INIT(initialize);
  }
  auto install_input_hooks() -> bool {
    return input_hooks.install_all(classic_input,0x77AE80,classic_mouse,"map_navigation","classic map input",
      current_input,0x6C60D0,current_mouse,"map_navigation","current map input");
  }
  auto uninstall_input_hooks() -> bool {return input_hooks.uninstall();}
}
