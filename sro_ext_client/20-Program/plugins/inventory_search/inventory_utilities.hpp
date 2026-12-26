#pragma once
#include "sdk/ui/cgwnd.hpp"
#include "core/client_events.hpp"
namespace ext_client::plugins::inventory_search::utilities {
  enum class page { none, supplies, loot };
  auto reset(bool destroy) -> void;
  auto tick() -> void; // Continues tracking when inventory is closed.
  auto on_packet(core::event::packet_context& packet) -> void;
  auto show(cgwnd* tools, page selected, cgwnd_create_rect rect) -> bool;
  auto hide() -> void;
  auto suspend() -> void;
  auto low_supplies() -> unsigned;
  auto toggle_tracker() -> void;
}
