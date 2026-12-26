#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <limits>
#include <type_traits>
#include <vector>
#include <string>
#include <unordered_map>
#include <queue>

namespace ext_client::plugins::map_navigation {
  struct npc_selection_gate {
    std::uint32_t uid=0,sent=0,accepted_at=0;bool accepted=false,rejected=false;unsigned error=0;
    auto begin(std::uint32_t target,std::uint32_t now) -> void {*this={};uid=target;sent=now;}
    auto observe(const std::uint8_t* bytes,std::size_t size,std::uint32_t now) -> void {
      if(!uid||accepted||rejected||!bytes||!size) return;
      if(bytes[0]==1&&size>=5) {
        const auto target=std::uint32_t(bytes[1])|(std::uint32_t(bytes[2])<<8)|(std::uint32_t(bytes[3])<<16)|(std::uint32_t(bytes[4])<<24);
        if(target==uid) {accepted=true;accepted_at=now;}
      } else if(bytes[0]==2&&size>=3) {rejected=true;error=unsigned(bytes[1])|(unsigned(bytes[2])<<8);}
    }
    auto ready(std::uint32_t target,std::uint32_t now) const -> bool {return uid==target&&accepted&&!rejected&&now-accepted_at>=100;}
    auto timed_out(std::uint32_t now) const -> bool {return uid&&!accepted&&now-sent>=5000;}
  };
  template<class ReadName> auto character_identity_name(ReadName&& read_name) -> std::wstring {
    // B23670 assigns the base name at +110. The separate CICUser string
    // returned by B3DCE0 (+8C8) can be empty and must not be mandatory.
    auto name=read_name(0x110);
    return name.empty()?read_name(0x8C8):name;
  }
  // CCB1B0 copies this value into manager +110; CC0680 consumes it on
  // terrain-cell transitions and returns 20h on exhaustion.
  inline constexpr unsigned collision_traversal_limit=32;
  inline auto collision_result_clear(unsigned result) -> bool {return (result&0x10000021u)==0;}
  // CCF6A0 adds 8 before CCECF0; its tree head is +10 in that
  // embedded object, therefore +18 in CRegionManagerBody itself.
  template<class Read>
  auto loaded_region_body(std::uint32_t manager,std::uint16_t region,Read&& read) -> std::uint32_t {
    std::uint32_t head=0,node=0;
    if(!read(manager,0x18,head)||!head||!read(head,4,node)) return 0;
    for(unsigned depth=0;node&&node!=head&&depth<64;++depth) {
      std::uint8_t nil=1;std::uint16_t key=0;std::uint32_t body=0;
      if(!read(node,0x21,nil)||nil||!read(node,0xC,key)) return 0;
      if(key==region) return read(node,0x14,body)?body:0;
      if(!read(node,region<key?0:8,node)) return 0;
    }
    return 0;
  }
  // Registry tree node layout verified in 401010, 4016F0 and 402110.
  // All addresses stay 32-bit even in an offline test process.
  struct registry_node {
    std::uint32_t left=0,parent=0,right=0,key=0,value=0;
    std::uint8_t color=0,isnil=0;std::uint16_t padding=0;
  };
  static_assert(sizeof(registry_node)==24);
  template<class Read,class Visit>
  auto scan_registry(std::uint32_t head,Read&& read,Visit&& visit,unsigned budget=128) -> bool {
    registry_node sentinel;
    if(!head||!read(head,sentinel)||!sentinel.isnil) return false;
    std::array<std::uint32_t,128> stack{},seen{};
    unsigned pending=0,count=0;
    if(sentinel.parent&&sentinel.parent!=head) stack[pending++]=sentinel.parent;
    budget=std::min(budget,128u);
    while(pending) {
      auto address=stack[--pending];if(!address||address==head) continue;
      bool duplicate=false;for(unsigned i=0;i<count;++i) if(seen[i]==address) duplicate=true;
      if(duplicate) return false; // A shared branch/cycle is an invalid red-black tree.
      if(count>=budget) return false;
      seen[count++]=address;registry_node node;
      if(!read(address,node)||node.isnil) return false;
      visit(node.key,node.value);
      for(auto child:{node.left,node.right}) if(child&&child!=head) {
        if(pending==stack.size()) return false;
        stack[pending++]=child;
      }
    }
    return true;
  }
  struct map_layout {
    std::uint32_t vtable;std::size_t viewport,marker,scale,map_id;std::uintptr_t refresh;
    std::size_t origin,min_x,max_z,metadata,type;
  };
  inline constexpr map_layout classic_map{0xFFB564,0x9804,0x97D8,0x9824,0x7D8,0x772140,0x95F8,0x9814,0x9820,0x9848,0x97FC};
  inline constexpr map_layout current_map{0xFEDC0C,0xA34C,0xA320,0xA36C,0x7B4,0x6B0210,0xA140,0xA35C,0xA368,0xA394,0xA344};
  inline auto layout_for(std::uintptr_t vtable) -> const map_layout* {
    if(vtable==classic_map.vtable) return &classic_map;
    if(vtable==current_map.vtable) return &current_map;
    if(vtable==0xFDBB14) return &current_map; // CNIFFortressMapFrame inherits the same layout.
    return nullptr;
  }
  struct click_point {int x=0,y=0;};
  class right_click_tracker {
    click_point start{},release{};bool pressed=false,ready=false;
  public:
    auto reset() -> void {pressed=ready=false;}
    auto pending() const -> bool {return ready;}
    auto peek(click_point& out) const -> bool {if(!ready) return false;out=release;return true;}
    auto down(int x,int y) -> void {start={x,y};pressed=true;ready=false;}
    auto up(int x,int y) -> void {
      ready=pressed&&std::abs(x-start.x)<5&&std::abs(y-start.y)<5;
      pressed=false;release={x,y};
    }
    auto take(click_point& out) -> bool {if(!ready) return false;ready=false;out=release;return true;}
  };
  struct point { float x=0, z=0; };
  inline auto distance(point a,point b) -> float { return std::hypot(a.x-b.x,a.z-b.z); }
  class transfer_arrival_gate {
    bool reset_seen=false,loading_seen=false;
  public:
    auto observe_reset() -> void {reset_seen=true;}
    auto observe_ready(bool ready) -> void {if(!ready) loading_seen=true;}
    auto refusal_final(std::uint32_t elapsed) const -> bool {
      // B05A has no hop identifier. Allow a short window for actual landing
      // evidence before discarding the itinerary; a reset/loading cycle uses
      // the enclosing transfer's normal 45-second timeout instead.
      return !reset_seen&&!loading_seen&&elapsed>=5000;
    }
    auto arrived(point origin,point landing,point current,bool ready) const -> bool {
      if(!ready||!std::isfinite(current.x)||!std::isfinite(current.z)) return false;
      const auto landing_gap=distance(current,landing);
      // Short transfers need not recreate the world. Without reset evidence,
      // use a much tighter landing check and require actual displacement.
      if(landing_gap>(reset_seen?800.f:150.f)) return false;
      // A short-hop origin can already be inside the 80m landing radius.
      const auto moved=std::clamp(distance(origin,landing)*.5f,25.f,100.f);
      return distance(origin,current)>=moved||(reset_seen&&loading_seen&&distance(origin,landing)<25);
    }
  };
  struct guide_sample {point position;float yaw=0;};
  inline constexpr std::size_t guide_limit=24;
  inline constexpr float guide_horizon=2400.f;
  inline auto guide_samples(point start,const std::vector<point>& path,std::size_t first) -> std::vector<guide_sample> {
    std::vector<guide_sample> samples;float remaining=45.f,covered=0;
    for(auto i=first;i<path.size()&&samples.size()<guide_limit;++i) {
      auto end=path[i];float length=distance(start,end);
      if(!std::isfinite(length)) return {};
      if(length<0.01f) {start=end;continue;}
      const float dx=(end.x-start.x)/length,dz=(end.z-start.z)/length;
      // Native 6CE340/ C180B0 yaw: acos(dx)+pi/2, mirrored for negative Z.
      const float yaw=1.57079632679f+std::atan2(dz,dx);
      while(remaining<=length&&samples.size()<guide_limit&&covered+remaining<=guide_horizon) {
        samples.push_back({{start.x+dx*remaining,start.z+dz*remaining},yaw});remaining+=100.f;
      }
      covered+=length;if(covered>=guide_horizon) break;
      remaining-=length;start=end;
    }
    return samples;
  }
  inline auto outdoor_point(std::uint16_t region,float x,float z) -> point {
    return {float(region&255)*1920+x,float(region>>8)*1920+z};
  }
  struct ferry_link {unsigned npc_ref,gate;point source,landing;int bank;unsigned fee=500;};
  inline auto transfer_condition_allowed(unsigned type,unsigned low,unsigned high,unsigned level) -> bool {
    if(!type||(!low&&!high)) return true;
    return type==1&&level>=low&&(!high||level<=high);
  }
  // Client teleportlink/data + npcpos: two Huang He ferry pairs, 500 gold.
  inline const std::array<ferry_link,4> huang_he_ferries{{
    {2011,4,outdoor_point(24993,362.30f,1761.33f),outdoor_point(25761,636,1482),0},
    {2119,6,outdoor_point(24734,330.34f,1606.66f),outdoor_point(25244,1025,601),0},
    {2056,3,outdoor_point(25761,513.16f,1281.35f),outdoor_point(24993,560,1460),1},
    {2120,9,outdoor_point(25244,919.72f,366.88f),outdoor_point(24734,523,1267),1}
  }};
  inline auto choose_ferry(point start,point end) -> int {
    // This local bank classifier is scoped to the Jangan/Donwhang map area.
    auto in_area=[](point p){return std::isfinite(p.x)&&std::isfinite(p.z)&&p.x>=145*1920.f&&p.x<176*1920.f&&p.z>=90*1920.f&&p.z<110*1920.f;};
    if(!in_area(start)||!in_area(end)) return -1;
    auto bank=[](point p){float best=std::numeric_limits<float>::infinity();int side=0;
      for(auto& ferry:huang_he_ferries) if(auto d=distance(p,ferry.source);d<best) {best=d;side=ferry.bank;}return side;};
    auto from=bank(start);if(from==bank(end)) return -1;
    float best=std::numeric_limits<float>::infinity();int selected=-1;
    for(std::size_t i=0;i<huang_he_ferries.size();++i) if(huang_he_ferries[i].bank==from) {
      const auto& ferry=huang_he_ferries[i];auto cost=distance(start,ferry.source)+distance(ferry.landing,end);
      if(cost<best) {best=cost;selected=int(i);}
    }
    return selected;
  }
  inline auto transfer_route(point start,point end,const std::vector<ferry_link>& links) -> std::vector<int> {
    // A bank Voronoi boundary is not an obstacle. Nearby goals belong to
    // the collision-checked local planner, even across that boundary.
    if(distance(start,end)<=1200) return {};
    if(links.empty()||links.size()>512) return {};
    auto walk=[](point a,point b){auto d=distance(a,b);return std::isfinite(d)&&d<=30000&&choose_ferry(a,b)<0;};
    const auto n=links.size();std::vector<float> cost(n,std::numeric_limits<float>::infinity());
    std::vector<int> parent(n,-1);std::vector<bool> closed(n,false);
    float best=walk(start,end)?distance(start,end):std::numeric_limits<float>::infinity();int last=-1;
    for(std::size_t i=0;i<n;++i) if(walk(start,links[i].source)) cost[i]=distance(start,links[i].source)+300.f+links[i].fee*.02f;
    for(std::size_t work=0;work<n;++work) {
      int at=-1;float current=std::numeric_limits<float>::infinity();
      for(std::size_t i=0;i<n;++i) if(!closed[i]&&cost[i]<current) {at=int(i);current=cost[i];}
      if(at<0||current>=best) break;closed[at]=true;
      if(walk(links[at].landing,end)) {
        auto total=current+distance(links[at].landing,end);if(total<best) {best=total;last=at;}
      }
      for(std::size_t i=0;i<n;++i) if(!closed[i]&&walk(links[at].landing,links[i].source)) {
        auto next=current+distance(links[at].landing,links[i].source)+300.f+links[i].fee*.02f;
        if(next<cost[i]) {cost[i]=next;parent[i]=at;}
      }
    }
    std::vector<int> result;
    for(int at=last;at>=0&&result.size()<12;at=parent[at]) result.push_back(at);
    if(!result.empty()&&parent[result.back()]>=0) return {};
    std::reverse(result.begin(),result.end());return result;
  }
  inline auto region_point(point p,std::uint16_t& region,float& x,float& z) -> bool {
    if(!std::isfinite(p.x)||!std::isfinite(p.z)||p.x<0||p.z<0||p.x>=256*1920.f||p.z>=128*1920.f) return false;
    const auto rx=int(std::floor(p.x/1920)),rz=int(std::floor(p.z/1920));
    region=std::uint16_t(rx|(rz<<8));x=p.x-rx*1920.f;z=p.z-rz*1920.f;return true;
  }
  inline auto map_point(point player,float marker_x,float marker_y,float scale_x,float scale_y,
                        int click_x,int click_y,point& out) -> bool {
    if(!std::isfinite(marker_x)||!std::isfinite(marker_y)||!std::isfinite(scale_x)||
       !std::isfinite(scale_y)||scale_x<=0||scale_y<=0||scale_x>10000||scale_y>10000) return false;
    out={player.x+(click_x-marker_x)*scale_x*10,player.z-(click_y-marker_y)*scale_y*10};
    std::uint16_t region;float x,z;return region_point(out,region,x,z);
  }
  inline auto native_map_point(float origin_x,float origin_y,float scale_x,float scale_z,
                                int min_x,int max_z,int height,int click_x,int click_y,point& out) -> bool {
    if(!std::isfinite(origin_x)||!std::isfinite(origin_y)||!std::isfinite(scale_x)||!std::isfinite(scale_z)||
       scale_x<=0||scale_z<=0||scale_x>10000||scale_z>10000||height<=0||height>16384) return false;
    out={(float(click_x)-origin_x)*scale_x*10+min_x*10.f+135*1920.f,
      (max_z-(float(click_y)-origin_y-height)*scale_z)*10+92*1920.f};
    std::uint16_t region;float x,z;return region_point(out,region,x,z);
  }
  inline auto viewer_map_point(const std::array<int,4>& viewport,const std::array<float,2>& pan,
    const std::array<float,2>& scale,int min_x,int min_z,int height,int x,int y,point& out) -> bool {
    for(auto edge:viewport) if(edge<0||edge>32768) return false;
    if(viewport[2]<=viewport[0]+8||viewport[3]<=viewport[1]+8||
       x<viewport[0]+4||y<viewport[1]+4||x>=viewport[2]-4||y>=viewport[3]-4||
       !std::isfinite(pan[0])||!std::isfinite(pan[1])||std::abs(pan[0])>100000||std::abs(pan[1])>100000) return false;
    // 6FCD80 truncates pan when placing map images; viewport is LTRB.
    return native_map_point(float(viewport[0]+int(pan[0])),float(viewport[1]+int(pan[1])),
      scale[0],scale[1],min_x,min_z,height,x,y,out);
  }

  // Incremental local A*: bounded work and no native pointers retained by the planner.
  class failed_approaches {
    struct entry {point from{},to{};std::uint32_t at=0;bool valid=false;};
    std::array<entry,24> entries{};std::size_t next=0;
  public:
    auto clear() -> void {entries={};next=0;}
    auto add(point from,point to,std::uint32_t now) -> void {entries[next]={from,to,now,true};next=(next+1)%entries.size();}
    auto add_stalled(point from,point to,std::uint32_t now) -> void {
      add(from,to,now);
      const float len=distance(from,to);
      if(len>65.f) {
        const float ux=(to.x-from.x)/len,uz=(to.z-from.z)/len;
        add(from,{from.x+ux*50.f,from.z+uz*50.f},now);
        if(len>110.f) add(from,{from.x+ux*90.f,from.z+uz*90.f},now);
      }
    }
    auto blocks(point from,point to,std::uint32_t now,std::uint32_t lifetime=15000,float tolerance=40.f) const -> bool {
      for(const auto& item:entries) if(item.valid&&now-item.at<lifetime&&
        distance(from,item.from)<tolerance&&distance(to,item.to)<tolerance) return true;
      return false;
    }
  };
  inline auto movement_pending(std::uint32_t now,std::uint32_t command_at,std::uint32_t progress_at) -> bool {
    return now-command_at<500||now-progress_at<2000;
  }
  inline auto command_stalled(std::uint32_t now,std::uint32_t command_at,std::uint32_t progress_at,bool moving_now,bool moving_seen) -> bool {
    if(now-command_at<350) return false;
    if(moving_seen&&!moving_now) return true;
    if(!moving_seen&&!moving_now&&now-command_at>=850) return true;
    return now-progress_at>=1600;
  }
  template<class Pt>
  inline auto collinear_span(point start,const std::vector<Pt>& pts,std::size_t first,std::size_t last,float tolerance=2.5f) -> bool {
    auto get_point=[](const Pt& item) -> point {
      if constexpr(std::is_same_v<Pt,point>) return item;
      else return item.p;
    };
    const auto end=get_point(pts[last]);const float len=distance(start,end);
    if(len<1.f) return true;
    const float dx=end.x-start.x,dz=end.z-start.z;
    for(auto i=first;i<last;++i) {
      const auto p=get_point(pts[i]);
      const float px=p.x-start.x,pz=p.z-start.z;
      const float perp=std::abs(px*dz-pz*dx)/len;
      const float proj=(px*dx+pz*dz)/len;
      if(perp>tolerance||proj<-1.f||proj>len+1.f) return false;
    }
    return true;
  }
  inline auto corridor_rays(point a,point b,float clearance) -> std::array<std::pair<point,point>,2> {
    const float len=distance(a,b);
    if(len<1.f) return {{{a,b},{a,b}}};
    const float ux=(b.x-a.x)/len,uz=(b.z-a.z)/len,nx=-uz,nz=ux;
    const float inset=std::min(16.f,len*0.2f);
    const point p0{a.x+ux*inset,a.z+uz*inset},p1{b.x-ux*inset,b.z-uz*inset};
    return {{
      {{p0.x+nx*clearance,p0.z+nz*clearance},{p1.x+nx*clearance,p1.z+nz*clearance}},
      {{p0.x-nx*clearance,p0.z-nz*clearance},{p1.x-nx*clearance,p1.z-nz*clearance}}
    }};
  }
  inline auto passed_waypoint(point here,point start,point target,float clearance=60.f) -> bool {
    const auto dx=target.x-start.x,dz=target.z-start.z,len2=dx*dx+dz*dz;
    if(len2<1) return false;
    const auto t=((here.x-start.x)*dx+(here.z-start.z)*dz)/len2;
    if(t<1) return false;
    return distance(here,{start.x+t*dx,start.z+t*dz})<clearance;
  }
  struct visible_waypoint {std::size_t index;bool checked=false;};
  template<class Edge> auto route_lookahead(point here,const std::vector<point>& route,std::size_t first,Edge&& clear,unsigned budget=3) -> visible_waypoint {
    if(first>=route.size()) return {first,false};
    visible_waypoint result{first,false};std::size_t blocked=route.size();
    // Preserve ordinary corner lookahead before spending remaining probes on
    // farther fine-grid shortcuts. Blocked distant candidates must not consume
    // the entire allowance and make corner following worse than before.
    for(unsigned i=0;i<2&&result.index+1<route.size()&&budget;++i) {
      auto next=result.index+1;if(distance(here,route[next])>=350) break;
      --budget;if(!clear(here,route[next])) {blocked=next;break;}
      result={next,true};
    }
    const auto last=std::min(route.size()-1,first+8);
    for(auto i=last;i>result.index&&budget;--i) if(i!=blocked&&distance(here,route[i])<350) {
      --budget;if(clear(here,route[i])) return {i,true};
    }
    return result;
  }
  // A sparse graph avoids clipping detours to a box around the actor. Nodes
  // are generated only as they are reached; every arc is checked by the caller.
  class route_planner {
    struct node {int x,z,parent=-1;float cost,estimate,y=0.f;bool closed=false;};
    struct raw_step {point p{};float y=0.f;};
    struct entry {float score,cost;int index;};
    struct order {auto operator()(const entry& a,const entry& b) const -> bool {
      return a.score>b.score||(a.score==b.score&&a.index>b.index);
    }};
    std::vector<node> nodes;
    std::unordered_map<std::uint64_t,int> indices;
    std::priority_queue<entry,std::vector<entry>,order> open;
    std::vector<raw_step> raw;
    std::vector<point> result;
    point origin{},goal{},smooth_anchor{},goal_endpoint{},frontier_probe{};
    float spacing=50.f,radius=0,origin_y=0.f,smooth_anchor_y=0.f,goal_endpoint_y=0.f;
    float best_frontier_gap=std::numeric_limits<float>::infinity();
    int current=-1,best_frontier=-1;unsigned neighbor=0,expanded=0,queries=0;
    std::uint8_t cardinal_blocked=0,cardinal_open=0,goal_phase=0;
    std::array<float,4> cardinal_y{};
    std::size_t smooth_index=0,smooth_cand=0;unsigned smooth_ray=0;
    bool finished=false,found=false,limited=false,smoothing=false,cand_active=false;
    bool partial_frontier=false,saw_unloaded=false;
    static constexpr unsigned capacity=32768;
    static constexpr std::array<std::pair<int,int>,8> dirs{{
      {-1,0},{1,0},{0,-1},{0,1},{-1,-1},{1,-1},{-1,1},{1,1}
    }};
    static auto key(int x,int z) -> std::uint64_t {return (std::uint64_t(std::uint32_t(x))<<32)|std::uint32_t(z);}
    auto location(int i) const -> point {return {origin.x+nodes[i].x*spacing,origin.z+nodes[i].z*spacing};}
    auto estimate(point p) const -> float {
      const float dx=std::abs(goal.x-p.x),dz=std::abs(goal.z-p.z);
      return 1.02f*(std::max(dx,dz)+0.41421356f*std::min(dx,dz));
    }
    auto wall_penalty() const -> float {
      const unsigned blocked=(cardinal_blocked&1u)+((cardinal_blocked>>1)&1u)+
        ((cardinal_blocked>>2)&1u)+((cardinal_blocked>>3)&1u);
      return 0.35f*spacing*float(blocked);
    }
    auto begin_smoothing(point endpoint,float endpoint_y) -> void {
      raw.clear();
      raw.push_back({endpoint,endpoint_y});
      for(int i=current;i>0;i=nodes[i].parent) {
        if(distance(raw.back().p,location(i))>.01f) raw.push_back({location(i),nodes[i].y});
      }
      std::reverse(raw.begin(),raw.end());
      if(raw.size()<=1) {
        result.clear();
        for(const auto& step:raw) result.push_back(step.p);
        finished=found=true;return;
      }
      result.clear();smooth_anchor=origin;smooth_anchor_y=origin_y;
      smooth_index=0;smooth_cand=0;smooth_ray=0;cand_active=false;smoothing=true;
    }
  public:
    struct always_loaded {
      constexpr auto operator()(point) const noexcept -> bool {return true;}
    };
    auto begin(point start,point destination,float grid_spacing=50.f,float stop_radius=0,bool=false,float start_y=0.f) -> void {
      nodes.clear();indices.clear();open={};raw.clear();result.clear();origin=start;goal=destination;
      spacing=std::clamp(grid_spacing,25.f,100.f);
      radius=std::clamp(stop_radius,0.f,150.f);
      origin_y=start_y;smooth_anchor_y=start_y;goal_endpoint_y=start_y;
      best_frontier=-1;best_frontier_gap=std::numeric_limits<float>::infinity();frontier_probe={};
      partial_frontier=saw_unloaded=false;
      current=-1;neighbor=expanded=queries=0;cardinal_blocked=cardinal_open=goal_phase=0;cardinal_y={};
      smooth_anchor={};goal_endpoint={};smooth_index=smooth_cand=0;smooth_ray=0;
      finished=found=limited=smoothing=cand_active=false;
      nodes.push_back({0,0,-1,0,estimate(start),start_y});indices.emplace(key(0,0),0);
      open.push({nodes[0].estimate,0,0});
    }
    template<class Edge3D,class Continue,class RegionLoaded=always_loaded>
    auto step_queries_3d(Edge3D&& clear3d,unsigned budget,Continue&& allow,RegionLoaded&& region_loaded={}) -> void {
      if(!budget) return;
      auto take_query=[&]() -> bool {
        if(!budget||!allow()) return false;
        --budget;++queries;return true;
      };
      auto relax=[&](int x,int z,float cost,float y) -> bool {
        const auto id=key(x,z);const auto existing=indices.find(id);
        if(existing==indices.end()) {
          if(nodes.size()>=capacity) {finished=limited=true;return false;}
          const int index=int(nodes.size());
          const point there{origin.x+x*spacing,origin.z+z*spacing};
          indices.emplace(id,index);
          nodes.push_back({x,z,current,cost,estimate(there),y});
          open.push({cost+nodes[index].estimate,cost,index});
        } else if(!nodes[existing->second].closed&&cost<nodes[existing->second].cost) {
          const int index=existing->second;
          nodes[index].cost=cost;nodes[index].parent=current;nodes[index].y=y;
          open.push({cost+nodes[index].estimate,cost,index});
        }
        return true;
      };
      while(!finished) {
        if(smoothing) {
          while(smooth_index<raw.size()) {
            if(!cand_active) {
              smooth_cand=std::min(raw.size()-1,smooth_index+8);
              while(smooth_cand>smooth_index&&distance(smooth_anchor,raw[smooth_cand].p)>300.f) --smooth_cand;
              smooth_ray=0;cand_active=true;
            }
            if(smooth_cand==smooth_index) {
              result.push_back(raw[smooth_index].p);
              smooth_anchor=raw[smooth_index].p;smooth_anchor_y=raw[smooth_index].y;
              ++smooth_index;cand_active=false;continue;
            }
            const auto target=raw[smooth_cand].p;
            const bool straight=distance(smooth_anchor,target)<40.f||collinear_span(smooth_anchor,raw,smooth_index,smooth_cand);
            if(smooth_ray==0) {
              if(!region_loaded(target)) {--smooth_cand;smooth_ray=0;continue;}
              if(!take_query()) return;
              float dummy_y=smooth_anchor_y;
              if(!clear3d(smooth_anchor,smooth_anchor_y,target,dummy_y)) {--smooth_cand;smooth_ray=0;continue;}
              if(straight) {
                result.push_back(target);smooth_anchor=target;smooth_anchor_y=dummy_y;
                smooth_index=smooth_cand+1;cand_active=false;continue;
              }
              smooth_ray=1;
            } else {
              const auto rays=corridor_rays(smooth_anchor,target,18.f);
              const auto& seg=rays[smooth_ray-1];
              if(!region_loaded(seg.first)||!region_loaded(seg.second)) {--smooth_cand;smooth_ray=0;continue;}
              if(!take_query()) return;
              float side_y=smooth_anchor_y;
              if(!clear3d(seg.first,smooth_anchor_y,seg.second,side_y)) {--smooth_cand;smooth_ray=0;continue;}
              if(smooth_ray==1) smooth_ray=2;
              else {
                result.push_back(target);smooth_anchor=target;smooth_anchor_y=raw[smooth_cand].y;
                smooth_index=smooth_cand+1;cand_active=false;
              }
            }
          }
          smoothing=false;finished=found=true;return;
        }
        if(current<0) {
          if(open.empty()) {
            if(best_frontier>=0) {
              current=best_frontier;partial_frontier=true;
              begin_smoothing(location(best_frontier),nodes[best_frontier].y);
              continue;
            }
            finished=true;return;
          }
          const auto next=open.top();open.pop();
          if(nodes[next.index].closed||nodes[next.index].cost!=next.cost) continue;
          current=next.index;nodes[current].closed=true;++expanded;
          neighbor=0;goal_phase=0;cardinal_blocked=cardinal_open=0;cardinal_y={};
        }
        const auto here=location(current);const float here_y=nodes[current].y;const auto gap=distance(here,goal);
        if(goal_phase<3) {
          if(gap>300) {
            goal_phase=3;
          } else {
            if(goal_phase==0) {
              const auto travel=std::max(0.f,gap-radius);
              goal_endpoint=gap>0?point{here.x+(goal.x-here.x)*travel/gap,here.z+(goal.z-here.z)*travel/gap}:here;
              if(travel<.01f) {goal_endpoint_y=here_y;begin_smoothing(goal_endpoint,goal_endpoint_y);continue;}
              if(!region_loaded(goal_endpoint)) {
                saw_unloaded=true;
                const float progress=distance(origin,goal)-gap;
                if(current>0&&progress>=100.f&&distance(origin,here)>=100.f) {
                  partial_frontier=true;frontier_probe=goal_endpoint;
                  begin_smoothing(here,here_y);continue;
                }
                goal_phase=3;
              } else {
                if(!take_query()) return;
                float end_y=here_y;
                if(!clear3d(here,here_y,goal_endpoint,end_y)) goal_phase=3;
                else {
                  goal_endpoint_y=end_y;
                  if(travel<=std::max(spacing,60.f)) {begin_smoothing(goal_endpoint,goal_endpoint_y);continue;}
                  goal_phase=1;
                }
              }
            }
            while(goal_phase==1||goal_phase==2) {
              const auto rays=corridor_rays(here,goal_endpoint,18.f);
              const auto& seg=rays[goal_phase-1];
              if(!region_loaded(seg.first)||!region_loaded(seg.second)) {goal_phase=3;break;}
              if(!take_query()) return;
              float side_y=here_y;
              if(!clear3d(seg.first,here_y,seg.second,side_y)) {goal_phase=3;break;}
              if(goal_phase==1) goal_phase=2;
              else {begin_smoothing(goal_endpoint,goal_endpoint_y);break;}
            }
            if(smoothing||finished) continue;
          }
        }
        // Probe all four cardinals before pushing any to open so early open
        // neighbors do not miss a wall penalty from later blocked cardinals.
        while(neighbor<4) {
          const int dx=dirs[neighbor].first,dz=dirs[neighbor].second;
          const int x=nodes[current].x+dx,z=nodes[current].z+dz;
          const auto existing=indices.find(key(x,z));
          const float base_cost=nodes[current].cost+spacing;
          if(existing!=indices.end()&&(nodes[existing->second].closed||nodes[existing->second].cost<=base_cost)) {++neighbor;continue;}
          const point there{origin.x+x*spacing,origin.z+z*spacing};
          if(!region_loaded(there)) {
            saw_unloaded=true;
            const float origin_gap=distance(origin,goal),there_gap=distance(there,goal),progress=origin_gap-gap;
            if(current>0&&there_gap<gap&&progress>=100.f&&distance(origin,here)>=100.f) {
              if(gap<best_frontier_gap) {best_frontier=current;best_frontier_gap=gap;frontier_probe=there;}
              if(!region_loaded(goal)&&progress>=250.f) {
                partial_frontier=true;frontier_probe=there;
                begin_smoothing(here,here_y);break;
              }
            }
            ++neighbor;continue;
          }
          if(!take_query()) return;
          float there_y=here_y;
          if(clear3d(here,here_y,there,there_y)) {
            cardinal_open|=std::uint8_t(1u<<neighbor);cardinal_y[neighbor]=there_y;
          } else {
            cardinal_blocked|=std::uint8_t(1u<<neighbor);
          }
          ++neighbor;
        }
        if(smoothing||finished) continue;
        if(neighbor==4&&cardinal_open) {
          const float penalty=wall_penalty();
          for(unsigned dir=0;dir<4;++dir) {
            if(!(cardinal_open&(1u<<dir))) continue;
            const int x=nodes[current].x+dirs[dir].first,z=nodes[current].z+dirs[dir].second;
            if(!relax(x,z,nodes[current].cost+spacing+penalty,cardinal_y[dir])) return;
          }
          cardinal_open=0;
        }
        while(neighbor<8) {
          const int dx=dirs[neighbor].first,dz=dirs[neighbor].second;
          const unsigned cx=dx<0?0u:1u,cz=dz<0?2u:3u;
          if((cardinal_blocked&(1u<<cx))&&(cardinal_blocked&(1u<<cz))) {++neighbor;continue;}
          const float corner_penalty=((cardinal_blocked&((1u<<cx)|(1u<<cz)))!=0)?0.65f*spacing:0.f;
          const int x=nodes[current].x+dx,z=nodes[current].z+dz;
          const float cost=nodes[current].cost+1.41421356f*spacing+corner_penalty+wall_penalty();
          const auto existing=indices.find(key(x,z));
          if(existing!=indices.end()&&(nodes[existing->second].closed||nodes[existing->second].cost<=cost)) {++neighbor;continue;}
          const point there{origin.x+x*spacing,origin.z+z*spacing};
          if(!region_loaded(there)) {saw_unloaded=true;++neighbor;continue;}
          if(!take_query()) return;
          float there_y=here_y;
          if(clear3d(here,here_y,there,there_y)&&!relax(x,z,cost,there_y)) return;
          ++neighbor;
        }
        current=-1;
      }
    }
    template<class Edge,class Continue> auto step_queries(Edge&& clear,unsigned budget,Continue&& allow) -> void {
      step_queries_3d([&](point from,float,point to,float&) {return clear(from,to);},budget,allow);
    }
    auto done() const -> bool {return finished;}
    auto successful() const -> bool {return found;}
    auto resource_limited() const -> bool {return limited;}
    auto partial() const -> bool {return partial_frontier;}
    auto blocked_frontier() const -> point {return frontier_probe;}
    auto touched_unloaded() const -> bool {return saw_unloaded;}
    auto endpoint_height() const -> float {return raw.empty()?origin_y:raw.back().y;}
    auto path() const -> const std::vector<point>& {return result;}
    auto query_count() const -> unsigned {return queries;}
    auto expansions() const -> unsigned {return expanded;}
    auto requested_refinement() const -> bool {return false;}
    auto open_comparisons() const -> unsigned {return 0;}
  };
  // Legacy bounded planner retained for comparison in offline studies.
  class local_planner {
    // The main search covers 3200 units in each direction. Fine searches
    // retain their smaller extent to keep narrow-passage recovery bounded.
    static constexpr int side=65,half=side/2,count=side*side;
    struct node { float cost=std::numeric_limits<float>::infinity(),heuristic=0;int parent=-1,heap_position=-1;bool closed=false; };
    std::array<node,count> nodes{};
    std::array<int,count> open{};unsigned open_count=0,comparisons=0;
    point origin{},goal{};int best=half*side+half;unsigned expanded=0;
    bool finished=false,found=false;
    int current=-1;unsigned neighbor=0,queries=0,rejected=0;
    bool goal_checked=false,refine=false,wide=false;
    std::vector<point> result;
    float spacing=100.f,arrival_radius=0;
    auto location(int i) const -> point { return {origin.x+(i%side-half)*spacing,origin.z+(i/side-half)*spacing}; }
    auto precedes(int a,int b) -> bool {
      ++comparisons;const auto fa=nodes[a].cost+nodes[a].heuristic,fb=nodes[b].cost+nodes[b].heuristic;
      // Match the previous ascending array scan's exact tie order.
      return fa<fb||(fa==fb&&a<b);
    }
    auto exchange(unsigned a,unsigned b) -> void {
      std::swap(open[a],open[b]);nodes[open[a]].heap_position=int(a);nodes[open[b]].heap_position=int(b);
    }
    auto queue(int index) -> void {
      auto position=nodes[index].heap_position;
      if(position<0) {
        position=int(open_count++);open[position]=index;nodes[index].heap_position=position;
        nodes[index].heuristic=distance(location(index),goal);
      }
      while(position>0) {
        auto parent=(position-1)/2;if(!precedes(open[position],open[parent])) break;
        exchange(unsigned(position),unsigned(parent));position=parent;
      }
    }
    auto take_next() -> int {
      if(!open_count) return -1;
      const auto result=open[0];nodes[result].heap_position=-1;
      --open_count;
      if(open_count) {
        open[0]=open[open_count];nodes[open[0]].heap_position=0;unsigned position=0;
        while(position*2+1<open_count) {
          auto child=position*2+1;
          if(child+1<open_count&&precedes(open[child+1],open[child])) ++child;
          if(!precedes(open[child],open[position])) break;
          exchange(position,child);position=child;
        }
      }
      return result;
    }
    auto finish(int at,bool exact) -> void {
      finished=true;found=at!=half*side+half||exact;
      if(!found) return;
      if(exact) result.push_back(goal);
      for(int i=at;i!=half*side+half&&i>=0;i=nodes[i].parent) result.push_back(location(i));
      std::reverse(result.begin(),result.end());
    }
    template<class Edge,class Permit> auto pump(Edge&& clear,Permit&& permit,unsigned node_budget) -> void {
      unsigned started=0;
      while(!finished) {
        if(current<0) {
          if(started>=node_budget) return;
          current=take_next();
          const auto progress=nodes[half*side+half].heuristic-nodes[best].heuristic;
          if(!wide&&spacing==100&&expanded>=24&&progress<150&&queries&&rejected*3>=queries) {
            refine=true;finished=true;found=false;return;
          }
          if(current<0||expanded>=(wide?unsigned(count):(spacing==50?192u:96u))) {
            // Do not wander arbitrarily if no useful frontier towards the goal exists.
            if(progress>=100) finish(best,false);
            else {finished=true;found=false;}
            break;
          }
          nodes[current].closed=true;++expanded;++started;neighbor=0;goal_checked=false;
        }
        auto here=location(current);
        const auto gap=nodes[current].heuristic;
        if(!goal_checked&&arrival_radius>0&&gap<=300) {
          const auto travel=std::max(0.f,gap-arrival_radius);
          const point approach=gap>0?point{here.x+(goal.x-here.x)*travel/gap,here.z+(goal.z-here.z)*travel/gap}:here;
          if(travel>=1&&!permit()) return;
          bool reachable=travel<1;
          if(!reachable) {++queries;reachable=clear(here,approach);if(!reachable) ++rejected;}
          if(reachable) {
            finish(current,false);found=true;
            if(result.empty()||distance(result.back(),approach)>1) result.push_back(approach);
            break;
          }
        } else if(!goal_checked&&gap<=300) {
          if(!permit()) return;
          ++queries;if(clear(here,goal)) {finish(current,true);break;}++rejected;
        }
        goal_checked=true;
        if(gap<nodes[best].heuristic) best=current;
        if((!wide||distance(origin,goal)>3200)&&distance(origin,here)>=500&&nodes[half*side+half].heuristic-gap>=100) {finish(current,false);break;}
        while(neighbor<9) {
          int dx=int(neighbor%3)-1,dz=int(neighbor/3)-1;
          if(!dx&&!dz) {++neighbor;continue;}
          int x=current%side+dx,z=current/side+dz;
          const int extent=wide?32:(spacing==50?16:8);
          if(std::abs(x-half)>extent||std::abs(z-half)>extent) {++neighbor;continue;}
          int next=z*side+x;if(nodes[next].closed) {++neighbor;continue;}
          auto there=location(next);float cost=nodes[current].cost+distance(here,there);
          if(cost<nodes[next].cost) {
            if(!permit()) return;
            ++queries;
            if(clear(here,there)) {nodes[next].cost=cost;nodes[next].parent=current;queue(next);}else ++rejected;
          }
          ++neighbor;
        }
        current=-1;
      }
    }
  public:
    auto begin(point start,point destination,float grid_spacing=100.f,float stop_radius=0,bool wide_search=false) -> void {
      spacing=grid_spacing==50.f?50.f:100.f;
      wide=wide_search&&spacing==100.f;
      arrival_radius=std::clamp(stop_radius,0.f,150.f);
      nodes={};open_count=comparisons=0;origin=start;goal=destination;best=half*side+half;expanded=queries=rejected=neighbor=0;
      current=-1;goal_checked=refine=finished=found=false;result.clear();nodes[best].cost=0;
      queue(best);
    }
    template<class Edge> auto step(Edge&& clear,unsigned budget=4) -> void {
      pump(clear,[]{return true;},budget);
    }
    template<class Edge,class Continue> auto step_queries(Edge&& clear,unsigned budget,Continue&& allow) -> void {
      pump(clear,[&]{if(!budget||!allow()) return false;--budget;return true;},count);
    }
    auto done() const -> bool {return finished;}
    auto successful() const -> bool {return found;}
    auto path() const -> const std::vector<point>& {return result;}
    auto query_count() const -> unsigned {return queries;}
    auto expansions() const -> unsigned {return expanded;}
    auto requested_refinement() const -> bool {return refine;}
    auto open_comparisons() const -> unsigned {return comparisons;}
  };
}
