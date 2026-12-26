#pragma once
#include "sdk/ui/cif_wnd.hpp"
#include "sdk/ui/cif_inventory_layout.hpp"
#include "sdk/render/cg_interface.hpp"
class cso_item;

// CIFStorageRoom v234: constructor 7AD610, visible slots 7AC610,
// item lookup 7ACB90, page refresh 7ACE10 and byte capacity setter 7AE5B0. Personal storage only (HUD key 19).
class cif_storage_room : public cif_wnd {
public:
  static constexpr std::size_t max_slots = 255, slots_per_page = 30;
  static auto from_interface(cg_interface* hud) -> cif_storage_room* {
    auto* child = hud ? hud->get_ui_child(19, true) : nullptr;
    std::uintptr_t table = 0;
    return ext_client::sdk::inventory_ui::read(child, 0, table) && table == 0x00FFE5F4
      ? reinterpret_cast<cif_storage_room*>(child) : nullptr;
  }
  auto items(std::array<cso_item*, max_slots>& out, std::size_t& count) const -> bool {
    using ext_client::sdk::inventory_ui::read;
    out.fill(nullptr); count = 0;
    std::uintptr_t begin = 0, end = 0, capacity = 0;
    std::uint32_t unlocked = 0;
    if (!read(this, 0x804, begin) || !read(this, 0x808, end) || !read(this, 0x80C, capacity) ||
        !read(this, 0x7F4, unlocked) || !begin || end < begin || capacity < end ||
        (end - begin) % 0x1F8 || (end - begin) / 0x1F8 > max_slots || !unlocked ||
        unlocked > (end - begin) / 0x1F8) return false;
    for (std::size_t i = 0; i < unlocked; ++i) {
      auto* item = reinterpret_cast<cso_item*>(begin + i * 0x1F8);
      std::uint32_t table = 0;
      if (!read(item, 0, table) || table != 0x00FE2A98) { out.fill(nullptr); return false; }
      out[i] = item;
    }
    count = unlocked; return true;
  }
  auto page() const -> int {
    std::uint32_t value = 0, count = 0;
    return ext_client::sdk::inventory_ui::read(this, 0x7EC, value) &&
      ext_client::sdk::inventory_ui::read(this, 0x7F4, count) && count && count <= max_slots &&
      value < (count + 29) / 30 ? static_cast<int>(value) : -1;
  }
  auto slot(std::size_t visible_index) const -> cgwnd* {
    using ext_client::sdk::inventory_ui::read;
    std::uintptr_t slots = 0, table = 0; cgwnd* value = nullptr;
    if (visible_index >= slots_per_page || !read(this, 0x7D8, slots) || !slots ||
        !ext_client::utils::memory::safe_read(reinterpret_cast<cgwnd* const*>(slots + 4 * visible_index), value)) return nullptr;
    return read(value, 0, table) && table == 0x00FF7A3C ? value : nullptr;
  }
};
