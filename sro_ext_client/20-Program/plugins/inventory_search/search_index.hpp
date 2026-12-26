#pragma once
#include <Windows.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include "sdk/ui/cif_inventory_layout.hpp"

namespace ext_client::plugins::inventory_search {
  inline auto normalize(std::wstring_view text) -> std::wstring {
    const auto first = text.find_first_not_of(L" \t\r\n");
    if (first == std::wstring_view::npos) return {};
    text = text.substr(first, text.find_last_not_of(L" \t\r\n") - first + 1);
    // Native edit input and localized names are UTF-16; do not fold UTF-8 bytes.
    const int count = LCMapStringW(LOCALE_INVARIANT, LCMAP_LOWERCASE, text.data(),
                                   static_cast<int>(text.size()), nullptr, 0);
    if (count <= 0) return std::wstring(text);
    std::wstring result(count, L'\0');
    LCMapStringW(LOCALE_INVARIANT, LCMAP_LOWERCASE, text.data(), static_cast<int>(text.size()),
                  result.data(), count);
    return result;
  }
  enum class item_filter : unsigned { all, equipment, consumables, pets, other, quest, count };
  inline constexpr std::array<const wchar_t*, static_cast<unsigned>(item_filter::count)> filter_names{
    L"All", L"Equipment", L"Consumables", L"Pets", L"Other", L"Quest"
  };
  inline auto is_expendable_family(std::uint32_t type) noexcept -> bool {
    return (type & 0xC) != 4 && (type & 0x3F0) == 0x30 && (type & 0xFC00) == 0xC00;
  }
  // v234 native TypeID masks (499160 / 49FB00 / 9DA110), not item-name heuristics.
  inline auto classify(std::uint32_t type) noexcept -> item_filter {
    if ((type & 0xC) == 4 || (type & 0x3F0) != 0x30) return item_filter::other;
    switch (type & 0xFC00) {
      case 0x400: return item_filter::equipment;
      case 0x800:
      case 0x1000: return item_filter::pets; // COS and Fellow equipment (4D43C0).
      // Refitem TypeID3=9 contains quest/event collection items, including
      // the THANKS letters. The native expendable family is broader than the
      // player-facing Consumables filter; retain native counts/move semantics.
      case 0xC00: return ((type >> 16) & 0xFF) == 9 ? item_filter::quest : item_filter::consumables;
      default: return item_filter::other;
    }
  }
  inline auto item_quantity(std::uint32_t type, std::uint32_t stack_limit, std::uint32_t count) noexcept -> std::uint32_t {
    // 9DA110 reads expendable counts as uint16 into CSOItem +9C. Equipment
    // and timed expendables (51F330) do not deserialize a stack count there.
    const bool timed = ((type >> 16) & 0xFF) == 5 && ((type >> 24) & 0xFF) != 1;
    return is_expendable_family(type) && stack_limit > 1 && !timed
      ? (std::min)(count, std::uint32_t{65535}) : 1;
  }
  struct indexed_item {
    std::uint32_t ref_id = 0;
    std::wstring name;
    item_filter category = item_filter::other;
    std::uint32_t quantity = 1, type = 0, stack_limit = 1;
  };
  template<std::size_t Capacity, std::size_t PageSize, std::size_t Pages> class container_search_index {
  public:
    static constexpr auto capacity = Capacity;
    static_assert(Capacity <= PageSize * Pages);
    std::array<indexed_item, capacity> items{};
    std::array<bool, capacity> matches{};
    std::array<unsigned, Pages> page_counts{};
    std::array<unsigned, Pages> free_slots{}, page_capacity{};
    std::wstring query;
    item_filter filter = item_filter::all;
    std::size_t bag_size = capacity, total = 0, occupied = 0;
    std::uint64_t quantity = 0, bag_quantity = 0;
    auto active() const noexcept -> bool { return !query.empty() || filter != item_filter::all; }
    void search(std::wstring_view input, item_filter selected = item_filter::all) {
      query = normalize(input); filter = selected;
      total = occupied = 0; quantity = bag_quantity = 0;
      matches.fill(false); page_counts.fill(0); free_slots.fill(0); page_capacity.fill(0);
      for (std::size_t i = 0; i < (std::min)(bag_size, capacity); ++i) {
        const auto page = i / PageSize;
        ++page_capacity[page];
        if (!items[i].ref_id) { ++free_slots[page]; continue; }
        ++occupied; bag_quantity += items[i].quantity;
        if (active() && (filter == item_filter::all || items[i].category == filter) &&
            (query.empty() || items[i].name.find(query) != std::wstring::npos)) {
          matches[i] = true; ++total; ++page_counts[page]; quantity += items[i].quantity;
        }
      }
    }
    void clear() { *this = {}; }
  };
  using search_index = container_search_index<96, 32, 3>;
  using storage_search_index = container_search_index<255, 30, 9>;
}
