#include "pch.hpp"
#include "sdk/runtime/object_inspection.hpp"
#include "sdk/runtime/rtti.hpp"
#include "sdk/game/ccontroler.hpp"
#include "sdk/game/centity_manager.hpp"
#include "sdk/ui/cgwnd.hpp"
#include "sdk/ui/cif_static.hpp"
#include "utils/string.hpp"
#include <unordered_set>
#include <unordered_map>
#include <chrono>
#include "utils/memory.hpp"
#include "utils/work_budget.hpp"
#include <Windows.h>

namespace ext_client::sdk::inspection {
  namespace {
    constexpr std::size_t max_records = 8192;
    int read_fault(unsigned code) {
      return code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR
        ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
    }
    struct window_raw {
      std::uintptr_t parent;
      int control_id, unique_id;
      bool visible;
      cgwnd_bounds bounds;
      wchar_t text[256];
      char texture[260];
    };
    bool read_window(cgwnd* wnd, window_raw& out) {
      __try {
        if (!rtti::is_kind_of(wnd, "CGWnd")) return false;
        out.parent = reinterpret_cast<std::uintptr_t>(wnd->get_parent());
        out.control_id = wnd->get_control_id(); out.unique_id = wnd->get_unique_id();
        out.visible = wnd->is_visible(); out.bounds = wnd->get_bounds();
        cif_static::read_text(wnd, out.text, std::size(out.text));
        cif_static::read_ddj_path(wnd, out.texture, std::size(out.texture));
        out.text[std::size(out.text) - 1] = 0;
        out.texture[std::size(out.texture) - 1] = 0;
        return true;
      } __except (read_fault(GetExceptionCode())) { return false; }
    }
    struct child_queue {
      std::vector<cgwnd*>* pending;
      std::unordered_set<std::uintptr_t>* queued;
    };
    bool children(cgwnd* wnd, std::vector<cgwnd*>& pending, std::unordered_set<std::uintptr_t>& queued) {
      child_queue context{&pending, &queued};
      __try {
        wnd->for_each_child([](cgwnd* child, void* ctx) {
          auto& queue = *static_cast<child_queue*>(ctx);
          if (queue.pending->size() < max_records && queue.queued->insert(reinterpret_cast<std::uintptr_t>(child)).second)
            queue.pending->push_back(child);
        }, &context, false);
        return true;
      } __except (read_fault(GetExceptionCode())) { return false; }
    }
    void roots(std::vector<cgwnd*>& pending) {
      __try {
        if (auto* root = cgwnd::get_game_ui_root()) pending.push_back(root);
        if (auto* process = ccontroler::active_child()) pending.push_back(reinterpret_cast<cgwnd*>(process));
        if (auto* hovered = cgwnd::get_interface_under_cursor()) pending.push_back(hovered);
      } __except (read_fault(GetExceptionCode())) {}
    }
    struct entity_raw {
      std::uint32_t ref, level, hp, max_hp, mp, max_mp;
      s_position position;
      wchar_t name[256];
    };
    bool read_entity(ci_charactor* entity, entity_raw& out) {
      __try {
        if (!rtti::is_kind_of(entity, "CICharactor")) return false;
        out.ref = entity->get_refobj_id();
        out.level = entity->get_level(); out.hp = entity->get_hp(); out.max_hp = entity->get_max_hp();
        out.mp = entity->get_mp(); out.max_mp = entity->get_max_mp();
        out.position = *entity->get_position();
        const auto* name = entity->get_display_name();
        if (name) for (std::size_t i = 0; i + 1 < std::size(out.name) && name[i]; ++i) out.name[i] = name[i];
        return true;
      } __except (read_fault(GetExceptionCode())) { return false; }
    }
    struct entity_pointer { ci_charactor* object; std::uint32_t uid; };
    bool entity_pointers(std::vector<entity_pointer>& out) {
      __try {
        const auto map = centity_manager::gid_map_view();
        if (!map.empty()) {
          map.for_each([&](std::uint32_t uid, ci_charactor* entity) -> bool {
            if (out.size() >= max_records) return false;
            out.push_back({entity, uid});
            return true;
          });
          return true;
        }
        centity_manager::get_singleton()->for_each_entity([&](ci_charactor* entity) -> bool {
          if (out.size() >= max_records) return false;
          out.push_back({entity, 0});
          return true;
        });
        return true;
      } __except (read_fault(GetExceptionCode())) { return false; }
    }
  }

  auto hovered_window() -> std::uintptr_t {
    __try { return reinterpret_cast<std::uintptr_t>(cgwnd::get_interface_under_cursor()); }
    __except (read_fault(GetExceptionCode())) { return 0; }
  }

  auto inspect_hovered(window_record& output) -> bool {
    const auto address = hovered_window();
    if (!address) return false;
    window_raw raw{};
    if (!read_window(reinterpret_cast<cgwnd*>(address), raw)) return false;
    auto probe = probe_address(address); // One explicitly picked object, never a registry scan.
    if (!probe.byte_count) return false;
    output.object = {probe.address, probe.vtable, std::move(probe.class_name)};
    output.parent = raw.parent; output.control_id = raw.control_id; output.unique_id = raw.unique_id;
    output.visible = raw.visible; output.bounds = raw.bounds;
    output.text = utils::string::to_utf8(raw.text); output.texture = raw.texture;
    return true;
  }

  struct capture_job::state {
    snapshot staging;
    std::vector<cgwnd*> pending;
    std::vector<entity_pointer> entities;
    std::unordered_set<std::uintptr_t> visited, queued;
    std::unordered_map<std::uint32_t, std::string> classes;
    std::size_t cursor{};
    bool world{}, initialized{};

    auto identity(std::uintptr_t address) -> object_identity {
      object_identity result;
      result.address = address;
      if (!utils::memory::safe_read(reinterpret_cast<const void*>(address), result.vtable)) return {};
      auto [type, inserted] = classes.try_emplace(result.vtable);
      if (inserted) {
        char name[128]{};
        if (rtti::class_name(result.vtable, name, sizeof(name))) type->second = name;
      }
      result.class_name = type->second;
      return result;
    }
  };

  capture_job::capture_job() = default;
  capture_job::~capture_job() = default;
  auto capture_job::begin(bool world) -> void {
    state_ = std::make_unique<state>();
    state_->world = world;
  }
  auto capture_job::cancel() -> void { state_.reset(); }
  auto capture_job::active() const -> bool { return state_ != nullptr; }

  auto capture_job::step(snapshot& output) -> bool {
    if (!state_) return false;
    auto& job = *state_;
    auto clock_us = [] {
      return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
    };
    utils::work_budget budget(clock_us(), 32, 1000);
    if (!job.initialized) {
      job.initialized = true;
      job.staging.hovered = hovered_window();
      if (job.world) {
        if (!entity_pointers(job.entities)) ++job.staging.skipped;
      } else {
        roots(job.pending);
        for (auto* root : job.pending) job.queued.insert(reinterpret_cast<std::uintptr_t>(root));
      }
    }
    if (job.world) {
      while (job.cursor < job.entities.size() && budget.take(clock_us())) {
        const auto pointer = job.entities[job.cursor++];
        const auto address = reinterpret_cast<std::uintptr_t>(pointer.object);
        if (!job.visited.insert(address).second) continue;
        auto identity = job.identity(address);
        if (!identity.vtable) { ++job.staging.skipped; continue; }
        entity_raw raw{};
        entity_record record;
        record.character = !identity.class_name.empty() && read_entity(pointer.object, raw);
        record.object = std::move(identity);
        // g_sHashGID is keyed by the native instance UID (sub_B24030).
        // Do not replace it with CICharactor +0x10: that field is not a
        // reliable instance ID. The vector fallback has no known UID.
        record.uid = pointer.uid;
        if (record.character) {
          record.reference_id = raw.ref;
          record.level = raw.level; record.hp = raw.hp; record.max_hp = raw.max_hp;
          record.mp = raw.mp; record.max_mp = raw.max_mp; record.position = raw.position;
          record.name = utils::string::to_utf8(raw.name);
        }
        job.staging.entities.push_back(std::move(record));
      }
      if (job.cursor < job.entities.size()) return false;
      output.entities.swap(job.staging.entities);
      job.staging.truncated = job.entities.size() >= max_records;
    } else {
      while (job.cursor < job.pending.size() && budget.take(clock_us())) {
        auto* wnd = job.pending[job.cursor++];
        const auto address = reinterpret_cast<std::uintptr_t>(wnd);
        if (!address || !job.visited.insert(address).second) continue;
        auto identity = job.identity(address);
        window_raw raw{};
        if (!identity.vtable || identity.class_name.empty() || !read_window(wnd, raw)) { ++job.staging.skipped; continue; }
        window_record record;
        record.object = std::move(identity); record.parent = raw.parent;
        record.control_id = raw.control_id; record.unique_id = raw.unique_id;
        record.visible = raw.visible; record.bounds = raw.bounds;
        record.text = utils::string::to_utf8(raw.text); record.texture = raw.texture;
        job.staging.windows.push_back(std::move(record));
        if (!children(wnd, job.pending, job.queued)) ++job.staging.skipped;
        if (raw.parent && job.pending.size() < max_records && job.queued.insert(raw.parent).second)
          job.pending.push_back(reinterpret_cast<cgwnd*>(raw.parent));
      }
      if (job.cursor < job.pending.size()) return false;
      output.windows.swap(job.staging.windows);
      job.staging.truncated = job.pending.size() >= max_records;
    }
    output.hovered = job.staging.hovered;
    output.skipped = job.staging.skipped;
    output.truncated = job.staging.truncated;
    state_.reset();
    return true;
  }
}
