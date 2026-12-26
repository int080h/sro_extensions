#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class cref_skill;

// ---------------------------------------------------------------------------
// CSkillManager — Game Client Skill System Interface
// ---------------------------------------------------------------------------
class c_skill_manager {
public:
  static constexpr std::uintptr_t k_global_ref_mgr_addr = 0x0117EE20;
  static constexpr std::uintptr_t k_find_ref_skill_fn   = 0x00A75BD0;
  static constexpr std::uintptr_t k_cast_skill_ui_fn    = 0x009127A0;
  static constexpr std::uintptr_t k_is_skill_cooldown_fn= 0x00B0C2B0;
  static constexpr std::uintptr_t k_get_cooltime_mgr_fn = 0x0085E7A0;
  static constexpr std::uintptr_t k_get_runtime_mgr_fn  = 0x0085E7C0;
  static constexpr std::uintptr_t k_cg_interface_ptr    = 0x013BAE3C;

  struct s_learned_mastery {
    std::uint32_t id{0};
    std::uint32_t raw_key{0};
    std::uint8_t  level{0};
    std::string   name;
    std::string   loc_key;
  };

  // 1. Static RefSkill Definition Lookup
  [[nodiscard]] static auto get_ref_skill(std::uint32_t skill_id) -> const cref_skill*;

  // 2A. Native CIFSkill window (*(popup + 0x7CC))
  [[nodiscard]] static auto get_skill_wnd() -> void*;

  // 2B. Runtime Learned Skill Manager (*(CGInterface + 0x79C) via sub_85E7C0)
  [[nodiscard]] static auto get_runtime_mgr() -> void*;

  // 2C. Query if skill is learned by the local player (std::map at skill_wnd + 0x380)
  [[nodiscard]] static auto is_skill_learned(std::uint32_t skill_id) -> bool;

  // 2D. Get all learned skill IDs (std::map at skill_wnd + 0x380)
  [[nodiscard]] static auto get_learned_skill_ids() -> std::vector<std::uint32_t>;

  // Native catalogue built by sub_A95200. Each mastery has a vector at +24
  // of row pointers; each row has a vector at +4 of 20-byte slot records.
  static auto copy_mastery_base_skill_ids(std::uint32_t mastery, std::uint32_t* ids, std::size_t capacity) -> std::size_t;

  // Read the same mastery, SP, attribute and prerequisite gates as
  // CIFSkillSlot::sub_780F60 / sub_7816E0. Never sends a learn request.
  static auto skill_ui_flags(std::uint32_t id) -> unsigned;

  static auto mastery_upgrade_available(std::uint8_t level, std::uint8_t player_level,
                                        std::uint32_t sp, std::uint32_t total, std::uint32_t cap) -> bool;

  struct s_raw_skill_data {
    std::uint32_t skill_id{0};
    std::uint32_t series_id{0};
    std::uint8_t  level{1};
    std::uint8_t  is_active{1};
    std::uint32_t mastery_id{0};
    std::uint8_t  req_mastery_level{0};
    bool          is_job_skill{false};
    std::int32_t  branch_index{0};
    std::int32_t  slot_index{0};
    std::uint32_t req_str{0};
    std::uint32_t req_int{0};
    std::uint32_t req_sp{0};
    std::uint32_t req_weapon_1{0};
    std::uint32_t req_weapon_2{0};
    std::uint32_t hp_cost{0};
    std::uint32_t mp_cost{0};
    std::uint16_t hp_ratio_cost{0};
    std::uint16_t mp_ratio_cost{0};
    float         cast_time_sec{0.0f};
    float         cooldown_sec{0.0f};
    float         duration_sec{0.0f};
    float         range_meters{0.0f};
    std::int32_t  phy_atk_min{0};
    std::int32_t  phy_atk_max{0};
    std::int32_t  mag_atk_min{0};
    std::int32_t  mag_atk_max{0};
    float         atk_ratio{0.0f};
    std::uint32_t cooldown_ms{0};
    char          icon_buf[260]{};
    wchar_t       name_key[128]{};
    wchar_t       desc_key[256]{};
    wchar_t       localized_name[128]{};
    wchar_t       localized_desc[512]{};
    char          effects_buf[1024]{};
    bool          has_next_level{false};
    bool          is_max_level{false};
    std::uint8_t  next_req_mastery_level{0};
    std::uint32_t next_mastery_id{0};
    std::uint32_t next_req_str{0};
    std::uint32_t next_req_int{0};
    std::uint32_t next_req_sp{0};
    struct s_raw_prereq {
      char          name[128]{};
      std::uint8_t  req_level{0};
      std::uint32_t skill_id{0};
    };
    std::vector<s_raw_prereq> next_prereqs;
  };

  static auto safe_get_skill_data(void* ref_mgr, std::uint32_t skill_id) -> void*;

  static auto safe_get_skill_by_level(void* ref_mgr, std::uint32_t series_id, std::uint8_t level) -> void*;

  static auto raw_format_effects_seh(void* sdata, void* fn_init_ptr, void* fn_format_ptr, void* fn_free_ptr, wchar_t* out_wbuf, std::size_t max_count) -> bool;

  static auto safe_format_effects(void* sdata, char* out_buf, std::size_t max_bytes) -> bool;

  static auto safe_get_localized_text(void* text_mgr, void* key_ptr, wchar_t* out_buf, std::size_t max_count) -> bool;

  static auto query_runtime_skill_data(void* ref_mgr, std::uint32_t skill_id, s_raw_skill_data* out) -> bool;

  static auto get_weapon_name(std::uint32_t type) -> std::string;

  static auto get_mastery_name_by_id(std::uint32_t mastery_id) -> std::string;

  static auto get_mastery_row_count(std::uint32_t mastery_id) -> int;

  static auto get_mastery_row_emblem(std::uint32_t mastery_id, int row_idx, std::string* out_icon) -> bool;

  struct s_skill_details {
    std::uint32_t id{0};
    std::uint32_t series_id{0};
    std::string   code_name;
    std::string   name;
    std::string   description;
    std::string   icon_path;
    std::uint8_t  level{1};
    bool          is_active{true};
    std::uint32_t mastery_id{0};
    std::string   mastery_name;
    std::uint8_t  req_mastery_level{0};
    bool          is_job_skill{false};
    std::int32_t  branch_index{0};
    std::int32_t  slot_index{0};
    std::uint32_t req_str{0};
    std::uint32_t req_int{0};
    std::uint32_t req_sp{0};
    std::string   req_weapon;
    std::uint32_t req_weapon_1{0};
    std::uint32_t req_weapon_2{0};
    std::uint32_t skill_type{1};
    float         cast_time_sec{0.0f};
    float         cooldown_sec{0.0f};
    float         duration_sec{0.0f};
    float         range_meters{0.0f};
    std::uint32_t mp_cost{0};
    std::uint32_t hp_cost{0};
    std::uint16_t hp_ratio_cost{0};
    std::uint16_t mp_ratio_cost{0};
    std::int32_t  phy_atk_min{0};
    std::int32_t  phy_atk_max{0};
    std::int32_t  mag_atk_min{0};
    std::int32_t  mag_atk_max{0};
    float         atk_ratio{0.0f};
    std::uint32_t cooldown_ms{0};
    bool          is_learned{false};
    bool          ui_state_known{false};
    bool          ui_unlocked{false};
    bool          ui_can_upgrade{false};
    std::string   effects_text;
    bool          has_next_level{false};
    bool          is_max_level{false};
    std::uint8_t  next_req_mastery_level{0};
    std::string   next_mastery_name;
    std::uint32_t next_req_str{0};
    std::uint32_t next_req_int{0};
    std::uint32_t next_req_sp{0};
    struct s_prereq_info {
      std::string   name;
      std::uint8_t  req_level{0};
      std::uint32_t skill_id{0};
    };
    std::vector<s_prereq_info> next_prereqs;
  };

  [[nodiscard]] static auto get_skill_details(std::uint32_t skill_id) -> s_skill_details;

  // 2E. Get all learned skill masteries (std::map at skill_wnd + 0x374)
  [[nodiscard]] static auto get_learned_masteries() -> std::vector<s_learned_mastery>;

  [[nodiscard]] static auto get_player_mastery_level(std::uint32_t mastery_id) -> std::uint8_t;

  [[nodiscard]] static auto call_native_total_mastery_fn(void* map_ptr) -> int;

  // 2F. Native Total Mastery Level Calculation (via sub_B10010)
  [[nodiscard]] static auto get_total_mastery_level() -> std::uint32_t;

  // 2G. Silkroad Native Mastery Cap (min(2 * player_level, dword_1151CFC) for EU, 300 for Chinese)
  [[nodiscard]] static auto get_max_mastery_cap(bool has_europe, std::uint8_t player_level) -> std::uint32_t;

  // 2E. Get CoolTime Manager (*(CGInterface + 0x794) via sub_85E7A0)
  [[nodiscard]] static auto get_cooltime_mgr() -> void*;

  // 2E. Remaining cooldown in milliseconds (sub_B0C2B0: returns remaining ms, or <= 0 if ready)
  [[nodiscard]] static auto get_cooldown_remaining_ms(std::uint32_t skill_id) -> int;

  [[nodiscard]] static auto is_skill_ready(std::uint32_t skill_id) -> bool;

  // 2F. Cooldown Status Check (boolean)
  [[nodiscard]] static auto is_on_cooldown(std::uint32_t skill_id) -> bool;

  // 3. Native In-Game Skill Cast (Simulates Quickbar Action Dispatcher)
  static auto cast_skill_native(std::uint32_t skill_id) -> bool;

  // 4. Low-Level Packet Injection Skill Cast (Opcode 0x7074)
  static auto send_cast_skill_packet(std::uint32_t skill_id, std::uint32_t target_id = 0) -> bool;
};
