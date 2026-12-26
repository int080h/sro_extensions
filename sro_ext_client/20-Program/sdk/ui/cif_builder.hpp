#pragma once

#include "sdk/ui/cgwnd.hpp"
#include "sdk/ui/cif_resources.hpp"
#include <cstdint>
#include <cstddef>

// Geometry is relative to the parent when creating a control. The engine stores
// screen coordinates afterwards and moves descendants with their parent.
struct control_desc {
  const char* class_name = nullptr;
  cgwnd_create_rect rect{};
  cgwnd_create_rect client_rect{};
  int id = 0;
  int add_id = 0;
  int style = 0;
  const char* ddj = "";
  const wchar_t* text = L"";
  int h_align = 0;
  int v_align = 0;
  int font_index = 0;
  std::uint32_t font_color = 0xFFFFFFFF;
};

// Native commands are queued and delivered on the next UI tick, after native
// mouse handling returns. Callbacks may safely create/remove controls.
using control_click_fn = void (*)(cgwnd* control, int id, void* user);
// Synchronous native drag admission; may redirect selection to a native source.
using control_drag_fn = bool (*)(cgwnd* control, void* user);

class cif_builder {
public:
  // All control operations run on the game UI thread. The dispatch mutex also
  // serializes them against teardown; it does not make native UI thread-safe.
  // Controls and their memory belong to the engine, not this builder.

  // Lifecycle (called by core).
  // Initialize/detach custom-instance adapters. No engine code is patched.
  static auto install() -> bool;
  static auto uninstall() -> bool;
  static auto tick() -> void;

  // Optional loading of resources already present in the game's archive.
  static auto load_section(cgwnd* parent, const char* path, const char* section = "Create") -> bool;
  // Creates registered CIFWnd subclasses; CNIF controls require a separate adapter.
  // Parents: CGInterface, CIFWnd, or native macro window child-list adapters.
  // Duplicate sibling IDs fail.
  static auto create(cgwnd* parent, const control_desc& desc) -> cgwnd*;
  static auto find(cgwnd* parent, int id) -> cgwnd*;
  static auto is_alive(const cgwnd* control) -> bool;
  // Uses the native recursive removal path, including parent and global registry.
  static auto destroy(cgwnd* control) -> void;

  // Native frame chrome IDs are reserved; custom controls start at 3.
  static constexpr int caption_id = ext_client::native_ui::main_frame_metrics::caption_id;
  static constexpr int drag_area_id = ext_client::native_ui::main_frame_metrics::drag_id;
  static constexpr int close_button_id = ext_client::native_ui::main_frame_metrics::close_id;
  static constexpr int first_custom_id = 3;
  static constexpr int window_background_id = 0x7FFFFF01;
  // Control factories.
  // MainFrame owns native caption(0), drag area(1), close(2); custom IDs start at 3.
  static auto window(cgwnd* parent, int id, cgwnd_create_rect rect, const wchar_t* title) -> cgwnd*;
  static auto label(cgwnd* parent, int id, cgwnd_create_rect rect, const wchar_t* text,
                    std::uint32_t color = 0xFFFFFFFF) -> cgwnd*;
  static auto button(cgwnd* parent, int id, cgwnd_create_rect rect, const wchar_t* text,
                     control_click_fn callback = nullptr, void* user = nullptr) -> cgwnd*;
  // CIFButton input/lifetime with archive-native blue tab artwork.
  static auto tab(cgwnd* parent, int id, cgwnd_create_rect rect, const wchar_t* text,
                  control_click_fn callback = nullptr, void* user = nullptr) -> cgwnd*;
  static auto match_tab_artwork(cgwnd* control, cgwnd* native_tab) -> bool;
  static auto set_tab_selected(cgwnd* control, bool selected) -> bool;
  static auto edit(cgwnd* parent, int id, cgwnd_create_rect rect, const wchar_t* text = L"") -> cgwnd*;
  static auto checkbox(cgwnd* parent, int id, cgwnd_create_rect rect, bool checked,
                       control_click_fn callback = nullptr, void* user = nullptr) -> cgwnd*;
  static auto panel(cgwnd* parent, int id, cgwnd_create_rect rect,
                    const char* texture = ext_client::native_ui::resources::panel) -> cgwnd*;

  static auto image(cgwnd* parent, int id, cgwnd_create_rect rect, const char* texture) -> cgwnd*;
  static auto frame(cgwnd* parent, int id, cgwnd_create_rect rect,
                    const char* prefix = ext_client::native_ui::resources::main_frame) -> cgwnd*;
  // Mutations/readback accept live builder-managed controls, including tracked
  // native chrome. find/load_section may return/create untracked native children;
  // those require their native SDK APIs. Null/detached controls fail safely.
  // Bounds are parent-relative, including on later edits.
  static auto set_bounds(cgwnd* control, cgwnd_create_rect rect) -> bool;
  static auto set_visible(cgwnd* control, bool visible) -> bool;
  static auto set_enabled(cgwnd* control, bool enabled) -> bool;
  static auto set_texture(cgwnd* control, const char* texture) -> bool;
  static auto set_image_uv(cgwnd* control, float left, float top, float right, float bottom) -> bool;
  static auto set_font(cgwnd* control, int font_index) -> bool;
  static auto set_color(cgwnd* control, std::uint32_t color) -> bool;
  static auto set_alignment(cgwnd* control, int horizontal, int vertical) -> bool;
  static auto set_style(cgwnd* control, int style) -> bool;
  static auto set_text(cgwnd* control, const wchar_t* text) -> void;
  static auto get_text(cgwnd* control, wchar_t* destination, std::size_t count) -> bool;
  static auto set_checked(cgwnd* control, bool checked) -> bool;
  static auto is_checked(cgwnd* control) -> bool;
  static auto set_draggable(cgwnd* window, int caption_height = 34, int right_exclusion = 32) -> bool;
  static auto set_draggable(cgwnd* window, bool enabled) -> bool;
  // Replaces the callback; nullptr disconnects. Only native buttons/checks emit commands.
  static auto on_click(cgwnd* control, control_click_fn callback, void* user = nullptr) -> bool;
  static auto on_drag_begin(cgwnd* control, control_drag_fn callback, void* user = nullptr) -> bool;
};
