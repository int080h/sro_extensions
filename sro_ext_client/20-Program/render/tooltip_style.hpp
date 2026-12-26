#pragma once
#include "render/imgui_renderer.hpp"
#include <imgui.h>

namespace ext_client::render {
  // Apply popup styling before BeginTooltip so padding and rounding take effect.
  inline void begin_detail_tooltip() {
    ImGui::PushFont(native_ui_font() ? native_ui_font() : ImGui::GetFont());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 8));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4, 2));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 3);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 3);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(23, 29, 48, 242));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(93, 116, 151, 220));
    ImGui::PushStyleColor(ImGuiCol_Separator, IM_COL32(76, 94, 122, 150));
    ImGui::BeginTooltip();
  }
  inline void end_detail_tooltip() {
    ImGui::EndTooltip();
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar(5);
    ImGui::PopFont();
  }
}
