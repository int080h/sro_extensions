#pragma once
#include <array>
#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <span>
#include <optional>
#include <utility>
namespace ext_client::sdk::macro {
  struct skill_entry { std::uint32_t slot = 0, id = 0; bool operator==(const skill_entry&) const = default; };
  // Native MSVC map node, verified at 626610; DWORD key padding is ignored.
  struct editor_skill_node {
    std::uint32_t left,parent,right,key,id;
    std::uint8_t color,nil,padding[2];
  };
  static_assert(sizeof(editor_skill_node)==24);
  template<class Reader>
  auto read_editor_skills(std::uint32_t head_address,std::uint32_t count,Reader read,
                          std::vector<skill_entry>& out,std::vector<std::uintptr_t>* nodes=nullptr) -> bool {
    if(!head_address || count>32) return false;
    editor_skill_node head{};if(!read(head_address,head) || !head.nil) return false;
    std::vector<std::uint32_t> stack,visited;
    std::vector<skill_entry> entries;std::vector<std::uintptr_t> addresses;
    auto at=head.parent;
    while(at!=head_address || !stack.empty()) {
      while(at!=head_address) {
        if(visited.size()>=count || std::find(visited.begin(),visited.end(),at)!=visited.end()) return false;
        editor_skill_node node{};if(!read(at,node) || node.nil || !node.id) return false;
        visited.push_back(at);stack.push_back(at);at=node.left;
      }
      at=stack.back();stack.pop_back();editor_skill_node node{};
      if(!read(at,node)) return false;
      const auto key=node.key & 255;
      if(!entries.empty() && key<=entries.back().slot) return false;
      entries.push_back({key,node.id});addresses.push_back(at);at=node.right;
    }
    if(entries.size()!=count) return false;
    out=std::move(entries);if(nodes) *nodes=std::move(addresses);return true;
  }
  struct macro_profile {
    std::uint8_t mask = 0;
    std::array<std::uint8_t, 64> potions{};
    std::array<std::uint8_t, 4> skill_flags{};
    std::array<std::vector<skill_entry>, 2> skills;
    std::array<std::uint8_t, 9> hunt{};
    bool operator==(const macro_profile&) const = default;
  };
  // Native receivers assign only the low byte of each slot DWORD. Its other
  // bytes are padding, not part of the slot identity (9BBA00 / 625840).
  inline auto canonicalize_native_slots(std::vector<skill_entry>& list) -> void {
    for (auto& item : list) item.slot &= 0xFFu;
  }
  // 49AC00 stores world units; the native client uses ten units per metre.
  inline auto hunting_radius_metres(unsigned selection) -> unsigned {
    return selection<4 ? std::array<unsigned,4>{30,50,70,100}[selection] : 0;
  }
  inline auto move_skill(std::vector<skill_entry>& list, std::size_t from, std::size_t to) -> bool {
    if(from>=list.size() || to>=list.size() || from==to) return false;
    // Slot is the native map key, not an ordinal carried with the skill.
    // Keep gaps and bindings intact, and exchange skills between those keys.
    std::swap(list[from].id,list[to].id);
    return true;
  }
  inline auto drop_skill(std::vector<skill_entry>& list,unsigned source,unsigned target) -> bool {
    if(source>255 || target>255 || list.size()>24) return false;
    for(std::size_t i=0;i<list.size();++i) {
      if(!list[i].id || list[i].slot>255) return false;
      for(std::size_t j=0;j<i;++j) if(list[i].slot==list[j].slot) return false;
    }
    auto from=std::find_if(list.begin(),list.end(),[&](const auto& e){return e.slot==source;});
    if(from==list.end()) return false;
    auto to=std::find_if(list.begin(),list.end(),[&](const auto& e){return e.slot==target;});
    if(to!=list.end()) std::swap(from->id,to->id);
    else {from->slot=target;std::sort(list.begin(),list.end(),[](const auto& a,const auto& b){return a.slot<b.slot;});}
    return true;
  }
  inline auto valid_settings(const macro_profile& p) -> bool {
    if (p.mask & ~7u) return false;
    for (auto i : {4, 12, 28, 36}) if (p.potions[i] > 100) return false;
    for (auto i : {5, 13, 20, 29, 37, 44, 52, 60}) if (p.potions[i] > 1) return false;
    if (p.hunt[0] > 3) return false;
    for (const auto& list : p.skills) {
      if (list.size() > 32) return false;
      for (const auto& item : list) if (!item.id || item.slot > 255) return false;
    }
    return true;
  }
  inline auto valid(const macro_profile& p) -> bool {
    return p.mask != 0 && valid_settings(p);
  }
  inline auto encode(const macro_profile& p) -> std::string {
    if (!valid(p)) return {};
    std::vector<std::uint8_t> bytes{1, p.mask};
    bytes.insert(bytes.end(), p.potions.begin(), p.potions.end());
    bytes.insert(bytes.end(), p.skill_flags.begin(), p.skill_flags.end());
    bytes.insert(bytes.end(), p.hunt.begin(), p.hunt.end());
    for (const auto& list : p.skills) {
      bytes.push_back(static_cast<std::uint8_t>(list.size()));
      for (const auto& item : list) for (auto value : {item.slot, item.id})
        for (unsigned shift = 0; shift < 32; shift += 8) bytes.push_back(static_cast<std::uint8_t>(value >> shift));
    }
    std::string result; result.reserve(bytes.size() * 2);
    for (auto value : bytes) { result += "0123456789ABCDEF"[value >> 4]; result += "0123456789ABCDEF"[value & 15]; }
    return result;
  }
  inline auto decode(std::string_view input, macro_profile& out) -> bool {
    if (input.size() % 2 || input.size() > 1200) return false;
    std::vector<std::uint8_t> b; b.reserve(input.size()/2);
    auto hex = [](char c) -> int { if(c >= '0' && c <= '9') return c-'0'; if(c >= 'A' && c <= 'F') return c-'A'+10; if(c >= 'a' && c <= 'f') return c-'a'+10; return -1; };
    for (std::size_t i=0;i<input.size();i+=2) { int a=hex(input[i]),c=hex(input[i+1]); if(a<0||c<0) return false; b.push_back(static_cast<std::uint8_t>(a*16+c)); }
    if (b.size() < 81 || b[0] != 1) return false;
    macro_profile p; p.mask=b[1]; std::size_t at=2;
    for(auto& v:p.potions) v=b[at++]; for(auto& v:p.skill_flags) v=b[at++]; for(auto& v:p.hunt) v=b[at++];
    for(auto& list:p.skills) {
      if(at>=b.size()) return false; auto count=b[at++]; if(count>32 || b.size()-at < count*8u) return false;
      for(unsigned i=0;i<count;++i) { skill_entry item; for(auto* value:{&item.slot,&item.id}) for(unsigned shift=0;shift<32;shift+=8) *value |= std::uint32_t(b[at++])<<shift; list.push_back(item); }
    }
    if(at!=b.size() || !valid(p)) return false; out=std::move(p); return true;
  }
  inline auto category_equal(const macro_profile& a,const macro_profile& b,unsigned c) -> bool {
    return c==0 ? a.potions==b.potions : c==1 ? a.skill_flags==b.skill_flags && a.skills==b.skills : c==2 && a.hunt==b.hunt;
  }
  struct macro_reply { bool save = false; unsigned category = 0; std::uint16_t result = 0; };
  inline auto parse_reply(std::span<const std::uint8_t> b) -> std::optional<macro_reply> {
    if(b.size()<4 || b[0]>1 || b[1]>2) return {};
    const auto code=std::uint16_t(std::uint16_t(b[2]) | (std::uint16_t(b[3])<<8));
    if(b[0]==0 && code==1 && (b.size()<5 || b[4]>1)) return {};
    return macro_reply{b[0]==1,b[1],code};
  }
  inline auto next_category(const macro_profile& live,const macro_profile& desired,unsigned start) -> unsigned {
    while(start<3 && (!(desired.mask & (1u<<start)) || category_equal(live,desired,start))) ++start;
    return start;
  }

}
