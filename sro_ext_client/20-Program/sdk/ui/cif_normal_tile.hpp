#pragma once
#include "sdk/ui/cif_tile_wnd.hpp"
// CIFNormalTile repeats a single DDJ through CIFTileWnd (912220 / FB1A90).
class cif_normal_tile : public cif_tile_wnd {
public:
  static constexpr const char* k_class_name = "CIFNormalTile";
  static constexpr std::uint32_t k_vtable_addr = 0x102C4C4;
};
