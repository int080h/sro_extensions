#pragma once

class cps_title;
namespace ext_client::core::event { struct packet_context; }

namespace ext_client::plugins::title::location_sync {
  auto reset() -> void;
  auto update(cps_title* title, bool enabled) -> void;
  auto on_packet(core::event::packet_context& ctx) -> void;
}
