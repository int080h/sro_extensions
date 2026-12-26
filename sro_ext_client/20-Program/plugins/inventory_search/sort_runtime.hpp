#pragma once
#include "plugins/inventory_search/sort_plan.hpp"
class cif_inventory;
namespace ext_client::core::event { struct packet_context; }
namespace ext_client::plugins::inventory_search::ordering {
  auto start(cif_inventory* inventory, const search_index& names, int page, order_mode mode) -> void;
  auto tick(cif_inventory* inventory, const search_index& names) -> void;
  auto on_packet(core::event::packet_context& packet) -> void;
  auto cancel() -> void;
  auto reset() -> void;
  auto running() -> bool;
  auto status() -> std::wstring;
}
