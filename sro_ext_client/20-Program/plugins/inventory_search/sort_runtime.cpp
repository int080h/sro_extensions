#include "pch.hpp"
#include "plugins/inventory_search/sort_runtime.hpp"
#include "core/client_events.hpp"
#include "sdk/game/cso_item.hpp"
#include "sdk/render/cg_interface.hpp"
#include "sdk/ui/cif_inventory.hpp"
#include "sdk/net/cmsg.hpp"
#include <chrono>

namespace ext_client::plugins::inventory_search::ordering {
  namespace {
    sort_plan plan;
    cif_inventory* owner = nullptr;
    std::uint64_t poll_at = 0;
    auto clock_ms() -> std::uint64_t {
      return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    auto snapshot(cif_inventory* inventory, const search_index& names, bag_snapshot& out) -> bool {
      std::array<cso_item*, search_index::capacity> items{};
      out = {};
      if (!inventory || !inventory->items(items, out.size) || !out.size) return false;
      for (std::size_t i = 0; i < out.size; ++i) {
        std::uint8_t active = 0; std::uint32_t table = 0;
        if (!sdk::inventory_ui::read(items[i], 0, table) || table != 0x00FE2A98 ||
            !sdk::inventory_ui::read(items[i], 0x28, active)) return false;
        if (!active) continue;
        auto& token = out.items[i]; std::uint32_t count = 0;
        if (!sdk::inventory_ui::read(items[i], 0x34, token.ref) || !token.ref ||
            !sdk::inventory_ui::read(items[i], 0x38, token.instance) ||
            !sdk::inventory_ui::read(items[i], 0x9C, count)) return false;
        const indexed_item* metadata = nullptr;
        for (const auto& entry : names.items) if (entry.ref_id == token.ref) { metadata = &entry; break; }
        if (!metadata || !metadata->type) return false;
        // 87E790 uses the native uint16 count for all ordinary expendables.
        const bool expendable = is_expendable_family(metadata->type);
        token.quantity = expendable ? count & 0xFFFF : 1;
        // 581980 special COS can merge by template +2D8 even across reference
        // IDs; timed expendables do not deserialize a regular stack count.
        const auto family = (metadata->type >> 16) & 0xFF, detail = metadata->type >> 24;
        token.fixed = (metadata->category == item_filter::pets && family == 3 && detail == 1) ||
          (expendable && family == 5 && detail != 1);
        if (!token.quantity && !token.fixed) return false;
        if (expendable && !token.fixed) {
          token.stack_limit = (std::min)(metadata->stack_limit, std::uint32_t{65535});
          if (!sdk::inventory_ui::read(items[i], 0x17C, token.binding)) return false;
          if (token.binding == 1 && (!sdk::inventory_ui::read(items[i], 0x184, token.lease_a) ||
                                    !sdk::inventory_ui::read(items[i], 0x188, token.lease_b))) return false;
        }
        if (metadata->category == item_filter::equipment && !sdk::inventory_ui::read(items[i], 0x8C, token.plus)) return false;
      }
      return true;
    }
  }
  auto start(cif_inventory* inventory, const search_index& names, int page, order_mode mode) -> void {
    if (plan.running()) return;
    bag_snapshot live;
    if (!snapshot(inventory, names, live) || cg_interface::inventory_move_busy()) {
      plan.stop(L"Inventory unavailable or busy"); return;
    }
    const std::size_t first = page < 0 ? 0 : static_cast<std::size_t>(page) * sdk::inventory_ui::slots_per_page;
    const auto end = page < 0 ? live.size : (std::min)(live.size, first + sdk::inventory_ui::slots_per_page);
    if (!plan.start(live, names, first, end, mode, clock_ms())) { plan.stop(L"Cannot plan this inventory"); return; }
    owner = inventory; poll_at = 0;
  }
  auto tick(cif_inventory* inventory, const search_index& names) -> void {
    if (!plan.running()) return;
    if (inventory != owner) { plan.stop(L"Stopped: inventory changed"); return; }
    const auto now = clock_ms();
    if (now < poll_at) return;
    poll_at = now + 50;
    bag_snapshot live;
    if (!snapshot(inventory, names, live)) { plan.stop(L"Stopped: inventory data changed"); return; }
    const auto step = plan.next(now, live, cg_interface::inventory_move_busy());
    if (step != order_step::send) return;
    auto* hud = cg_interface::get(); const auto move = plan.move();
    // Arm before calling native code: its send passes through existing packet events.
    plan.dispatched(now);
    if (!hud || !hud->move_inventory_item(move.source, move.destination)) plan.stop(L"Stopped: native move unavailable");
  }
  auto on_packet(core::event::packet_context& packet) -> void {
    if (!plan.pending() || packet.opcode != 0xB034 || packet.blocked ||
        packet.direction != packet_direction::server_to_client || !packet.cmsg_msg) return;
    const auto bytes = packet.cmsg_msg->extract_payload(7);
    plan.response(bytes);
  }
  auto cancel() -> void { if (plan.running()) plan.stop(); owner = nullptr; }
  auto reset() -> void { plan = {}; owner = nullptr; poll_at = 0; }
  auto running() -> bool { return plan.running(); }
  auto status() -> std::wstring {
    if (!plan.running()) return plan.message();
    return L"Ordering: " + std::to_wstring(plan.completed()) + L" / " + std::to_wstring(plan.total()) + L" moves";
  }
}
