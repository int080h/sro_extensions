#pragma once
class cic_player;

namespace ext_client::plugins::target_window {
  // Native-looking views: own their display snapshots, never game item pointers.
  void render_native_inventory(cic_player& player);
  void render_native_skills(cic_player& player);
  void reset_native_inspector();
  void invalidate_native_inspector();
  void render_skill_details(cic_player* player);
  void reset_skill_details();
}
