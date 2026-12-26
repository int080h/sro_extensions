#pragma once
#include "sdk/runtime/object_probe.hpp"
#include "sdk/types/cgwnd_bounds.hpp"
#include "sdk/types/s_position.hpp"
#include <vector>
#include <memory>

namespace ext_client::sdk::inspection {
  struct window_record {
    object_identity object;
    std::uintptr_t parent{};
    int control_id{}, unique_id{};
    bool visible{};
    cgwnd_bounds bounds{};
    std::string text, texture;
  };
  struct entity_record {
    object_identity object;
    bool character{};
    std::uint32_t uid{}, reference_id{}, level{}, hp{}, max_hp{}, mp{}, max_mp{};
    s_position position{};
    std::string name;
  };
  struct snapshot {
    std::vector<window_record> windows;
    std::vector<entity_record> entities;
    std::uintptr_t hovered{};
    unsigned skipped{};
    bool truncated{};
  };
  // Scan only the selected registry. Work advances only when step() is called
  // from the visible inspector; never retain iterators into native containers.
  class capture_job {
  public:
    capture_job();
    ~capture_job();
    auto begin(bool world) -> void;
    auto cancel() -> void;
    auto active() const -> bool;
    auto step(snapshot& output) -> bool; // true when the completed result is published
  private:
    struct state;
    std::unique_ptr<state> state_;
  };
  auto hovered_window() -> std::uintptr_t;
  auto inspect_hovered(window_record& output) -> bool;
}
