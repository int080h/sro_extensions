#pragma once
#include "plugins/inventory_search/search_index.hpp"
#include "sdk/game/cso_item.hpp"
#include "sdk/game/cref_obj_item.hpp"
#include "utils/string.hpp"
namespace ext_client::plugins::inventory_search {
  inline auto read_indexed_item(cso_item* item, indexed_item& cached) -> bool {
    using sdk::inventory_ui::read;
    std::uint8_t active = 0; std::uint32_t ref = 0, table = 0;
    if (!read(item, 0, table) || table != 0x00FE2A98 || !read(item, 0x28, active) ||
        (active && !read(item, 0x34, ref))) return false;
    if (!active || !ref) { cached = {}; return true; }
    if (cached.ref_id != ref) {
      indexed_item value; value.ref_id = ref;
      if (auto* reference = cref_obj_item::get(ref)) {
        value.name = normalize(utils::string::to_wide(reference->name()));
        if (!read(reference, 0, value.type) || !read(reference, 0x1C0, value.stack_limit)) return false;
        value.category = classify(value.type);
      } else return false;
      cached = std::move(value);
    }
    std::uint32_t count = 0;
    if (!read(item, 0x9C, count)) return false;
    cached.quantity = item_quantity(cached.type, cached.stack_limit, count);
    return true;
  }
}
