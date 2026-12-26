#pragma once
#include "sdk/game/cso_item.hpp"
#include "sdk/ui/cif_slot_with_help.hpp"
#include <array>
#include <memory>

namespace ext_client::sdk::ui {
  // Native deep copy (6322C0) owns its strings/maps/vectors. Never memcpy a
  // CSOItem or keep a bag pointer in a tooltip after a transfer/destruction.
  class native_item_preview {
    alignas(4) std::array<std::byte, 0x1F8> storage_{};
    bool constructed_ = false;
  public:
    native_item_preview(const native_item_preview&) = delete;
    auto operator=(const native_item_preview&) -> native_item_preview& = delete;
    native_item_preview() = default;
    ~native_item_preview() { clear(); }
    auto get() -> cso_item* { return constructed_ ? reinterpret_cast<cso_item*>(storage_.data()) : nullptr; }
    auto matches(const cso_item* item) -> bool {
      const auto* preview = get();
      if (!preview || !item || !item->is_valid()) return false;
      if (preview->ref_id() != item->ref_id() || preview->count() != item->count() ||
          preview->opt_level() != item->opt_level() || preview->adv_elixir_level() != item->adv_elixir_level() ||
          preview->variance_raw() != item->variance_raw() || preview->durability() != item->durability() ||
          preview->awaken_state() != item->awaken_state() || preview->pet_level() != item->pet_level()) return false;
      for (std::size_t i = 0; i < 3; ++i) {
        const auto before = preview->get_socket(i), after = item->get_socket(i);
        if (before.stone_id != after.stone_id || before.param != after.param) return false;
      }
      const auto before = preview->magic_params(), after = item->magic_params();
      if (before.size() != after.size()) return false;
      for (std::size_t i = 0; i < before.size(); ++i)
        if (before[i].id != after[i].id || before[i].value != after[i].value) return false;
      return true;
    }
    auto clear() -> void {
      if (constructed_) off::as_fn<void(__thiscall*)(void*)>(0x009D9F50)(storage_.data());
      constructed_ = false;
    }
    auto copy(const cso_item* item) -> void {
      clear();
      off::as_fn<void*(__thiscall*)(void*, const cso_item*)>(0x006322C0)(storage_.data(), item);
      constructed_ = true;
    }
    auto consumable(std::uint32_t ref) -> void {
      clear(); off::as_fn<void(__thiscall*)(void*)>(0x009DA7C0)(storage_.data()); constructed_ = true;
      off::field_at<std::uint8_t>(storage_.data(), 0x28) = 1;
      off::field_at<std::uint32_t>(storage_.data(), 0x34) = ref;
      off::field_at<std::uint32_t>(storage_.data(), 0x9C) = 1;
    }
    static auto configure(cif_slot_with_help* slot) -> void {
      // Native storage tooltip family; drag gate +5A4 stays off. Item selection
      // belongs to the explicit Select button, never to inventory movement.
      off::as_fn<void(__thiscall*)(void*, int)>(0x00741680)(slot, 19);
      // Empty kind-19 slots fall back to the skill cooldown path when +690
      // is nonzero (760AC0 -> B0C1E0). Item previews never own a skill ID.
      off::as_fn<void(__thiscall*)(void*, int)>(0x007416C0)(slot, 0);
      off::as_fn<void(__thiscall*)(void*, char)>(0x007417B0)(slot, 0);
      off::as_fn<void(__thiscall*)(void*, char)>(0x00D5DE00)(slot, 0);
    }
    static auto configure_inventory(cif_slot_with_help* slot, std::size_t index, bool movable) -> void {
      // Same kind/index/gates as CIFInventory::Create (7964F0). The index is
      // the bag index, not the result-list position or the wire +13 slot.
      off::as_fn<void(__thiscall*)(void*, int)>(0x00741680)(slot, 70);
      off::as_fn<void(__thiscall*)(void*, int)>(0x00741770)(slot, static_cast<int>(index));
      off::as_fn<void(__thiscall*)(void*, char)>(0x007417B0)(slot, movable ? 1 : 0);
      off::as_fn<void(__thiscall*)(void*, char)>(0x00D5DE00)(slot, movable ? 1 : 0);
    }
    static auto bind(cif_slot_with_help* slot, cso_item* item) -> void {
      off::as_fn<void*(__thiscall*)(void*, cso_item*)>(0x0076C350)(slot, item);
      // Row text shows aggregate quantities. Keep the preview icon uncluttered.
      off::field_at<std::uint8_t>(slot, 0x6AD) = 0;
    }
  };
}
