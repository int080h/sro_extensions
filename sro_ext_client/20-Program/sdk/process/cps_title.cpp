#include "pch.hpp"
#include "sdk/process/cps_title.hpp"

#include "sdk/game/ccontroler.hpp"
#include "sdk/ui/cgwnd.hpp"
#include "sdk/ui/cif_static.hpp"
#include "sdk/net/cclient_config.hpp"
#include "utils/msvc9_stl.hpp"

namespace {

  using ext_client::off::as_fn;
  using ext_client::off::global_at;

  auto has_title_ui_root(const cps_title* title) -> bool {
    if (!title) {
      return false;
    }
    const void* map = reinterpret_cast<const std::uint8_t*>(title) + 0x0B0;
    return map != nullptr;
  }

  auto find_from_widget_chain() -> cps_title* {
    const cgwnd* start = cgwnd::get_interface_under_cursor();
    if (!start) {
      return nullptr;
    }

    for (const cgwnd* walk = start; walk != nullptr; walk = walk->get_parent()) {
      if (!cps_title::is_instance(walk)) {
        continue;
      }
      auto* title = const_cast<cps_title*>(reinterpret_cast<const cps_title*>(walk));
      if (has_title_ui_root(title)) {
        return title;
      }
    }
    return nullptr;
  }

  auto read_active_instance() -> cps_title* {
    auto* title = global_at<cps_title*>(0x0117E91C);
    if (!title || !cps_title::is_instance(title) || !has_title_ui_root(title)) {
      return nullptr;
    }
    return title;
  }
} // namespace

auto cps_title::is_instance(const void* ptr) -> bool {
  return ccontroler::is_process(ptr, "CPSTitle");
}

auto cps_title::current() -> cps_title* {
  return resolve_live();
}

auto cps_title::is_live(const void* ptr) -> bool {
  return ccontroler::is_process(ptr, "CPSTitle");
}

auto cps_title::create() -> cps_title* {
  using create_instance_fn = int(__cdecl*)();
  const auto fn = as_fn<create_instance_fn>(0x00976CE0);
  return reinterpret_cast<cps_title*>(fn());
}

auto cps_title::resolve_live() -> cps_title* {
  if (auto* title = ccontroler::active_child_as<cps_title>("CPSTitle")) {
    return title;
  }

  if (auto* active = ccontroler::active_child()) {
    if (auto* title = reinterpret_cast<cps_title*>(active); cps_title::is_instance(title) && has_title_ui_root(title)) {
      return title;
    }
  }

  if (auto* title = read_active_instance()) {
    return title;
  }

  return find_from_widget_chain();
}

auto cps_title::get_channel_index() -> int {
  return global_at<int>(0x0117E918);
}

auto cps_title::is_captcha_active() const -> bool {
  const auto* bytes = reinterpret_cast<const std::uint8_t*>(this);
  return bytes[0x1C1] != 0;
}

auto cps_title::get_autologin_dialog() const -> void* {
  const auto* bytes = reinterpret_cast<const std::uint8_t*>(this);
  return *reinterpret_cast<void* const*>(bytes + 0x210);
}

auto cps_title::trigger_login() -> int {
  using do_login_fn = int(__thiscall*)(cps_title * self);
  const auto fn = as_fn<do_login_fn>(0x0096A3A0);
  return fn(this);
}

// IDA 973B50: CIFList server rows (count +384); texture getter 904950,
// setter 904800. Both take row first, then column; dimensions are pixel sizes.
auto cps_title::server_row_count() -> int {
  auto* list = get_ui_child(0x33);
  if (!list) return 0;
  const auto rows = ext_client::off::field_at<int>(list, 0x384);
  return rows >= 0 && rows <= 512 ? rows : 0;
}

auto cps_title::read_server_rows(std::vector<server_row>& output) -> void {
  auto* list = get_ui_child(0x33);
  const auto count = list ? ext_client::off::field_at<int>(list, 0x384) : 0;
  if (count <= 0 || count > 512) { output.clear(); return; }
  output.resize(count); // Retain row/string capacity between refreshes.
  using get_cell_fn = void(__thiscall*)(void*, int, int, void*);
  for (int row = 0; row < count; ++row) {
    ext_client::msvc9::wstring name;
    ext_client::msvc9::string flag, ping;
    as_fn<get_cell_fn>(0x00904890)(list, row, 1, name.raw());
    as_fn<get_cell_fn>(0x00904950)(list, row, 2, flag.raw());
    as_fn<get_cell_fn>(0x00904950)(list, row, 0, ping.raw());
    output[row].name = name.c_str();
    output[row].flag = flag.c_str();
    output[row].ping = ping.c_str();
  }
}

auto cps_title::selected_server_name() -> std::wstring {
  if (auto* combo = get_ui_child(0x2B)) {
    using get_text_fn = const wchar_t*(__thiscall*)(void*);
    const auto* vtable = *reinterpret_cast<void***>(combo);
    if (vtable && vtable[0x2E]) {
      const auto* text = reinterpret_cast<get_text_fn>(vtable[0x2E])(combo);
      if (text && *text) return text;
    }
  }
  if (auto* config = cgwnd::get_client_config()) return config->get_selected_server().c_str();
  return {};
}

auto cps_title::set_server_indicator(int row, bool flag, const std::string& path) -> void {
  if (path.empty() || row < 0 || row >= server_row_count()) return;
  using set_cell_fn = bool(__thiscall*)(void*, int, int, const char*, const int*);
  const int size[]{flag ? 28 : 16, flag ? 20 : 16};
  as_fn<set_cell_fn>(0x00904800)(get_ui_child(0x33), row, flag ? 2 : 0, path.c_str(), size);
}

auto cps_title::set_login_indicators(const std::string& flag, const std::string& ping) -> void {
  auto set = [&](int id, const std::string& path) {
    auto* widget = static_cast<cif_static*>(get_ui_child(id));
    if (!widget || path.empty()) return;
    char current[260]{};
    if (!cif_static::read_ddj_path(widget, current, sizeof(current)) || path != current)
      widget->set_texture_path(path.c_str());
  };
  set(0xCA, flag);
  set(0xC9, ping);
}

auto cps_title::resolve_location_country(const std::string& path, unsigned char& country) -> bool {
  if (path.empty()) return false;
  using country_fn = unsigned char(__thiscall*)(void*, const void*);
  using flag_fn = void*(__thiscall*)(void*, void*, unsigned char);
  ext_client::msvc9::string flag{path.c_str()}, canonical;
  auto* refs = reinterpret_cast<void*>(0x0117EE20);
  // IDA CPSTitle_OnTimer (972A00): ECX=117EE20, one string pointer argument.
  country = as_fn<country_fn>(0x00A747C0)(refs, flag.raw());
  as_fn<flag_fn>(0x00A74720)(refs, canonical.raw(), country);
  // Country zero is valid (Korea) and also the reverse lookup's failure value.
  return path == canonical.c_str();
}

auto cps_title::country_ping_texture(unsigned char country) -> std::string {
  // IDA 972150: reads measurements +1DC and thresholds +1F4. Does not start
  // a probe or mutate selection. An absent measurement/threshold yields black.
  using ping_fn = void*(__thiscall*)(void*, void*, unsigned char);
  ext_client::msvc9::string ping;
  as_fn<ping_fn>(0x00972150)(this, ping.raw(), country);
  return ping.c_str();
}

auto cps_title::request_server_refresh() -> void {
  // IDA 967ED0: one-shot +139 banner synchronization and native shard request.
  using request_fn = void(__thiscall*)(void*, int);
  as_fn<request_fn>(0x00967ED0)(this, 1);
}
