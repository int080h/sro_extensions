#pragma once
#include "sdk/ui/cif_frame.hpp"
#include "sdk/ui/cif_resources.hpp"
#include "sdk/ui/cif_static.hpp"
#include "sdk/ui/cif_dragable_area.hpp"
#include "sdk/ui/cif_button.hpp"
// CIFMainFrame adds stock title, drag area and close button (90DD80 / FB1A10).
class cif_main_frame : public cif_frame {
public:
  static constexpr const char* k_class_name = "CIFMainFrame";
  static constexpr std::uint32_t k_vtable_addr = 0x102C39C;
  static constexpr std::size_t k_class_size = 0x7C4;
  auto caption() -> cif_static* { return reinterpret_cast<cif_static*>(get_child_by_unique_id(this, ext_client::native_ui::main_frame_metrics::caption_id)); }
  auto drag_area() -> cif_dragable_area* { return reinterpret_cast<cif_dragable_area*>(get_child_by_unique_id(this, ext_client::native_ui::main_frame_metrics::drag_id)); }
  auto close_button() -> cif_button* { return reinterpret_cast<cif_button*>(get_child_by_unique_id(this, ext_client::native_ui::main_frame_metrics::close_id)); }
};
