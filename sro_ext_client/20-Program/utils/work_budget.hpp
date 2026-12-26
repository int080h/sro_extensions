#pragma once
#include <cstdint>

namespace ext_client::utils {
  // Cooperative limit, checked between work items. A single native call may
  // exceed the time target; the item cap still prevents an unbounded batch.
  class work_budget {
  public:
    work_budget(std::uint64_t start_us, unsigned max_items, std::uint64_t time_us)
      : start_(start_us), duration_(time_us), remaining_(max_items) {}
    auto take(std::uint64_t now_us) -> bool {
      if (!remaining_ || now_us < start_ || now_us - start_ >= duration_) return false;
      --remaining_;
      return true;
    }
  private:
    std::uint64_t start_, duration_;
    unsigned remaining_;
  };
}
