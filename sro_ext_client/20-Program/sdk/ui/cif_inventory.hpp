#pragma once
#include "sdk/ui/cif_wnd.hpp"
#include "sdk/ui/cif_inventory_layout.hpp"
#include <array>
class cg_interface;
class cif_main_popup;
class cso_item;

// Native CIFInventory (v234), size 0x3F8. Bag slots are separate from equipment.
class cif_inventory : public cif_wnd {
public:
  static auto from_interface(cg_interface* hud, cif_main_popup*& popup) -> cif_inventory*;
  auto page() const -> int;
  auto tab(std::size_t index) const -> cgwnd*;
  auto items(std::array<cso_item*, ext_client::sdk::inventory_ui::max_slots>& out,
             std::size_t& count) const -> bool;
  auto slot(std::size_t index) const -> cgwnd*;
  auto item(std::size_t index) const -> cso_item*;
  auto select_item(std::size_t index, std::uint32_t expected_ref) -> bool;
};
