#pragma once
#include "plugins/inventory_search/search_index.hpp"
#include <span>
#include <vector>

namespace ext_client::plugins::inventory_search {
  inline auto supply_quantity(const search_index& bag, std::uint32_t ref) -> std::uint64_t {
    std::uint64_t total = 0;
    if (ref) for (std::size_t i = 0; i < (std::min)(bag.bag_size, bag.capacity); ++i)
      if (bag.items[i].ref_id == ref) total += bag.items[i].quantity;
    return total;
  }
  // A query must resolve to one exact template; never silently track the first
  // of several potion sizes or different localized items with similar names.
  inline auto unique_supply(const search_index& bag, std::wstring_view input) -> std::uint32_t {
    const auto query = normalize(input);
    if (query.empty()) return 0;
    std::uint32_t ref = 0;
    for (std::size_t i = 0; i < (std::min)(bag.bag_size, bag.capacity); ++i) {
      const auto& item = bag.items[i];
      if (!item.ref_id || item.category != item_filter::consumables || item.name.find(query) == std::wstring::npos) continue;
      if (ref && ref != item.ref_id) return 0;
      ref = item.ref_id;
    }
    return ref;
  }
  inline auto supply_choices(const search_index& bag, std::wstring_view input) -> std::vector<std::uint32_t> {
    const auto query = normalize(input);
    std::vector<std::uint32_t> result;
    for (std::size_t i = 0; i < (std::min)(bag.bag_size, bag.capacity); ++i) {
      const auto& item = bag.items[i];
      if (item.ref_id && item.category == item_filter::consumables &&
          (query.empty() || item.name.find(query) != std::wstring::npos) &&
          std::find(result.begin(), result.end(), item.ref_id) == result.end()) result.push_back(item.ref_id);
    }
    return result;
  }
  inline auto short_item_name(std::wstring_view name, std::size_t limit) -> std::wstring {
    if (name.size() <= limit) return std::wstring(name);
    if (limit <= 3) return L"...";
    auto count = limit - 3;
    // Do not split a UTF-16 surrogate pair when shortening a localized name.
    if (count && name[count - 1] >= 0xD800 && name[count - 1] <= 0xDBFF) --count;
    return std::wstring(name.substr(0, count)) + L"...";
  }
  struct pickup_marker {
    bool valid = false, gold = false;
    std::size_t slot = 0;
    std::uint32_t amount = 0;
  };
  inline auto ground_pickup(std::span<const std::uint8_t> bytes) -> pickup_marker {
    // Native 98D860: successful B034 operation 6 carries destination byte.
    // 97DB10 maps it to bag/equipment; 989520 reads gold FE as uint32.
    // Other operations (shop/storage/rewards/COS transfer) are excluded.
    if (bytes.size() < 3 || bytes[0] != 1 || bytes[1] != 6) return {};
    if (bytes[2] == 0xFE) {
      if (bytes.size() != 7) return {};
      std::uint32_t amount = 0;
      for (unsigned i = 0; i < 4; ++i) amount |= std::uint32_t(bytes[3 + i]) << (i * 8);
      return {amount != 0, true, 0, amount};
    }
    if (bytes[2] < 13 || bytes[2] >= 13 + search_index::capacity || bytes.size() <= 3) return {};
    return {true, false, static_cast<std::size_t>(bytes[2] - 13), 0};
  }
  inline auto ground_drop(std::span<const std::uint8_t> bytes) -> pickup_marker {
    // 98D860 operation 7 reads one source byte; 97DB10 maps bag -> ground.
    if (bytes.size() != 3 || bytes[0] != 1 || bytes[1] != 7 ||
        bytes[2] < 13 || bytes[2] >= 13 + search_index::capacity) return {};
    return {true, false, static_cast<std::size_t>(bytes[2] - 13), 0};
  }
  struct loot_identity {
    std::uint32_t ref = 0;
    std::uint64_t variance = 0;
    std::uint8_t plus = 0;
    bool operator==(const loot_identity&) const = default;
  };
  class returned_loot {
    struct credit { loot_identity identity; std::uint64_t quantity; };
    std::vector<credit> credits;
  public:
    bool remember(loot_identity identity, std::uint32_t quantity) {
      if (!identity.ref || !quantity) return false;
      for (auto& entry : credits) if (entry.identity == identity) { entry.quantity += quantity; return true; }
      if (credits.size() == 128) return false;
      credits.push_back({identity, quantity}); return true;
    }
    std::uint32_t fresh(loot_identity identity, std::uint32_t quantity) {
      for (auto it = credits.begin(); it != credits.end(); ++it) if (it->identity == identity) {
        const auto returned = static_cast<std::uint32_t>((std::min)(std::uint64_t{quantity}, it->quantity));
        it->quantity -= returned; if (!it->quantity) credits.erase(it);
        return quantity - returned;
      }
      return quantity;
    }
    void clear() { credits.clear(); }
  };
  struct loot_entry { std::uint32_t ref = 0; std::wstring name; std::uint64_t quantity = 0; };
  class loot_session {
  public:
    static constexpr std::size_t capacity = 128;
    std::vector<loot_entry> entries;
    std::uint64_t gold = 0, quantity = 0, pickups = 0;
    bool limited = false;
    void add(const indexed_item& item, std::uint32_t amount) {
      if (!item.ref_id || !amount) return;
      quantity += amount; ++pickups;
      for (auto& entry : entries) if (entry.ref == item.ref_id) { entry.quantity += amount; return; }
      if (entries.size() == capacity) { limited = true; return; }
      entries.push_back({item.ref_id, item.name, amount});
    }
    void clear() { *this = {}; }
  };
  inline auto pickup_increase(const indexed_item& before, const indexed_item& after) -> std::uint32_t {
    if (!after.ref_id || (before.ref_id && before.ref_id != after.ref_id)) return 0;
    const auto old = before.ref_id ? before.quantity : 0;
    return after.quantity > old ? after.quantity - old : 0;
  }
}
