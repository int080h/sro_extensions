#pragma once
#include "sdk/ui/cif_wnd.hpp"
// CIFTileWnd: four corners and four tiled edge surfaces (FB1B20 / 911420).
class cif_tile_wnd : public cif_wnd {
public:
  static constexpr const char* k_class_name = "CIFTileWnd";
  static constexpr std::uint32_t k_vtable_addr = 0x102C834;
  static constexpr std::size_t k_class_size = 0x7B8;
};
