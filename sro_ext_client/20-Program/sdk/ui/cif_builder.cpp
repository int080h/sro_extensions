#include "pch.hpp"
#include "sdk/ui/cif_builder.hpp"
#include "sdk/ui/cif_resources.hpp"
#include "sdk/ui/cif_button.hpp"
#include "sdk/ui/cif_edit.hpp"
#include "sdk/ui/cif_check_box.hpp"
#include "sdk/ui/cif_main_frame.hpp"
#include "sdk/ui/cif_normal_tile.hpp"
#include "sdk/ui/native_ui_abi.hpp"
#include "sdk/ui/native_ui_commands.hpp"
#include "sdk/render/cg_interface.hpp"
#include "sdk/runtime/gfx_runtime.hpp"
#include "core/event_bus.hpp"
#include "utils/hooks.hpp"
#include "utils/log.hpp"
#include "utils/msvc9_stl.hpp"
#include "utils/offsets.hpp"
#include <algorithm>
#include <cstring>
#include <exception>
#include <memory>
#include <unordered_map>
#include <vector>

namespace {
  using ext_client::off::as_fn;
  using ext_client::off::field_at;
  using ext_client::off::global_at;
  using namespace ext_client::core::event;
  using namespace ext_client::native_ui;
  // Native entry points and image ranges verified for the v234 client.
  namespace engine {
    constexpr std::uintptr_t find_class = 0x00D69190;
    constexpr std::uintptr_t font_manager = 0x013BAE00;
    constexpr std::uintptr_t get_font = 0x00D702A0;
    constexpr std::uintptr_t stretch_texture = 0x009108C0;
    constexpr std::uintptr_t rdata_begin = 0x00FBE6AC;
    constexpr std::uintptr_t rdata_end = 0x01135000;
    constexpr std::uintptr_t code_begin = 0x00401000;
    constexpr std::uintptr_t code_end = 0x00FBE000;
    constexpr std::uintptr_t set_client_rect = 0x0072F110;
    constexpr std::uintptr_t add_style = 0x0072F670;
    constexpr std::uintptr_t set_disabled_color = 0x00B13660;
    constexpr std::uintptr_t set_uv = 0x0072FCC0;
    constexpr std::uintptr_t prepare_render = 0x0072F9B0;
    constexpr std::uintptr_t remove_window = 0x00D614F0;
    constexpr std::uintptr_t load_resource = 0x009CF640;
    constexpr std::uintptr_t find_resource_section = 0x009CF8B0;
    constexpr std::uintptr_t create_resource_section = 0x009CFB30;
    constexpr std::uintptr_t class_inherits = 0x00D62620;
    constexpr std::uintptr_t create_window = 0x00D62410;
    constexpr std::uintptr_t set_pickable = 0x00D5DD80;
    constexpr std::uintptr_t set_font = 0x00731CA0;
    constexpr std::uintptr_t set_color = 0x00B13630;
    constexpr std::uintptr_t remove_style = 0x0072F6B0;
  }

  // Instance lifetime and ownership; the engine owns the actual controls.
  struct binding {
    cgwnd* window{};
    cgwnd* parent{};
    const ext_client::gfx_runtime::gfx_runtime_class* type{};
    const std::uintptr_t* original{};
    instance_table table;
    message_entry entries[2]{};
    message_map messages{};
    control_click_fn callback{};
    control_drag_fn drag_callback{};
    void* drag_user{};
    void* user{};
    std::shared_ptr<std::atomic<bool>> owner;
    int id{};
    std::uint64_t revision{};
    int caption_height = 34, right_exclusion = 32;
    bool alive = true;
    bool tab_control = false, tab_selected = false;
    std::string tab_on=resources::tab_on,tab_off=resources::tab_off;
  };
  struct pending_command { std::shared_ptr<binding> target; std::uint64_t revision; };
  constexpr std::size_t max_pending = 256;
  std::unordered_map<const cgwnd*, std::shared_ptr<binding>> g_controls;
  std::vector<std::weak_ptr<binding>> g_roots;
  command_queue<pending_command, max_pending> g_commands;
  // Retain detached tables until the core has drained callbacks and unloaded.
  std::vector<std::shared_ptr<binding>> g_detached;
  bool g_initialized = false;

  auto lookup(const cgwnd* wnd) -> std::shared_ptr<binding> {
    const auto found = g_controls.find(wnd);
    return found == g_controls.end() || !found->second->alive ? nullptr : found->second;
  }
  auto is_kind(cgwnd* wnd, const char* name) -> bool {
    // Created native classes have immutable descriptors. Resolve once at attach
    // instead of probing memory and invoking the runtime-class virtual each time.
    if (auto state = lookup(wnd)) {
      for (auto* type = state->type; type; type = type->m_pBaseClass)
        if (type->m_lpszClassName && std::strcmp(type->m_lpszClassName, name) == 0) return true;
      return false;
    }
    return ext_client::gfx_runtime::is_kind_of(wnd, name);
  }
  auto supported_parent(cgwnd* wnd) -> bool {
    return wnd && (cg_interface::is_instance(wnd) || is_kind(wnd, "CIFWnd"));
  }
  auto supported_control_parent(cgwnd* wnd) -> bool {
    // CNIFMacroMenuWnd uses the same CGWnd child list and insertion path
    // (D62410 -> vtable[7] D6BC70), but has no CIF resource map at +1C4.
    // Permit direct controls only; archive section loading keeps its CIF guard.
    return supported_parent(wnd) || is_kind(wnd, "CNIFWnd") || (wnd &&
      (ext_client::gfx_runtime::is_class_name_match(wnd, "CNIFMacroMenuWnd") ||
       ext_client::gfx_runtime::is_class_name_match(wnd, "CNIFMacroWnd")));
  }
  auto board(cgwnd* wnd) -> void* { return &field_at<std::uint8_t>(wnd, 0x84); }
  auto res_map(cgwnd* wnd) -> void* {
    return &field_at<std::uint8_t>(wnd, cg_interface::is_instance(wnd) ? 0x374 : 0x1C4);
  }
  auto take_string(ext_client::msvc9::string& value) -> ext_client::msvc9::string_pod {
    ext_client::msvc9::string_pod pod{};
    std::memcpy(&pod, value.raw(), sizeof(pod));
    ext_client::msvc9::string empty;
    std::memcpy(value.raw(), empty.raw(), sizeof(pod));
    return pod;
  }
  auto descriptor(const char* name) -> void* {
    if (!name || !name[0]) return nullptr;
    ext_client::msvc9::string key(name);
    return as_fn<void*(__cdecl*)(void*, void*)>(engine::find_class)(key.raw(), nullptr);
  }
  auto font_at(int index) -> void* {
    auto* fonts = global_at<void*>(engine::font_manager);
    if (!fonts || index < 0) return nullptr;
    const auto begin = field_at<std::uintptr_t>(fonts, 0x64), end = field_at<std::uintptr_t>(fonts, 0x68);
    if (!begin || end < begin || static_cast<std::size_t>(index) >= (end - begin) / 4) return nullptr;
    return as_fn<void*(__thiscall*)(void*, int)>(engine::get_font)(fonts, index);
  }
  auto texture(cgwnd* wnd, const char* path) -> void {
    if (!path || !path[0]) return;
    ext_client::msvc9::string value(path);
    if (is_kind(wnd, "CIFStretchWnd")) {
      as_fn<void(__thiscall*)(cgwnd*, ext_client::msvc9::string_pod)>(engine::stretch_texture)(wnd, take_string(value));
      as_fn<void(__thiscall*)(cgwnd*, int)>(wnd->get_vftable()[47])(wnd, 0);
    } else {
      auto* text = board(wnd);
      const auto* vt = *reinterpret_cast<const std::uintptr_t**>(text);
      as_fn<void(__thiscall*)(void*, ext_client::msvc9::string_pod, int, int)>(vt[13])(text, take_string(value), 0, 0);
    }
  }
  auto refresh(cgwnd* wnd) -> void {
    as_fn<void(__thiscall*)(cgwnd*)>(wnd->get_vftable()[41])(wnd);
  }
  auto release_drag(cgwnd* wnd) -> void {
    if (!is_kind(wnd, "CIFMainFrame")) return;
    auto* drag = cgwnd::get_child_by_unique_id(wnd, cif_builder::drag_area_id);
    if (drag && is_kind(drag, "CIFDragableArea")) {
      reinterpret_cast<cif_dragable_area*>(drag)->release_drag();
    }
  }

  // These are subclass virtuals on custom instances, not detours on game code.
  const message_map* __fastcall get_messages(cgwnd* self, void*) {
    ext_client::utils::hook_call_scope active_call;
    std::lock_guard lock(dispatch_mutex());
    auto state = lookup(self);
    if (state) return state->callback ? &state->messages : state->messages.base;
    const auto fn = self->get_vftable()[3];
    return fn != reinterpret_cast<std::uintptr_t>(&get_messages)
      ? as_fn<const message_map*(__thiscall*)(cgwnd*)>(fn)(self) : nullptr;
  }
  int __fastcall command_received(cgwnd* self, void*, int) {
    ext_client::utils::hook_call_scope active_call;
    std::lock_guard lock(dispatch_mutex());
    auto state = lookup(self);
    if (g_initialized && state && state->callback && !ext_client::utils::hook_stopping() && !dispatch_stopping() &&
        (!state->owner || state->owner->load())) {
      if (!g_commands.push({state, state->revision}))
        ext_client::utils::log_msg("[native_ui] pending command limit reached");
    }
    return 1; // Native button/check state is already updated. Consume our command.
  }
  char __fastcall drag_begin(cgwnd* self, void*, cgwnd*) {
    ext_client::utils::hook_call_scope active_call;
    std::lock_guard lock(dispatch_mutex());
    auto state = lookup(self);
    if (!g_initialized || !state || !state->drag_callback ||
        ext_client::utils::hook_stopping() || dispatch_stopping() ||
        (state->owner && !state->owner->load())) return 0;
    try { return state->drag_callback(self, state->drag_user) ? 1 : 0; }
    catch (...) { return 0; }
  }
  auto forget(cgwnd* self, const std::shared_ptr<binding>& state) -> void {
    state->alive = false;
    *reinterpret_cast<const std::uintptr_t**>(self) = state->original;
    g_controls.erase(self);
  }
  char __fastcall on_destroy(cgwnd* self, void*) {
    ext_client::utils::hook_call_scope active_call;
    std::lock_guard lock(dispatch_mutex());
    auto state = lookup(self);
    const auto fn = state ? state->original[11] : self->get_vftable()[11];
    if (state) forget(self, state);
    return fn != reinterpret_cast<std::uintptr_t>(&on_destroy)
      ? as_fn<char(__thiscall*)(cgwnd*)>(fn)(self) : 1;
  }
  void* __fastcall deleting_destructor(cgwnd* self, void*, char flags) {
    ext_client::utils::hook_call_scope active_call;
    std::lock_guard lock(dispatch_mutex());
    auto state = lookup(self);
    const auto fn = state ? state->original[2] : self->get_vftable()[2];
    if (state) forget(self, state);
    return fn != reinterpret_cast<std::uintptr_t>(&deleting_destructor)
      ? as_fn<void*(__thiscall*)(cgwnd*, char)>(fn)(self, flags) : self;
  }
  auto attach(cgwnd* wnd, cgwnd* parent, int id) -> bool {
    if (!wnd || g_controls.contains(wnd)) return false;
    auto state = std::make_shared<binding>();
    state->window = wnd; state->parent = parent; state->id = id;
    state->type = ext_client::gfx_runtime::get_runtime_class(wnd);
    if (!state->type) return false;
    state->original = wnd->get_vftable();
    const auto address = reinterpret_cast<std::uintptr_t>(state->original - 1);
    if (address < engine::rdata_begin || address >= engine::rdata_end) return false;
    const auto available = (std::min)(std::size_t{130}, (engine::rdata_end - address) / sizeof(std::uintptr_t));
    if (!state->table.copy({state->original - 1, available}, engine::code_begin, engine::code_end)) return false;
    auto* slots = state->table.slots();
    slots[2] = reinterpret_cast<std::uintptr_t>(&deleting_destructor);
    slots[11] = reinterpret_cast<std::uintptr_t>(&on_destroy);
    state->messages.base = as_fn<const message_map*(__thiscall*)(cgwnd*)>(state->original[3])(wnd);
    state->messages.entries = state->entries;
    state->entries[0] = {1, 0, static_cast<std::uint32_t>(id), static_cast<std::uint32_t>(id), 2, 0,
                         reinterpret_cast<std::uintptr_t>(&command_received), 0, 0, 0};
    if (auto owner = lookup(parent)) state->owner = owner->owner;
    else state->owner = resolve_owner_state(current_owner());
    g_controls.emplace(wnd, state);
    if (!lookup(parent)) g_roots.push_back(state);
    *reinterpret_cast<std::uintptr_t**>(wnd) = slots;
    return true;
  }
  auto basic(const char* type, int id, cgwnd_create_rect rect, const wchar_t* text = L"") -> control_desc {
    control_desc desc{}; desc.class_name = type; desc.id = id; desc.rect = rect; desc.text = text;
    return desc;
  }
  auto text_target(cgwnd* wnd) -> cgwnd* {
    return is_kind(wnd, "CIFMainFrame") ? cgwnd::get_child_by_unique_id(wnd, cif_builder::caption_id) : wnd;
  }
  auto align_text(cgwnd* wnd, int horizontal, int vertical) -> void {
    auto* text = board(wnd);
    const auto* vt = *reinterpret_cast<const std::uintptr_t**>(text);
    as_fn<void(__thiscall*)(void*, int)>(vt[5])(text, horizontal);
    as_fn<void(__thiscall*)(void*, int)>(vt[6])(text, vertical);
  }
  auto apply(cgwnd* wnd, const control_desc& desc, void* font) -> void {
    as_fn<void(__thiscall*)(cgwnd*, const cgwnd_create_rect*)>(engine::set_client_rect)(wnd, &desc.client_rect);
    // Native render preparation below finishes creation. Individual setters
    // refresh visible controls, which would add two redundant refreshes here.
    if (auto* target = text_target(wnd)) {
      as_fn<void(__thiscall*)(void*, void*)>(engine::set_font)(board(target), font);
      align_text(target, desc.h_align, desc.v_align);
    }
    as_fn<void(__thiscall*)(cgwnd*, int)>(engine::add_style)(wnd, desc.style);
    cif_builder::set_color(wnd, desc.font_color);
    as_fn<void(__thiscall*)(void*, std::uint8_t, std::uint32_t)>(engine::set_disabled_color)(
      &field_at<std::uint8_t>(wnd, 0x90), 3, 0xFFB4B4B4);
    texture(wnd, desc.ddj);
    if (is_kind(wnd, "CIFEdit")) {
      field_at<std::uint8_t>(wnd, 0xB4AC) = 0;
      field_at<std::uint32_t>(wnd, 0xB4A8) = 0x004DE100;
    }
    cif_builder::set_text(wnd, desc.text);
    using uv_fn = void(__thiscall*)(cgwnd*, float, float, float, float, float, float, float, float);
    as_fn<uv_fn>(engine::set_uv)(wnd, 0, 0, 1, 0, 1, 1, 0, 1);
    as_fn<void(__thiscall*)(cgwnd*)>(engine::prepare_render)(wnd);
    as_fn<void(__thiscall*)(cgwnd*)>(wnd->get_vftable()[40])(wnd);
    if (desc.style & 0x40) wnd->set_visible(false);
  }
}

auto cif_builder::install() -> bool {
  std::lock_guard lock(dispatch_mutex());
  g_initialized = true;
  return true;
}
auto cif_builder::uninstall() -> bool {
  std::lock_guard lock(dispatch_mutex());
  g_initialized = false;
  g_commands.clear();
  for (auto& root : g_roots) if (auto state = root.lock(); state && state->alive) {
    release_drag(state->window); state->window->set_visible(false);
  }
  bool detached = true;
  for (auto& [wnd, state] : g_controls) {
    if (!state->alive) continue; // A previous detach attempt already restored it.
    const auto* current = wnd->get_vftable();
    if (current != state->table.slots() && current != state->original) {
      detached = false; // Another extension retains our subclass: keep DLL resident.
      continue;
    }
    state->callback = nullptr; state->alive = false;
    *reinterpret_cast<const std::uintptr_t**>(const_cast<cgwnd*>(wnd)) = state->original;
    g_detached.push_back(state);
  }
  if (!detached) return false;
  g_controls.clear(); g_roots.clear();
  return true;
}
auto cif_builder::tick() -> void {
  if (ext_client::utils::hook_stopping()) return;
  std::lock_guard lock(dispatch_mutex());
  if (!g_initialized || ext_client::utils::hook_stopping()) return;
  // Only top-level custom windows are examined, not every control/game message.
  std::erase_if(g_roots, [](const auto& root) { return root.expired(); });
  for (auto& root : g_roots) if (auto state = root.lock(); state && state->alive &&
      state->owner && !state->owner->load() && state->window->is_visible()) {
    release_drag(state->window); state->window->set_visible(false);
  }
  // Never let a plugin's C++ callback exception escape into the game's tick.
  // The queue clears the active batch during unwinding before we report it.
  try {
    g_commands.drain([](const pending_command& event) {
      const auto& state = event.target;
      if (state->alive && state->callback && state->revision == event.revision &&
          (!state->owner || state->owner->load()) && !dispatch_stopping() &&
          !ext_client::utils::hook_stopping())
        state->callback(state->window, state->id, state->user);
    });
  } catch (const std::exception& error) {
    ext_client::utils::log_msg("[native_ui] command callback failed: %s", error.what());
  } catch (...) {
    ext_client::utils::log_msg("[native_ui] command callback failed: unknown C++ exception");
  }
}
auto cif_builder::is_alive(const cgwnd* wnd) -> bool {
  std::lock_guard lock(dispatch_mutex());
  const auto state = lookup(wnd);
  return state && state->alive;
}
auto cif_builder::destroy(cgwnd* wnd) -> void {
  std::lock_guard lock(dispatch_mutex());
  if (auto state = lookup(wnd); state && state->alive) as_fn<int(__cdecl*)(cgwnd*)>(engine::remove_window)(wnd);
}
auto cif_builder::load_section(cgwnd* parent, const char* path, const char* section) -> bool {
  std::lock_guard lock(dispatch_mutex());
  if (!supported_parent(parent) || !path || !path[0]) return false;
  auto* map = res_map(parent);
  as_fn<void*(__thiscall*)(void*, const char*)>(engine::load_resource)(map, path);
  auto* container = field_at<void*>(map, 0x0C);
  if (!container) return false;
  ext_client::msvc9::string key(section && section[0] ? section : "Create");
  struct find_out { void* owner; void* node; } found{};
  as_fn<void(__thiscall*)(void*, find_out*, void*)>(engine::find_resource_section)(container, &found, key.raw());
  if (!found.owner || !found.node || found.node == field_at<void*>(found.owner, 4)) return false;
  return as_fn<char(__thiscall*)(void*, ext_client::msvc9::string_pod, cgwnd*)>(engine::create_resource_section)(map, take_string(key), parent) != 0;
}
auto cif_builder::create(cgwnd* parent, const control_desc& desc) -> cgwnd* {
  std::lock_guard lock(dispatch_mutex());
  if (!g_initialized || ext_client::utils::hook_stopping() || !supported_control_parent(parent) ||
      desc.rect.width <= 0 || desc.rect.height <= 0 || (desc.style & 0x200) ||
      desc.h_align < 0 || desc.h_align > 2 || desc.v_align < 0 || desc.v_align > 2 ||
      find(parent, desc.id)) return nullptr;
  auto* font = font_at(desc.font_index);
  if (!font) return nullptr;
  auto* type = descriptor(desc.class_name); auto* base = descriptor("CIFWnd");
  // apply() and mutation APIs use CIFWnd/CTextBoard method contracts.
  // A shared +84 board offset does not establish compatible virtual signatures:
  // CNIFTabButton has a different text setter and must not enter this path.
  if (!type || !base || !as_fn<char(__thiscall*)(void*, void*)>(engine::class_inherits)(type, base)) return nullptr;
  auto* wnd = as_fn<cgwnd*(__cdecl*)(cgwnd*, void*, const cgwnd_create_rect*, int, int)>(engine::create_window)(
    parent, type, &desc.rect, desc.id, desc.add_id);
  if (!wnd) return nullptr;
  if (!attach(wnd, parent, desc.id)) { as_fn<int(__cdecl*)(cgwnd*)>(engine::remove_window)(wnd); return nullptr; }
  apply(wnd, desc, font);
  return wnd;
}
auto cif_builder::find(cgwnd* parent, int id) -> cgwnd* {
  std::lock_guard lock(dispatch_mutex());
  return supported_control_parent(parent) ? cgwnd::get_child_by_unique_id(parent, id) : nullptr;
}
auto cif_builder::set_text(cgwnd* wnd, const wchar_t* text) -> void {
  std::lock_guard lock(dispatch_mutex());
  if (lookup(wnd)) as_fn<char(__thiscall*)(cgwnd*, const wchar_t*)>(wnd->get_vftable()[45])(wnd, text ? text : L"");
}
auto cif_builder::get_text(cgwnd* wnd, wchar_t* dst, std::size_t count) -> bool {
  std::lock_guard lock(dispatch_mutex());
  if (!dst || !count) return false;
  dst[0] = 0;
  if (!lookup(wnd)) return false;
  if (is_kind(wnd, "CIFEdit")) return reinterpret_cast<cif_edit*>(wnd)->text(dst, count);
  if (is_kind(wnd, "CIFMainFrame")) wnd = find(wnd, caption_id);
  return wnd && ext_client::msvc9::wstring_ref::from(&field_at<std::uint8_t>(wnd, 0x1A4)).copy_to(dst, count);
}
auto cif_builder::set_checked(cgwnd* wnd, bool checked) -> bool {
  std::lock_guard lock(dispatch_mutex());
  if (!lookup(wnd) || !is_kind(wnd, "CIFCheckBox")) return false;
  reinterpret_cast<cif_check_box*>(wnd)->set_checked(checked);
  return true;
}
auto cif_builder::is_checked(cgwnd* wnd) -> bool {
  std::lock_guard lock(dispatch_mutex());
  return lookup(wnd) && is_kind(wnd, "CIFCheckBox") && reinterpret_cast<cif_check_box*>(wnd)->is_checked();
}
auto cif_builder::set_draggable(cgwnd* wnd, int height, int exclude) -> bool {
  std::lock_guard lock(dispatch_mutex());
  if (!lookup(wnd) || !is_kind(wnd, "CIFMainFrame") || height <= 0 || exclude < 0) return false;
  auto* drag = find(wnd, drag_area_id);
  if (!drag || !is_kind(drag, "CIFDragableArea")) return false;
  auto state = lookup(wnd);
  state->caption_height = height;
  state->right_exclusion = exclude;
  const auto rect = main_frame_metrics::drag(wnd->get_rect_w(), height, exclude);
  drag->set_position(wnd->get_rect_x() + rect.x, wnd->get_rect_y() + rect.y);
  drag->set_size(rect.width, rect.height);
  drag->set_visible(true); return true;
}
auto cif_builder::on_drag_begin(cgwnd* wnd, control_drag_fn callback, void* user) -> bool {
  std::lock_guard lock(dispatch_mutex());
  auto state = lookup(wnd);
  if (!state || !is_kind(wnd, "CIFSlotWithHelp")) return false;
  state->drag_callback = callback; state->drag_user = user;
  state->table.slots()[25] = callback ? reinterpret_cast<std::uintptr_t>(&drag_begin) : state->original[25];
  return true;
}

auto cif_builder::on_click(cgwnd* wnd, control_click_fn callback, void* user) -> bool {
  std::lock_guard lock(dispatch_mutex());
  auto state = lookup(wnd);
  if (!state || (!is_kind(wnd, "CIFButton") && !is_kind(wnd, "CIFCheckBox"))) return false;
  state->callback = callback; state->user = user; ++state->revision;
  state->table.slots()[3] = callback ? reinterpret_cast<std::uintptr_t>(&get_messages) : state->original[3];
  return true;
}
auto cif_builder::set_bounds(cgwnd* wnd, cgwnd_create_rect rect) -> bool {
  std::lock_guard lock(dispatch_mutex());
  auto state = lookup(wnd);
  if (!state || rect.width <= 0 || rect.height <= 0) return false;
  const int x = rect.x + (state->parent ? state->parent->get_rect_x() : 0);
  const int y = rect.y + (state->parent ? state->parent->get_rect_y() : 0);
  wnd->set_position(x, y); wnd->set_size(rect.width, rect.height);
  if (is_kind(wnd, "CIFMainFrame")) {
    if (auto* title = find(wnd, caption_id)) set_bounds(title, main_frame_metrics::caption(rect.width));
    if (auto* close = find(wnd, close_button_id)) set_bounds(close, main_frame_metrics::close(rect.width));
    auto* drag = find(wnd, drag_area_id);
    const bool movable = drag && drag->is_visible();
    set_draggable(wnd, state->caption_height, state->right_exclusion);
    if (drag && !movable) drag->set_visible(false);
    if (auto* fill = find(wnd, window_background_id)) set_bounds(fill, main_frame_metrics::body(rect.width, rect.height));
  }
  return true;
}
auto cif_builder::set_visible(cgwnd* wnd, bool visible) -> bool {
  std::lock_guard lock(dispatch_mutex());
  if (!lookup(wnd)) return false;
  if (wnd->is_visible() == visible) return true;
  if (!visible) release_drag(wnd);
  wnd->set_visible(visible);
  return true;
}
auto cif_builder::set_enabled(cgwnd* wnd, bool enabled) -> bool {
  std::lock_guard lock(dispatch_mutex());
  if (!lookup(wnd)) return false;
  if (is_kind(wnd, "CIFButton")) reinterpret_cast<cif_button*>(wnd)->set_enabled(enabled);
  else if (is_kind(wnd, "CIFCheckBox")) reinterpret_cast<cif_check_box*>(wnd)->set_enabled(enabled);
  else as_fn<char(__thiscall*)(cgwnd*, char)>(engine::set_pickable)(wnd, enabled);
  return true;
}
auto cif_builder::set_texture(cgwnd* wnd, const char* path) -> bool {
  std::lock_guard lock(dispatch_mutex());
  if (!lookup(wnd) || !path || !path[0]) return false;
  texture(wnd, path); refresh(wnd); return true;
}
auto cif_builder::set_image_uv(cgwnd* wnd, float left, float top, float right, float bottom) -> bool {
  std::lock_guard lock(dispatch_mutex());
  if (!lookup(wnd) || !std::isfinite(left) || !std::isfinite(top) || !std::isfinite(right) ||
      !std::isfinite(bottom) || left < 0 || top < 0 || right > 1 || bottom > 1 || left >= right || top >= bottom) return false;
  using uv_fn = void(__thiscall*)(cgwnd*, float, float, float, float, float, float, float, float);
  as_fn<uv_fn>(engine::set_uv)(wnd, left, top, right, top, right, bottom, left, bottom);
  as_fn<void(__thiscall*)(cgwnd*)>(engine::prepare_render)(wnd);
  return true;
}
auto cif_builder::set_font(cgwnd* wnd, int index) -> bool {
  std::lock_guard lock(dispatch_mutex());
  if (!lookup(wnd)) return false;
  auto* font = font_at(index); if (!font) return false;
  auto* target = text_target(wnd);
  if (!target) return false;
  as_fn<void(__thiscall*)(void*, void*)>(engine::set_font)(board(target), font); refresh(target); return true;
}
auto cif_builder::set_color(cgwnd* wnd, std::uint32_t color) -> bool {
  std::lock_guard lock(dispatch_mutex());
  if (!lookup(wnd)) return false;
  auto* target = text_target(wnd);
  if (!target) return false;
  as_fn<int(__thiscall*)(void*, std::uint32_t)>(engine::set_color)(&field_at<std::uint8_t>(target, 0x90), color); return true;
}
auto cif_builder::set_alignment(cgwnd* wnd, int horizontal, int vertical) -> bool {
  std::lock_guard lock(dispatch_mutex());
  if (!lookup(wnd) || horizontal < 0 || horizontal > 2 || vertical < 0 || vertical > 2) return false;
  auto* target = text_target(wnd);
  if (!target) return false;
  align_text(target, horizontal, vertical);
  refresh(target);
  return true;
}
auto cif_builder::set_style(cgwnd* wnd, int style) -> bool {
  std::lock_guard lock(dispatch_mutex());
  if (!lookup(wnd) || (style & 0x200)) return false;
  as_fn<void(__thiscall*)(cgwnd*, int)>(engine::remove_style)(wnd, ~0);
  as_fn<void(__thiscall*)(cgwnd*, int)>(engine::add_style)(wnd, style);
  return set_visible(wnd, !(style & 0x40));
}
auto cif_builder::window(cgwnd* parent, int id, cgwnd_create_rect rect, const wchar_t* title) -> cgwnd* {
  std::lock_guard lock(dispatch_mutex());
  if (rect.width < 100 || rect.height < 80) return nullptr;
  auto desc = basic(cif_main_frame::k_class_name, id, rect, title);
  desc.ddj = resources::main_frame; desc.style = 0x40; desc.h_align = 1;
  auto* wnd = create(parent, desc);
  if (wnd) {
    // Make stock chrome available through the same lifetime-safe control API.
    for (int child_id = 0; child_id < first_custom_id; ++child_id) {
      auto* child = find(wnd, child_id);
      if (!child || !attach(child, wnd, child_id)) { destroy(wnd); return nullptr; }
    }
    set_draggable(wnd);
  }
  if (wnd && !panel(wnd, window_background_id, main_frame_metrics::body(rect.width, rect.height),
                    resources::background)) { destroy(wnd); return nullptr; }
  return wnd;
}
auto cif_builder::label(cgwnd* parent, int id, cgwnd_create_rect rect, const wchar_t* text, std::uint32_t color) -> cgwnd* {
  auto desc = basic(cif_static::k_class_name, id, rect, text); desc.v_align = 1; desc.font_color = color;
  auto* wnd = create(parent, desc);
  if (wnd) as_fn<char(__thiscall*)(cgwnd*, char)>(engine::set_pickable)(wnd, 0); // Decorative, click through.
  return wnd;
}
auto cif_builder::button(cgwnd* parent, int id, cgwnd_create_rect rect, const wchar_t* text,
                               control_click_fn callback, void* user) -> cgwnd* {
  auto desc = basic(cif_button::k_class_name, id, rect, text); desc.ddj = resources::button;
  desc.h_align = 1; desc.v_align = 1;
  auto* wnd = create(parent, desc); if (wnd) on_click(wnd, callback, user); return wnd;
}
auto cif_builder::tab(cgwnd* parent, int id, cgwnd_create_rect rect, const wchar_t* text,
                      control_click_fn callback, void* user) -> cgwnd* {
  std::lock_guard lock(dispatch_mutex());
  auto desc=basic(cif_button::k_class_name,id,rect,text);
  desc.h_align=1;desc.v_align=1;
  // No automatic _focus/_press filenames: the archive's tab assets use on/off.
  auto* wnd=create(parent,desc);if(!wnd) return nullptr;
  auto state=lookup(wnd);state->tab_control=true;
  using state_texture_fn=void(__thiscall*)(void*,ext_client::msvc9::string_pod);
  ext_client::msvc9::string focus(resources::tab_on),press(resources::tab_on);
  // CIFTextBoard focus setter receives +84, CIFButton press setter the full object.
  // Both consume a 28-byte native string (ret 1C), verified in 733320 callers.
  as_fn<state_texture_fn>(0x7321A0)(board(wnd),take_string(focus));
  as_fn<state_texture_fn>(0x733010)(wnd,take_string(press));
  // Force initial normal image through the same selection setter used later.
  state->tab_selected=true;
  if(!set_tab_selected(wnd,false) || !on_click(wnd,callback,user)) {destroy(wnd);return nullptr;}
  return wnd;
}

auto cif_builder::match_tab_artwork(cgwnd* wnd,cgwnd* native_tab) -> bool {
  std::lock_guard lock(dispatch_mutex());auto state=lookup(wnd);
  if(!state || !state->tab_control || !native_tab || !ext_client::gfx_runtime::is_class_name_match(native_tab,"CNIFTabButton")) return false;
  // 424460 owns on/off native strings at +380/+39C; copy paths only, never CNIF virtuals.
  auto read_path=[&](std::uintptr_t offset,std::string& out) {
    std::array<std::uint32_t,7> pod{};
    if(!ext_client::utils::memory::safe_read_bytes(reinterpret_cast<char*>(native_tab)+offset,pod.data(),28)) return false;
    auto length=pod[5],capacity=pod[6];if(!length || length>240 || capacity<length) return false;
    out.resize(length);const void* data=capacity<16?static_cast<const void*>(&pod[1]):reinterpret_cast<const void*>(pod[1]);
    return ext_client::utils::memory::safe_read_bytes(data,out.data(),length) && out.ends_with(".ddj");
  };
  std::string on,off;if(!read_path(0x380,on) || !read_path(0x39C,off)) return false;
  state->tab_on=on;state->tab_off=off;
  ext_client::msvc9::string focus(on.c_str()),press(on.c_str());
  using fn=void(__thiscall*)(void*,ext_client::msvc9::string_pod);
  as_fn<fn>(0x7321A0)(board(wnd),take_string(focus));as_fn<fn>(0x733010)(wnd,take_string(press));
  const bool selected=state->tab_selected;state->tab_selected=!selected;return set_tab_selected(wnd,selected);
}

auto cif_builder::set_tab_selected(cgwnd* wnd,bool selected) -> bool {
  std::lock_guard lock(dispatch_mutex());
  auto state=lookup(wnd);
  if(!state || !state->tab_control || !is_kind(wnd,"CIFButton")) return false;
  if(state->tab_selected==selected) return true;
  ext_client::msvc9::string normal(selected?state->tab_on.c_str():state->tab_off.c_str());
  // CIFTextBoard base texture setter, called by CIFButton::SetTexture at 733320.
  // It consumes the native string plus two integers (ret 24); bypass variant inference.
  as_fn<void(__thiscall*)(void*,ext_client::msvc9::string_pod,int,int)>(0x7320B0)(
    board(wnd),take_string(normal),0,0);
  state->tab_selected=selected;
  // CNIFTabButton::Select (424870) toggles font style 2. CIF uses
  // CGFontTexture at +90 and its own style setters, not the CNIF ABI.
  // Apply to all states so hover/press cannot revert a selected label.
  as_fn<void(__thiscall*)(void*,char,int)>(selected?0xB1DE70:0xB1DF20)(
    &field_at<std::uint8_t>(wnd,0x90),5,2);
  align_text(wnd,1,1);
  set_color(wnd,0xFFFFFFFF);refresh(wnd);return true;
}

auto cif_builder::edit(cgwnd* parent, int id, cgwnd_create_rect rect, const wchar_t* text) -> cgwnd* {
  auto desc = basic(cif_edit::k_class_name, id, rect, text); desc.v_align = 1; return create(parent, desc);
}
auto cif_builder::checkbox(cgwnd* parent, int id, cgwnd_create_rect rect, bool checked,
                                 control_click_fn callback, void* user) -> cgwnd* {
  auto* wnd = create(parent, basic(cif_check_box::k_class_name, id, rect));
  if (wnd) { set_checked(wnd, checked); on_click(wnd, callback, user); } return wnd;
}
auto cif_builder::panel(cgwnd* parent, int id, cgwnd_create_rect rect, const char* path) -> cgwnd* {
  auto desc = basic(cif_normal_tile::k_class_name, id, rect); desc.ddj = path;
  auto* wnd = create(parent, desc);
  if (wnd) as_fn<char(__thiscall*)(cgwnd*, char)>(engine::set_pickable)(wnd, 0); return wnd;
}
auto cif_builder::image(cgwnd* parent, int id, cgwnd_create_rect rect, const char* path) -> cgwnd* {
  auto desc = basic(cif_static::k_class_name, id, rect); desc.ddj = path; return create(parent, desc);
}
auto cif_builder::frame(cgwnd* parent, int id, cgwnd_create_rect rect, const char* prefix) -> cgwnd* {
  auto desc = basic(cif_frame::k_class_name, id, rect); desc.ddj = prefix; return create(parent, desc);
}

auto cif_builder::set_draggable(cgwnd* wnd, bool enabled) -> bool {
  std::lock_guard lock(dispatch_mutex());
  auto state = lookup(wnd);
  if (!state || !is_kind(wnd, "CIFMainFrame")) return false;
  auto* drag = find(wnd, drag_area_id);
  if (!drag) return false;
  if (!enabled) release_drag(wnd);
  drag->set_visible(enabled);
  return true;
}
