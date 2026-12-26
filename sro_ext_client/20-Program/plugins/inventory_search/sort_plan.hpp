#pragma once
#include "plugins/inventory_search/search_index.hpp"
#include <span>
#include <vector>

namespace ext_client::plugins::inventory_search {
  enum class order_mode { pack, type_name };
  struct bag_item {
    std::uint32_t ref = 0, quantity = 0, instance = 0;
    std::uint8_t plus = 0;
    bool fixed = false;
    std::uint32_t stack_limit = 1, binding = 0, lease_a = 0, lease_b = 0;
    bool operator==(const bag_item&) const = default;
  };
  struct bag_snapshot {
    std::array<bag_item, search_index::capacity> items{};
    std::size_t size = 0;
    bool operator==(const bag_snapshot&) const = default;
  };
  struct bag_move { std::size_t source = 0, destination = 0; bool combine = false; };
  inline auto compatible_stacks(const bag_item& a, const bag_item& b) noexcept -> bool {
    // Native 9D65D0 / 9D6260: same ref and compatible binding/lease state.
    return a.ref && a.ref == b.ref && !a.fixed && !b.fixed && a.stack_limit > 1 &&
      a.stack_limit == b.stack_limit && a.quantity && b.quantity &&
      a.quantity <= a.stack_limit && b.quantity <= b.stack_limit &&
      a.binding == b.binding && !(a.binding & 2) &&
      (a.binding != 1 || (a.lease_a == b.lease_a && a.lease_b == b.lease_b));
  }
  inline auto apply_move(bag_snapshot& snapshot, bag_move move) -> void {
    auto& source = snapshot.items[move.source]; auto& destination = snapshot.items[move.destination];
    if (!move.combine) { std::swap(source, destination); return; }
    const auto transferred = (std::min)(source.quantity, destination.stack_limit - destination.quantity);
    destination.quantity += transferred; source.quantity -= transferred;
    if (!source.quantity) source = {};
  }
  enum class order_step { waiting, send, complete, stopped };
  // Value-only state machine. No packet sends or game pointers in the planner.
  class sort_plan {
  public:
    auto start(const bag_snapshot& snapshot, const search_index& names, std::size_t first,
               std::size_t end, order_mode mode, std::uint64_t now) -> bool {
      *this = {};
      if (!snapshot.size || snapshot.size > search_index::capacity || first >= end || end > snapshot.size) return false;
      expected_ = snapshot;
      auto simulated = snapshot;
      if (mode == order_mode::pack) {
        for (std::size_t destination = first; destination < end; ++destination) {
          for (std::size_t source = destination + 1; source < end; ++source) {
            const auto& target = simulated.items[destination];
            if (target.quantity >= target.stack_limit) break;
            if (!compatible_stacks(target, simulated.items[source])) continue;
            const bag_move move{source, destination, true};
            moves_.push_back(move); apply_move(simulated, move);
          }
        }
      }
      auto desired = simulated.items;
      std::vector<bag_item> movable;
      for (std::size_t i = first; i < end; ++i) if (!desired[i].fixed) movable.push_back(desired[i]);
      if (mode == order_mode::pack) {
        std::stable_partition(movable.begin(), movable.end(), [](const bag_item& item) { return item.ref != 0; });
      } else {
        const auto metadata = [&](std::uint32_t ref) -> const indexed_item* {
          for (const auto& item : names.items) if (item.ref_id == ref && ref) return &item;
          return nullptr;
        };
        for (const auto& item : movable) if (item.ref && !metadata(item.ref)) return false;
        std::stable_sort(movable.begin(), movable.end(), [&](const bag_item& a, const bag_item& b) {
          if (!a.ref || !b.ref) return a.ref && !b.ref;
          const auto* ma = metadata(a.ref); const auto* mb = metadata(b.ref);
          if (ma->category != mb->category) return ma->category < mb->category;
          if (ma->name != mb->name) return ma->name < mb->name;
          return a.ref < b.ref;
        });
      }
      std::size_t next_item = 0;
      for (std::size_t i = first; i < end; ++i) if (!desired[i].fixed) desired[i] = movable[next_item++];
      for (std::size_t destination = first; destination < end; ++destination) {
        if (desired[destination].fixed) continue;
        if (!desired[destination].ref) continue;
        const auto equal = [&](const bag_item& item) {
          return mode == order_mode::pack ? item == desired[destination] : item.ref == desired[destination].ref;
        };
        if (equal(simulated.items[destination])) continue;
        std::size_t source = destination + 1;
        while (source < end && (simulated.items[source].fixed || !equal(simulated.items[source]))) ++source;
        if (source == end || simulated.items[source].ref == simulated.items[destination].ref) return false;
        moves_.push_back({source, destination});
        std::swap(simulated.items[source], simulated.items[destination]);
      }
      active_ = true; last_progress_ = ready_at_ = now;
      return true;
    }
    auto next(std::uint64_t now, const bag_snapshot& live, bool busy) -> order_step {
      if (!active_) return order_step::stopped;
      if (now - last_progress_ > 5000) { stop(L"Stopped: move timed out"); return order_step::stopped; }
      if (pending_) {
        auto after = expected_;
        const auto move = moves_[done_]; apply_move(after, move);
        if (live != expected_ && live != after) { stop(L"Stopped: inventory changed"); return order_step::stopped; }
        if (!acknowledged_ || busy || live != after) return order_step::waiting;
        expected_ = after; ++done_; pending_ = acknowledged_ = false;
        ready_at_ = now + 200; last_progress_ = now;
      } else if (live != expected_) { stop(L"Stopped: inventory changed"); return order_step::stopped; }
      if (done_ == moves_.size()) { active_ = false; message_ = L"Finished"; return order_step::complete; }
      if (busy || now < ready_at_) return order_step::waiting;
      return order_step::send;
    }
    auto dispatched(std::uint64_t now) -> void { pending_ = true; acknowledged_ = false; last_progress_ = now; }
    auto response(std::span<const std::uint8_t> bytes) -> void {
      if (!active_ || !pending_) return;
      // 98E1E0/98D860: result, operation, source, destination, uint16 count,
      // additional-operation count. Only an exact ordinary bag move is accepted.
      if (bytes.size() >= 3 && bytes[0] == 2) { stop(L"Stopped: server rejected the move"); return; }
      if (bytes.size() < 7 || bytes[0] != 1 || bytes[1] != 0 || bytes[6] != 0) {
        stop(L"Stopped: unexpected move response"); return;
      }
      const auto move = moves_[done_];
      const auto count = static_cast<unsigned>(bytes[4]) | (static_cast<unsigned>(bytes[5]) << 8);
      const auto& source = expected_.items[move.source];
      const auto& target = expected_.items[move.destination];
      // A capped combine may report the transferred count rather than the full
      // requested stack. Either still requires the exact resulting live snapshot.
      const auto transferred = move.combine ? (std::min)(source.quantity, target.stack_limit - target.quantity) : source.quantity;
      if (bytes[2] != move.source + 13 || bytes[3] != move.destination + 13 ||
          (count != source.quantity && count != transferred)) { stop(L"Stopped: move response differs"); return; }
      acknowledged_ = true;
    }
    auto stop(const wchar_t* reason = L"Stopped") -> void { active_ = pending_ = acknowledged_ = false; message_ = reason; }
    auto running() const noexcept -> bool { return active_; }
    auto pending() const noexcept -> bool { return pending_; }
    auto move() const -> bag_move { return moves_[done_]; }
    auto completed() const noexcept -> std::size_t { return done_; }
    auto total() const noexcept -> std::size_t { return moves_.size(); }
    auto message() const -> const std::wstring& { return message_; }
  private:
    bag_snapshot expected_{};
    std::vector<bag_move> moves_;
    std::size_t done_ = 0;
    std::uint64_t last_progress_ = 0, ready_at_ = 0;
    bool active_ = false, pending_ = false, acknowledged_ = false;
    std::wstring message_ = L"Ready";
  };
}
