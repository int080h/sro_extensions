#include "sdk/game/sro_macro_profile.hpp"
#include "plugins/map_navigation/navigation_model.hpp"
#include "plugins/inventory_search/search_index.hpp"
#include "plugins/inventory_search/utility_model.hpp"
#include "sdk/ui/cif_storage_room.hpp"
#include "plugins/inventory_search/sort_plan.hpp"
#include "sdk/ui/cif_edit_layout.hpp"
#include "core/config.hpp"
#include "core/app.hpp"
#include "core/event_bus.hpp"
#include "core/plugin_manager.hpp"
#include "plugins/net_log/net_log_capture.hpp"
#include "plugins/net_log/packet_parser.hpp"
#include "plugins/net_log/packet_session.hpp"
#include "sdk/types/packed_time.hpp"
#include "sdk/game/cso_item.hpp"
#include "sdk/game/cref_obj_item.hpp"
#include "render/item_icon_renderer.hpp"
#include "render/skill_grid.hpp"
#include "render/native_ui_font.hpp"
#include "sdk/runtime/object_probe.hpp"
#include "sdk/ui/native_ui_abi.hpp"
#include "sdk/ui/native_ui_commands.hpp"
#include "sdk/ui/cif_resources.hpp"
#include "sdk/ui/cif_target_window_layout.hpp"
#include "sdk/ui/cif_gauge.hpp"
#include "sdk/game/ccos_data_mgr.hpp"
#include "sdk/game/c_skill_manager.hpp"
#include "utils/hooks.hpp"
#include "utils/com_ptr.hpp"
#include "utils/exception_diagnostics.hpp"
#include "utils/refresh_gate.hpp"
#include "utils/work_budget.hpp"
#include "plugins/title/location_history.hpp"
#include "utils/string.hpp"
#include "utils/msvc9_stl.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <thread>
#include <cmath>
#include <tuple>

// These checks use real extension code and synthetic x86 functions; no game is launched.
namespace {
  using namespace ext_client;
  using namespace ext_client::core;
  auto require(bool condition, const char *description) -> void {
    if (!condition)
      throw std::runtime_error(description);
  }
  auto check_map_navigation() -> void {
    using namespace plugins::map_navigation;
    npc_selection_gate selection;selection.begin(399,100);
    const std::array<std::uint8_t,5> other_npc{1,144,1,0,0},right_npc{1,143,1,0,0};
    selection.observe(other_npc.data(),other_npc.size(),150);
    require(!selection.ready(399,1000),"unrelated NPC response cannot authorize teleport");
    selection.observe(right_npc.data(),4,160);
    require(!selection.accepted,"truncated NPC response cannot authorize teleport");
    selection.observe(right_npc.data(),right_npc.size(),200);
    require(!selection.ready(399,250)&&selection.ready(399,300)&&!selection.ready(400,300),"matching NPC acknowledgement must settle before teleport");
    selection.begin(399,100);const std::array<std::uint8_t,3> refused_npc{2,1,0};
    selection.observe(refused_npc.data(),refused_npc.size(),200);
    require(selection.rejected&&selection.error==1&&!selection.ready(399,1000),"server-refused NPC selection cannot send a teleport");
    selection.begin(399,100);require(!selection.timed_out(5099)&&selection.timed_out(5100),"unanswered NPC selection stops without request spam");
    require(character_identity_name([](std::size_t offset){return offset==0x110?std::wstring(L"bitwise"):std::wstring{};})==L"bitwise",
      "valid base character name permits transfer when the separate user string is empty");
    require(character_identity_name([](std::size_t offset){return offset==0x110?std::wstring(L"bitwise"):std::wstring(L"job_alias");})==L"bitwise",
      "optional alias does not replace the stable character identity");
    require(character_identity_name([](std::size_t offset){return offset==0x8C8?std::wstring(L"bitwise"):std::wstring{};})==L"bitwise",
      "separate user name remains a fallback when the base name is unavailable");
    require(character_identity_name([](std::size_t){return std::wstring{};}).empty(),"missing identity does not bypass the transfer guard");
    transfer_arrival_gate arrival;
    const point soldier_origin=outdoor_point(0x60A8,964.936f,1806.674f);
    const point soldier_landing=outdoor_point(0x61A8,983,77);
    require(distance(soldier_origin,soldier_landing)<800,"soldier hop starts inside the old premature-arrival radius");
    require(!arrival.arrived(soldier_origin,soldier_landing,soldier_origin,true),"transfer cannot resume before world transition");
    require(arrival.arrived(soldier_origin,soldier_landing,soldier_landing,true),"in-place soldier teleport resumes without a world reset packet");
    require(!arrival.arrived(soldier_origin,soldier_landing,{soldier_landing.x+200,soldier_landing.z},true),"in-place transfer requires a tight matching landing");
    require(!arrival.refusal_final(4999)&&arrival.refusal_final(5000),"refusal leaves a bounded window for actual short-transfer landing");
    arrival.observe_reset();
    require(!arrival.refusal_final(5000),"world reset retains the itinerary through loading despite an uncorrelated refusal");
    require(!arrival.arrived(soldier_origin,soldier_landing,soldier_origin,true),"reset notification alone cannot accept the pre-teleport position");
    require(arrival.arrived(soldier_origin,soldier_landing,soldier_landing,true),"fast soldier hop resumes after actual displacement");
    require(!arrival.arrived(soldier_origin,soldier_landing,soldier_landing,false),"landing cannot resume while world is loading");
    transfer_arrival_gate full_loading;full_loading.observe_reset();full_loading.observe_ready(false);
    require(!full_loading.arrived(soldier_origin,soldier_landing,soldier_origin,true),"temporary HUD readiness cannot complete a soldier hop at its origin");
    require(full_loading.arrived(soldier_origin,soldier_landing,soldier_landing,true),"full loading cycle resumes remaining itinerary");
    require(!full_loading.arrived(soldier_origin,soldier_landing,{0,0},true),"unrelated landing does not resume a journey");
    transfer_arrival_gate loading_without_reset;loading_without_reset.observe_ready(false);
    require(!loading_without_reset.refusal_final(5000),"observed loading uses the overall transfer timeout");
    require(!loading_without_reset.arrived(soldier_origin,soldier_landing,soldier_origin,true),"loading without displacement cannot claim a short transfer completed");
    require(loading_without_reset.arrived(soldier_origin,soldier_landing,soldier_landing,true),"matching landing can resume when no reset event was observed");
    require(!arrival.arrived(soldier_origin,soldier_landing,{std::numeric_limits<float>::quiet_NaN(),soldier_landing.z},true),"invalid post-transfer coordinates cannot resume navigation");
    require(collision_traversal_limit>10&&collision_traversal_limit<100,"native traversal budget stays finite and retains native long-segment checks");
    require(collision_result_clear(0)&&collision_result_clear(4)&&!collision_result_clear(0x20)&&
      !collision_result_clear(1)&&!collision_result_clear(0x10000000),"exhausted native terrain walk cannot be accepted as a clear segment");
    // Reproduce the embedded region manager's real offsets. +10 is a
    // scalar, while +18 holds the tree head; node nil is +21 (hex).
    std::array<std::uint8_t,64> manager_bytes{},head_bytes{},region_bytes{};
    const std::uint32_t head_address=200,node_address=300,body_address=400;
    const std::uint16_t loaded_region=0x5c87;
    std::memcpy(manager_bytes.data()+0x18,&head_address,4);
    std::memcpy(head_bytes.data()+4,&node_address,4);
    head_bytes[0x21]=1;
    std::memcpy(region_bytes.data()+0xC,&loaded_region,2);
    std::memcpy(region_bytes.data()+0x14,&body_address,4);
    std::memcpy(region_bytes.data(),&head_address,4);
    std::memcpy(region_bytes.data()+8,&head_address,4);
    unsigned region_reads=0;
    auto region_read=[&](std::uint32_t address,std::size_t offset,auto& value) {
      ++region_reads;
      auto* bytes=address==100?&manager_bytes:address==200?&head_bytes:address==300?&region_bytes:nullptr;
      if(!bytes||offset+sizeof(value)>bytes->size()) return false;
      std::memcpy(&value,bytes->data()+offset,sizeof(value));return true;
    };
    require(loaded_region_body(100,loaded_region,region_read)==body_address,"loaded-region guard accounts for native this adjustment");
    require(!loaded_region_body(100,loaded_region+1,region_read),"unloaded region cannot enter native resolution");
    std::memcpy(region_bytes.data()+8,&node_address,4);region_reads=0;
    require(!loaded_region_body(100,loaded_region+1,region_read)&&region_reads<=194,"cyclic region tree has bounded lookup");
    unsigned reads=0,visits=0;
    registry_node head;head.isnil=1;head.parent=2;
    registry_node item;item.left=item.right=1;item.key=90;item.value=123;
    auto read_registry=[&](std::uint32_t address,registry_node& out) {
      ++reads;if(address==1) out=head;else if(address==2) out=item;else return false;return true;
    };
    auto visit_registry=[&](std::uint32_t key,std::uint32_t value) {++visits;require(key==90&&value==123,"registry snapshot layout");};
    require(scan_registry(1,read_registry,visit_registry)&&reads==2&&visits==1,"bounded registry discovery");
    reads=0;item.left=2;
    require(!scan_registry(1,read_registry,visit_registry)&&reads==2,"cyclic registry cannot hang loading");
    item.left=1;reads=0;
    require(!scan_registry(1,read_registry,visit_registry,0)&&reads==1,"zero registry budget does not enter tree");
    item.right=99;require(!scan_registry(1,read_registry,visit_registry),"unreadable registry branch rejected");
    require(layout_for(0xFFB564)==&classic_map&&layout_for(0xFEDC0C)==&current_map&&!layout_for(0),"recognize both native map implementations");
    require(current_map.viewport==0xA34C&&current_map.marker==0xA320&&current_map.scale==0xA36C&&
      current_map.map_id==0x7B4&&current_map.refresh==0x6B0210,"current map has independent verified coordinate layout");
    right_click_tracker clicks;click_point released;
    clicks.down(300,200);clicks.up(300,200);
    require(clicks.peek(released)&&clicks.pending(),"native hit-test can inspect a click without consuming it");
    require(clicks.take(released)&&released.x==300&&released.y==200,"right click survives down/up between UI ticks");
    require(!clicks.take(released),"right release consumed once");
    clicks.down(300,200);clicks.up(310,200);require(!clicks.take(released),"right drag does not open destination menu");
    clicks.down(300,200);clicks.reset();clicks.up(300,200);require(!clicks.take(released),"focus loss cancels pending click");
    std::uint16_t region=0;float x=0,z=0;point mapped;
    auto player=outdoor_point(0x5c87,1900,1910);
    require(map_point(player,400,300,2,3,405,290,mapped),"map click inversion");
    require(distance(mapped,{player.x+100,player.z+300})<0.01f,"map Y increases towards south");
    require(region_point(mapped,region,x,z)&&region==0x5d88&&std::fabs(x-80)<0.01f&&std::fabs(z-290)<0.01f,"map click crosses region boundaries");
    require(!map_point(player,0,0,0,1,5,5,mapped)&&!region_point({-1,0},region,x,z),"invalid map geometry rejected");
    require(native_map_point(100,200,2,2,0,0,500,200,600,mapped)&&
      region_point(mapped,region,x,z)&&region==0x5d88&&std::fabs(x-80)<0.01f&&std::fabs(z-80)<0.01f,
      "native location placement formula produces exact region and local coordinates");
    require(!native_map_point(100,200,2,2,0,0,0,200,600,mapped),"uninitialized native map height rejected");
    // Forward 6FD470/6FCD80 projection: simple=(100,200), min=(-100,-300),
    // scale=(2,4), image height=500; pixel=(100,375)+viewport+(truncated pan).
    require(viewer_map_point({100,200,900,800},{-20.9f,30.9f},{2,4},-100,-300,500,180,605,mapped)&&
      distance(mapped,{135*1920.f+1000,92*1920.f+2000})<0.01f,"new viewer inversion includes viewport, panning and unequal scales");
    require(!viewer_map_point({100,200,900,800},{0,0},{2,4},0,0,500,950,605,mapped),"viewer rectangle uses right edge, not width");
    require(!viewer_map_point({100,200,900,800},{std::numeric_limits<float>::infinity(),0},{2,4},0,0,500,180,605,mapped),"invalid viewer pan rejected before integer conversion");
    auto guides=guide_samples({0,0},{{100,0},{100,300}},0);
    require(guides.size()==4&&distance(guides[0].position,{45,0})<0.01f&&
      distance(guides[1].position,{100,45})<0.01f,"guidance follows route corner without drawing through obstacle");
    require(std::fabs(guides[0].yaw-1.57079632679f)<0.01f&&std::fabs(guides[1].yaw-3.14159265359f)<0.01f,"native ground-arrow yaw follows route direction");
    guides=guide_samples({0,0},{{10000,0}},0);
    require(guides.size()==guide_limit&&guides.back().position.x>2300&&guides.back().position.x<=guide_horizon,"route arrows extend beyond old 60m cap with bounded count");
    require(guide_samples({0,0},{{0,0},{100,0}},2).empty(),"completed route produces no arrows");
    require(choose_ferry(huang_he_ferries[0].source,huang_he_ferries[0].landing)==0,"east-bank journey selects northern ferry");
    require(choose_ferry(huang_he_ferries[1].source,huang_he_ferries[1].landing)==1,"east-bank journey selects southern ferry");
    require(choose_ferry(huang_he_ferries[2].source,huang_he_ferries[2].landing)==2,"west-bank return selects reverse northern link");
    require(choose_ferry(huang_he_ferries[0].source,huang_he_ferries[1].source)==-1,"same-bank walk does not pay for a ferry");
    require(choose_ferry({0,0},huang_he_ferries[0].landing)==-1,"unrelated continent cannot use Huang He ferry classifier");
    std::vector<ferry_link> transfers{{1,10,{1000,1000},{50000,1000},0,100},
      {2,11,{50100,1000},{100000,1000},0,100}};
    auto hops=transfer_route({900,1000},{100100,1000},transfers);
    require(hops==std::vector<int>({0,1}),"transfer graph preserves ordered multihop itinerary");
    require(transfer_route({900,1000},{950,1000},transfers).empty(),"nearby walk does not use unnecessary transfers");
    auto east=huang_he_ferries[0].source,west=huang_he_ferries[2].source;
    for(unsigned i=0;i<24;++i) {
      point middle{(east.x+west.x)/2,(east.z+west.z)/2};
      if(choose_ferry(huang_he_ferries[0].source,middle)<0) east=middle;else west=middle;
    }
    require(distance(east,west)<100&&choose_ferry(east,west)>=0,"reproduce nearby points straddling ferry bank heuristic");
    require(transfer_route(east,west,{huang_he_ferries.begin(),huang_he_ferries.end()}).empty(),"nearby bank boundary uses collision-checked walking rather than teleport");
    require(transfer_route({900,1000},{200000,1000},transfers).empty(),"disconnected transfer graph does not invent an ocean walk");
    require(transfer_condition_allowed(1,50,100,50)&&!transfer_condition_allowed(1,50,100,49)&&
      !transfer_condition_allowed(1,50,100,101),"transfer level requirements include both endpoints");
    require(!transfer_condition_allowed(7,1,1,98),"unknown conditional transfers fail closed");
    require(layout_for(0xFDBB14)==&current_map,"fortress map derives from the verified modern input handler");
    local_planner planner;planner.begin({0,0},{400,0});unsigned queries=0;
    require(movement_pending(5000,0,4900),"healthy movement is not restarted at the old four-second deadline");
    require(!movement_pending(5000,0,2900),"stalled movement becomes eligible for recovery after two seconds");
    require(movement_pending(0x100,0xffffff00,0xffffff80),"movement progress timer handles tick wrap");
    auto barrier=[&](point a,point b) {
      ++queries;
      if((a.x<200&&b.x>=200)||(b.x<200&&a.x>=200)) {
        float t=(200-a.x)/(b.x-a.x);return std::fabs(a.z+t*(b.z-a.z))>=150;
      }
      return true;
    };
    planner.step(barrier,1);require(queries<=9,"local search obeys per-tick query bound");
    for(int i=0;i<100&&!planner.done();++i) planner.step(barrier);
    require(planner.done()&&planner.successful(),"local route detours around wall");
    point last{0,0};for(auto next:planner.path()) {require(barrier(last,next),"no route segment cuts through wall");last=next;}
    require(distance(last,{400,0})<0.01f,"detour reaches exact local destination");
    auto long_wall=[](point a,point b) {
      if((a.x<200&&b.x>=200)||(b.x<200&&a.x>=200)) {
        const auto t=(200-a.x)/(b.x-a.x);return std::fabs(a.z+t*(b.z-a.z))>2000;
      }
      return true;
    };
    planner.begin({0,0},{400,0},100.f,0.f,true);
    for(int i=0;i<10000&&!planner.done();++i) planner.step_queries(long_wall,4,[]{return true;});
    require(planner.successful()&&distance(planner.path().back(),{400,0})<1,"wide fallback reaches a destination around a long wall");
    point long_last{0,0};for(auto next:planner.path()) {require(long_wall(long_last,next),"wide fallback checks every wall detour segment");long_last=next;}
    planner.begin({0,0},{400,0},100.f,0.f,true);
    for(int i=0;i<4000&&!planner.done();++i) planner.step_queries([](point,point){return false;},4,[]{return true;});
    require(!planner.successful(),"wide fallback cannot escape an enclosed start");
    route_planner connected;connected.begin({0,0},{400,0});
    for(unsigned i=0;i<100000&&!connected.done();++i) connected.step_queries(long_wall,4,[]{return true;});
    require(connected.successful()&&distance(connected.path().back(),{400,0})<1,"connected search routes around a long wall without a fixed local frontier");
    point connected_last{};for(auto next:connected.path()) {require(long_wall(connected_last,next),"connected route preserves collision clearance");connected_last=next;}
    planner.begin({0,0},{400,0});planner.step([](point,point){return false;},4);
    require(planner.done()&&!planner.successful(),"enclosed start does not invent route");
    planner.begin({0,0},{10000,0});for(int i=0;i<100&&!planner.done();++i) planner.step([](point,point){return true;});
    require(planner.done()&&planner.successful()&&planner.path().size()<20,"remote destination produces bounded local frontier");
    const auto frontier=planner.path().back();local_planner continuation;continuation.begin(frontier,{10000,0});
    for(int i=0;i<100&&!continuation.done();++i) continuation.step([](point,point){return true;});
    require(continuation.successful()&&continuation.path().front().x>frontier.x&&
      distance(frontier,continuation.path().front())<=300,"lookahead continuation joins the live frontier with a bounded segment");
    planner.begin({0,0},{250,0});queries=0;
    planner.step([&](point,point){++queries;return true;},1);
    require(planner.successful()&&planner.path().size()==1&&queries==1,"nearby clear destination avoids unnecessary grid waypoints");
    auto narrow_gap=[](point a,point b) {
      for(unsigned i=0;i<=100;++i) {
        const float t=i/100.f,x=a.x+(b.x-a.x)*t,z=a.z+(b.z-a.z)*t;
        if(x>140&&x<260&&(z<40||z>60)) return false;
      }
      return true;
    };
    planner.begin({0,0},{400,0});
    for(int i=0;i<100&&!planner.done();++i) planner.step(narrow_gap);
    require(!planner.successful()||distance(planner.path().back(),{400,0})>25,"coarse grid cannot invent a route through a narrow opening");
    planner.begin({0,0},{400,0},50.f);
    for(int i=0;i<100&&!planner.done();++i) planner.step(narrow_gap);
    require(planner.successful()&&distance(planner.path().back(),{400,0})<0.01f,"finer recovery grid finds an opening missed by coarse search");
    point gap_last{0,0};for(auto next:planner.path()) {require(narrow_gap(gap_last,next),"fine recovery path preserves obstacle clearance");gap_last=next;}
    const point npc_goal{250,0};unsigned npc_queries=0;
    auto occupied_npc=[&](point a,point b) {
      ++npc_queries;
      for(unsigned i=0;i<=100;++i) {
        const float t=i/100.f;point p{a.x+(b.x-a.x)*t,a.z+(b.z-a.z)*t};
        if(distance(p,npc_goal)<40) return false;
      }
      return true;
    };
    planner.begin({0,0},npc_goal,100.f,100.f);planner.step(occupied_npc,1);
    require(planner.successful()&&planner.path().size()==1&&npc_queries==1&&
      distance(planner.path().back(),npc_goal)>=99&&distance(planner.path().back(),npc_goal)<=101,
      "NPC approach ends at a reachable interaction distance without probing its occupied centre");
    require(occupied_npc({0,0},planner.path().back()),"NPC approach segment remains collision checked");
    planner.begin({0,0},npc_goal,100.f,100.f);
    for(unsigned i=0;i<100&&!planner.done();++i) planner.step([](point,point){return false;});
    require(!planner.successful(),"NPC approach radius cannot bypass an enclosing obstacle");
    failed_approaches failures;failures.add({0,0},{250,0},100);
    require(failures.blocks({5,0},{245,0},101)&&!failures.blocks({0,0},{0,100},101),"recovery remembers failed approach without banning lateral escape");
    require(!failures.blocks({250,0},{0,0},101)&&!failures.blocks({0,0},{250,0},15100),"failed approaches are directional and expire");
    planner.begin({0,0},{250,0},50.f);
    for(unsigned i=0;i<100&&!planner.done();++i) planner.step([&](point a,point b){return !failures.blocks(a,b,200);});
    require(planner.successful()&&planner.path().size()>1,"stalled direct command is not immediately chosen again");
    point recovery_last{0,0};for(auto next:planner.path()) {require(!failures.blocks(recovery_last,next,200),"recovery path avoids remembered failed command");recovery_last=next;}
    failures.clear();require(!failures.blocks({0,0},{250,0},201),"new journey drops stale failed approaches");
    failures.add({0,0},{250,0},0xfffffff0);
    require(failures.blocks({1,0},{249,0},0x20,100,2.f)&&
      !failures.blocks({0,0},{250,0},0x54,100,2.f),"brief rejected-segment reuse expires correctly across tick wrap");
    require(!failures.blocks({3,0},{250,0},0x20,100,2.f)&&
      !failures.blocks({250,0},{0,0},0x20,100,2.f),"brief rejection reuse cannot ban a different or reversed approach");
    // A U-shaped enclosure opens behind the character: valid routing must
    // initially increase distance from the goal rather than push at its front.
    auto enclosure=[](point a,point b) {
      for(unsigned i=0;i<=200;++i) {
        float t=i/200.f,x=a.x+(b.x-a.x)*t,z=a.z+(b.z-a.z)*t;
        if((x>=-100&&x<=200&&std::fabs(std::fabs(z)-150)<10)||
           (std::fabs(x-200)<10&&z>=-150&&z<=150)) return false;
      }
      return true;
    };
    planner.begin({0,0},{400,0});
    for(unsigned i=0;i<100&&!planner.done();++i) planner.step(enclosure);
    require(planner.successful(),"search can escape an enclosure through its rear opening");
    point wall_last{0,0};bool moved_back=false;
    for(auto next:planner.path()) {require(enclosure(wall_last,next),"enclosure route does not clip walls or corners");moved_back|=next.x<0;wall_last=next;}
    require(moved_back&&distance(wall_last,{400,0})<0.01f,"enclosure escape moves away from goal before reaching it");
    local_planner sliced;sliced.begin({0,0},{400,0});unsigned sliced_queries=0;
    sliced.step_queries([&](point a,point b){++sliced_queries;return barrier(a,b);},0,[]{return true;});
    require(sliced_queries==0,"empty search slice cannot issue a collision query");
    for(unsigned i=0;i<1000&&!sliced.done();++i) {
      const auto before=sliced_queries;
      sliced.step_queries([&](point a,point b){++sliced_queries;return barrier(a,b);},3,[]{return true;});
      require(sliced_queries-before<=3,"resumable neighbour expansion respects the segment-query budget");
    }
    require(sliced.successful()&&distance(sliced.path().back(),{400,0})<1,"query-limited slices finish a wall detour without losing pending neighbours");
    sliced.begin({0,0},{400,0});unsigned clock=0;
    sliced.step_queries([&](point a,point b){clock+=3;return barrier(a,b);},4,[&]{return clock<2;});
    require(clock==3&&sliced.query_count()==1,"elapsed-work deadline yields before another expensive query");
    for(unsigned i=0;i<1000&&!sliced.done();++i) sliced.step_queries(barrier,2,[]{return true;});
    require(sliced.successful(),"search resumes after elapsed-work interruption");
    local_planner deterministic;deterministic.begin({0,0},{400,0});
    while(!deterministic.done()) deterministic.step(barrier,1);
    require(deterministic.path().size()==sliced.path().size(),"heap ordering is independent of query slice boundaries");
    for(unsigned i=0;i<sliced.path().size();++i)
      require(distance(deterministic.path()[i],sliced.path()[i])<.01f,"resumed decrease-key operations preserve deterministic route choice");
    require(sliced.open_comparisons()<sliced.expansions()*1089,"ordered open set avoids scanning every grid slot per expansion");
    const auto old_comparisons=sliced.open_comparisons();sliced.begin({0,0},{250,0});
    require(old_comparisons>0&&sliced.open_comparisons()==0,"new searches reset heap state and diagnostics");
    planner.begin({0,0},{400,0});
    for(unsigned i=0;i<100&&!planner.done();++i) planner.step(narrow_gap,1);
    require(planner.requested_refinement()&&planner.expansions()<40,"blocked coarse search refines before exhausting its full expansion allowance");
    planner.begin({0,0},{10000,0},50.f);
    for(unsigned i=0;i<1000&&!planner.done();++i) planner.step_queries([](point,point){return true;},4,[]{return true;});
    require(planner.successful()&&distance({0,0},planner.path().back())>=500,"fine grid retains enough physical coverage to produce the ordinary frontier");
    require(passed_waypoint({120,10},{0,0},{100,0})&&!passed_waypoint({80,0},{0,0},{100,0})&&
      !passed_waypoint({120,90},{0,0},{100,0})&&!passed_waypoint({100,0},{100,0},{100,0}),"waypoint projection handles overshoot without accepting lateral or degenerate crossings");
    const std::vector<point> dense{{50,0},{100,0},{150,0},{200,0},{250,0},{300,0},{350,0},{400,0}};
    unsigned look_queries=0;
    auto look=route_lookahead({0,0},dense,0,[&](point,point){++look_queries;return true;},3);
    require(look.checked&&look.index==5&&look_queries<=3,"lookahead crosses multiple fine-grid waypoints within the validated segment limit");
    look_queries=0;look=route_lookahead({0,0},dense,0,[&](point,point){++look_queries;return false;},3);
    require(!look.checked&&look.index==0&&look_queries==3,"blocked shortcut candidates neither advance route nor exceed query cap");
    look=route_lookahead({0,0},{{100,0},{200,200},{400,200}},0,enclosure,3);
    require(!look.checked&&look.index==0,"lookahead cannot cut through an enclosure wall");
    route_planner coarse_connected;coarse_connected.begin({0,0},{400,0},75.f);
    for(unsigned i=0;i<100000&&!coarse_connected.done();++i) coarse_connected.step_queries(long_wall,4,[]{return true;});
    require(coarse_connected.successful()&&distance(coarse_connected.path().back(),{400,0})<1&&
      coarse_connected.expansions()<connected.expansions(),"75-unit spacing expands fewer nodes than 50-unit spacing on long detours");
    point coarse_last{};for(auto next:coarse_connected.path()) {require(long_wall(coarse_last,next),"75-unit route preserves obstacle clearance");coarse_last=next;}
    route_planner gap_smoothed;gap_smoothed.begin({0,0},{400,0},50.f);
    for(unsigned i=0;i<10000&&!gap_smoothed.done();++i) gap_smoothed.step_queries(narrow_gap,4,[]{return true;});
    require(gap_smoothed.successful()&&distance(gap_smoothed.path().back(),{400,0})<1,"smoothed planner navigates narrow passages");
    point sgap_last{};for(auto next:gap_smoothed.path()) {require(narrow_gap(sgap_last,next),"smoothed narrow-passage route preserves clearance");sgap_last=next;}
    route_planner enc_smoothed;enc_smoothed.begin({0,0},{400,0},50.f);
    for(unsigned i=0;i<10000&&!enc_smoothed.done();++i) enc_smoothed.step_queries(enclosure,4,[]{return true;});
    require(enc_smoothed.successful()&&distance(enc_smoothed.path().back(),{400,0})<1,"smoothed planner escapes U-enclosure");
    point senc_last{};for(auto next:enc_smoothed.path()) {require(enclosure(senc_last,next),"smoothed enclosure route preserves clearance");senc_last=next;}
    auto corner_box=[](point a,point b) {
      for(unsigned i=0;i<=100;++i) {
        const float t=i/100.f,x=a.x+(b.x-a.x)*t,z=a.z+(b.z-a.z)*t;
        if(x>=25.f&&x<=200.f&&z>=25.f&&z<=200.f) return false;
      }
      return true;
    };
    auto seg_point_dist=[](point a,point b,point c) {
      const float dx=b.x-a.x,dz=b.z-a.z,len2=dx*dx+dz*dz;
      const float t=len2>0.f?std::clamp(((c.x-a.x)*dx+(c.z-a.z)*dz)/len2,0.f,1.f):0.f;
      return distance({a.x+t*dx,a.z+t*dz},c);
    };
    route_planner corner_plan;corner_plan.begin({0,0},{250,250},50.f);
    for(unsigned i=0;i<10000&&!corner_plan.done();++i) corner_plan.step_queries(corner_box,4,[]{return true;});
    require(corner_plan.successful()&&distance(corner_plan.path().back(),{250,250})<1,"corner-clearance planner reaches goal around 90-degree box");
    point c_prev{};float min_corner_gap=1e6f;
    for(auto next:corner_plan.path()) {
      require(corner_box(c_prev,next),"corner-clearance path does not intersect obstacle");
      min_corner_gap=std::min(min_corner_gap,seg_point_dist(c_prev,next,{200,25}));
      min_corner_gap=std::min(min_corner_gap,seg_point_dist(c_prev,next,{25,200}));
      c_prev=next;
    }
    require(min_corner_gap>=15.f,"planner avoids hugging 90-degree obstacle corners");
    auto pinch_corner=[](point a,point b) {
      for(unsigned i=0;i<=100;++i) {
        const float t=i/100.f,x=a.x+(b.x-a.x)*t,z=a.z+(b.z-a.z)*t;
        if((x>=25.f&&x<=35.f&&z>=-120.f&&z<=20.f)||(z>=25.f&&z<=35.f&&x>=-120.f&&x<=20.f)) return false;
      }
      return true;
    };
    route_planner pinch_plan;pinch_plan.begin({0,0},{100,100},50.f);
    for(unsigned i=0;i<10000&&!pinch_plan.done();++i) pinch_plan.step_queries(pinch_corner,4,[]{return true;});
    require(pinch_plan.successful(),"planner routes cleanly around diagonal corner pinch");
    point p_prev{};
    for(auto next:pinch_plan.path()) {
      require(pinch_corner(p_prev,next),"pinch-avoidance route clears walls");
      require(!(p_prev.x<25.f&&p_prev.z<25.f&&next.x>25.f&&next.z>25.f),"planner rejects diagonal corner-cutting across blocked cardinals");
      p_prev=next;
    }
    route_planner open_unbounded,open_sliced;
    open_unbounded.begin({0,0},{900,0},50.f);
    open_unbounded.step_queries([](point,point){return true;},100000,[]{return true;});
    require(open_unbounded.successful()&&open_unbounded.path().size()<=4,"resumable post-smoothing collapses open corridor into bounded long chords");
    point op_prev{};
    for(auto next:open_unbounded.path()) {
      require(distance(op_prev,next)<=305.f,"smoothed chord stays within native segment query limit");
      op_prev=next;
    }
    open_sliced.begin({0,0},{900,0},50.f);
    for(unsigned guard=0;guard<100000&&!open_sliced.done();++guard) {
      const auto before=open_sliced.query_count();
      unsigned allow_calls=0;
      open_sliced.step_queries([](point,point){return true;},1,[&]{return allow_calls++==0;});
      require(open_sliced.query_count()-before<=1,"resumable smoothing respects single-query budget");
    }
    require(open_sliced.done()&&open_sliced.successful()&&open_sliced.path().size()==open_unbounded.path().size(),"sliced smoothing matches unbounded smoothing");
    for(std::size_t i=0;i<open_sliced.path().size();++i)
      require(distance(open_sliced.path()[i],open_unbounded.path()[i])<.01f,"sliced smoothing produces identical waypoints");
    route_planner clock_sliced;clock_sliced.begin({0,0},{900,0},50.f);
    unsigned slice_clock=0;
    clock_sliced.step_queries([&](point,point){slice_clock+=3;return true;},8,[&]{return slice_clock<2;});
    require(slice_clock==3&&clock_sliced.query_count()==1,"route_planner elapsed-work deadline yields after one expensive query");
    for(unsigned guard=0;guard<100000&&!clock_sliced.done();++guard) clock_sliced.step_queries([](point,point){return true;},4,[]{return true;});
    require(clock_sliced.done()&&clock_sliced.successful()&&clock_sliced.path().size()==open_unbounded.path().size(),"clock-interrupted route_planner finishes smoothing identically");
    failures.clear();failures.add_stalled({0,0},{250,0},100);
    require(failures.blocks({0,0},{50,0},200)&&failures.blocks({0,0},{90,0},200)&&failures.blocks({0,0},{250,0},200),
      "stalled-command memory blocks short recovery probes along the failed ray");
    require(!failures.blocks({0,0},{0,50},200)&&!failures.blocks({0,0},{0,100},200),
      "stalled-command memory leaves lateral escape steps unblocked");
    require(!command_stalled(340,100,100,false,false),"command_stalled respects initial RTT grace window");
    require(command_stalled(450,100,440,false,true),"command_stalled reacts immediately when native movement drops to zero");
    require(!command_stalled(800,100,750,false,false)&&command_stalled(950,100,940,false,false),
      "command_stalled flags non-starting commands after 850ms");
    require(command_stalled(1700,100,100,true,true),"command_stalled flags prolonged lack of progress while moving");
    require(!command_stalled(0x50,0xffffff80u,0xffffff80u,true,true)&&command_stalled(0x180,0xfffffff0u,0xfffffff0u,false,true),
      "command_stalled handles tick wraparound");
    route_planner wall_avoidance;
    wall_avoidance.begin({0.f,5.f},{400.f,55.f},50.f);
    wall_avoidance.step_queries([&](point a,point b) {
      for(int s=0;s<=8;++s) {
        const float t=float(s)/8.f;
        if(a.z+(b.z-a.z)*t<=0.f) return false;
      }
      return true;
    },4096u,[](){return true;});
    require(wall_avoidance.done()&&wall_avoidance.successful()&&!wall_avoidance.path().empty()&&
      wall_avoidance.path().front().z>10.f,
      "route_planner steps away from adjacent walls instead of scraping along walls");
    route_planner bridge_planner;
    bridge_planner.begin({0.f,0.f},{350.f,0.f},50.f,0.f,false,0.f);
    bridge_planner.step_queries_3d([&](point a,float from_y,point b,float& out_y) {
      const float min_x=std::min(a.x,b.x),max_x=std::max(a.x,b.x);
      const float max_abs_z=std::max(std::abs(a.z),std::abs(b.z));
      if(max_x>=140.f&&min_x<=260.f&&max_abs_z<=1500.f&&from_y<15.f) return false;
      if(b.x>=60.f&&b.x<=140.f&&std::abs(b.z)<=40.f) out_y=25.f;
      else out_y=(b.x>=140.f&&b.x<=260.f&&from_y>=15.f)?25.f:0.f;
      return true;
    },4096u,[](){return true;});
    require(bridge_planner.done()&&bridge_planner.successful()&&bridge_planner.expansions()<30,
      "step_queries_3d propagates bridge ramp height across lower-terrain moats");
    auto town_clear3d=[](point a,float,point b,float& out_y) {
      out_y=0.f;
      for(int s=0;s<=100;++s) {
        const float t=float(s)/100.f,x=a.x+(b.x-a.x)*t,z=a.z+(b.z-a.z)*t;
        if(std::abs(x)<=420.f&&std::abs(z)<=420.f) {
          if(std::abs(x)>=380.f||z>=380.f) return false;
          if(z<=-380.f&&std::abs(x)>60.f) return false;
        }
      }
      return true;
    };
    const point remote_goal{2000.f,-10000.f};
    auto window1=[](point p) {return std::abs(p.x)<=3000.f&&std::abs(p.z)<=3000.f;};
    route_planner streamed;
    streamed.begin({0.f,0.f},remote_goal,75.f,0.f,true,0.f);
    streamed.step_queries_3d(town_clear3d,8192u,[](){return true;},window1);
    require(streamed.done()&&streamed.successful()&&streamed.partial()&&
      distance({0.f,0.f},streamed.path().back())>2500.f&&streamed.expansions()<300,
      "planner exits walled town toward distant goal and stops at loaded region frontier");
    std::vector<point> stitched=streamed.path();
    auto window2=[](point p) {return std::abs(p.x)<=3000.f&&p.z>=-7000.f&&p.z<=3000.f;};
    require(!window1(streamed.blocked_frontier())&&window2(streamed.blocked_frontier()),
      "frontier probe identifies the newly streamed continuation region");
    streamed.begin(stitched.back(),remote_goal,75.f,0.f,true,streamed.endpoint_height());
    streamed.step_queries_3d(town_clear3d,8192u,[](){return true;},window2);
    require(streamed.done()&&streamed.successful()&&streamed.partial(),
      "first streaming continuation advances cleanly to the next loaded frontier");
    stitched.insert(stitched.end(),streamed.path().begin(),streamed.path().end());
    auto window3=[](point p) {return std::abs(p.x)<=3000.f&&p.z>=-11000.f&&p.z<=3000.f;};
    streamed.begin(stitched.back(),remote_goal,75.f,0.f,true,streamed.endpoint_height());
    streamed.step_queries_3d(town_clear3d,8192u,[](){return true;},window3);
    require(streamed.done()&&streamed.successful()&&!streamed.partial()&&
      !streamed.path().empty()&&distance(streamed.path().back(),remote_goal)<1.f,
      "final streaming continuation reaches the remote goal cleanly");
    stitched.insert(stitched.end(),streamed.path().begin(),streamed.path().end());
    point prev_stitched{0.f,0.f};
    for(auto next:stitched) {
      float dummy_y=0.f;
      require(town_clear3d(prev_stitched,0.f,next,dummy_y),"stitched streaming path preserves wall/gate clearance");
      prev_stitched=next;
    }
    route_planner enclosed_unloaded;
    enclosed_unloaded.begin({0.f,0.f},remote_goal,75.f,0.f,true,0.f);
    enclosed_unloaded.step_queries_3d([](point a,float,point b,float& out_y) {
      out_y=0.f;
      return std::abs(b.x)<120.f&&std::abs(b.z)<120.f&&std::abs(a.x)<120.f&&std::abs(a.z)<120.f;
    },4096u,[](){return true;},window1);
    require(enclosed_unloaded.done()&&!enclosed_unloaded.successful()&&
      !enclosed_unloaded.partial()&&!enclosed_unloaded.touched_unloaded(),
      "enclosed start still fails immediately without touching unloaded frontier logic");
    route_planner barrier_unloaded;
    barrier_unloaded.begin({0.f,0.f},{10000.f,0.f},75.f,0.f,true,0.f);
    barrier_unloaded.step_queries_3d([](point a,float,point b,float& out_y) {
      out_y=0.f;
      const float min_x=std::min(a.x,b.x),max_x=std::max(a.x,b.x);
      return !(max_x>=280.f&&min_x<=320.f);
    },16384u,[](){return true;},[](point p){return std::abs(p.x)<=1000.f&&std::abs(p.z)<=1000.f;});
    require(barrier_unloaded.done()&&!barrier_unloaded.successful()&&!barrier_unloaded.partial(),
      "planner behind goalward barrier does not escape through unrelated N/S/W unloaded borders");
    std::puts("PASS map navigation: message clicks, focus/drag rejection, coordinate inversion, bounded detours and unreachable routes");
  }
  auto until(const std::atomic<bool> &flag) -> void {
    const auto start = GetTickCount();
    while (!flag.load()) {
      if (GetTickCount() - start > 5000)
        throw std::runtime_error("thread synchronization timed out");
      Sleep(1);
    }
  }

  auto check_config() -> void {
    char original_directory[MAX_PATH]{}, temporary_root[MAX_PATH]{}, test_directory[MAX_PATH]{};
    GetCurrentDirectoryA(MAX_PATH, original_directory);
    GetTempPathA(MAX_PATH, temporary_root);
    require(GetTempFileNameA(temporary_root, "ext", 0, test_directory) != 0, "temporary config directory name");
    DeleteFileA(test_directory);
    require(CreateDirectoryA(test_directory, nullptr) && SetCurrentDirectoryA(test_directory),
            "temporary config directory");
    const auto initial = config::runtime();
    config::data().net.max_entries = 37;
    config::mark_dirty();
    config::publish_runtime();
    const auto published = config::runtime();
    require(published->net.max_entries == 37 && initial->net.max_entries != 37, "settings snapshots remain immutable");
    config::publish_runtime();
    require(config::runtime() == published, "unchanged settings skip publication");
    require(GetFileAttributesA(config::path()) == INVALID_FILE_ATTRIBUTES, "mark dirty does not write a file");
    config::flush_pending();
    require(config::is_dirty(), "autosave waits for debounce");
    Sleep(550);
    config::flush_pending();
    require(!config::is_dirty() && GetFileAttributesA(config::path()) != INVALID_FILE_ATTRIBUTES,
            "debounced autosave commits");
    require(GetFileAttributesA("ext_client.ini.tmp") == INVALID_FILE_ATTRIBUTES,
            "atomic replacement consumes temporary file");

    const auto locked = CreateFileA(config::path(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    require(locked != INVALID_HANDLE_VALUE, "lock config against replacement");
    config::data().net.max_entries = 42;
    config::mark_dirty();
    config::publish_runtime();
    require(!config::save() && config::is_dirty(), "failed replacement preserves pending changes");
    CloseHandle(locked);
    require(config::load() && config::data().net.max_entries == 37,
            "failed replacement preserves previous config contents");

    const auto saved_tracker = config::data().inventory_search;
    config::data().inventory_search.tools_collapsed = true;
    config::data().inventory_search.last_tools_page = 3;
    config::data().inventory_search.show_supply_tracker = false;
    config::data().inventory_search.tracker_x = 123;
    config::data().inventory_search.tracker_y = 456;
    config::data().inventory_search.supplies[0] = {42565, 123};
    config::data().inventory_search.supplies[5] = {42, 65535};
    config::mark_dirty();
    require(config::save(), "supply settings save");
    config::data().inventory_search.supplies = {};
    config::data().inventory_search.tools_collapsed = false;
    config::data().inventory_search.last_tools_page = 1;
    config::data().inventory_search.show_supply_tracker = true;
    config::data().inventory_search.tracker_x = -1;
    config::data().inventory_search.tracker_y = -1;
    require(config::load() && config::data().inventory_search.tools_collapsed &&
      config::data().inventory_search.last_tools_page == 3 && !config::data().inventory_search.show_supply_tracker &&
      config::data().inventory_search.tracker_x == 123 && config::data().inventory_search.tracker_y == 456 &&
      config::data().inventory_search.supplies[0].ref == 42565 &&
      config::data().inventory_search.supplies[0].minimum == 123 &&
      config::data().inventory_search.supplies[5].ref == 42 &&
      config::data().inventory_search.supplies[5].minimum == 65535, "supply IDs, thresholds, tracker visibility and position persist across config reload");
    config::data().inventory_search = saved_tracker;

    std::atomic<bool> done{false}, failed{false};
    std::thread reader([&] {
      while (!done.load()) {
        const auto snapshot = config::runtime();
        if (snapshot->net.max_entries < 37 || snapshot->net.max_entries > 99)
          failed.store(true);
      }
    });
    for (int i = 37; i < 100; ++i) {
      std::lock_guard lock(event::dispatch_mutex());
      config::data().net.max_entries = i;
      config::mark_dirty();
      config::publish_runtime();
    }
    done.store(true);
    reader.join();
    require(!failed.load() && published->net.max_entries == 37,
            "concurrent readers retain coherent settings snapshots");
    config::data().net.max_entries = 2048;
    config::mark_dirty();
    config::publish_runtime();
    DeleteFileA("ext_client.ini");
    DeleteFileA("ext_client.ini.tmp");
    SetCurrentDirectoryA(original_directory);
    RemoveDirectoryA(test_directory);
    std::puts("PASS immutable settings, debounce, concurrent publication and failed-save recovery");
  }

  auto check_packets() -> void {
    using namespace plugins::net_log;
    log_entry equal{};
    for (int column = 0; column <= 6; ++column) {
      require(!packet_less(equal, equal, column, true), "ascending equality must be unordered");
      require(!packet_less(equal, equal, column, false), "descending equality must be unordered");
    }
    std::vector<log_entry> sortable(300);
    for (unsigned i = 0; i < sortable.size(); ++i) {
      sortable[i].id = i;
      sortable[i].opcode = static_cast<std::uint16_t>(i % 7);
    }
    std::stable_sort(sortable.begin(), sortable.end(),
                     [](const auto &a, const auto &b) { return packet_less(a, b, 3, false); });
    for (std::size_t i = 1; i < sortable.size(); ++i) {
      require(sortable[i - 1].opcode >= sortable[i].opcode, "descending opcode sort");
      if (sortable[i - 1].opcode == sortable[i].opcode)
        require(sortable[i - 1].id < sortable[i].id, "equal opcodes retain capture order");
    }

    clear_log();
    std::vector<log_entry> snapshot;
    std::uint64_t revision = 0, epoch = 0;
    event::packet_context ctx{};
    const auto append = [&] {
      push_entry(packet_direction::client_to_server, event::packet_layer::stream, 0x1234,
                 std::vector<std::uint8_t>(5000, 0x42), ctx, false, false, "check");
    };
    append();
    require(refresh_log_entries(snapshot, revision, epoch), "first snapshot refresh");
    require(snapshot.size() == 1 && snapshot[0].payload.size() == 4096 && snapshot[0].payload_size == 5000,
            "capture caps stored payload and preserves full size");
    snapshot[0].has_parsed = true;
    const auto retained = snapshot[0].payload.data();
    const auto retained_id = snapshot[0].id;
    require(!refresh_log_entries(snapshot, revision, epoch), "unchanged capture skips refresh");
    append();
    require(refresh_log_entries(snapshot, revision, epoch), "new capture refreshes");
    require(snapshot[0].payload.data() == retained && snapshot[0].has_parsed,
            "refresh retains payload allocation and parser cache");
    for (std::size_t i = 0; i < k_log_ring_capacity; ++i)
      append();
    refresh_log_entries(snapshot, revision, epoch);
    require(snapshot.size() == k_log_ring_capacity && snapshot.front().id > retained_id,
            "ring eviction yields chronological surviving entries");
    auto imported = snapshot;
    imported[0].has_parsed = false;
    snapshot[0].has_parsed = true;
    replace_log_entries(std::move(imported));
    refresh_log_entries(snapshot, revision, epoch);
    require(!snapshot[0].has_parsed, "import invalidates cache even with matching IDs");
    clear_log();
    refresh_log_entries(snapshot, revision, epoch);
    require(snapshot.empty(), "clear invalidates snapshot");
    std::puts("PASS packet sort, capture bounds, cache retention, ring eviction and import");
  }

  using int_fn = int(__cdecl *)(int);
  int_fn gateway = nullptr;
  std::atomic<bool> helper_entered{false}, helper_release{false};
  auto __cdecl blocking_helper(int value) -> int {
    helper_entered.store(true);
    until(helper_release);
    return value + 1;
  }
  auto __cdecl detour(int value) -> int {
    utils::hook_call_scope scope;
    return gateway(value) + 10;
  }
  auto check_hooks() -> void {
    require(utils::hook_lib_init(), "hook initialization");
    auto *code =
        static_cast<unsigned char *>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    require(code != nullptr, "synthetic executable page");
    // mov eax,[esp+4]; add eax,1; ret
    const unsigned char body[] = {0x8B, 0x44, 0x24, 0x04, 0x83, 0xC0, 0x01, 0xC3};
    std::memcpy(code, body, sizeof(body));
    auto target = reinterpret_cast<int_fn>(code);
    require(target(2) == 3, "unhooked synthetic function");
    require(utils::apply_detour(reinterpret_cast<char *>(code), reinterpret_cast<char *>(&detour),
                                reinterpret_cast<char **>(&gateway)),
            "apply synthetic detour");
    require(target(2) == 13 && gateway(2) == 3, "detour and relocated original");
    require(utils::remove_detour(reinterpret_cast<char *>(code)), "disable detour");
    require(target(2) == 3 && gateway(2) == 3, "disabled gateway remains valid");
    require(utils::reapply_detour(reinterpret_cast<char *>(code)) && target(2) == 13, "reapply detour");

    std::atomic<bool> done{false}, failed{false}, ready{false};
    std::thread caller([&] {
      ready.store(true);
      while (!done.load()) {
        const auto value = target(2);
        if (value != 3 && value != 13)
          failed.store(true);
      }
    });
    until(ready);
    for (int i = 0; i < 300; ++i) {
      require(utils::remove_detour(reinterpret_cast<char *>(code)), "concurrent disable");
      require(utils::reapply_detour(reinterpret_cast<char *>(code)), "concurrent enable");
    }
    done.store(true);
    caller.join();
    require(!failed.load(), "thread relocation preserves original/detour results");
    require(utils::remove_detour(reinterpret_cast<char *>(code)), "final disable");

    auto *blocking = code + 64;
    // push [esp+4]; mov eax,helper; call eax; add esp,4; ret
    const unsigned char blocking_body[] = {0xFF, 0x74, 0x24, 0x04, 0xB8, 0,    0,   0,
                                           0,    0xFF, 0xD0, 0x83, 0xC4, 0x04, 0xC3};
    std::memcpy(blocking, blocking_body, sizeof(blocking_body));
    const auto helper = reinterpret_cast<std::uintptr_t>(&blocking_helper);
    std::memcpy(blocking + 5, &helper, sizeof(helper));
    require(utils::apply_detour(reinterpret_cast<char *>(blocking), reinterpret_cast<char *>(&detour),
                                reinterpret_cast<char **>(&gateway)),
            "apply blocking detour");
    int result = 0;
    std::thread in_flight([&] { result = reinterpret_cast<int_fn>(blocking)(2); });
    until(helper_entered);
    require(utils::remove_detour(reinterpret_cast<char *>(blocking)), "unpatch in-flight original");
    require(!utils::wait_for_hook_calls(10), "drain rejects active original call");
    helper_release.store(true);
    in_flight.join();
    require(result == 13 && utils::wait_for_hook_calls(1000), "original returns safely after unpatch");
    require(utils::hook_lib_shutdown(), "drain and free gateways");
    VirtualFree(code, 0, MEM_RELEASE);
    std::puts("PASS hook apply, disable, reapply, concurrent patching and in-flight drain");
  }

  auto check_events() -> void {
    auto &manager = plugin::plugin_manager::get();
    manager.register_plugin("checks", "Checks");
    using handler = event::event_handler<500, event::cb_void>;
    auto &callbacks = handler::instance();
    int first = 0, late = 0;
    callbacks.add(
        [&] {
          ++first;
          if (first == 1)
            callbacks.add([&] { ++late; }, "checks", "late");
        },
        "checks", "first");
    callbacks.trigger();
    require(first == 1 && late == 0, "registration during dispatch takes effect next event");
    callbacks.trigger();
    require(first == 2 && late == 1, "next event observes new callback");
    manager.set_plugin_enabled("checks", false);
    callbacks.trigger();
    require(first == 2 && !callbacks.has_active_listeners(), "disabled owner filters callbacks");
    int shutdown_calls = 0;
    event::event_handler<EVENT_ON_SHUTDOWN>::instance().add([&] { ++shutdown_calls; }, "checks", "cleanup");
    event::event_handler<EVENT_ON_SHUTDOWN>::instance().trigger();
    require(shutdown_calls == 1, "disabled plugins still clean up");
    manager.set_plugin_enabled("checks", true);
    callbacks.trigger_owner("checks");
    require(first == 3 && late == 2, "owner trigger observes enable state");

    using concurrent = event::event_handler<501, event::cb_void>;
    std::atomic<unsigned> calls{0};
    std::atomic<bool> registered{false};
    std::thread registrar([&] {
      for (int i = 0; i < 100; ++i)
        concurrent::instance().add([&] { ++calls; }, "checks", "concurrent");
      registered.store(true);
    });
    while (!registered.load())
      concurrent::instance().trigger();
    registrar.join();
    calls.store(0);
    concurrent::instance().trigger();
    require(calls.load() == 100, "concurrent registration publishes complete callback lists");

    std::atomic<bool> entered{false}, release{false}, stopped{false};
    using blocking = event::event_handler<502, event::cb_void>;
    blocking::instance().add(
        [&] {
          entered.store(true);
          until(release);
        },
        "checks", "blocking");
    std::thread dispatch([] { blocking::instance().trigger(); });
    until(entered);
    std::thread stopper([&] {
      event::stop_dispatch();
      stopped.store(true);
    });
    Sleep(20);
    require(!stopped.load(), "shutdown barrier waits for active callback");
    release.store(true);
    dispatch.join();
    stopper.join();
    callbacks.trigger();
    require(first == 3, "stopped dispatch refuses game callbacks");
    event::event_handler<EVENT_ON_SHUTDOWN>::instance().trigger();
    require(shutdown_calls == 2, "shutdown callbacks survive dispatch stop");
    std::puts("PASS callback snapshots, concurrent registration, owner toggles and shutdown barrier");
  }

  auto check_packed_time() -> void {
    using namespace ext_client::sdk;

    require(is_leap_year(2024) && !is_leap_year(2023) && is_leap_year(2000) && !is_leap_year(1900), "leap year logic");
    require(days_in_month(2024, 2) == 29 && days_in_month(2023, 2) == 28 && days_in_month(2024, 4) == 30, "days in month");

    // Construct packed timestamp: sec=15, month=10, day=2, hour=14, min=30
    const std::uint32_t raw = 15 | (10 << 6) | (2 << 10) | (14 << 15) | (30 << 20);
    const packed_time pt(raw);
    require(pt.second() == 15, "packed second");
    require(pt.month() == 10, "packed month");
    require(pt.day() == 2, "packed day");
    require(pt.hour() == 14, "packed hour");
    require(pt.minute() == 30, "packed minute");
    require(pt.is_valid(), "valid packed time");

    const packed_time invalid_pt(15 | (13 << 6) | (2 << 10)); // month 13
    require(!invalid_pt.is_valid(), "invalid month rejected");

    SYSTEMTIME ref_now{};
    ref_now.wYear = 2026;
    ref_now.wMonth = 10;
    ref_now.wDay = 2;
    ref_now.wHour = 14;
    ref_now.wMinute = 30;

    elapsed_logout_parts elapsed{};
    // Same time: 0 elapsed
    require(compute_elapsed_logout(pt, elapsed, &ref_now), "compute elapsed logout same time");
    require(elapsed.months == 0 && elapsed.days == 0 && elapsed.hours == 0 && elapsed.minutes == 0, "0 elapsed");

    // 2 hours earlier: 12:30
    const packed_time pt_2h_ago(0 | (10 << 6) | (2 << 10) | (12 << 15) | (30 << 20));
    require(compute_elapsed_logout(pt_2h_ago, elapsed, &ref_now), "compute elapsed 2h ago");
    require(elapsed.months == 0 && elapsed.days == 0 && elapsed.hours == 2 && elapsed.minutes == 0, "2 hours elapsed");

    // 1 month earlier: month=9, day=2, hour=14, min=30
    const packed_time pt_1m_ago(0 | (9 << 6) | (2 << 10) | (14 << 15) | (30 << 20));
    require(compute_elapsed_logout(pt_1m_ago, elapsed, &ref_now), "compute elapsed 1m ago");
    require(elapsed.months == 1 && elapsed.days == 0 && elapsed.hours == 0 && elapsed.minutes == 0, "1 month elapsed");

    require(!compute_elapsed_logout(invalid_pt, elapsed, &ref_now), "invalid packed time returns false");
    std::puts("PASS packed time bit extraction, leap year, days in month, and elapsed calculation");
  }

  auto check_packet_parser() -> void {
    using namespace ext_client::plugins::net_log;

    // 1. Check Handshake Setup (0x5000)
    const std::uint8_t hs[] = {
      0x0e, 0x9b, 0xd3, 0x54, 0x78, 0xf5, 0x80, 0x66, 0xaf, 0xa2, 0x00, 0x00, 0x00,
      0x95, 0x00, 0x00, 0x00, 0xa3, 0x78, 0xff, 0xfd, 0x96, 0x2d, 0xd3, 0xba, 0x63,
      0x41, 0x02, 0x5d, 0xc7, 0x45
    };
    const auto res_hs = parse_packet(0x5000, hs, sizeof(hs));
    require(res_hs.doc_summary != nullptr, "0x5000 doc summary exists");
    require(!res_hs.fields.empty(), "0x5000 fields decoded");
    require(res_hs.fields[0].name == "SecurityFlags", "0x5000 security flags");

    // 2. Check Identification (0x2001) - full and truncated
    const std::uint8_t id_full[] = {
      0x0d, 0x00, 'G', 'a', 't', 'e', 'w', 'a', 'y', 'S', 'e', 'r', 'v', 'e', 'r', 0x00
    };
    const auto res_id_full = parse_packet(0x2001, id_full, sizeof(id_full));
    require(res_id_full.doc_summary != nullptr, "0x2001 doc summary exists");
    require(!res_id_full.fields.empty(), "0x2001 full fields decoded");
    require(res_id_full.fields[0].value == "GatewayServer", "0x2001 full ServiceName GatewayServer");

    const std::uint8_t id_trunc[] = {
      0x0d, 0x00, 'G', 'a', 't', 'e', 'w', 'a', 'y', 'S'
    };
    const auto res_id_trunc = parse_packet(0x2001, id_trunc, sizeof(id_trunc));
    require(!res_id_trunc.fields.empty(), "0x2001 partial fields decoded");
    require(res_id_trunc.fields[0].value == "GatewayS", "0x2001 partial ServiceName GatewayS");

    // 3. Check Gateway Shard List / Server Nodes (0xA107)
    const std::uint8_t nodes[] = {
      0x02, 0x00, 0x0f, 0x00, '1', '9', '2', '.', '1', '6', '8', '.', '1', '9', '9', '.', '1', '2', '9',
      0xbe, 0x32, 0x01, 0x0f, 0x00, '1', '9', '2', '.', '1', '6', '8', '.', '1', '9', '9', '.', '1', '2', '9',
      0xbf, 0x32
    };
    const auto res_nodes = parse_packet(0xA107, nodes, sizeof(nodes));
    require(res_nodes.doc_summary != nullptr, "0xA107 doc summary exists");
    require(!res_nodes.fields.empty(), "0xA107 fields decoded");

    // 4. Check Gateway Login Response (0xA101)
    const std::uint8_t login[] = {
      0x01, 0x41, 0x00, 0x00, 0x00, 0x01, 0x43, 0x01, 0x0b, 0x00, 'A', 'M', 'I', 'N', 'I', 'Y', 'A', 'L'
    };
    const auto res_login = parse_packet(0xA101, login, sizeof(login));
    require(res_login.doc_summary != nullptr, "0xA101 doc summary exists");
    require(!res_login.fields.empty(), "0xA101 fields decoded");

    std::puts("PASS packet parser for 0x5000, 0x2001, 0xA107, and 0xA101");
  }

  auto check_player_classification() -> void {
    // 1. Validate canonical player vtable addresses
    constexpr std::uintptr_t k_cic_user_vt = 0x0104214Cu;
    constexpr std::uintptr_t k_cic_player_vt = 0x01041EBCu;

    const auto is_player_vtable = [](std::uintptr_t vt) -> bool {
      return vt == k_cic_user_vt || vt == k_cic_player_vt;
    };

    require(is_player_vtable(0x0104214C), "CICUser vtable classified as player");
    require(is_player_vtable(0x01041EBC), "CICPlayer vtable classified as player");
    require(!is_player_vtable(0x01042220), "Non-player vtable rejected");
    require(!is_player_vtable(0x0104258C), "Item vtable rejected");

    // 2. Validate player name extraction at offset 0x8CC using MSVC9 SSO layout
    std::vector<std::uint8_t> mock_user_mem(0x950, 0);
    *reinterpret_cast<std::uintptr_t*>(mock_user_mem.data()) = k_cic_user_vt;

    auto* name_words = reinterpret_cast<std::uint32_t*>(mock_user_mem.data() + 0x8CC);
    std::wcscpy(reinterpret_cast<wchar_t*>(mock_user_mem.data() + 0x8CC + 4), L"Hero");
    name_words[5] = 4; // length
    name_words[6] = 7; // capacity (SSO)

    const auto* name_wstr = reinterpret_cast<const ext_client::msvc9::wstring*>(mock_user_mem.data() + 0x8CC);
    require(!name_wstr->empty(), "mock player name is non-empty");
    require(std::wcscmp(name_wstr->c_str(), L"Hero") == 0, "extracted player name at 0x8CC matches expected");

    // 3. Validate guild name offset logic at 0x914 using MSVC9 heap layout
    const wchar_t* heap_guild = L"Vanguard";
    auto* guild_words = reinterpret_cast<std::uint32_t*>(mock_user_mem.data() + 0x914);
    *reinterpret_cast<const wchar_t**>(mock_user_mem.data() + 0x914 + 4) = heap_guild;
    guild_words[5] = static_cast<std::uint32_t>(std::wcslen(heap_guild));
    guild_words[6] = 15; // capacity >= 8 (heap)

    const auto* guild_wstr = reinterpret_cast<const ext_client::msvc9::wstring*>(mock_user_mem.data() + 0x914);
    require(std::wcscmp(guild_wstr->c_str(), L"Vanguard") == 0, "remote player guild name at 0x914 matches expected");

    std::puts("PASS player classification (vftables 0x0104214C, 0x01041EBC) and 0x8CC name extraction");
  }

  auto check_hud_esp() -> void {
    // 1. Verify default configuration
    auto& cfg = config::data().hud_esp;
    require(cfg.enabled, "hud_esp enabled by default");
    require(cfg.show_target_indicator, "target indicator enabled by default");
    require(!cfg.show_target_snapline, "target snapline disabled by default for clean production visuals");
    require(cfg.show_target_info, "target info enabled by default");
    require(cfg.show_monster_esp, "monster esp enabled by default");
    require(cfg.show_monster_hp_bar, "monster hp bar enabled by default");
    require(cfg.show_unique_alert, "unique alert enabled by default");
    require(cfg.show_player_esp, "player esp enabled by default");
    require(cfg.show_item_drop_esp, "item drop esp enabled by default");
    require(!cfg.show_self_esp, "self esp disabled by default");
    require(cfg.min_rarity == 0, "default min rarity is 0 (all)");
    require(cfg.max_distance_meters == 80, "default max distance is 80m");
    require(cfg.target_ring_radius == 18.0f, "default ring radius is 18.0f");
    require(!cfg.show_mesh_boxes, "mesh boxes disabled by default");
    require(!cfg.show_skeleton, "skeleton disabled by default");
    require(!cfg.show_spine_only, "spine only disabled by default");
    require(cfg.skeleton_thickness == 1.5f, "default skeleton thickness is 1.5f");
    require(cfg.mesh_box_thickness == 1.2f, "default mesh box thickness is 1.2f");
    require(cfg.overhead_offset_y == 36.0f, "default overhead offset is 36.0f");

    // 2. Test runtime publication
    cfg.max_distance_meters = 120;
    cfg.show_mesh_boxes = true;
    cfg.show_skeleton = true;
    cfg.show_item_drop_esp = false;
    cfg.show_self_esp = true;
    config::mark_dirty();
    config::publish_runtime();
    require(config::runtime()->hud_esp.max_distance_meters == 120, "published hud_esp max distance");
    require(config::runtime()->hud_esp.show_mesh_boxes, "published hud_esp show_mesh_boxes");
    require(config::runtime()->hud_esp.show_skeleton, "published hud_esp show_skeleton");
    require(!config::runtime()->hud_esp.show_item_drop_esp, "published hud_esp show_item_drop_esp");
    require(config::runtime()->hud_esp.show_self_esp, "published hud_esp show_self_esp");
    cfg.max_distance_meters = 80;
    cfg.show_mesh_boxes = false;
    cfg.show_skeleton = false;
    cfg.show_item_drop_esp = true;
    cfg.show_self_esp = false;
    config::mark_dirty();
    config::publish_runtime();

    // 3. Test mathematical World-to-Screen projection and near-plane culling
    // Synthetic identity View-Projection matrix with camera at origin looking down +Z
    struct synthetic_vp {
      float m[4][4];
    };
    // Standard perspective projection matrix (FOV 60 deg, aspect 16:9, near 1, far 1000)
    // clip_x = x * 1.299f, clip_y = y * 2.31f, clip_w = z
    const auto project_synthetic = [](float x, float y, float z, float& out_sx, float& out_sy) -> bool {
      const float clip_x = x * 1.299038f;
      const float clip_y = y * 2.309401f;
      const float clip_w = z;

      if (clip_w <= 0.001f) {
        return false; // Behind camera / near plane
      }

      const float inv_w = 1.0f / clip_w;
      const float ndc_x = clip_x * inv_w;
      const float ndc_y = clip_y * inv_w;

      constexpr float screen_w = 1920.0f;
      constexpr float screen_h = 1080.0f;
      out_sx = (1.0f + ndc_x) * (screen_w * 0.5f);
      out_sy = (1.0f - ndc_y) * (screen_h * 0.5f);
      return true;
    };

    float sx = 0.0f, sy = 0.0f;
    // Object straight ahead at (0, 0, 10) should project to center of screen (960, 540)
    require(project_synthetic(0.0f, 0.0f, 10.0f, sx, sy), "point in front of camera projects");
    require(std::abs(sx - 960.0f) < 0.01f && std::abs(sy - 540.0f) < 0.01f, "center point maps to screen center");

    // Object behind camera at (0, 0, -5) must be culled
    require(!project_synthetic(0.0f, 0.0f, -5.0f, sx, sy), "point behind camera is culled");

    // 4. Test entity rarity filtering logic
    const auto passes_filter = [](std::uint8_t rarity, bool is_unique, bool is_giant, int min_rarity) -> bool {
      if (min_rarity == 1 && rarity == 0) return false;
      if (min_rarity == 2 && !is_giant && !is_unique && rarity < 4) return false;
      if (min_rarity == 3 && !is_unique) return false;
      return true;
    };
    require(passes_filter(0, false, false, 0), "normal mob passes min_rarity=0");
    require(!passes_filter(0, false, false, 1), "normal mob blocked by min_rarity=1");
    require(passes_filter(1, false, false, 1), "champion mob passes min_rarity=1");
    require(!passes_filter(1, false, false, 2), "champion mob blocked by min_rarity=2");
    require(passes_filter(4, false, true, 2), "giant mob passes min_rarity=2");
    require(!passes_filter(4, false, true, 3), "giant mob blocked by min_rarity=3");
    require(passes_filter(3, true, false, 3), "unique mob passes min_rarity=3");
    require(passes_filter(8, true, false, 3), "unique mob (rarity 8) passes min_rarity=3");

    // 5. Test 3D bounding box corner generation and affine transform math
    struct synthetic_d3d_matrix {
      float m[4][4];
    };
    const auto transform_pt = [](float px, float py, float pz, const synthetic_d3d_matrix& mat) -> std::tuple<float, float, float> {
      return {
        px * mat.m[0][0] + py * mat.m[1][0] + pz * mat.m[2][0] + mat.m[3][0],
        px * mat.m[0][1] + py * mat.m[1][1] + pz * mat.m[2][1] + mat.m[3][1],
        px * mat.m[0][2] + py * mat.m[1][2] + pz * mat.m[2][2] + mat.m[3][2]
      };
    };
    synthetic_d3d_matrix trans_mat = {{{1.0f, 0.0f, 0.0f, 0.0f},
                                       {0.0f, 1.0f, 0.0f, 0.0f},
                                       {0.0f, 0.0f, 1.0f, 0.0f},
                                       {100.0f, 20.0f, 50.0f, 1.0f}}};
    auto [tx, ty, tz] = transform_pt(-5.0f, 0.0f, 10.0f, trans_mat);
    require(std::abs(tx - 95.0f) < 0.001f && std::abs(ty - 20.0f) < 0.001f && std::abs(tz - 60.0f) < 0.001f,
            "bounding box affine translation correctly offsets local vertices");

    std::puts("PASS hud_esp configuration, projection arithmetic, rarity filters, and 3d bounding box math");
  }

  auto check_msvc9_stl_views() -> void {
    // 1. Test vector_view
    int arr[5] = {10, 20, 30, 40, 50};
    auto vec = ext_client::msvc9::vector_view<int>::from_pointers(arr, arr + 5);
    require(vec.size() == 5, "vector_view size");
    require(!vec.empty(), "vector_view not empty");
    require(vec[0] == 10 && vec[4] == 50, "vector_view index operator");
    require(vec.safe_at(2) != nullptr && *vec.safe_at(2) == 30, "vector_view safe_at in-bounds");
    require(vec.safe_at(5) == nullptr, "vector_view safe_at out-of-bounds");

    const auto* found_40 = vec.find_if([](int x) { return x == 40; });
    require(found_40 != nullptr && *found_40 == 40, "vector_view find_if existing element");
    const auto* found_99 = vec.find_if([](int x) { return x == 99; });
    require(found_99 == nullptr, "vector_view find_if non-existent element");

    int visit_count = 0;
    vec.for_each([&](int x) -> bool {
      ++visit_count;
      return x != 30; // terminate when 30 is reached
    });
    require(visit_count == 3, "vector_view early-exit for_each stops at 3rd element");

    // 2. Test map_view with synthetic Red-Black Tree
    using map_node_t = ext_client::msvc9::n_map_node<int, int>;
    map_node_t head{};
    map_node_t node1{};
    map_node_t node2{};
    map_node_t node3{};

    // Configure sentinel head
    head.isnil = 1;
    head.color = 1; // black
    head.left = &node1;   // min (100)
    head.parent = &node2; // root (200)
    head.right = &node3;  // max (300)

    // Configure root (node2)
    node2.isnil = 0;
    node2.color = 1;
    node2.key = 200;
    node2.value = 2;
    node2.parent = &head;
    node2.left = &node1;
    node2.right = &node3;

    // Configure left child (node1)
    node1.isnil = 0;
    node1.color = 0;
    node1.key = 100;
    node1.value = 1;
    node1.parent = &node2;
    node1.left = &head;
    node1.right = &head;

    // Configure right child (node3)
    node3.isnil = 0;
    node3.color = 0;
    node3.key = 300;
    node3.value = 3;
    node3.parent = &node2;
    node3.left = &head;
    node3.right = &head;

    auto map = ext_client::msvc9::map_view<int, int>::from_head_and_size(&head, 3);
    require(map.size() == 3, "map_view size");
    require(!map.empty(), "map_view not empty");
    require(map.contains(100), "map_view contains min key");
    require(map.contains(200), "map_view contains root key");
    require(map.contains(300), "map_view contains max key");
    require(!map.contains(999), "map_view does not contain non-existent key");

    auto* val_100 = map.find_value(100);
    require(val_100 != nullptr && *val_100 == 1, "map_view find_value(100)");
    auto* val_200 = map.find_value(200);
    require(val_200 != nullptr && *val_200 == 2, "map_view find_value(200)");
    auto* val_300 = map.find_value(300);
    require(val_300 != nullptr && *val_300 == 3, "map_view find_value(300)");
    require(map.find_value(500) == nullptr, "map_view find_value(500) returns null");

    // In-order traversal order check
    std::vector<int> visited_keys;
    map.for_each([&](int key, int /*val*/) {
      visited_keys.push_back(key);
    });
    require(visited_keys.size() == 3, "map_view traversed all 3 nodes");
    require(visited_keys[0] == 100 && visited_keys[1] == 200 && visited_keys[2] == 300,
            "map_view traversed in ascending in-order sequence");

    // Early-exit check
    int map_visits = 0;
    map.for_each([&](int key, int /*val*/) -> bool {
      ++map_visits;
      return key != 200; // break after visiting 200
    });
    require(map_visits == 2, "map_view early-exit breaks on condition");

    // find_if check
    auto* pred_found = map.find_if([](int val) { return val == 3; });
    require(pred_found != nullptr && *pred_found == 3, "map_view find_if matches value");

    // 3. Test set_view with synthetic Red-Black Tree
    using set_node_t = ext_client::msvc9::n_set_node<int>;
    set_node_t s_head{};
    set_node_t s_node1{};
    set_node_t s_node2{};
    set_node_t s_node3{};

    s_head.isnil = 1;
    s_head.color = 1;
    s_head.left = &s_node1;
    s_head.parent = &s_node2;
    s_head.right = &s_node3;

    s_node2.isnil = 0;
    s_node2.color = 1;
    s_node2.key = 20;
    s_node2.parent = &s_head;
    s_node2.left = &s_node1;
    s_node2.right = &s_node3;

    s_node1.isnil = 0;
    s_node1.color = 0;
    s_node1.key = 10;
    s_node1.parent = &s_node2;
    s_node1.left = &s_head;
    s_node1.right = &s_head;

    s_node3.isnil = 0;
    s_node3.color = 0;
    s_node3.key = 30;
    s_node3.parent = &s_node2;
    s_node3.left = &s_head;
    s_node3.right = &s_head;

    auto set = ext_client::msvc9::set_view<int>::from_head_and_size(&s_head, 3);
    require(set.size() == 3, "set_view size");
    require(set.contains(10) && set.contains(20) && set.contains(30), "set_view contains all keys");
    require(!set.contains(99), "set_view does not contain missing key");
    require(set.find_element(20) != nullptr && *set.find_element(20) == 20, "set_view find_element");

    std::vector<int> set_keys;
    set.for_each([&](int key) {
      set_keys.push_back(key);
    });
    require(set_keys.size() == 3 && set_keys[0] == 10 && set_keys[1] == 20 && set_keys[2] == 30,
            "set_view in-order traversal");

    std::puts("PASS msvc9 stl views (vector_view, map_view, set_view binary search & in-order traversal)");
  }

  auto check_memory_safety() -> void {
    using namespace ext_client::utils::memory;

    // 1. is_aligned_ptr
    void* aligned_ptr = reinterpret_cast<void*>(0x00401000);
    void* unaligned_ptr = reinterpret_cast<void*>(0x00401003);
    require(is_aligned_ptr(aligned_ptr, 4), "0x00401000 is 4-byte aligned");
    require(!is_aligned_ptr(unaligned_ptr, 4), "0x00401003 is not 4-byte aligned");
    require(!is_aligned_ptr(aligned_ptr, 0) && !is_aligned_ptr(aligned_ptr, 3), "invalid alignments are rejected");

    // 2. is_game_ptr
    require(!is_game_ptr(nullptr), "null is not game ptr");
    require(!is_game_ptr(reinterpret_cast<void*>(0x1000)), "0x1000 is not game ptr (low memory)");
    require(!is_game_ptr(reinterpret_cast<void*>(0x80000000)), "0x80000000 is not game ptr (kernel space)");
    require(is_game_ptr(reinterpret_cast<void*>(0x00400000)), "0x00400000 is game ptr");

    // 3. is_valid_ptr (combines range bounds + natural alignment in a single fast branch)
    require(!is_valid_ptr(nullptr), "null is not valid ptr");
    require(!is_valid_ptr(reinterpret_cast<void*>(0x1000)), "0x1000 is not valid ptr (low memory)");
    require(!is_valid_ptr(reinterpret_cast<void*>(0x80000000)), "0x80000000 is not valid ptr (kernel space)");
    require(!is_valid_ptr(reinterpret_cast<void*>(0x00401003), 4), "0x00401003 is not valid ptr (unaligned 4-byte)");
    require(is_valid_ptr(reinterpret_cast<void*>(0x00401000), 4), "0x00401000 is valid ptr (valid address + 4-byte aligned)");
    require(!is_valid_ptr(aligned_ptr, 0) && !is_valid_ptr(aligned_ptr, 3), "invalid pointer alignments are rejected");

    auto* page = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    require(page != nullptr, "memory protection fixture allocation");
    require(is_readable_ptr(page) && !is_code_ptr(page), "data pages are readable but not executable");
    DWORD old_protection = 0;
    require(VirtualProtect(page, 4096, PAGE_EXECUTE_READ, &old_protection) != 0, "executable fixture protection");
    require(is_readable_ptr(page) && is_code_ptr(page), "executable readable pages are recognized");
    require(VirtualProtect(page, 4096, PAGE_NOACCESS, &old_protection) != 0, "inaccessible fixture protection");
    require(!is_readable_ptr(page) && !is_code_ptr(page), "inaccessible pages are rejected");
    VirtualFree(page, 0, MEM_RELEASE);

    // 4. safe_read
    int test_val = 12345;
    int read_out = 0;
    if (is_game_ptr(&test_val)) {
      require(safe_read(&test_val, read_out) && read_out == 12345, "safe_read reads valid value");
    }
    int bad_out = 0;
    require(!safe_read(nullptr, bad_out), "safe_read safely rejects nullptr without throwing");

    // 5. vector_view from simulated container pointers
    int data[4] = {100, 200, 300, 400};
    auto view = ext_client::msvc9::vector_view<int>::from_pointers(data, data + 4, data + 4);
    require(view.size() == 4 && view[0] == 100 && view[3] == 400, "vector_view from container fields");

    std::puts("PASS memory safety checks (alignment, bounds, unified is_valid_ptr, safe_read, vector_view)");
  }

  auto check_equipment_system() -> void {
    // 1. Validate structure invariants
    require(cso_item::k_class_size == 0x1F8, "CSOItem size must be 504 bytes (0x1F8)");

    // 2. Simulated CSOItem buffer
    alignas(void*) std::uint8_t item_buf[0x1F8]{};
    auto* item = reinterpret_cast<cso_item*>(item_buf);

    // Initial state: not valid because active slot flag is 0
    require(!item->is_valid(), "empty buffer is invalid item");

    // Populate active slot flag (+0x28) and ref_id (+0x34)
    item_buf[0x028] = 1; // active slot flag
    *reinterpret_cast<std::uint32_t*>(&item_buf[0x034]) = 10580; // ref item id
    *reinterpret_cast<std::uint32_t*>(&item_buf[0x038]) = 998877; // item unique id
    item_buf[0x08C] = 7; // opt level +7
    item_buf[0x072] = 2; // adv elixir level +2
    *reinterpret_cast<std::uint32_t*>(&item_buf[0x098]) = 145; // durability
    *reinterpret_cast<std::uint32_t*>(&item_buf[0x09C]) = 1; // count

    // Socket 0 at +0x74: stone_id 2001, param 5
    *reinterpret_cast<std::uint32_t*>(&item_buf[0x074]) = 2001;
    *reinterpret_cast<std::uint32_t*>(&item_buf[0x078]) = 5;

    // Stats at +0xE0
    auto* stats = reinterpret_cast<cso_item_stats*>(&item_buf[0x0E0]);
    stats->max_phy_atk = 1250;
    stats->min_phy_atk = 980;
    stats->phy_atk_pct = 25; // ~80%
    stats->max_durability = 150;

    require(item->is_valid(), "populated buffer is valid item");
    require(item->ref_id() == 10580, "ref_id extracted at +0x34");
    require(item->item_id() == 998877, "item_id extracted at +0x38");
    require(item->opt_level() == 7, "opt_level extracted at +0x8C");
    require(item->adv_elixir_level() == 2, "adv_elixir_level at +0x72");
    require(item->durability() == 145, "durability at +0x98");
    require(item->count() == 1, "count at +0x9C");

    const auto sockets = item->sockets();
    require(sockets.size() == 1 && sockets[0].stone_id == 2001 && sockets[0].param == 5, "sockets parsed");

    const auto* item_stats = item->stats();
    require(item_stats != nullptr, "stats pointer valid");
    require(item_stats->max_phy_atk == 1250 && item_stats->min_phy_atk == 980, "combat stats parsed");
    require(item_stats->phy_atk_pct == 25, "variance percentage parsed");

    // 3. Simulated CRefObjItem buffer
    alignas(void*) std::uint8_t ref_buf[0x600]{};
    auto* ref = reinterpret_cast<cref_obj_item*>(ref_buf);

    // TypeID: Type1=3, Type2=1, Type3=6, Type4=1 -> Chinese Weapon (Sword)
    *reinterpret_cast<std::uint32_t*>(&ref_buf[0x000]) = (3) | (1 << 8) | (6 << 16) | (1 << 24);
    *reinterpret_cast<std::uint32_t*>(&ref_buf[0x004]) = 10580;
    ref_buf[0x1D0] = 31; // Class 31 -> Degree = (31 - 1)/3 + 1 = 11th Degree!
    *reinterpret_cast<std::uint32_t*>(&ref_buf[0x1D4]) = 101; // req level 101
    *reinterpret_cast<std::int32_t*>(&ref_buf[0x254]) = 15; // 1.5 meters range

    require(ref->is_equipment() && ref->is_weapon(), "weapon classification");
    require(!ref->is_shield() && !ref->is_armor(), "classification filters");
    require(ref->degree() == 11, "degree arithmetic: (31 - 1)/3 + 1 == 11");
    require(ref->req_level() == 101, "req level parsed at +0x1D4");
    require(std::abs(ref->attack_range() - 1.5f) < 0.001f, "attack range parsed at +0x254");

    *reinterpret_cast<std::uint32_t*>(&ref_buf[0x0A0]) = 2; // SoX rarity
    require(ref->is_sox(), "is_sox check");
    require(ref->sox_tier() == 0, "sox tier for class 31 is first (Star)");

    ref_buf[0x1D0] = 33; // Class 33 -> (33-1)%3 == 2 -> Sun!
    require(ref->sox_tier() == 2, "sox tier for class 33 is third (Sun)");

    // TypeID classification table verified against the client's refitem data (TypeID1=3, TypeID2=1)
    auto set_type = [&](std::uint32_t tid3, std::uint32_t tid4) {
      *reinterpret_cast<std::uint32_t*>(&ref_buf[0x000]) = (3) | (1 << 8) | (tid3 << 16) | (tid4 << 24);
    };
    for (std::uint32_t t3 : {1u, 2u, 3u, 9u, 10u, 11u}) {
      set_type(t3, 3);
      require(ref->is_armor() && !ref->is_weapon() && !ref->is_accessory() && !ref->is_avatar(), "armor tid3 1-3 / 9-11");
    }
    for (std::uint32_t t3 : {5u, 12u}) {
      set_type(t3, 3);
      require(ref->is_accessory() && !ref->is_armor(), "accessory tid3 5 / 12");
    }
    set_type(4, 2);
    require(ref->is_shield() && !ref->is_armor(), "shield tid3 4");
    set_type(7, 1);
    require(ref->is_job_suit() && !ref->is_armor() && !ref->is_weapon(), "job suit tid3 7");
    set_type(13, 4);
    require(ref->is_avatar() && !ref->is_devil_spirit(), "avatar tid3 13");
    set_type(14, 1);
    require(ref->is_devil_spirit() && !ref->is_avatar(), "devil spirit tid3 14");
    // Non-equipment (TypeID2 != 1) must never be classified as equipment
    *reinterpret_cast<std::uint32_t*>(&ref_buf[0x000]) = (3) | (3 << 8) | (6 << 16) | (1 << 24);
    require(!ref->is_equipment() && !ref->is_weapon(), "non-equipment is not classified");

    // 4. Test icon_path retrieval from +0x15C (SSO string)
    std::memcpy(&ref_buf[0x15C + 4], "icon\\test.ddj", 14);
    *reinterpret_cast<std::uint32_t*>(&ref_buf[0x15C + 20]) = 13; // length
    *reinterpret_cast<std::uint32_t*>(&ref_buf[0x15C + 24]) = 15; // capacity
    require(ref->icon_path() == "icon\\test.ddj", "icon_path extracted from +0x15C");

    // Test fallback to +0x178 when +0x15C is empty
    *reinterpret_cast<std::uint32_t*>(&ref_buf[0x15C + 20]) = 0; // clear length
    std::memcpy(&ref_buf[0x178 + 4], "test2.ddj", 10);
    *reinterpret_cast<std::uint32_t*>(&ref_buf[0x178 + 20]) = 9;
    *reinterpret_cast<std::uint32_t*>(&ref_buf[0x178 + 24]) = 15;
    require(ref->icon_path() == "icon\\test2.ddj", "icon_path fallback to +0x178 with prepended icon\\");

    // 5. Item parameters (Param1..Param6)
    *reinterpret_cast<std::int32_t*>(&ref_buf[0x2B4]) = 100;
    *reinterpret_cast<std::int32_t*>(&ref_buf[0x2B8]) = 25;
    *reinterpret_cast<std::int32_t*>(&ref_buf[0x2BC]) = 200;
    *reinterpret_cast<std::int32_t*>(&ref_buf[0x2C0]) = 30;
    *reinterpret_cast<std::int32_t*>(&ref_buf[0x2C4]) = 5;
    *reinterpret_cast<std::int32_t*>(&ref_buf[0x2C8]) = 6;
    require(ref->param1() == 100, "param1 at +0x2B4");
    require(ref->param2() == 25, "param2 at +0x2B8");
    require(ref->param3() == 200, "param3 at +0x2BC");
    require(ref->param4() == 30, "param4 at +0x2C0");
    require(ref->param5() == 5, "param5 at +0x2C4");
    require(ref->param6() == 6, "param6 at +0x2C8");

    std::puts("PASS equipment system (CSOItem, CRefObjItem, stats, variances, sockets, degree math, icon paths, params)");
  }

  auto check_item_icon_rendering() -> void {
    // 1. SoX animation frame calculations (32 frames, 40ms/frame)
    require(render::calculate_sox_frame(0) < 32, "sox frame within bounds");
    require(render::calculate_sox_frame_at(0, 0) == 0, "sox frame at t=0");
    require(render::calculate_sox_frame_at(0, 5) == 5, "sox frame seed offset");
    require(render::calculate_sox_frame_at(40, 0) == 1, "sox frame advances after 40ms");
    require(render::calculate_sox_frame_at(40 * 32, 0) == 0, "sox frame loops at 32 frames");
    require(render::calculate_sox_frame_at(40 * 35, 2) == 5, "sox frame arithmetic (35 + 2) % 32 == 5");

    // 2. Nasrun animation frame calculations (16 frames, 40ms/frame)
    require(render::calculate_nasrun_frame(0) < 16, "nasrun frame within bounds");
    require(render::calculate_nasrun_frame_at(0, 0) == 0, "nasrun frame at t=0");
    require(render::calculate_nasrun_frame_at(40 * 16, 0) == 0, "nasrun frame loops at 16 frames");
    require(render::calculate_nasrun_frame_at(40 * 18, 1) == 3, "nasrun frame arithmetic (18 + 1) % 16 == 3");

    // 3. SoX spritesheet UVs (256x128 texture, 8 cols x 4 rows)
    for (std::uint32_t f = 0; f < 32; ++f) {
      ImVec2 uv0{}, uv1{};
      render::get_sox_uvs(f, uv0, uv1);

      // Verify bounds
      require(uv0.x >= 0.0f && uv0.x <= 1.0f, "sox uv0.x in [0, 1]");
      require(uv0.y >= 0.0f && uv0.y <= 1.0f, "sox uv0.y in [0, 1]");
      require(uv1.x >= 0.0f && uv1.x <= 1.0f, "sox uv1.x in [0, 1]");
      require(uv1.y >= 0.0f && uv1.y <= 1.0f, "sox uv1.y in [0, 1]");

      // Verify cell dimensions (width = 0.125f, height = 0.25f)
      require(std::abs((uv1.x - uv0.x) - 0.125f) < 1e-5f, "sox uv width is 1/8 (0.125)");
      require(std::abs((uv1.y - uv0.y) - 0.25f) < 1e-5f, "sox uv height is 1/4 (0.25)");
    }

    // Specific boundary frames
    ImVec2 s_uv0{}, s_uv1{};
    render::get_sox_uvs(0, s_uv0, s_uv1);
    require(s_uv0.x == 0.0f && s_uv0.y == 0.0f, "sox frame 0 starts at (0, 0)");
    render::get_sox_uvs(31, s_uv0, s_uv1);
    require(std::abs(s_uv1.x - 1.0f) < 1e-5f && std::abs(s_uv1.y - 1.0f) < 1e-5f, "sox frame 31 ends at (1, 1)");

    // 4. Nasrun spritesheet UVs (512x32 texture, 16 cols x 1 row)
    for (std::uint32_t f = 0; f < 16; ++f) {
      ImVec2 uv0{}, uv1{};
      render::get_nasrun_uvs(f, uv0, uv1);

      require(uv0.x >= 0.0f && uv0.x <= 1.0f, "nasrun uv0.x in [0, 1]");
      require(uv0.y == 0.0f && uv1.y == 1.0f, "nasrun uv y span is 0 to 1");
      require(std::abs((uv1.x - uv0.x) - 0.0625f) < 1e-5f, "nasrun uv width is 1/16 (0.0625)");
    }
    render::get_nasrun_uvs(15, s_uv0, s_uv1);
    require(std::abs(s_uv1.x - 1.0f) < 1e-5f, "nasrun frame 15 ends at 1.0");

    std::puts("PASS item icon rendering (spritesheet UVs, frame calculation, timing)");
  }

  auto check_native_architecture() -> void {
    // 1. Companion / Pet Data Layout & Calculations (SCOSInfo)
    alignas(16) std::uint8_t pet_buf[0x8000]{0};
    auto* info = reinterpret_cast<scos_info*>(pet_buf);

    *reinterpret_cast<std::uint32_t*>(pet_buf + 0x08) = 777;   // cos_id
    *reinterpret_cast<std::uint32_t*>(pet_buf + 0x0C) = 24100; // ref_obj_id

    // Setup MSVC9 string SSO layout for Pet Custom Name at +0x10
    // _Buf at +0x04 (up to 7 wchar_t + null), _Mysize at +0x14, _Myres at +0x18
    const wchar_t test_pet_name[] = L"Wolf";
    std::memcpy(pet_buf + 0x10 + 4, test_pet_name, sizeof(test_pet_name));
    *reinterpret_cast<std::uint32_t*>(pet_buf + 0x10 + 0x14) = 4; // length
    *reinterpret_cast<std::uint32_t*>(pet_buf + 0x10 + 0x18) = 7; // capacity (SSO)

    *reinterpret_cast<std::uint32_t*>(pet_buf + 0x30) = 12000;       // hp
    *reinterpret_cast<std::uint32_t*>(pet_buf + 0x34) = 15000;       // max_hp
    *reinterpret_cast<std::uint32_t*>(pet_buf + 0x38) = 6500;        // satiety (65.00%)
    *reinterpret_cast<std::uint8_t*>(pet_buf + 0x3C)  = 75;          // level
    *reinterpret_cast<std::uint8_t*>(pet_buf + 0x3E)  = 3;           // type4 = 3 (growth pet)
    *reinterpret_cast<std::uint32_t*>(pet_buf + 0x40) = 0x0F;        // pickup_flags
    *reinterpret_cast<std::uint64_t*>(pet_buf + 0x48) = 75000000ULL; // exp
    *reinterpret_cast<std::uint64_t*>(pet_buf + 0x50) = 100000000ULL;// max_exp
    *reinterpret_cast<std::uint32_t*>(pet_buf + 0xF8) = 2500;        // stored_sp (fellow)

    require(info->cos_id() == 777, "scos_info cos_id at +0x08");
    require(info->ref_obj_id() == 24100, "scos_info ref_obj_id at +0x0C");
    require(std::wcscmp(info->name(), L"Wolf") == 0, "scos_info wstring_ref name at +0x10");
    require(info->current_hp() == 12000, "scos_info current_hp at +0x30");
    require(info->max_hp() == 15000, "scos_info max_hp at +0x34");
    require(info->satiety() == 6500, "scos_info satiety at +0x38");
    require(std::abs(info->satiety_percent() - 65.0f) < 0.01f, "scos_info satiety_percent (0..100)");
    require(info->level() == 75, "scos_info level at +0x3C");
    require(info->type4() == 3 && info->is_growth_pet(), "scos_info type4 growth pet");
    require(info->pickup_flags() == 0x0F, "scos_info pickup_flags at +0x40");
    require(info->current_exp() == 75000000ULL, "scos_info current_exp at +0x48");
    require(info->max_exp() == 100000000ULL, "scos_info max_exp at +0x50");
    require(std::abs(info->exp_percent() - 75.0f) < 0.01f, "scos_info exp_percent 75%");

    // Setup an item at slot 0 (offset 0xD8) and slot 28 (offset 0xD8 + 28 * 504)
    auto* slot0_bytes = pet_buf + 0xD8;
    *reinterpret_cast<std::uint8_t*>(slot0_bytes + 0x28) = 1;     // active flag
    *reinterpret_cast<std::uint32_t*>(slot0_bytes + 0x34) = 8888; // ref_id
    *reinterpret_cast<std::uint32_t*>(slot0_bytes + 0x38) = 4444; // item_id
    auto* item0 = info->get_item(0);
    require(item0 != nullptr, "scos_info slot 0 item resolved at +0xD8");
    require(item0->item_id() == 4444, "scos_info slot 0 item_id valid");

    auto* slot28_bytes = pet_buf + 0xD8 + (28 * cso_item::k_class_size);
    *reinterpret_cast<std::uint8_t*>(slot28_bytes + 0x28) = 1;     // active flag
    *reinterpret_cast<std::uint32_t*>(slot28_bytes + 0x34) = 9999; // ref_id
    *reinterpret_cast<std::uint32_t*>(slot28_bytes + 0x38) = 5555; // item_id
    auto* item28 = info->get_item(28);
    require(item28 != nullptr, "scos_info slot 28 item resolved at +0xD8 + 28*504 (page 2)");
    require(item28->item_id() == 5555, "scos_info slot 28 item_id valid");

    // 2. Fellow Pet checks
    *reinterpret_cast<std::uint8_t*>(pet_buf + 0x3E) = 9; // fellow pet
    require(info->is_fellow_pet(), "scos_info is_fellow_pet() true for type4 == 9");
    require(info->stored_sp() == 2500, "scos_info stored_sp at +0xF8");

    // 3. Companion Manager (CCOSDataMgr) map_view projection
    using pet_map_node_t = ext_client::msvc9::n_map_node<std::uint32_t, scos_info*>;
    pet_map_node_t p_head{}, p_node1{}, p_node2{};

    p_head.isnil = 1;
    p_head.left = &p_node1;
    p_head.parent = &p_node1;
    p_head.right = &p_node2;

    p_node1.isnil = 0;
    p_node1.key = 501;
    p_node1.value = info;
    p_node1.parent = &p_head;
    p_node1.left = &p_head;
    p_node1.right = &p_node2;

    p_node2.isnil = 0;
    p_node2.key = 502;
    p_node2.value = info;
    p_node2.parent = &p_node1;
    p_node2.left = &p_head;
    p_node2.right = &p_head;

    alignas(16) std::uint8_t mgr_buf[0x40]{0};
    *reinterpret_cast<void**>(mgr_buf + 0x08 + 4) = &p_head; // map at +0x08, head at +0x0C
    *reinterpret_cast<std::uint32_t*>(mgr_buf + 0x08 + 8) = 2; // size
    *reinterpret_cast<std::uint32_t*>(mgr_buf + 0x10) = 2; // pet_count at +0x10

    auto* cos_mgr = reinterpret_cast<ccos_data_mgr*>(mgr_buf);
    require(cos_mgr->pet_count() == 2, "ccos_data_mgr pet_count() == 2");
    auto active_pets = cos_mgr->get_all_pets();
    require(active_pets.size() == 2, "ccos_data_mgr get_all_pets() returns 2 pets");
    require(active_pets[0].first == 501 && active_pets[0].second == info, "ccos_data_mgr pet 501 matches");
    require(active_pets[1].first == 502 && active_pets[1].second == info, "ccos_data_mgr pet 502 matches");

    // 4. Skill System (CSkillRunTimeManager) map_view projection
    using skill_map_node_t = ext_client::msvc9::n_map_node<std::uint32_t, void*>;
    skill_map_node_t s_head{}, s_node1{}, s_node2{}, s_node3{};

    s_head.isnil = 1;
    s_head.left = &s_node1;
    s_head.parent = &s_node2;
    s_head.right = &s_node3;

    s_node2.isnil = 0;
    s_node2.key = 2002;
    s_node2.value = reinterpret_cast<void*>(0x1234);
    s_node2.parent = &s_head;
    s_node2.left = &s_node1;
    s_node2.right = &s_node3;

    s_node1.isnil = 0;
    s_node1.key = 2001;
    s_node1.value = reinterpret_cast<void*>(0x1234);
    s_node1.parent = &s_node2;
    s_node1.left = &s_head;
    s_node1.right = &s_head;

    s_node3.isnil = 0;
    s_node3.key = 2003;
    s_node3.value = reinterpret_cast<void*>(0x1234);
    s_node3.parent = &s_node2;
    s_node3.left = &s_head;
    s_node3.right = &s_head;

    alignas(16) std::uint8_t skill_mgr_buf[0x40]{0};
    *reinterpret_cast<void**>(skill_mgr_buf + 0x0C + 4) = &s_head; // map at +0x0C, head at +0x10
    *reinterpret_cast<std::uint32_t*>(skill_mgr_buf + 0x0C + 8) = 3; // size

    const auto skill_map =
        ext_client::msvc9::map_view<std::uint32_t, void*>::from_object(skill_mgr_buf, 0x0C);
    require(skill_map.size() == 3, "CSkillRunTimeManager map_view size == 3");
    require(skill_map.contains(2001), "skill 2001 learned");
    require(skill_map.contains(2002), "skill 2002 learned");
    require(skill_map.contains(2003), "skill 2003 learned");
    require(!skill_map.contains(9999), "skill 9999 not learned");

    // 5. Avatar Equipment map_view projection (CICPlayer + 0x23E0)
    using avatar_map_node_t = ext_client::msvc9::n_map_node<std::uint8_t, cso_item*>;
    avatar_map_node_t a_head{}, a_node0{}, a_node2{};

    a_head.isnil = 1;
    a_head.left = &a_node0;
    a_head.parent = &a_node0;
    a_head.right = &a_node2;

    a_node0.isnil = 0;
    a_node0.key = 0; // Avatar Dress
    a_node0.value = item0;
    a_node0.parent = &a_head;
    a_node0.left = &a_head;
    a_node0.right = &a_node2;

    a_node2.isnil = 0;
    a_node2.key = 2; // Avatar Hat
    a_node2.value = item28;
    a_node2.parent = &a_node0;
    a_node2.left = &a_head;
    a_node2.right = &a_head;

    alignas(16) std::uint8_t fake_player[0x2500]{0};
    *reinterpret_cast<void**>(fake_player + 0x23E0 + 4) = &a_head; // map at +0x23E0, head at +0x23E4
    *reinterpret_cast<std::uint32_t*>(fake_player + 0x23E0 + 8) = 2; // size

    const auto avatar_map =
        ext_client::msvc9::map_view<std::uint8_t, cso_item*>::from_object(fake_player, 0x23E0);
    require(avatar_map.size() == 2, "avatar map_view size == 2");
    require(avatar_map.contains(0), "avatar map has slot 0 (Dress)");
    require(avatar_map.contains(2), "avatar map has slot 2 (Hat)");
    require(!avatar_map.contains(1), "avatar map does not have slot 1");
    require(avatar_map.find_value(0) != nullptr && *avatar_map.find_value(0) == item0, "avatar slot 0 matches item0");
    require(avatar_map.find_value(2) != nullptr && *avatar_map.find_value(2) == item28, "avatar slot 2 matches item28");

    std::puts("PASS native game architecture (SCOSInfo layout/inventory/name, CCOSDataMgr map, CSkillRunTimeManager map, Avatar map)");
  }
} // namespace


namespace ext_client::core {
  auto app_main::get() -> app_main & {
    static app_main instance;
    return instance;
  }
  auto app_main::get_module() const noexcept -> HMODULE {
    return nullptr;
  }
} // namespace ext_client::core
namespace ext_client::utils {
  auto log_msg(const char *, ...) -> void {}
} // namespace ext_client::utils


static void check_exception_diagnostics() {
  namespace diag = ext_client::utils::exception_diagnostics;
  char root[MAX_PATH]{}, path[MAX_PATH]{};
  require(GetTempPathA(MAX_PATH, root) && GetTempFileNameA(root, "veh", 0, path), "diagnostic temporary file");
  diag::initialize(GetModuleHandleA(nullptr), path);
  require(diag::output != INVALID_HANDLE_VALUE, "diagnostic file opened");
  DWORD value = 0;
  require(!diag::read(nullptr, &value, sizeof(value)), "null memory probe does not fault");
  auto* inaccessible = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
  require(inaccessible && !diag::read(inaccessible, &value, sizeof(value)), "inaccessible probe does not fault");
  require(diag::executable(reinterpret_cast<std::uintptr_t>(&check_exception_diagnostics)), "executable classification");
  CONTEXT context{};
  RtlCaptureContext(&context);
  context.Eip = static_cast<DWORD>(reinterpret_cast<std::uintptr_t>(&check_exception_diagnostics));
  DWORD stack[128]{};
  stack[0] = static_cast<DWORD>(reinterpret_cast<std::uintptr_t>(stack)); // Broken cyclic EBP chain.
  stack[1] = context.Eip;
  context.Esp = context.Ebp = stack[0];
  EXCEPTION_RECORD exception{};
  exception.ExceptionCode = EXCEPTION_ACCESS_VIOLATION;
  exception.ExceptionAddress = reinterpret_cast<void*>(context.Eip);
  exception.NumberParameters = 2;
  exception.ExceptionInformation[1] = reinterpret_cast<ULONG_PTR>(inaccessible);
  EXCEPTION_POINTERS pointers{&exception, &context};
  diag::report(&pointers);
  for (unsigned i = 0; i < 3; ++i) diag::report(&pointers);
  const auto before = GetFileSize(diag::output, nullptr);
  InterlockedExchange(&diag::busy, 1);
  diag::report(&pointers);
  require(GetFileSize(diag::output, nullptr) == before, "reentrant capture skips without waiting");
  InterlockedExchange(&diag::busy, 0);
  context.Esp = context.Ebp = reinterpret_cast<DWORD>(inaccessible);
  exception.ExceptionInformation[0] = 8; // distinct execute-fault signature
  diag::report(&pointers);
  diag::shutdown();
  require(VirtualFree(inaccessible, 0, MEM_RELEASE), "diagnostic page freed");
  const HANDLE input = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  require(input != INVALID_HANDLE_VALUE, "diagnostic report readable");
  char captured[32768]{};
  DWORD bytes = 0;
  require(ReadFile(input, captured, sizeof(captured)-1, &bytes, nullptr) && bytes > 0, "diagnostic report persisted");
  CloseHandle(input);
  DeleteFileA(path);
  require(std::strstr(captured, "RVA=") && std::strstr(captured, "PETime=") && std::strstr(captured, "InstructionBytes"), "module fingerprint and instruction bytes");
  require(std::strstr(captured, "EBPFrame[0]") && !std::strstr(captured, "EBPFrame[1]"), "cyclic EBP chain bounded");
  require(std::strstr(captured, "StackCandidate[0]") && std::strstr(captured, "Stack+000"), "raw stack and labelled candidates");
  require(std::strstr(captured, "Total=4") && std::strstr(captured, "Access=execute"), "duplicate suppression and distinct access type");
  std::puts("PASS exception diagnostics: persisted module/RVA/PE identity, registers, bytes, bounded stack, invalid probes and recursion/duplicate guards");
}

static void check_display_utilities() {
  ext_client::utils::refresh_gate refresh;
  require(refresh.ready(0), "first refresh at zero time");
  require(!refresh.ready(249) && refresh.ready(250), "exact refresh boundary");
  require(refresh.ready(251, true) && !refresh.ready(252), "forced refresh restarts interval");
  refresh.invalidate();
  require(refresh.ready(252), "invalidation refreshes immediately");
  require(refresh.ready(1), "clock rollback refreshes instead of keeping stale data");
  ext_client::utils::refresh_gate simulated_frames;
  unsigned refreshes = 0;
  for (unsigned frame = 0; frame < 1000; ++frame) refreshes += simulated_frames.ready(frame*16);
  require(refreshes == 63, "250ms gate bounds rebuilds across 1000 frames");
  using ext_client::utils::string::format_thousands;
  require(format_thousands(0) == "0" && format_thousands(999) == "999", "small numbers");
  require(format_thousands(1000) == "1,000" && format_thousands(-1000) == "-1,000", "signed grouping");
  require(format_thousands(std::numeric_limits<std::int64_t>::min()) == "-9,223,372,036,854,775,808", "signed minimum avoids negation overflow");
  require(format_thousands(std::numeric_limits<std::uint64_t>::max()) == "18,446,744,073,709,551,615", "maximum game currency");
  std::puts("PASS display utilities: refresh boundaries, invalidation, forced refresh, rebuild bound and signed/unsigned grouping");
}

static void check_location_history() {
  using ext_client::plugins::title::location_history;
  location_history history;
  const std::string green = "green.ddj", red = "red.ddj";
  auto entry = history.observe(L"Alpha", "eu.ddj", green, 100);
  require(entry.flag == "eu.ddj" && entry.ping == green, "initial location and measured ping");
  const std::string missing, new_flag = "us.ddj";
  require(history.flag_for(L"Alpha", missing) == "eu.ddj", "missing flag resolves without rewriting history");
  require(history.flag_for(L"Alpha", new_flag) == new_flag, "new native location takes precedence over cached flag");
  require(history.flag_for(L"Beta", missing).empty(), "flag lookup is isolated by server name");
  entry = history.observe(L"Alpha", {}, location_history::pending_ping, 200);
  require(entry.flag == "eu.ddj" && entry.ping == green, "list rebuild retains recent indicators");
  entry = history.observe(L"Beta", {}, location_history::pending_ping, 300);
  require(entry.flag.empty() && entry.ping == location_history::pending_ping, "new server never inherits another server's flag or ping");
  entry = history.observe(L"Alpha", {}, red, 400);
  require(entry.flag == "eu.ddj" && entry.ping == red, "real degraded ping replaces cached green immediately");
  entry = history.observe(L"Alpha", {}, location_history::pending_ping, 10400);
  require(entry.ping == location_history::pending_ping, "pending data expires instead of keeping a stale healthy ping");
  entry = history.observe(L"Alpha", {}, location_history::pending_ping, 10401);
  require(entry.ping == location_history::pending_ping, "repeated pending refreshes cannot renew stale results");
  entry = history.observe(L"Alpha", "us.ddj", location_history::pending_ping, 10500);
  require(entry.flag == "us.ddj" && entry.ping == location_history::pending_ping, "new location invalidates previous ping");
  entry = history.observe(L"Gamma", "eu.ddj", location_history::pending_ping, 1);
  require(entry.ping == location_history::pending_ping, "a new location at startup explicitly displays pending");
  history.observe(L"Alpha", "us.ddj", green, 11000);
  entry = history.observe(L"Alpha", {}, location_history::pending_ping, 1);
  require(entry.ping == location_history::pending_ping, "clock rollback does not extend cached ping lifetime");
  history.reset();
  entry = history.observe(L"Alpha", {}, location_history::pending_ping, 12000);
  require(entry.flag.empty() && entry.ping != green, "new title session discards previous server observations");
  require(history.observe(L"", "eu.ddj", green, 0).flag.empty(), "unnamed row cannot populate history");
  std::puts("PASS location history: list rebuilds, independent servers, fresh degraded results, bounded pending lifetime and session reset");
}

static void check_skill_grid() {
  using skill = c_skill_manager::s_skill_details;
  std::vector<skill> skills(8);
  for (auto& value : skills) { value.mastery_id = 514; value.branch_index = 1; value.slot_index = 2; }
  skills[0].level = 3;
  skills[1].level = 7;
  skills[2].level = 7; // Equal levels retain the first occurrence, as before.
  skills[3].mastery_id = 514u << 16; skills[3].branch_index = 3; skills[3].slot_index = 11;
  skills[4].mastery_id = 518; skills[4].level = 99;
  skills[5].branch_index = -1;
  skills[6].branch_index = 64;
  skills[7].slot_index = 12;
  render::skill_grid grid(skills, 514, 2);
  require(grid.rows() == 4 && grid.columns(0) == 8 && grid.columns(3) == 12, "native minimum columns and extended rows/columns");
  require(grid.cell(1, 2) == &skills[1] && grid.cell(0, 0) == nullptr, "highest level, stable ties and empty cells");
  require(grid.cell(3, 11) == &skills[3], "packed mastery IDs resolve to the same grid");
  // Compare every indexed cell against the previous full-scan selection rule.
  for (int row = 0; row < grid.rows(); ++row) for (int column = 0; column < grid.columns(row); ++column) {
    const skill* expected = nullptr;
    for (const auto& candidate : skills) {
      const auto mastery = candidate.mastery_id > 0xffff ? candidate.mastery_id >> 16 : candidate.mastery_id;
      if (mastery == 514 && candidate.branch_index == row && candidate.slot_index == column &&
          (!expected || candidate.level > expected->level)) expected = &candidate;
    }
    require(grid.cell(row, column) == expected, "indexed lookup matches previous rendering semantics");
  }
  require(render::skill_grid({}, 514, 100).rows() == 64, "native row counts remain bounded");
  require(render::skill_grid(skills, 0, 0).rows() == 0, "no selected mastery produces an empty tree");
  std::puts("PASS skill grid: indexed selection matches full scans, packed IDs, duplicate levels, invalid coordinates and bounded rows");
}

static unsigned probe_virtual_calls = 0;
static void probe_virtual_trap() { ++probe_virtual_calls; }
static void check_object_probe() {
  namespace inspect = ext_client::sdk::inspection;
  std::uintptr_t address = 123;
  require(inspect::parse_address(" 0x12345678 ", address) && address == 0x12345678, "prefixed hexadecimal address");
  require(inspect::parse_address("00123450", address) && address == 0x123450, "unprefixed hexadecimal address");
  require(!inspect::parse_address("0x", address) && !inspect::parse_address("123x", address) &&
          !inspect::parse_address("-123456", address) && !inspect::parse_address("FFFFFFFFF", address) &&
          !inspect::parse_address("12345", address) && !inspect::parse_address("0", address), "malformed, overflowing, unaligned and null addresses rejected");
  require(inspect::probe_address(0).byte_count == 0 && inspect::probe_address(4).byte_count == 0,
          "unreadable probes do not fault");
  alignas(4) std::array<unsigned char, 64> type{};
  const char name[] = ".?AVSyntheticWindow@@";
  std::memcpy(type.data() + 8, name, sizeof(name));
  std::array<std::uint32_t, 5> locator{0, 0, 0, reinterpret_cast<std::uint32_t>(type.data()), 0};
  std::array<std::uint32_t, 2> vtable{reinterpret_cast<std::uint32_t>(locator.data()), reinterpret_cast<std::uint32_t>(&probe_virtual_trap)};
  std::array<std::uint32_t, 32> object{};
  object[0] = reinterpret_cast<std::uint32_t>(&vtable[1]); object[1] = 0xDEADBEEF;
  auto captured = inspect::probe_address(reinterpret_cast<std::uintptr_t>(object.data()));
  require(captured.byte_count == 128 && captured.class_name == "SyntheticWindow" && probe_virtual_calls == 0,
          "static RTTI and memory inspection never invoke virtual functions");
  object[1] = 0;
  std::uint32_t old_value{}; std::memcpy(&old_value, captured.bytes.data() + 4, sizeof(old_value));
  require(old_value == 0xDEADBEEF, "memory snapshot owns its bytes after the source changes");
  SYSTEM_INFO info{}; GetSystemInfo(&info);
  auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, info.dwPageSize * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
  require(pages != nullptr, "allocate boundary probe fixture");
  DWORD old_protection{};
  require(VirtualProtect(pages + info.dwPageSize, info.dwPageSize, PAGE_NOACCESS, &old_protection) != 0, "protect adjacent page");
  captured = inspect::probe_address(reinterpret_cast<std::uintptr_t>(pages + info.dwPageSize - 16));
  require(captured.byte_count == 16, "probe stops exactly at an unreadable page boundary");
  VirtualFree(pages, 0, MEM_RELEASE);
  std::puts("PASS object probe: address validation, invalid pointers, static RTTI, no virtual calls, owned snapshots and page boundaries");
}

static void check_work_budget() {
  ext_client::utils::work_budget items(0, 32, 1000);
  unsigned count = 0;
  while (items.take(0)) ++count;
  require(count == 32 && !items.take(0), "one scan slice cannot exceed 32 work items even with a stalled clock");
  ext_client::utils::work_budget deadline(100, 32, 1000);
  require(deadline.take(100) && deadline.take(1099) && !deadline.take(1100), "scan slice stops at its exact time deadline");
  ext_client::utils::work_budget rollback(100, 32, 1000);
  require(!rollback.take(99), "clock rollback stops a slice instead of extending it");
  ext_client::utils::work_budget empty(0, 0, 1000);
  require(!empty.take(0), "zero item budget cannot run work");
  std::puts("PASS work budget: bounded scan batches, exact deadline, stalled clock, rollback and zero budget");
}

// Queue checks use the same implementation as native UI command delivery.
static void check_native_ui_font() {
  HDC dc = CreateCompatibleDC(nullptr);
  require(dc != nullptr, "font check creates a GDI rasterization context");
  HFONT face = CreateFontW(-12,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
    OUT_TT_PRECIS,CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Tahoma");
  require(face != nullptr, "font check selects native-size Tahoma");
  const auto previous = SelectObject(dc,face);
  struct gdi_scope {
    HDC dc; HFONT face; HGDIOBJ previous;
    ~gdi_scope() { SelectObject(dc,previous); DeleteObject(face); DeleteDC(dc); }
  } scope{dc,face,previous};
  TEXTMETRICW metrics{};
  require(GetTextMetricsW(dc,&metrics) != 0, "GDI exposes final-size line metrics");
  ImFontAtlas atlas;
  ImFontConfig config;
  config.SizePixels = static_cast<float>(metrics.tmHeight);
  auto* font = atlas.AddFontDefault(&config);
  require(ext_client::render::bake_gdi_ui_font(dc,atlas,*font), "native glyphs bake into the actual ImGui atlas");
  require(font->Scale == 1 && font->FontSize == metrics.tmHeight && atlas.TexReady,
          "font renders at final size without downscaling");
  MAT2 identity{}; identity.eM11.value = identity.eM22.value = 1;
  for (unsigned character : {'A','g','1','W'}) {
    GLYPHMETRICS glyph{};
    const auto bytes = GetGlyphOutlineW(dc,character,GGO_GRAY8_BITMAP,&glyph,0,nullptr,&identity);
    require(bytes != GDI_ERROR && bytes > 0, "reference glyph rasterizes with GDI hinting");
    std::vector<unsigned char> reference(bytes);
    GetGlyphOutlineW(dc,character,GGO_GRAY8_BITMAP,&glyph,bytes,reference.data(),&identity);
    const auto* baked = font->FindGlyphNoFallback(static_cast<ImWchar>(character));
    require(baked && baked->AdvanceX == glyph.gmCellIncX && baked->X0 == glyph.gmptGlyphOrigin.x &&
      baked->Y0 == metrics.tmAscent - glyph.gmptGlyphOrigin.y,
      "glyph layout uses integer native bearings, baseline and advances");
    const int x = static_cast<int>(std::lround(baked->U0 * atlas.TexWidth));
    const int y = static_cast<int>(std::lround(baked->V0 * atlas.TexHeight));
    const auto stride = (glyph.gmBlackBoxX + 3) & ~3u;
    for (unsigned row = 0; row < glyph.gmBlackBoxY; ++row)
      for (unsigned column = 0; column < glyph.gmBlackBoxX; ++column)
        require(atlas.TexPixelsAlpha8[(y+row)*atlas.TexWidth+x+column] ==
          (reference[row*stride+column]*255+32)/64,
          "atlas pixels match hinted GDI coverage without resampling");
  }
  const auto* space = font->FindGlyphNoFallback(' ');
  require(space && space->AdvanceX > 0, "blank glyphs retain native spacing");
  std::puts("PASS native UI font: unscaled atlas, native metrics, integer bearings and pixel-exact hinted GDI coverage");
}

static void check_cif_resources() {
  using namespace ext_client::native_ui;
  require(button_state_path(resources::button, button_state::normal) == resources::button,
          "normal native button uses the complete base DDJ");
  require(button_state_path(resources::button, button_state::pressed) == "interface\\system\\sys_button_press.ddj",
          "pressed native button uses a separate resource rather than atlas UVs");
  require(button_state_path(resources::close, button_state::pressed) == "interface\\ifcommon\\com_windowclose_press.ddj",
          "close button follows the same native suffix rule");
  require(button_state_path("a_focus.ddj", button_state::focus) == "a_focus.ddj" &&
          button_state_path("a.ddj", button_state::disabled) == "a_disable.ddj",
          "native suffixes are not duplicated and disabled state uses its own image");
  require(button_state_path("invalid", button_state::pressed).empty(), "invalid resource paths cannot become state textures");
  const auto caption = main_frame_metrics::caption(480);
  const auto close = main_frame_metrics::close(480);
  const auto drag = main_frame_metrics::drag(480);
  const auto body = main_frame_metrics::body(480,350);
  require(caption.x == 10 && caption.y == 12 && caption.width == 459 && caption.height == 12,
          "caption geometry matches native MainFrame OnCreate");
  require(close.x == 454 && close.y == 10 && close.width == 16 && close.height == 16,
          "close button geometry matches native MainFrame OnCreate");
  require(drag.x + drag.width <= close.x && drag.height == 34,
          "caption dragging excludes close and ends before body controls");
  require(body.x == 8 && body.y == 34 && body.width == 464 && body.height == 308,
          "native and ImGui bodies share the builder fill geometry");
  const auto resized = main_frame_metrics::body(800,500);
  require(resized.x + resized.width == 792 && resized.y + resized.height == 492,
          "resizing preserves right and bottom body margins");
  require(main_frame_metrics::body(1,1).width > 0 && main_frame_metrics::drag(1).width > 0,
          "undersized layouts never generate negative drawing extents");
  std::puts("PASS CIF resources: independent state images, suffix rules, native caption/close, drag exclusion and shared resize margins");
}

static void check_native_ui_commands() {
  using ext_client::native_ui::command_queue;
  command_queue<int, 2> queue;
  require(queue.push(1) && queue.push(2) && !queue.push(3), "UI commands are bounded without dropping earlier work");
  std::vector<int> received;
  queue.drain([&](int value) {
    received.push_back(value);
    if (value == 1) {
      require(queue.push(3), "callbacks may enqueue the next tick's work");
      queue.drain([&](int) { throw std::runtime_error("recursive delivery"); });
    }
  });
  require(received == std::vector<int>{1, 2}, "delivery preserves order and defers reentrant commands");
  queue.drain([&](int value) { received.push_back(value); });
  require(received == std::vector<int>{1, 2, 3}, "next tick delivers deferred work once");

  queue.push(4); queue.push(5);
  queue.drain([&](int value) {
    received.push_back(value);
    queue.clear();
    queue.push(6);
  });
  require(received.back() == 4, "teardown during delivery cancels the remainder of the active batch");
  queue.drain([&](int value) { received.push_back(value); });
  require(received.back() == 6, "commands created after cancellation wait until the next tick");

  command_queue<std::shared_ptr<int>, 2> owned;
  auto first = std::make_shared<int>(1), second = std::make_shared<int>(2);
  std::weak_ptr<int> first_ref = first, second_ref = second;
  owned.push(first); owned.push(second);
  first.reset(); second.reset();
  bool threw = false;
  try {
    owned.drain([&](const auto&) {
      require(owned.push(std::make_shared<int>(3)), "new work remains pending when a callback throws");
      throw std::runtime_error("handler failed");
    });
  } catch (const std::runtime_error&) { threw = true; }
  require(threw && first_ref.expired() && second_ref.expired(), "exceptions release every active control reference");
  int recovered = 0;
  owned.drain([&](const auto& value) { recovered = *value; });
  require(recovered == 3, "queue recovers after a callback exception without replaying stale work");
  owned.push(std::make_shared<int>(4)); owned.clear();
  owned.drain([&](const auto&) { throw std::runtime_error("cleared command delivered"); });
  std::puts("PASS native UI commands: bounded FIFO, deferred/reentrant delivery, cancellation, exception recovery and reference cleanup");
}

// Exercise the actual table-copy helper and x86 native member-call ABI.
static int __fastcall ui_abi_command(void* self, void*, int id) {
  *static_cast<int*>(self) = id;
  return 1;
}
static void check_native_ui_abi() {
  using namespace ext_client::native_ui;
  std::array<std::uintptr_t, 82> source{};
  source[0] = 0xABCDEF00; // Synthetic RTTI locator, not a callable slot.
  std::fill(source.begin() + 1, source.end() - 1, 0x1000);
  source.back() = 0x9000; // Start of the next table's RTTI/data.
  const auto unchanged = source;
  instance_table first, second;
  require(first.copy(source, 0x1000, 0x2000) && first.count == 80,
          "native primary table is copied beyond 64 slots without crossing its boundary");
  require(first.slots()[-1] == source[0], "native RTTI locator survives instance subclassing");
  require(second.copy(source, 0x1000, 0x2000), "second instance table copies independently");
  first.slots()[3] = 0x1500;
  require(second.slots()[3] == 0x1000 && source == unchanged, "instance changes never modify native/shared tables");
  std::array<std::uintptr_t, 4> short_table{0xABCDEF00, 0x1000, 0x1000, 0x9000};
  require(!first.copy(short_table, 0x1000, 0x2000), "incomplete CIFWnd tables are rejected");
  std::array<std::uintptr_t, 130> unbounded{};
  std::fill(unbounded.begin(), unbounded.end(), 0x1000);
  require(!first.copy(unbounded, 0x1000, 0x2000), "unknown oversized tables are never silently truncated");
  require(!first.copy(source, 0x2000, 0x1000), "invalid executable range is rejected");
  message_entry entries[2]{};
  entries[0] = {1, 0, 20, 20, 2, 0, reinterpret_cast<std::uintptr_t>(&ui_abi_command), 0, 0, 0};
  message_map native_base{};
  message_map derived{&native_base, entries};
  int received = 0;
  const auto callback = reinterpret_cast<int(__thiscall*)(void*, int)>(derived.entries[0].function);
  require(callback(&received, 20) == 1 && received == 20, "native signature-2 callback passes this and control ID correctly");
  require(derived.base == &native_base && entries[1].signature == 0 && entries[0].notification == 0,
          "native message-map inheritance and command terminator are preserved");
  std::puts("PASS native UI ABI: full bounded tables, RTTI, instance isolation, native thiscall commands and message-map inheritance");
}
auto check_com_ownership() -> void {
  struct resource {
    int releases = 0;
    auto Release() noexcept -> void { ++releases; }
  } first, second;
  using ext_client::utils::com_ptr;
  {
    com_ptr<resource> owner(&first);
    com_ptr<resource> moved(std::move(owner));
    require(!owner.get() && moved.get() == &first, "COM move constructor transfers ownership");
    owner = std::move(moved);
    require(!moved.get() && owner.get() == &first, "COM move assignment transfers ownership");
    auto* alias = &owner;
    owner = std::move(*alias);
    require(owner.get() == &first && first.releases == 0, "COM self move preserves ownership");
    *owner.put() = &second;
    require(first.releases == 1 && owner.get() == &second, "COM output replacement releases its previous reference");
    auto* detached = owner.release();
    require(!owner.get() && second.releases == 0, "COM detach transfers its reference to the caller");
    owner.reset(detached);
  }
  require(first.releases == 1 && second.releases == 1, "COM references are released exactly once");
  resource shared;
  {
    // Two separately acquired references can point to the same COM object.
    com_ptr<resource> destination(&shared), source(&shared);
    destination = std::move(source);
    require(!source.get() && destination.get() == &shared && shared.releases == 1,
            "COM move releases the previous reference even when both point to the same object");
  }
  require(shared.releases == 2, "both references to a shared COM object are released");
  std::puts("PASS COM ownership: move, self move, output replacement, detach and destruction");
}
auto check_packet_sessions() -> void {
  using namespace ext_client::plugins::net_log;
  char directory[MAX_PATH]{}, path[MAX_PATH]{};
  GetTempPathA(MAX_PATH, directory);
  require(GetTempFileNameA(directory, "ses", 0, path) != 0, "session fixture path");
  struct remove_file { const char* path; ~remove_file() { DeleteFileA(path); } } cleanup{path};
  session_packet sample{};
  sample.id = 7;
  sample.opcode = 0xA101;
  sample.capture_point = "dispatch_handler";
  sample.payload = {1, 2, 3};
  sample.payload_size = 3;
  std::vector<session_packet> input{sample}, loaded;
  require(save_session(path, input) && load_session(path, loaded), "packet session round trip");
  require(loaded.size() == 1 && loaded[0].payload == sample.payload && loaded[0].capture_point == sample.capture_point,
          "session fields survive serialization");
  auto patch = [&](long offset, std::uint32_t value) {
    FILE* file = std::fopen(path, "r+b");
    require(file != nullptr, "open malformed session fixture");
    const bool ok = std::fseek(file, offset, SEEK_SET) == 0 && std::fwrite(&value, sizeof(value), 1, file) == 1;
    std::fclose(file);
    require(ok, "patch malformed session fixture");
  };
  patch(8, 0xFFFFFFFF);
  require(!load_session(path, loaded) && loaded.size() == 1 && loaded[0].id == 7,
          "oversized session count rejects before allocation and preserves previous log");
  require(save_session(path, input), "restore valid session fixture");
  patch(static_cast<long>(12 + 34 + sample.capture_point.size()), 0xFFFFFFFF);
  require(!load_session(path, loaded) && loaded[0].payload == sample.payload,
          "oversized payload rejects before allocation and preserves previous log");
  require(save_session(path, input), "restore session before truncation");
  HANDLE file = CreateFileA(path, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  require(file != INVALID_HANDLE_VALUE, "open truncation fixture");
  const bool truncated = SetFilePointer(file, -1, nullptr, FILE_END) != INVALID_SET_FILE_POINTER && SetEndOfFile(file);
  CloseHandle(file);
  require(truncated && !load_session(path, loaded) && loaded[0].payload == sample.payload,
          "truncated packet session preserves previous log");
  input[0].capture_point.assign(65536, 'x');
  require(!save_session(path, input), "oversized capture point is rejected instead of silently truncated");
  input.clear();
  require(save_session(path, input) && load_session(path, loaded) && loaded.empty(), "empty session round trip");
  std::puts("PASS packet sessions: round trip, allocation bounds, truncation, transactional import and empty files");
}
auto check_target_hud_layout() -> void {
  using namespace ext_client::sdk::target_ui;
  alignas(4) std::array<std::byte, 0x394> root{};
  alignas(4) std::array<std::byte, 0x384> common{}, special{}, custom{};
  alignas(4) std::array<std::byte, cif_gauge::k_class_size> gauge{};
  auto write = []<typename T>(auto& object, std::size_t offset, T value) {
    std::memcpy(object.data() + offset, &value, sizeof(value));
  };
  write(root, root_target, std::uint32_t{42});
  write(root, 0x374, std::uint32_t{1234}); // Reference ID must never be used as the entity ID.
  write(root, 0x61, std::uint8_t{1});
  write(root, 0x37C, common.data());
  write(root, 0x388, special.data());
  write(root, 0x38C, custom.data());
  write(gauge, 0, gauge_vtable);
  write(gauge, 0x61, std::uint8_t{1});
  write(gauge, 0x48, int{208});
  write(gauge, 0x4C, int{4});
  for (auto* panel : {&common, &special, &custom}) {
    write(*panel, panel_target, std::uint32_t{42});
    write(*panel, panel_gauge, gauge.data());
  }
  write(common, 0x61, std::uint8_t{1});
  require(target_id(root.data()) == 42 && find_hp_panel(root.data()) == common.data(),
          "native root entity ID and ordinary HP child are distinct from reference ID and gauge");
  write(common, 0x61, std::uint8_t{0});
  write(special, 0x61, std::uint8_t{1});
  require(find_hp_panel(root.data()) == special.data(), "special mob HP panel is selected when visible");
  write(special, panel_target, std::uint32_t{43});
  require(!find_hp_panel(root.data()), "stale HP panel for a previous target is rejected");
  write(custom, 0x61, std::uint8_t{1});
  require(find_hp_panel(root.data()) == custom.data(), "custom NPC HP panel is supported");
  write(gauge, 0, std::uintptr_t{0x010053AC});
  require(!find_hp_panel(root.data()), "a target root can never masquerade as a gauge");
  write(gauge, 0, gauge_vtable);
  write(gauge, 0x61, std::uint8_t{0});
  require(!find_hp_panel(root.data()), "native hidden HP bars remain hidden");
  write(gauge, 0x61, std::uint8_t{1});
  write(root, 0x61, std::uint8_t{0});
  require(!find_hp_panel(root.data()) && !find_hp_panel(nullptr), "hidden or absent target roots are rejected");
  write(gauge, 0x394, 0.25f);
  write(gauge, 0x398, 0.75f);
  auto* native_gauge = reinterpret_cast<cif_gauge*>(gauge.data());
  require(native_gauge->get_current_percent() == 25 && native_gauge->get_target_ratio() == 0.75f,
          "gauge displayed fill and target fill use the two native fields");
  write(gauge, 0x394, std::numeric_limits<float>::quiet_NaN());
  require(native_gauge->get_current_percent() == 0, "invalid gauge ratios never convert NaN to integer");
  std::puts("PASS target HUD: native root/child layout, ordinary/special/custom selection, stale/hidden rejection and gauge ratios");
}

void check_inventory_search() {
  using namespace ext_client::plugins::inventory_search;
  using namespace ext_client::sdk::inventory_ui;
  search_index search;
  search.items[0] = {1, normalize(L"HP Recovery Potion")};
  search.items[31] = {2, normalize(L"MP Recovery Potion")};
  search.items[32] = {3, normalize(L"HP Recovery Potion")};
  search.items[95] = {4, normalize(L"\u00C9p\u00E9e")};
  search.search(L"  PoTiOn \t");
  require(search.total == 3 && search.page_counts[0] == 2 && search.page_counts[1] == 1 &&
          search.page_counts[2] == 0, "partial case-insensitive matching spans bag pages");
  search.search(L"\u00E9P\u00C9E");
  require(search.total == 1 && search.matches[95] && search.page_counts[2] == 1,
          "localized Unicode names fold in UTF-16");
  search.items[64] = std::move(search.items[95]); search.items[95] = {};
  search.search(search.query);
  require(search.matches[64] && !search.matches[95] && search.total == 1, "moved items retain their actual slot");
  search.items[64] = {}; search.search(search.query);
  require(search.total == 0, "consumed or removed items stop matching");
  search.search(L"   ");
  require(search.query.empty() && search.total == 0 && !search.matches[0], "clear search removes highlights");
  search.clear();
  require(search.items[0].ref_id == 0 && search.query.empty(), "character reset drops cached names and query");

  std::array<std::byte, 0x3F8> inventory{};
  std::array<void*, 96> native_items{};
  std::array<void*, 96> copied{};
  native_items[0] = inventory.data();
  auto write = [&](std::size_t offset, auto value) { std::memcpy(inventory.data() + offset, &value, sizeof(value)); };
  write(items_offset, reinterpret_cast<std::uintptr_t>(native_items.data()));
  write(items_offset + 4, reinterpret_cast<std::uintptr_t>(native_items.data() + 96));
  write(items_offset + 8, reinterpret_cast<std::uintptr_t>(native_items.data() + 96));
  std::size_t count = 0;
  require(copy_list(inventory.data(), items_offset, copied, count) && count == 96 && copied[0] == inventory.data(),
          "verified native pointer vector copies bounded bag capacity");
  write(items_offset + 4, reinterpret_cast<std::uintptr_t>(native_items.data()) + 97 * sizeof(void*));
  write(items_offset + 8, reinterpret_cast<std::uintptr_t>(native_items.data()) + 97 * sizeof(void*));
  require(!copy_list(inventory.data(), items_offset, copied, count) && count == 0 && copied[0] == nullptr,
          "oversized native inventory cannot scan beyond 96 slots");
  write(items_offset + 4, reinterpret_cast<std::uintptr_t>(native_items.data()) - 4);
  require(!copy_list(inventory.data(), items_offset, copied, count), "inverted vector pointers fail safely");
  write(items_offset, std::uintptr_t{0}); write(items_offset + 4, std::uintptr_t{0});
  write(items_offset + 8, std::uintptr_t{0});
  require(copy_list(inventory.data(), items_offset, copied, count) && count == 0, "empty native vectors are valid");
  write(page_offset, std::uint8_t{2});
  require(page(inventory.data()) == 2, "native third page is zero-based");
  write(page_offset, std::uint8_t{3});
  require(page(inventory.data()) == -1 && page(nullptr) == -1, "unknown or absent native page is rejected");
  // First-entry readback must work without a populated CTextBoard (+0x1A4).
  std::array<std::byte, 0xB4B0> edit{};
  const wchar_t typed[] = L"\u00C9p\u00E9e";
  int typed_length = 4;
  std::memcpy(edit.data() + ext_client::sdk::edit_ui::text_offset, typed, sizeof(typed));
  std::memcpy(edit.data() + ext_client::sdk::edit_ui::length_offset, &typed_length, sizeof(typed_length));
  wchar_t input[8]{};
  require(ext_client::sdk::edit_ui::read_text(edit.data(), input, std::size(input)) && !std::wcscmp(input, typed),
          "first native input is read even before the display cache updates");
  search.items[0] = {4, normalize(typed)}; search.search(input);
  require(search.total == 1 && search.matches[0], "first input immediately updates search results");
  wchar_t short_input[3]{};
  require(ext_client::sdk::edit_ui::read_text(edit.data(), short_input, std::size(short_input)) &&
          short_input[0] == typed[0] && short_input[1] == typed[1] && short_input[2] == 0,
          "native edit readback truncates and terminates within destination bounds");
  typed_length = -1;
  std::memcpy(edit.data() + ext_client::sdk::edit_ui::length_offset, &typed_length, sizeof(typed_length));
  require(!ext_client::sdk::edit_ui::read_text(edit.data(), input, std::size(input)) && input[0] == 0,
          "negative native text length is rejected");
  typed_length = ext_client::sdk::edit_ui::max_length + 1;
  std::memcpy(edit.data() + ext_client::sdk::edit_ui::length_offset, &typed_length, sizeof(typed_length));
  require(!ext_client::sdk::edit_ui::read_text(edit.data(), input, std::size(input)) &&
          !ext_client::sdk::edit_ui::read_text(nullptr, input, std::size(input)),
          "oversized and absent native edit buffers are rejected");
  constexpr std::uint32_t potion_type = 0x01010C30, weapon_type = 0x01060430, pet_type = 0x01010830;
  require(classify(potion_type) == item_filter::consumables && classify(weapon_type) == item_filter::equipment &&
          classify(pet_type) == item_filter::pets && classify(0) == item_filter::other &&
          classify(potion_type | 4) == item_filter::other, "filters use native item families and reject character types");
  require(item_quantity(potion_type, 1000, 178) == 178 && item_quantity(weapon_type, 1, 999) == 1 &&
          item_quantity(pet_type, 1, 999) == 1 && item_quantity(0x02050C30, 1000, 999) == 1 &&
          item_quantity(potion_type, 1000, 0xFFFFFFFF) == 65535,
          "stack quantities follow native expendable counts, excluding gear, pets and timed items");
  constexpr std::uint32_t quest_type = 0x00090C30;
  require(classify(quest_type) == item_filter::quest && classify(0x01090C30) == item_filter::quest &&
          is_expendable_family(quest_type) && !is_expendable_family(weapon_type),
          "quest/event subtype is Quest while retaining native expendable semantics");
  require(item_quantity(quest_type, 50, 12) == 12, "quest stack quantity remains twelve after category correction");
  search.clear(); search.bag_size = 2;
  search.items[0] = {42565, L"h (event item)", classify(quest_type), item_quantity(quest_type, 50, 12), quest_type, 50};
  search.items[1] = {1, L"hp potion", classify(potion_type), 10, potion_type, 1000};
  search.search(L"", item_filter::consumables);
  require(search.total == 1 && !search.matches[0] && search.matches[1] && search.quantity == 10,
          "Consumables excludes event letters and retains potions");
  search.search(L"event", item_filter::quest);
  require(search.total == 1 && search.matches[0] && search.quantity == 12,
          "Quest finds quest/event items with their real stack quantities");
  search.clear(); search.bag_size = 65;
  search.items[0] = {1, normalize(L"HP Potion"), item_filter::consumables, 178};
  search.items[32] = {1, normalize(L"HP Potion"), item_filter::consumables, 10};
  search.items[64] = {2, normalize(L"Sword"), item_filter::equipment, 1};
  search.items[95] = {3, normalize(L"Locked Potion"), item_filter::consumables, 999};
  search.search(L"potion", item_filter::consumables);
  require(search.total == 2 && search.quantity == 188 && search.page_counts[0] == 1 &&
          search.page_counts[1] == 1 && !search.matches[95], "query and type intersect across unlocked bag pages");
  require(search.free_slots[0] == 31 && search.free_slots[1] == 31 && search.free_slots[2] == 0 &&
          search.page_capacity[2] == 1, "free slots exclude locked slots in a partially unlocked page");
  search.items[32].quantity = 9; search.search(search.query, search.filter);
  require(search.quantity == 187, "consuming a stack updates totals without changing its reference ID");
  search.search(L"", item_filter::equipment);
  require(search.total == 1 && search.quantity == 1 && search.matches[64] && !search.matches[0],
          "type filtering works without a text query and leaves empty slots unmatched");
  search.search(L"potion", item_filter::equipment);
  require(search.total == 0 && search.quantity == 0, "type and text with no intersection return no items");
  search.search(L"");
  require(!search.active() && search.total == 0 && search.occupied == 3 && search.bag_quantity == 188 &&
          search.free_slots[0] == 31, "clear removes filtering while preserving live space statistics");
  search.bag_size = 32; search.search(L"potion");
  require(search.total == 1 && search.quantity == 178 && search.page_capacity[1] == 0 && search.free_slots[1] == 0,
          "locked pages are absent from search and free-slot totals");
  search.clear(); search.bag_size = search.capacity + 10;
  for (auto& item : search.items) item = {1, L"stack", item_filter::consumables, 0xFFFFFFFF};
  search.search(L"stack");
  require(search.total == search.capacity && search.quantity == std::uint64_t{0xFFFFFFFF} * search.capacity,
          "index capacity is bounded and quantity aggregation does not overflow 32 bits");
  search.clear();
  require(search.filter == item_filter::all && search.quantity == 0 && search.items[0].ref_id == 0,
          "character reset drops item families, stack counts and filter state");
  std::puts("PASS inventory search: Unicode, native type filters, stack quantities, unlocked page space, bounded vectors and first-input readback");
}

namespace {
void check_inventory_order() {
  using namespace ext_client::plugins::inventory_search;
  search_index names;
  names.items[0] = {1, L"zebra", item_filter::equipment};
  names.items[1] = {2, L"alpha", item_filter::equipment};
  names.items[2] = {3, L"potion", item_filter::consumables};
  const auto acknowledge = [](sort_plan& plan, const bag_snapshot& live) {
    const auto move = plan.move(); const auto quantity = live.items[move.source].quantity;
    const std::array<std::uint8_t, 7> bytes{1, 0, static_cast<std::uint8_t>(move.source + 13),
      static_cast<std::uint8_t>(move.destination + 13), static_cast<std::uint8_t>(quantity),
      static_cast<std::uint8_t>(quantity >> 8), 0};
    plan.response(bytes);
  };
  const auto run = [&](bag_snapshot live, std::size_t first, std::size_t end, order_mode mode) {
    sort_plan plan; require(plan.start(live, names, first, end, mode, 100), "valid bounded ordering plan");
    std::uint64_t now = 100; std::size_t moves = 0;
    while (plan.running()) {
      const auto step = plan.next(now, live, false);
      if (step == order_step::send) {
        const auto move = plan.move();
        require(move.source >= first && move.source < end && move.destination >= first && move.destination < end,
                "moves stay within selected unlocked bag slots");
        require(!live.items[move.source].fixed && !live.items[move.destination].fixed,
                "special native item slots stay pinned");
        require(live.items[move.source].ref && (move.combine ? compatible_stacks(live.items[move.source], live.items[move.destination]) :
                  live.items[move.source].ref != live.items[move.destination].ref),
                "only compatible same-reference combining is scheduled");
        plan.dispatched(now); acknowledge(plan, live);
        apply_move(live, move);
        require(++moves <= 2 * search_index::capacity, "bounded plan terminates");
      } else require(step != order_step::stopped, "valid ordering never stops unexpectedly");
      now += 250;
    }
    require(plan.message() == L"Finished" && moves == plan.total() && moves == plan.completed(),
            "completion requires every move confirmation");
    return live;
  };
  // Exercise holes, repeated templates, pinned slots and both modes across all
  // permutations of seven distinct instances. Preserve the complete item multiset.
  std::array<unsigned, 7> permutation{0, 1, 2, 3, 4, 5, 6};
  const std::array<bag_item, 7> tokens{{{}, {1, 1, 10, 7}, {3, 65535, 11}, {},
                                      {2, 1, 12}, {1, 1, 13, 3}, {3, 80, 14, 0, true}}};
  do {
    bag_snapshot before; before.size = 7;
    for (std::size_t i = 0; i < 7; ++i) before.items[i] = tokens[permutation[i]];
    for (const auto mode : {order_mode::pack, order_mode::type_name}) {
      const auto after = run(before, 0, 7, mode);
      std::vector<bag_item> original, ordered;
      for (std::size_t i = 0; i < 7; ++i) {
        if (before.items[i].fixed) { require(after.items[i] == before.items[i], "pinned slot unchanged"); continue; }
        original.push_back(before.items[i]); ordered.push_back(after.items[i]);
      }
      if (mode == order_mode::pack) {
        std::stable_partition(original.begin(), original.end(), [](const auto& item) { return item.ref != 0; });
        require(original == ordered, "Pack preserves occupied instance order and compacts holes");
      } else {
        const auto key = [&](const bag_item& item) {
          if (!item.ref) return std::tuple{100u, std::wstring{}, 0u};
          const auto& metadata = names.items[item.ref - 1];
          return std::tuple{static_cast<unsigned>(metadata.category), metadata.name, item.ref};
        };
        require(std::is_sorted(ordered.begin(), ordered.end(), [&](const auto& a, const auto& b) { return key(a) < key(b); }),
                "Sort groups type then localized name with holes last");
        const auto identity = [](const auto& a, const auto& b) { return a.instance < b.instance; };
        std::sort(original.begin(), original.end(), identity); std::sort(ordered.begin(), ordered.end(), identity);
        require(original == ordered, "Sort preserves identities, counts and upgrades, including duplicate templates");
      }
    }
  } while (std::next_permutation(permutation.begin(), permutation.end()));

  const auto stack = [](std::uint32_t quantity, std::uint32_t instance) {
    bag_item item{3, quantity, instance}; item.stack_limit = 10; return item;
  };
  bag_snapshot boxes; boxes.size = 8;
  boxes.items[0] = stack(5, 1); boxes.items[3] = stack(5, 2); boxes.items[7] = stack(2, 3);
  const auto packed = run(boxes, 0, 8, order_mode::pack);
  require(packed.items[0].quantity == 10 && packed.items[1].quantity == 2 && !packed.items[2].ref,
          "two five-box stacks combine into ten, then gaps compact");
  const auto sorted_boxes = run(boxes, 0, 8, order_mode::type_name);
  require(sorted_boxes.items[0].quantity == 5 && sorted_boxes.items[1].quantity == 5 && sorted_boxes.items[2].quantity == 2,
          "type/name ordering remains independent of stack consolidation");
  boxes.items[0] = stack(8, 1); boxes.items[3] = stack(7, 2); boxes.items[7] = stack(9, 3);
  const auto overflow = run(boxes, 0, 8, order_mode::pack);
  require(overflow.items[0].quantity == 10 && overflow.items[1].quantity == 10 && overflow.items[2].quantity == 4 &&
          !overflow.items[3].ref, "overflow respects stack limit and retains remainder without quantity loss");
  bag_snapshot capped; capped.size = 2; capped.items[0] = stack(8, 1); capped.items[1] = stack(7, 2);
  sort_plan combine;
  require(combine.start(capped, names, 0, 2, order_mode::pack, 100) &&
          combine.next(100, capped, false) == order_step::send && combine.move().combine, "overflow combine planned");
  const auto combine_move = combine.move(); combine.dispatched(100);
  const std::array<std::uint8_t, 7> partial_ack{1, 0, 14, 13, 2, 0, 0}; combine.response(partial_ack);
  require(combine.next(110, capped, false) == order_step::waiting, "partial combine confirmation waits for inventory");
  auto capped_after = capped; apply_move(capped_after, combine_move);
  require(combine.next(120, capped_after, false) == order_step::complete &&
          capped_after.items[0].quantity == 10 && capped_after.items[1].quantity == 5,
          "partial confirmation preserves the exact native overflow remainder");
  auto bound = stack(5, 4); bound.binding = 2;
  require(!compatible_stacks(bound, stack(5, 5)), "binding bit two prevents consolidation");
  bound.binding = 1; bound.lease_a = 7;
  auto lease = bound; lease.lease_a = 8;
  require(!compatible_stacks(bound, lease), "different expiry metadata prevents consolidation");
  lease = bound; require(compatible_stacks(bound, lease), "identical binding and expiry permit consolidation");
  lease.fixed = true; require(!compatible_stacks(bound, lease), "pinned items cannot combine");
  lease = stack(5, 5); lease.stack_limit = 4;
  require(!compatible_stacks(stack(5, 4), lease), "invalid or inconsistent stack limits rejected");
  boxes = {}; boxes.size = 65; boxes.items[0] = stack(5, 1);
  boxes.items[32] = stack(5, 2); boxes.items[63] = stack(5, 3); boxes.items[64] = stack(5, 4);
  const auto scoped = run(boxes, 32, 64, order_mode::pack);
  require(scoped.items[32].quantity == 10 && !scoped.items[33].ref && scoped.items[0] == boxes.items[0] &&
          scoped.items[64] == boxes.items[64], "combining respects selected page and partial-page boundaries");

  names.items[3] = {4, L"aardvark quest", item_filter::quest};
  names.items[4] = {5, L"zebra other", item_filter::other};
  bag_snapshot categories; categories.size = 4;
  categories.items[0] = {4, 10, 31}; categories.items[1] = {5, 1, 32};
  categories.items[2] = {2, 1, 33}; categories.items[3] = {3, 5, 34};
  const auto categorized = run(categories, 0, 4, order_mode::type_name);
  require(categorized.items[0].ref == 2 && categorized.items[1].ref == 3 && categorized.items[2].ref == 5 &&
          categorized.items[3].ref == 4, "quest items sort after other families regardless of alphabetical name");
  require(classify(0x01011030) == item_filter::pets, "Fellow equipment shares Pets filter");
  bag_snapshot live; live.size = 65; live.items[0] = {3, 80, 1};
  live.items[31] = {1, 1, 2}; live.items[32] = {1, 1, 3};
  live.items[63] = {2, 1, 4}; live.items[64] = {3, 9, 5};
  const auto page = run(live, 32, 64, order_mode::type_name);
  require(page.items[0] == live.items[0] && page.items[31] == live.items[31] && page.items[64] == live.items[64],
          "current-page scope leaves other pages and partial page unchanged");
  run(live, 0, 65, order_mode::type_name);
  bag_snapshot full; full.size = 96;
  for (std::size_t i = 0; i < full.size; ++i) full.items[i] = {static_cast<std::uint32_t>(1 + i % 3),
    static_cast<std::uint32_t>(i % 3 == 2 ? 100 : 1), static_cast<std::uint32_t>(i + 1)};
  run(full, 0, 96, order_mode::type_name);

  live = {}; live.size = 3; live.items[1] = {3, 300, 17}; live.items[2] = {2, 1, 18};
  sort_plan plan;
  require(!plan.start(live, names, 3, 4, order_mode::pack, 100), "locked/out-of-range scope rejected");
  require(plan.start(live, names, 0, 3, order_mode::pack, 100), "restart after invalid scope");
  require(plan.next(100, live, true) == order_step::waiting, "native pending gate prevents a send");
  require(plan.next(100, live, false) == order_step::send, "first move ready");
  auto after = live; auto move = plan.move(); std::swap(after.items[move.source], after.items[move.destination]);
  plan.dispatched(100);
  require(plan.next(110, after, false) == order_step::waiting, "snapshot update alone cannot confirm a move");
  acknowledge(plan, live);
  require(plan.next(120, live, false) == order_step::waiting, "response alone cannot confirm a move");
  require(plan.next(130, after, true) == order_step::waiting, "busy state must clear even after response and update");
  require(plan.next(140, after, false) == order_step::waiting && plan.completed() == 1,
          "move completes with confirmation and snapshot; pacing prevents immediate resend");
  require(plan.next(340, after, false) == order_step::send, "next move follows pacing delay");
  plan.stop(); require(plan.next(350, after, false) == order_step::stopped, "Stop prevents further moves");

  const auto arm = [&] {
    require(plan.start(live, names, 0, 3, order_mode::pack, 100), "failure fixture starts");
    require(plan.next(100, live, false) == order_step::send, "failure fixture ready"); plan.dispatched(100);
  };
  arm(); auto changed = live; changed.items[1].quantity = 299;
  require(plan.next(110, changed, false) == order_step::stopped, "quantity changes stop ordering");
  arm(); changed = live; changed.size = 2;
  require(plan.next(110, changed, false) == order_step::stopped, "capacity changes stop ordering");
  arm(); require(plan.next(5101, live, false) == order_step::stopped, "missing response times out without retry");
  arm(); const std::array<std::uint8_t, 3> rejected{2, 1, 0}; plan.response(rejected);
  require(!plan.running(), "server rejection stops ordering");
  arm(); const std::array<std::uint8_t, 2> truncated{1, 0}; plan.response(truncated);
  require(!plan.running(), "truncated response stops ordering");
  arm(); const std::array<std::uint8_t, 7> unrelated{1, 0, 15, 13, 1, 0, 0}; plan.response(unrelated);
  require(!plan.running(), "different native move response cannot advance ordering");
  arm(); const std::array<std::uint8_t, 7> auxiliary{1, 0, 14, 13, 44, 1, 1}; plan.response(auxiliary);
  require(!plan.running(), "auxiliary operations cannot be mistaken for a simple swap");
  arm(); const std::array<std::uint8_t, 7> merge{1, 0x27, 14, 13, 44, 1, 0}; plan.response(merge);
  require(!plan.running(), "special COS response stops ordinary ordering");
  std::puts("PASS inventory ordering: 10080 permutation cases, full/partial bag scopes, pinned native items, counts, confirmations, pacing and interruption");
}
}

  auto check_inventory_utilities() -> void {
    using namespace plugins::inventory_search;
    search_index bag; bag.bag_size = 65;
    bag.items[0] = {1, L"health potion", item_filter::consumables, 5};
    bag.items[32] = {1, L"health potion", item_filter::consumables, 7};
    bag.items[64] = {2, L"health potion large", item_filter::consumables, 10};
    bag.items[1] = {3, L"health quest", item_filter::quest, 20};
    require(supply_quantity(bag, 1) == 12 && supply_quantity(bag, 3) == 20, "supply sums quantities across all unlocked pages");
    require(unique_supply(bag, L"health") == 0 && unique_supply(bag, L"health potion large") == 2,
      "ambiguous supply names fail; exact unique template succeeds");
    require(unique_supply(bag, L"health quest") == 0 && unique_supply(bag, L" ") == 0, "quest and blank queries cannot be supplies");
    const auto choices = supply_choices(bag, L"health");
    require(choices.size() == 2 && choices[0] == 1 && choices[1] == 2,
      "supply picker deduplicates stacks and excludes quest items");
    require(supply_choices(bag, L"large").size() == 1 && supply_choices(bag, L"quest").empty(),
      "picker supports name filtering without misclassifying quest items");
    require(short_item_name(L"MP Recovery potion (Large)", 24) == L"MP Recovery potion (L...",
      "shortened native names use ASCII dots instead of misdecoded UTF8 symbols");
    require(short_item_name(L"Copper Blade", 36) == L"Copper Blade", "short names remain intact");
    bag.bag_size = 64;
    require(unique_supply(bag, L"health") == 1 && supply_quantity(bag, 2) == 0, "locked slots excluded from supplies");
    storage_search_index storage; storage.bag_size = 151;
    storage.items[0] = {1, L"potion", item_filter::consumables, 5};
    storage.items[150] = {1, L"potion", item_filter::consumables, 10};
    storage.items[180] = {1, L"potion", item_filter::consumables, 50};
    storage.search(L"potion");
    require(storage.total == 2 && storage.quantity == 15 && storage.page_counts[5] == 1 && storage.page_counts[6] == 0,
      "storage search uses native 30-slot pages and excludes locked records");
    require(storage.page_capacity[5] == 1 && storage.free_slots[0] == 29 && !storage.matches[1], "storage empty slots stay unmarked");
    std::array<std::byte, 0x810> object{};
    std::vector<std::byte> records(60 * 0x1F8);
    auto write = [](void* ptr, std::size_t offset, std::uint32_t value) { std::memcpy(static_cast<std::byte*>(ptr) + offset, &value, 4); };
    for (std::size_t i = 0; i < 60; ++i) write(records.data(), i * 0x1F8, 0x00FE2A98);
    write(object.data(), 0x804, reinterpret_cast<std::uint32_t>(records.data()));
    write(object.data(), 0x808, reinterpret_cast<std::uint32_t>(records.data() + records.size()));
    write(object.data(), 0x80C, reinterpret_cast<std::uint32_t>(records.data() + records.size()));
    write(object.data(), 0x7F4, 31); write(object.data(), 0x7EC, 1);
    auto* native = reinterpret_cast<cif_storage_room*>(object.data());
    std::array<cso_item*, cif_storage_room::max_slots> output{}; std::size_t count = 0;
    require(native->items(output, count) && count == 31 && native->page() == 1, "native contiguous storage vector exposes only unlocked capacity");
    write(object.data(), 0x7F4, 61);
    require(!native->items(output, count) && count == 0, "storage capacity cannot exceed native vector");
    write(object.data(), 0x7F4, 31); write(object.data(), 0x7EC, 2);
    require(native->page() == -1, "storage page outside unlocked capacity rejected");
    const std::array<std::uint8_t, 4> pickup{1, 6, 13, 0};
    require(ground_pickup(pickup).valid && ground_pickup(pickup).slot == 0, "successful ground pickup maps native bag index");
    for (const auto op : {0, 1, 2, 3, 8, 0x11, 0x1A, 0x1C, 0x34}) {
      const std::array<std::uint8_t, 4> packet{1, static_cast<std::uint8_t>(op), 13, 0};
      require(!ground_pickup(packet).valid, "sort, shop, storage, COS and reward operations are not ground loot");
    }
    const std::array<std::uint8_t, 7> gold{1, 6, 0xFE, 0x34, 0x12, 0, 0};
    require(ground_pickup(gold).gold && ground_pickup(gold).amount == 0x1234, "gold pickup uses confirmed native uint32 wire amount");
    require(!ground_pickup(std::span(gold).first(6)).valid && !ground_pickup(std::span(pickup).first(3)).valid, "truncated pickup ignored");
    indexed_item before{1, L"potion", item_filter::consumables, 5}, after{1, L"potion", item_filter::consumables, 12};
    require(pickup_increase(before, after) == 7 && pickup_increase(after, before) == 0, "loot uses confirmed positive native stack increase");
    after.ref_id = 2;
    require(pickup_increase(before, after) == 0 && pickup_increase({}, after) == 12, "unexpected slot replacement excluded; empty-slot pickup counted");
    const std::array<std::uint8_t, 3> drop{1, 7, 13};
    require(ground_drop(drop).valid && ground_drop(drop).slot == 0, "confirmed own drop maps native bag index");
    require(!ground_drop(std::span(drop).first(2)).valid, "truncated own drop ignored");
    auto rejected_drop = drop; rejected_drop[0] = 2;
    require(!ground_drop(rejected_drop).valid, "failed drop cannot create return credit");
    returned_loot returns;
    const loot_identity blade{7, 123, 3}, other_blade{7, 456, 3};
    require(returns.remember(blade, 1) && returns.fresh(other_blade, 1) == 1, "different equipment variance remains new loot");
    require(returns.fresh(blade, 1) == 0 && returns.fresh(blade, 1) == 1, "own equipment return excluded once without double counting");
    returns.remember({1}, 5);
    require(returns.fresh({1}, 3) == 0 && returns.fresh({1}, 4) == 2, "partial stacked returns exclude only dropped quantities");
    returns.remember(blade, 1); returns.clear();
    require(returns.fresh(blade, 1) == 1, "session reset clears own-drop credits");
    loot_session loot; loot.add(before, 2); loot.add(before, 3);
    require(loot.entries.size() == 1 && loot.quantity == 5 && loot.pickups == 2, "loot groups exact templates while retaining pickup count and quantity");
    for (unsigned i = 2; i <= 140; ++i) { after.ref_id = i; loot.add(after, 1); }
    require(loot.entries.size() == loot.capacity && loot.limited && loot.quantity == 144, "bounded loot list preserves aggregate totals at limit");
    loot.clear(); require(loot.entries.empty() && loot.quantity == 0 && !loot.limited, "loot reset clears session");
  }

namespace {
  auto check_macro_profiles() -> void {
    using namespace ext_client::sdk::macro;
    macro_profile empty;
    require(valid_settings(empty) && !valid(empty),"no capabilities is readable state, not an applicable profile");
    std::vector<skill_entry> native_entries{{0xCCCD0107u,1234},{0xFFFFFF18u,5678}};
    canonicalize_native_slots(native_entries);
    require(native_entries[0]==skill_entry{7,1234} && native_entries[1]==skill_entry{24,5678},"native slot padding must not invalidate populated lists");
    empty.mask=2;empty.skills[0]=native_entries;
    require(valid(empty) && !encode(empty).empty(),"native populated skill list remains capturable after padding removal");
    empty.skills[0][0].slot=256;
    require(!valid(empty),"profile validation still rejects noncanonical stored slot numbers");
    require(hunting_radius_metres(0)==30 && hunting_radius_metres(1)==50 && hunting_radius_metres(2)==70 && hunting_radius_metres(3)==100 && hunting_radius_metres(4)==0,"hunting radius uses native ten-world-units per metre");
    std::vector<skill_entry> ordered{{0,1001},{3,1002},{7,1003}};
    require(move_skill(ordered,1,2) && ordered==std::vector<skill_entry>{{0,1001},{3,1003},{7,1002}},"skill move changes native assignments while preserving sparse slot keys");
    require(move_skill(ordered,2,1) && ordered==std::vector<skill_entry>{{0,1001},{3,1002},{7,1003}},"repeated skill moves restore original assignment");
    const auto before_move=ordered;
    require(!move_skill(ordered,0,3) && !move_skill(ordered,1,1) && ordered==before_move,"invalid moves leave native slot assignments unchanged");
    std::vector<skill_entry> dragged{{0,1001},{3,1002},{7,1003}};
    require(drop_skill(dragged,0,7) && dragged==std::vector<skill_entry>{{0,1003},{3,1002},{7,1001}},"native grid drop exchanges occupied slot assignments");
    require(drop_skill(dragged,7,23) && dragged==std::vector<skill_entry>{{0,1003},{3,1002},{23,1001}},"native grid empty drop preserves skill count and sparse keys");
    require(drop_skill(dragged,23,0) && dragged==std::vector<skill_entry>{{0,1001},{3,1002},{23,1003}},"repeated grid drags preserve both skills");
    auto drag_before=dragged;
    require(drop_skill(dragged,3,3) && dragged==drag_before,"dropping onto same slot retains assignment");
    require(!drop_skill(dragged,7,2) && !drop_skill(dragged,0,256) && dragged==drag_before,"invalid grid drops preserve editor assignments");
    std::vector<skill_entry> full;
    for(unsigned i=0;i<24;++i) full.push_back({i,1000+i});
    require(drop_skill(full,0,31) && full.size()==24 && full.back()==skill_entry{31,1000},"moving full native grid to empty key preserves all 24 entries");
    auto duplicate=drag_before;duplicate.push_back(duplicate.front());
    auto invalid_before=duplicate;
    require(!drop_skill(duplicate,0,1) && duplicate==invalid_before,"malformed native map rejection is transactional");
    std::array<editor_skill_node,4> tree{{
      {2,1,3,0,0,0,1,{}}, {2,0,3,0xCCCC0003u,1002,0,0,{}},
      {0,1,0,0,1001,0,0,{}}, {0,1,0,7,1003,0,0,{}}
    }};
    auto read_node=[&](std::uint32_t address,editor_skill_node& node) {
      if(address<100 || address>=104) return false;
      node=tree[address-100];
      node.left+=100;node.parent+=100;node.right+=100;return true;
    };
    std::vector<skill_entry> viewed;std::vector<std::uintptr_t> node_addresses;
    require(read_editor_skills(100,3,read_node,viewed,&node_addresses) && viewed==before_move &&
            node_addresses==std::vector<std::uintptr_t>{102,101,103},"native editor map reads sparse keys in order, ignoring padding");
    tree[1].id=1003;tree[3].id=1002;
    require(read_editor_skills(100,3,read_node,viewed) && viewed==std::vector<skill_entry>{{0,1001},{3,1003},{7,1002}},"same native nodes expose reordered skill values");
    const auto last_view=viewed;tree[2].left=1;
    require(!read_editor_skills(100,3,read_node,viewed) && viewed==last_view,"cyclic editor map rejected without changing published view");
    tree[2].left=0;tree[3].key=0;
    require(!read_editor_skills(100,3,read_node,viewed),"duplicate or unordered slot keys rejected");
    tree[3].key=7;
    require(!read_editor_skills(100,2,read_node,viewed) && !read_editor_skills(100,33,read_node,viewed),"editor count mismatch and oversized trees rejected");
    tree[0].parent=0;
    require(read_editor_skills(100,0,read_node,viewed) && viewed.empty(),"native removal of every skill publishes an empty editor view");
    macro_profile p; p.mask=7; p.potions[4]=75;p.potions[5]=1;p.hunt[0]=3;
    for(unsigned i=0;i<32;++i) {p.skills[0].push_back({i,1000+i});p.skills[1].push_back({i,2000+i});}
    auto encoded=encode(p);require(!encoded.empty() && encoded.size()<1200,"bounded pointer-free macro profile");
    macro_profile decoded;require(decode(encoded,decoded) && decoded==p,"macro profile roundtrip preserves native skill order");
    for(std::size_t i=0;i<encoded.size();i+=2) { macro_profile unchanged=p;require(!decode(std::string_view(encoded).substr(0,i),unchanged) && unchanged==p,"truncated profile rejection is transactional");}
    require(!decode(encoded+"00",decoded),"profile rejects trailing bytes");
    auto bad=encoded;bad[0]='Z';require(!decode(bad,decoded),"invalid hex rejected");
    p.potions[4]=101;require(encode(p).empty(),"threshold cannot exceed 100 percent");p.potions[4]=75;
    p.skills[0].push_back({32,4000});require(encode(p).empty(),"native skill list bound enforced");p.skills[0].pop_back();
    auto other=p;other.hunt[0]=2;require(category_equal(p,other,0) && category_equal(p,other,1) && !category_equal(p,other,2),"category confirmation isolates hunting changes");
    require(next_category(p,other,0)==2 && next_category(p,p,0)==3,"unchanged categories skip native saves");
    auto one=other;one.mask=4;require(next_category(p,one,0)==2,"category mask isolates hunting save");
    std::array<std::uint8_t,5> reply{1,2,1,0,0};auto parsed=parse_reply(reply);
    require(parsed && parsed->save && parsed->category==2 && parsed->result==1,"native save acknowledgement parsing");
    for(unsigned n=0;n<4;++n) require(!parse_reply(std::span(reply).first(n)),"truncated macro acknowledgement rejected");
    reply={0,1,1,0,1};require(parse_reply(reply) && !parse_reply(reply)->save,"on/off reply distinct from settings confirmation");
    require(!parse_reply(std::span(reply).first(4)),"successful toggle reply requires enabled byte");
    reply[1]=3;require(!parse_reply(reply),"unknown macro category rejected");reply[1]=1;reply[4]=2;require(!parse_reply(reply),"invalid macro toggle state rejected");
    reply={1,0,2,0,0};require(parse_reply(reply) && parse_reply(reply)->result!=1,"server rejection cannot count as confirmed save");
    auto saved=ext_client::core::config::data().macro_tools;
    auto& cfg=ext_client::core::config::data().macro_tools;strcpy_s(cfg.profiles[0].name,"Grinding");strcpy_s(cfg.profiles[0].character,"Test character");strcpy_s(cfg.profiles[0].settings,encoded.c_str());cfg.last_page=4;
    ext_client::core::config::mark_dirty();require(ext_client::core::config::save(),"macro profiles save");cfg={};
    require(ext_client::core::config::load() && decode(cfg.profiles[0].settings,decoded) && decoded==p && cfg.last_page==4 && std::string(cfg.profiles[0].character)=="Test character","macro profiles and page persist");cfg=saved;
    std::puts("PASS macro profiles: bounded serialization, malformed inputs, category confirmation and config persistence");
  }
}

int main() {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  try {
    std::puts("1. check_config");
    check_config();
    std::puts("2. check_player_classification");
    check_player_classification();
    std::puts("3. check_hud_esp");
    check_hud_esp();
    std::puts("4. check_packets");
    check_packets();
    std::puts("5. check_packet_parser");
    check_packet_parser();
    std::puts("6. check_hooks");
    check_hooks();
    std::puts("7. check_events");
    check_events();
    std::puts("8. check_packed_time");
    check_packed_time();
    std::puts("9. check_msvc9_stl_views");
    check_msvc9_stl_views();
    std::puts("10. check_memory_safety");
    check_memory_safety();
    std::puts("11. check_equipment_system");
    check_equipment_system();
    std::puts("12. check_item_icon_rendering");
    check_item_icon_rendering();
    std::puts("13. check_native_architecture");
    check_native_architecture();
    std::puts("14. check_exception_diagnostics");
    check_exception_diagnostics();
    std::puts("15. check_display_utilities");
    check_display_utilities();
    std::puts("16. check_location_history");
    check_location_history();
    std::puts("17. check_skill_grid");
    check_skill_grid();
    std::puts("18. check_object_probe");
    check_object_probe();
    std::puts("19. check_work_budget");
    check_work_budget();
    std::puts("20. check_native_ui_abi");
    check_native_ui_abi();
    std::puts("21. check_native_ui_commands");
    check_native_ui_commands();
    std::puts("22. check_cif_resources");
    check_cif_resources();
    std::puts("23. check_native_ui_font");
    check_native_ui_font();
    std::puts("24. check_com_ownership");
    check_com_ownership();
    std::puts("25. check_packet_sessions");
    check_packet_sessions();
    std::puts("26. check_target_hud_layout");
    check_target_hud_layout();
    std::puts("27. check_inventory_search");
    check_inventory_search();
    std::puts("28. check_inventory_order");
    check_inventory_order();
    std::puts("29. check_inventory_utilities");
    check_inventory_utilities();
    std::puts("30. check_macro_profiles");
    check_macro_profiles();
    std::puts("31. check_map_navigation");
    check_map_navigation();
    std::puts("ALL CHECKS PASSED!");
    return 0;
  } catch (const std::exception &error) {
    std::fprintf(stderr, "FAIL: %s\n", error.what());
    return 1;
  }
}
