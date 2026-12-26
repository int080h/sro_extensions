#include "pch.hpp"
#include "plugins/title/location_sync.hpp"
#include "plugins/title/location_history.hpp"
#include "sdk/process/cps_title.hpp"
#include "core/event_bus.hpp"
#include "utils/refresh_gate.hpp"
#include <atomic>
#include <array>
#include <optional>
#include <chrono>

namespace ext_client::plugins::title::location_sync {
  namespace {
    cps_title* g_locate_owner = nullptr;
    bool g_locate_requested = false;
    location_history g_location_history;
    utils::refresh_gate g_locate_gate{100};
    std::atomic<bool> g_locate_dirty{false};
    std::vector<cps_title::server_row> g_rows;
    const std::string g_empty_flag;
    const std::string g_pending_ping{location_history::pending_ping};
  }
  auto reset() -> void {
    g_locate_owner = nullptr;
    g_locate_requested = false;
    g_location_history.reset();
    g_locate_gate.invalidate();
    g_locate_dirty.store(false, std::memory_order_relaxed);
    g_rows.clear();
  }

  auto on_packet(ext_client::core::event::packet_context& ctx) -> void {
    // This event precedes native handling. Queue a main-thread display refresh;
    // never read UI rows or retain a packet pointer on the network callback.
    if (ctx.direction == ext_client::packet_direction::server_to_client &&
        (ctx.opcode == 0xA106 || ctx.opcode == 0xA107))
      g_locate_dirty.store(true, std::memory_order_relaxed);
  }

  // Native selection also writes RECENTSERVER/combo/list selection. Update only
  // textures here; opening/closing LIST must not reset the selected server.
  auto update(cps_title* title, bool enabled) -> void {
    if (!enabled) {
      reset();
      return;
    }
    if (!title) return;
    if (g_locate_owner != title) {
      reset();
      g_locate_owner = title;
    }
    const auto now = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count());
    if (!g_locate_gate.ready(now, g_locate_dirty.exchange(false, std::memory_order_relaxed))) return;
    title->read_server_rows(g_rows);
    if (g_rows.empty()) return;

    // Networking has populated the list. Request once so the initial banner
    // does not depend on opening LIST; leave subsequent scheduling to the client.
    if (!g_locate_requested) {
      g_locate_requested = true;
      title->request_server_refresh();
    }
    const auto selected = title->selected_server_name();
    // Native ping belongs to a country, not a server row. Resolve each country's
    // measurement once per pass; refresh this table each time to avoid stale data.
    std::array<std::optional<std::string>, 256> country_pings{};
    for (std::size_t row = 0; row < g_rows.size(); ++row) {
      const auto& native = g_rows[row];
      if (native.name.empty()) continue;
      unsigned char country = 0;
      const bool valid_flag = cps_title::resolve_location_country(native.flag, country);
      const auto& flag = g_location_history.flag_for(native.name, valid_flag ? native.flag : g_empty_flag);
      const bool valid_country = valid_flag && flag == native.flag
        ? true : cps_title::resolve_location_country(flag, country);
      if (valid_country && !country_pings[country])
        country_pings[country] = title->country_ping_texture(country);
      const auto display = g_location_history.observe(native.name, flag,
        valid_country ? *country_pings[country] : g_pending_ping, now);
      if (display.flag != native.flag)
        title->set_server_indicator(static_cast<int>(row), true, display.flag);
      if (display.ping != native.ping)
        title->set_server_indicator(static_cast<int>(row), false, display.ping);
      // An unrecognized saved name must not silently select another server.
      if (native.name == selected)
        title->set_login_indicators(display.flag, display.ping);
    }
  }
}
