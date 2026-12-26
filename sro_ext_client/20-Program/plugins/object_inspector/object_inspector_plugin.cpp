#include "pch.hpp"
#include "core/event_bus.hpp"
#include "core/plugin_manager.hpp"
#include "render/menu_builder.hpp"
#include "sdk/runtime/object_inspection.hpp"
#include "utils/refresh_gate.hpp"
#include "utils/work_budget.hpp"
#include <imgui.h>
#include <Windows.h>
#include <chrono>
#include <sstream>
#include <iomanip>
#include <optional>
#include <unordered_map>

namespace ext_client::plugins::object_inspector {
  namespace {
    namespace inspect = sdk::inspection;
    inspect::snapshot snapshot;
    utils::refresh_gate refresh{5000};
    inspect::capture_job scan;
    ImGuiTextFilter filter;
    bool auto_refresh = false, include_hidden = true, world = false;
    bool rebuild_filter = true, f8_down = false, scan_world = false;
    bool indexing = false;
    std::uint64_t last_slice_us{}, peak_slice_us{};
    std::uintptr_t selected{};
    char address_input[32]{};
    std::string query_error;
    inspect::object_probe address_probe;
    inspect::object_probe memory_probe;
    std::optional<inspect::window_record> picked_window;
    std::vector<std::string> window_search, entity_search;
    std::vector<std::string> window_labels, entity_labels;
    std::vector<std::size_t> matches;
    std::unordered_map<std::uintptr_t, std::size_t> window_lookup, entity_lookup;
    std::unordered_map<std::uintptr_t, std::vector<std::size_t>> child_lookup;

    auto clock_ms() -> std::uint64_t {
      return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    auto hex(std::uintptr_t value) -> std::string {
      char text[24]{}; std::snprintf(text, sizeof(text), "0x%08X", static_cast<unsigned>(value)); return text;
    }
    auto clock_us() -> std::uint64_t {
      return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    }
    void begin_index() {
      if (scan_world) { entity_search.clear(); entity_labels.clear(); entity_lookup.clear(); }
      else { window_search.clear(); window_labels.clear(); window_lookup.clear(); child_lookup.clear(); }
      indexing = true; rebuild_filter = true;
    }
    void index_slice() {
      if (!indexing) return;
      utils::work_budget budget(clock_us(), 64, 500);
      if (!scan_world) while (window_search.size() < snapshot.windows.size() && budget.take(clock_us())) {
        const auto index = window_search.size();
        const auto& row = snapshot.windows[index];
        window_labels.push_back(row.object.class_name + " " + hex(row.object.address));
        window_lookup.emplace(row.object.address, index);
        if (row.parent) child_lookup[row.parent].push_back(index);
        window_search.push_back(row.object.class_name + " " + hex(row.object.address) + " " + row.text + " " + row.texture +
          " id:" + std::to_string(row.control_id) + " uid:" + std::to_string(row.unique_id) +
          " id:" + hex(row.control_id) + " uid:" + hex(row.unique_id) + " parent:" + hex(row.parent));
      }
      if (scan_world) while (entity_search.size() < snapshot.entities.size() && budget.take(clock_us())) {
        const auto index = entity_search.size();
        const auto& row = snapshot.entities[index];
        entity_labels.push_back(row.object.class_name + " " + hex(row.object.address));
        entity_lookup.emplace(row.object.address, index);
        entity_search.push_back(row.object.class_name + " " + hex(row.object.address) + " " + row.name +
          " uid:" + std::to_string(row.uid) + " ref:" + std::to_string(row.reference_id));
      }
      indexing = scan_world ? entity_search.size() < snapshot.entities.size() : window_search.size() < snapshot.windows.size();
      rebuild_filter = true;
    }
    void rebuild_matches() {
      if (!rebuild_filter) return;
      matches.clear();
      const auto& search = world ? entity_search : window_search;
      for (std::size_t i = 0; i < search.size(); ++i) {
        if (!world && !include_hidden && !snapshot.windows[i].visible) continue;
        if (filter.PassFilter(search[i].c_str())) matches.push_back(i);
      }
      rebuild_filter = false;
    }
    void memory_view(const inspect::object_identity& object) {
      ImGui::Text("Address: %s   VTable: %s", hex(object.address).c_str(), hex(object.vtable).c_str());
      ImGui::Text("Class: %s", object.class_name.empty() ? "No static RTTI found" : object.class_name.c_str());
      if (ImGui::Button("Copy address")) ImGui::SetClipboardText(hex(object.address).c_str());
      ImGui::SameLine();
      if (ImGui::Button("Read memory")) memory_probe = inspect::probe_address(object.address);
      if (memory_probe.address != object.address || memory_probe.vtable != object.vtable || !memory_probe.byte_count) {
        ImGui::TextDisabled("Memory is read only when requested for this object.");
        return;
      }
      ImGui::TextDisabled("Captured bytes: %zu / %zu", memory_probe.byte_count, memory_probe.bytes.size());
      if (ImGui::Button("Copy memory")) {
        std::ostringstream dump;
        dump << hex(object.address) << " " << object.class_name << " vtable=" << hex(object.vtable) << '\n';
        for (std::size_t offset = 0; offset < memory_probe.byte_count; ++offset) {
          if (offset % 16 == 0) dump << '\n' << hex(object.address + offset) << ": ";
          dump << std::hex << std::setfill('0') << std::setw(2) << static_cast<unsigned>(memory_probe.bytes[offset]) << ' ';
        }
        ImGui::SetClipboardText(dump.str().c_str());
      }
      if (ImGui::CollapsingHeader("Memory (read only)")) {
        for (std::size_t offset = 0; offset < memory_probe.byte_count; offset += 16) {
          char line[80]{};
          int written = std::snprintf(line, sizeof(line), "+%04X  ", static_cast<unsigned>(offset));
          for (std::size_t i = offset; i < std::min(offset + 16, memory_probe.byte_count); ++i)
            written += std::snprintf(line + written, sizeof(line) - written, "%02X ", memory_probe.bytes[i]);
          ImGui::TextUnformatted(line);
        }
      }
    }

    void pick_hovered() {
      inspect::window_record picked;
      if (inspect::inspect_hovered(picked)) {
        selected = picked.object.address;
        picked_window = std::move(picked);
      }
    }
    void details() {
      if (!selected) { ImGui::TextDisabled("Select a row or press F8 over a native window."); return; }
      const inspect::window_record* window = nullptr;
      if (picked_window && picked_window->object.address == selected) window = &*picked_window;
      else if (const auto found = window_lookup.find(selected); found != window_lookup.end()) window = &snapshot.windows[found->second];
      if (window) {
        const auto& row = *window;
        memory_view(row.object);
        ImGui::Separator();
        ImGui::Text("Control ID: %d (%s)   Unique ID: %d (%s)", row.control_id, hex(row.control_id).c_str(), row.unique_id, hex(row.unique_id).c_str());
        ImGui::Text("Visible flag: %s", row.visible ? "yes" : "no");
        ImGui::Text("Native rectangle: %d, %d   %d x %d", row.bounds.x, row.bounds.y, row.bounds.w, row.bounds.h);
        ImGui::Text("Parent: %s", hex(row.parent).c_str());
        if (row.parent && ImGui::Button("Inspect parent")) selected = row.parent;
        ImGui::SeparatorText("Text"); ImGui::TextWrapped("%s", row.text.c_str());
        ImGui::SeparatorText("Texture"); ImGui::TextWrapped("%s", row.texture.c_str());
        if (ImGui::CollapsingHeader("Children")) {
          if (const auto found = child_lookup.find(row.object.address); found != child_lookup.end()) {
            ImGui::BeginChild("##child_links", ImVec2(0, 160), ImGuiChildFlags_Border);
            ImGuiListClipper clipper; clipper.Begin(static_cast<int>(found->second.size()));
            while (clipper.Step()) for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
              const auto index = found->second[i];
              if (ImGui::Selectable(window_labels[index].c_str())) selected = snapshot.windows[index].object.address;
            }
            ImGui::EndChild();
          } else ImGui::TextDisabled("No indexed children. Refresh the window list to discover them.");
        }
        return;
      }
      if (const auto found = entity_lookup.find(selected); found != entity_lookup.end()) {
        const auto& row = snapshot.entities[found->second];
        memory_view(row.object); ImGui::Separator();
        if (!row.character) {
          ImGui::Text("Registry UID: %u", row.uid);
          ImGui::TextDisabled("Registered world object; character fields do not apply.");
          return;
        }
        ImGui::TextWrapped("Name: %s", row.name.c_str());
        ImGui::Text("UID: %u   Reference ID: %u   Level: %u", row.uid, row.reference_id, row.level);
        ImGui::Text("HP: %u / %u   MP: %u / %u", row.hp, row.max_hp, row.mp, row.max_mp);
        ImGui::Text("Region: %u   Position: %.2f, %.2f, %.2f", row.position.region_id, row.position.x, row.position.y, row.position.z);
        return;
      }
      if (address_probe.address == selected) {
        memory_view(address_probe);
        ImGui::TextDisabled("Address probe; not in the current window/entity snapshot.");
      } else ImGui::TextDisabled("Selection is absent from this snapshot. It may have closed or despawned.");
    }
    void draw_menu(render::menu::menu_builder&) {
      bool force = ImGui::Button("Scan selected list");
      ImGui::SameLine(); ImGui::Checkbox("Auto rescan (5 s)", &auto_refresh);
      ImGui::SameLine();
      if (ImGui::Button("Pick under mouse (F8)")) pick_hovered();
      if (scan.active() || indexing) {
        ImGui::SameLine();
        if (ImGui::Button("Cancel scan")) {
          scan.cancel(); indexing = false; auto_refresh = false;
        }
      }
      if (force || (!scan.active() && !indexing && auto_refresh && refresh.ready(clock_ms()))) {
        scan.begin(world); scan_world = world; indexing = false; peak_slice_us = 0;
      }
      if (scan.active()) {
        const auto start = clock_us();
        const bool complete = scan.step(snapshot);
        last_slice_us = clock_us() - start; peak_slice_us = std::max(peak_slice_us, last_slice_us);
        if (complete) { begin_index(); refresh.ready(clock_ms(), true); }
      }
      index_slice();
      if (scan.active() || indexing)
        ImGui::TextDisabled("%s %s... 1 ms target, up to 32 objects per scan slice.", indexing ? "Indexing" : "Scanning", scan_world ? "world objects" : "windows");
      ImGui::TextDisabled("Last scan slice: %.2f ms; peak: %.2f ms.", last_slice_us / 1000.0, peak_slice_us / 1000.0);
      ImGui::TextDisabled("Read-only snapshots: %zu windows, %zu world objects. F8 picks without opening the panel.", snapshot.windows.size(), snapshot.entities.size());
      if (snapshot.skipped || snapshot.truncated) ImGui::TextDisabled("Skipped unreadable entries: %u%s", snapshot.skipped, snapshot.truncated ? "; registry limit reached (8192)" : "");
      ImGui::SetNextItemWidth(180);
      ImGui::InputTextWithHint("##address", "Hex address, e.g. 0x12345678", address_input, sizeof(address_input));
      ImGui::SameLine();
      if (ImGui::Button("Inspect address")) {
        std::uintptr_t value{};
        if (inspect::parse_address(address_input, value)) {
          selected = value; address_probe = inspect::probe_address(value);
          memory_probe = address_probe;
          query_error = address_probe.byte_count ? "" : "Address is not readable.";
        } else query_error = "Enter an aligned hexadecimal user-space address.";
      }
      if (!query_error.empty()) ImGui::TextUnformatted(query_error.c_str());
      if (ImGui::RadioButton("Windows", !world)) { world = false; rebuild_filter = true; }
      ImGui::SameLine();
      if (ImGui::RadioButton("World objects", world)) { world = true; rebuild_filter = true; }
      ImGui::SameLine();
      if (!world && ImGui::Checkbox("Include hidden", &include_hidden)) rebuild_filter = true;
      ImGui::TextDisabled("Search: class, text, address, id:, uid:, ref:");
      rebuild_filter |= filter.Draw("##inspection_search", -1);
      rebuild_matches();
      ImGui::TextDisabled("%zu matches; comma separates alternatives, -term excludes.", matches.size());
      const auto available = ImGui::GetContentRegionAvail();
      ImGui::BeginChild("##inspection_list", ImVec2(std::max(240.0f, available.x * 0.48f), std::max(160.0f, available.y)), ImGuiChildFlags_Border);
      if (ImGui::BeginTable("objects", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("Class / address"); ImGui::TableSetupColumn(world ? "Name" : "Text"); ImGui::TableSetupColumn(world ? "UID" : "ID / visible"); ImGui::TableHeadersRow();
        ImGuiListClipper clipper; clipper.Begin(static_cast<int>(matches.size()));
        while (clipper.Step()) for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
          const auto index = matches[i];
          const auto& object = world ? snapshot.entities[index].object : snapshot.windows[index].object;
          ImGui::PushID(static_cast<int>(object.address)); ImGui::TableNextRow(); ImGui::TableNextColumn();
          const auto& label = world ? entity_labels[index] : window_labels[index];
          if (ImGui::Selectable(label.c_str(), selected == object.address, ImGuiSelectableFlags_SpanAllColumns)) selected = object.address;
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", label.c_str());
          ImGui::TableNextColumn();
          const auto* text = world ? snapshot.entities[index].name.c_str() : snapshot.windows[index].text.c_str();
          ImGui::TextUnformatted(text, std::strchr(text, '\n'));
          ImGui::TableNextColumn();
          if (world) ImGui::Text("%u", snapshot.entities[index].uid);
          else ImGui::Text("%d / %s", snapshot.windows[index].control_id, snapshot.windows[index].visible ? "shown" : "hidden");
          ImGui::PopID();
        }
        ImGui::EndTable();
      }
      ImGui::EndChild(); ImGui::SameLine();
      ImGui::BeginChild("##inspection_details", ImVec2(0, std::max(160.0f, available.y)), ImGuiChildFlags_Border);
      details(); ImGui::EndChild();
    }
    void tick() {
      const bool down = (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
      const bool pressed = down && !f8_down;
      f8_down = down;
      if (!pressed) return;
      DWORD foreground_pid{};
      GetWindowThreadProcessId(GetForegroundWindow(), &foreground_pid);
      if (foreground_pid == GetCurrentProcessId()) pick_hovered();
    }
  }
  void initialize() {
    REGISTER_PLUGIN("object_inspector", "Window & Object Inspector");
    ADD_EVENT(EVENT_ON_MENU, draw_menu);
    ADD_EVENT(EVENT_ON_TICK, tick);
  }
  PLUGIN_INIT(initialize);
}
