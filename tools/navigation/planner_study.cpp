// Offline experiment using the real planner header and synthetic obstacles.
// No game process, native queries, packets or runtime DLL changes.
#include "../../sro_ext_client/20-Program/plugins/map_navigation/navigation_model.hpp"
#include <iostream>
#include <set>
#include <tuple>
#include <stdexcept>
using namespace ext_client::plugins::map_navigation;
bool query_slices=false;
struct obstacle {float x0,z0,x1,z1;};
auto clear(point a,point b,const std::vector<obstacle>& obstacles) -> bool {
  // Exact slab intersection with closed rectangles; no native passability claims.
  for(auto box:obstacles) {
    float enter=0,leave=1;bool hit=true;
    for(auto axis:{0,1}) {
      const auto start=axis?a.z:a.x,delta=axis?b.z-a.z:b.x-a.x;
      const auto low=axis?box.z0:box.x0,high=axis?box.z1:box.x1;
      if(std::abs(delta)<.0001f) {if(start<low||start>high) hit=false;}
      else {
        auto lo=(low-start)/delta,hi=(high-start)/delta;if(lo>hi) std::swap(lo,hi);
        enter=std::max(enter,lo);leave=std::min(leave,hi);
      }
    }
    if(hit&&enter<=leave) return false;
  }
  return true;
}
struct metrics {unsigned commands=0,queries=0;float length=0;};
auto follow(point here,const std::vector<point>& path,const std::vector<obstacle>& boxes,bool farthest) -> metrics {
  metrics m;
  for(std::size_t i=0;i<path.size();) {
    auto chosen=i;
    if(farthest) {
      chosen=route_lookahead(here,path,i,[&](point a,point b){++m.queries;return clear(a,b,boxes);},3).index;
    } else {
      for(unsigned skip=0;skip<2&&chosen+1<path.size()&&distance(here,path[chosen+1])<350;++skip) {
        ++m.queries;if(!clear(here,path[chosen+1],boxes)) break;++chosen;
      }
    }
    if(!clear(here,path[chosen],boxes)) throw std::runtime_error("shortcut crossed obstacle");
    ++m.commands;m.length+=distance(here,path[chosen]);here=path[chosen];i=chosen+1;
  }
  return m;
}
auto study(const char* name,point goal,const std::vector<obstacle>& boxes,bool comma,bool fine_first=false) -> void {
  point here{};std::vector<point> route;unsigned queries=0,steps=0,searches=0,open_comparisons=0;
  std::set<std::tuple<float,float,float,float>> distinct;
  bool reached=false;
  for(unsigned leg=0;leg<12&&!reached;++leg) {
    local_planner planner;
    for(auto spacing:(fine_first?std::vector<float>{50.f}:std::vector<float>{100.f,50.f})) {
      ++searches;planner.begin(here,goal,spacing);
      while(!planner.done()&&steps<3000) {
        ++steps;
        auto edge=[&](point a,point b){++queries;distinct.emplace(a.x,a.z,b.x,b.z);return clear(a,b,boxes);};
        if(query_slices) planner.step_queries(edge,4,[]{return true;});else planner.step(edge,1);
      }
      open_comparisons+=planner.open_comparisons();
      if(planner.successful()) break;
    }
    if(!planner.successful()) break;
    route.insert(route.end(),planner.path().begin(),planner.path().end());
    here=route.back();reached=distance(here,goal)<1;
  }
  auto current=follow({},route,boxes,false),candidate=follow({},route,boxes,true);
  std::cout<<(comma?",\n":"")<<"  {\"scenario\":\""<<name<<"\",\"reached\":"<<(reached?"true":"false")
    <<",\"searches\":"<<searches<<(query_slices?",\"query_slices\":":",\"one_node_steps\":")<<steps
    <<",\"scheduled_search_ms\":"<<steps*(query_slices?16:100)<<",\"collision_calls\":"<<queries
    <<",\"open_comparisons\":"<<open_comparisons
    <<",\"repeated_directed_calls\":"<<queries-distinct.size()<<",\"raw_waypoints\":"<<route.size()
    <<",\"current_proxy_commands\":"<<current.commands<<",\"candidate_proxy_commands\":"<<candidate.commands
    <<",\"current_proxy_length\":"<<current.length<<",\"candidate_proxy_length\":"<<candidate.length
    <<",\"current_shortcut_queries\":"<<current.queries<<",\"candidate_shortcut_queries\":"<<candidate.queries<<"}";
}
int main(int argc,char** argv) {
  query_slices=argc>1&&std::string(argv[1])=="--sliced";
  try {
    std::cout<<"[\n";
    study("open_165m",{1656,0},{},false);
    study("wall_detour",{400,0},{{190,-150,210,150}},true);
    study("rear_opening",{400,0},{{-100,140,200,160},{-100,-160,200,-140},{190,-150,210,150}},true);
    study("offset_blocks",{1656,0},{{190,-250,310,90},{650,-90,850,250},{1150,-250,1250,90}},true);
    study("narrow_opening",{400,0},{{140,-2000,260,40},{140,60,260,2000}},true);
    study("narrow_opening_fine_first",{400,0},{{140,-2000,260,40},{140,60,260,2000}},true,true);
    study("offset_blocks_fine_first",{1656,0},{{190,-250,310,90},{650,-90,850,250},{1150,-250,1250,90}},true,true);
    study("enclosed_start",{400,0},{{-20,-20,-10,20},{10,-20,20,20},{-20,-20,20,-10},{-20,10,20,20}},true);
    std::cout<<"\n]\n";
  } catch(const std::exception& e) {std::cerr<<e.what();return 1;}
}
