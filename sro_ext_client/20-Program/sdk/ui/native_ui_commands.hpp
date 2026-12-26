#pragma once
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace ext_client::native_ui {
  // UI-thread queue: callbacks run after native input returns. Work queued during
  // delivery waits for the next tick; recursive delivery does nothing.
  template<class Command, std::size_t Capacity>
  class command_queue {
  public:
    command_queue() {
      pending_.reserve(Capacity);
      draining_.reserve(Capacity);
    }
    auto push(Command command) -> bool {
      if (pending_.size() == Capacity) return false;
      pending_.push_back(std::move(command));
      return true;
    }
    auto clear() -> void {
      ++generation_;
      pending_.clear();
      // Never invalidate the active iteration. Its scope releases references.
      if (!delivering_) draining_.clear();
    }
    template<class Deliver>
    auto drain(Deliver&& deliver) -> void {
      if (delivering_ || pending_.empty()) return;
      delivering_ = true;
      struct delivery_scope {
        command_queue& queue;
        ~delivery_scope() {
          queue.draining_.clear();
          queue.delivering_ = false;
        }
      } scope{*this};
      const auto generation = generation_;
      pending_.swap(draining_);
      for (auto& queued : draining_) {
        if (generation != generation_) break;
        // Release each control reference promptly, including on exceptions.
        auto command = std::move(queued);
        deliver(command);
      }
    }
  private:
    std::vector<Command> pending_, draining_;
    std::uint64_t generation_{};
    bool delivering_{};
  };
}
