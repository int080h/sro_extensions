#pragma once

#include "render/menu_builder.hpp"

namespace ext_client::core::event {
  struct packet_context;
}

namespace ext_client::plugins::title {

auto apply_from_control() -> void;
auto handle_tick() -> void;
auto handle_packet(ext_client::core::event::packet_context& ctx) -> void;
auto handle_menu(ext_client::render::menu::menu_builder& ui) -> void;
} // namespace ext_client::plugins::title