#include "pch.hpp"
#include "sdk/ui/cif_inventory.hpp"
#include "sdk/ui/cif_main_popup.hpp"
#include "sdk/render/cg_interface.hpp"
#include "sdk/game/cso_item.hpp"

using namespace ext_client::sdk::inventory_ui;
namespace {
  template<class T> auto at(const cif_inventory* inventory, std::size_t offset, std::size_t index) -> T* {
    if (index >= max_slots) return nullptr;
    std::uintptr_t begin = 0, end = 0;
    T* value = nullptr;
    if (!read(inventory, offset, begin) || !read(inventory, offset + 4, end) || !begin ||
        end < begin || (end - begin) % sizeof(T*) || (end - begin) / sizeof(T*) > max_slots ||
        index >= (end - begin) / sizeof(T*)) return nullptr;
    ext_client::utils::memory::safe_read(reinterpret_cast<T* const*>(begin + index * sizeof(T*)), value);
    return value;
  }
}
auto cif_inventory::from_interface(cg_interface* hud, cif_main_popup*& popup) -> cif_inventory* {
  popup = hud ? cif_main_popup::from_interface(hud) : nullptr;
  cif_inventory* inventory = nullptr;
  std::uintptr_t table = 0;
  return read(popup, 0x7C4, inventory) && read(inventory, 0, table) && table == vtable
    ? inventory : nullptr;
}
auto cif_inventory::page() const -> int { return ext_client::sdk::inventory_ui::page(this); }
auto cif_inventory::items(std::array<cso_item*, max_slots>& out, std::size_t& count) const -> bool {
  return copy_list(this, items_offset, out, count);
}
auto cif_inventory::slot(std::size_t index) const -> cgwnd* {
  auto* value = at<cgwnd>(this, slots_offset, index);
  std::uintptr_t table = 0;
  // CIFSlotWithHelp, verified by its native constructor/registry.
  return read(value, 0, table) && table == 0x00FF7A3C ? value : nullptr;
}
auto cif_inventory::item(std::size_t index) const -> cso_item* {
  auto* value = at<cso_item>(this, items_offset, index);
  std::uint8_t active = 0;
  std::uint32_t ref = 0;
  return read(value, 0x28, active) && active && read(value, 0x34, ref) && ref ? value : nullptr;
}

// The native page-button vector is +0x3C8 (7964F0, 793D30), at most three tabs.
auto cif_inventory::tab(std::size_t index) const -> cgwnd* {
  if (index >= 3) return nullptr;
  auto* value = at<cgwnd>(this, 0x3C8, index);
  return ext_client::utils::memory::is_game_ptr(value) ? value : nullptr;
}

// CGWnd item selection D5DE20 retains the original slot for native cursor/drop
// dispatch. Inventory destination 795860 passes its actual bag index to 87E790.
auto cif_inventory::select_item(std::size_t index, std::uint32_t expected_ref) -> bool {
  if (!is_visible() || !expected_ref) return false;
  auto* source = item(index); auto* native_slot = slot(index);
  std::uint32_t ref = 0; std::uint8_t selectable = 0, movable = 0;
  if (!read(source, 0x34, ref) || ref != expected_ref ||
      !read(native_slot, 0x64, selectable) || !selectable ||
      !read(native_slot, 0x5A4, movable) || !movable) return false;
  ext_client::off::as_fn<void(__cdecl*)(cgwnd*)>(0x00D5DE20)(native_slot);
  return ext_client::off::as_fn<cgwnd*(__cdecl*)()>(0x00D5DE70)() == native_slot;
}
