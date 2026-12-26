#pragma once
#include <cstdint>

namespace ext_client::utils {
  // Bounds expensive display-data refreshes. Callers force refresh when the
  // owner, selected page or gameplay values change; cached data owns its strings.
  class refresh_gate {
  public:
    refresh_gate() = default;
    explicit refresh_gate(std::uint64_t interval_ms) : interval_(interval_ms) {}
    bool ready(std::uint64_t now, bool force = false) noexcept {
      if (!force && valid_ && now >= last_ && now - last_ < interval_) return false;
      last_ = now;
      valid_ = true;
      return true;
    }
    void invalidate() noexcept { valid_ = false; }
  private:
    std::uint64_t interval_{250}, last_{};
    bool valid_{};
  };
}
