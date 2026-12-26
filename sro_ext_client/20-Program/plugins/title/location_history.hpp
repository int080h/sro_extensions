#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>

namespace ext_client::plugins::title {
  // UI rows are destroyed on each shard-list response. Keep observations by
  // server name, never by row index or widget address. Only pending ping values
  // may reuse a recent observation; fresh red/yellow results replace it at once.
  class location_history {
  public:
    struct entry {
      std::string flag;
      std::string ping;
      std::uint64_t ping_time = 0;
    };
    static constexpr const char* pending_ping = "interface\\outer\\login_window_eu_located_black.ddj";
    auto flag_for(const std::wstring& server, const std::string& observed) const -> const std::string& {
      if (!observed.empty()) return observed;
      const auto found = entries_.find(server);
      if (found != entries_.end()) return found->second.flag;
      static const std::string empty;
      return empty;
    }
    auto observe(const std::wstring& server, const std::string& flag,
                 const std::string& ping, std::uint64_t now) -> entry {
      if (server.empty()) return {};
      auto found = entries_.find(server);
      if (found == entries_.end()) {
        if (entries_.size() >= 512) return {flag, ping, now};
        found = entries_.emplace(server, entry{}).first;
      }
      auto& cached = found->second;
      if (!flag.empty() && flag != cached.flag) {
        cached = {flag, {}, 0}; // A changed location cannot inherit its old ping.
      }
      if (!ping.empty() && ping != pending_ping) {
        cached.ping = ping;
        cached.ping_time = now;
      }
      entry display = cached;
      if (ping.empty() || ping == pending_ping) {
        if (cached.ping.empty() || now < cached.ping_time || now - cached.ping_time >= 10000)
          display.ping = pending_ping;
      }
      return display;
    }
    auto reset() -> void { entries_.clear(); }
  private:
    std::unordered_map<std::wstring, entry> entries_;
  };
}
