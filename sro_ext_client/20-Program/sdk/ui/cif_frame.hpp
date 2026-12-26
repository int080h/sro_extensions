#pragma once
#include "sdk/ui/cif_tile_wnd.hpp"
// CIFFrame resolves a prefix into eight DDJs; it does not provide body fill.
class cif_frame : public cif_tile_wnd {
public:
  static constexpr const char* k_class_name = "CIFFrame";
  static constexpr std::uint32_t k_vtable_addr = 0x102C154;
};
