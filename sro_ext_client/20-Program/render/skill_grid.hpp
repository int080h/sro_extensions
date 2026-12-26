#pragma once

#include "sdk/game/c_skill_manager.hpp"
#include <algorithm>
#include <array>
#include <span>

namespace ext_client::render {
  // Frame-local pointers: never retained after the source snapshot changes.
  // One pass replaces a full skill scan for every rendered cell.
  class skill_grid {
  public:
    static constexpr int max_rows = 64, max_columns = 12;
    skill_grid(std::span<const c_skill_manager::s_skill_details> skills,
               std::uint32_t mastery, int native_rows) : rows_(std::clamp(native_rows, 0, max_rows)) {
      columns_.fill(8);
      if (!mastery) return;
      for (const auto& skill : skills) {
        const auto id = skill.mastery_id > 0xffff ? skill.mastery_id >> 16 : skill.mastery_id;
        const int row = skill.branch_index, column = skill.slot_index;
        if (id != mastery || row < 0 || row >= max_rows) continue;
        rows_ = std::max(rows_, row + 1);
        if (column < 0 || column >= max_columns) continue;
        columns_[row] = std::max(columns_[row], column + 1);
        auto& cell = cells_[row * max_columns + column];
        if (!cell || skill.level > cell->level) cell = &skill;
      }
    }
    auto rows() const -> int { return rows_; }
    auto columns(int row) const -> int { return columns_[row]; }
    auto cell(int row, int column) const -> const c_skill_manager::s_skill_details* {
      return cells_[row * max_columns + column];
    }
  private:
    int rows_{};
    std::array<int, max_rows> columns_{};
    std::array<const c_skill_manager::s_skill_details*, max_rows * max_columns> cells_{};
  };
}
