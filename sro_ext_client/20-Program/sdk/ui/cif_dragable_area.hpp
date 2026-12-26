#pragma once
#include "sdk/ui/cif_wnd.hpp"
// Preserve the game's "Dragable" spelling. Native caption capture/movement
// remains owned by CIFDragableArea (781B40), not by our event adapters.
class cif_dragable_area : public cif_wnd {
public:
  static constexpr const char* k_class_name = "CIFDragableArea";
  static constexpr std::uint32_t k_vtable_addr = 0xFFC0F4;
  static constexpr std::size_t k_class_size = 0x384;
  auto release_drag() -> void {
    ext_client::off::as_fn<char(__thiscall*)(cif_dragable_area*)>(0xD5DCD0)(this);
    ext_client::off::as_fn<char(__thiscall*)(cif_dragable_area*, char)>(0x72F720)(this, 0);
  }
};
