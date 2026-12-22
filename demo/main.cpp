// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <cstdlib>
#include <exception>

#include "demo.h"
#include "s/gui.h"
#include "s/log.h"

//////////////////////////////////////////////////////////// application

namespace {

// draws the global app_config tile shown in the app tab
void draw_app_config_tile(demo::demo_state &state) {
  s::gui::tile("app_config", [&] {
    if (s::gui::button("reset", "default"))
      state.app_cfg = demo::app_config{};
    s::gui::slider("spacing", state.app_cfg.spacing, 0.0f, 32.0f, "%.0fpx");
    s::gui::slider("sample_size", state.app_cfg.sample_size, 4.0f, 24.0f, "%.0fpx");
    s::gui::checkbox("show_filtered", state.app_cfg.show_filtered);
    s::gui::checkbox("animate", state.app_cfg.animate);
    ImGui::BeginDisabled(!state.app_cfg.animate);
    s::gui::slider("animation_period", state.app_cfg.animation_period, 2.0f, 60.0f, "%.1fs");
    ImGui::EndDisabled();
  });
}

// draws one frame of all demo tabs and the shared sample menu
void draw_app(demo::demo_state &state, bool &running) {
  s::gui::layout ui_layout{};
  ui_layout.spacing = state.app_cfg.spacing;
  s::gui::frame(
      running,
      [&] {
        demo::draw_color_tab(state);
        demo::draw_grid_tab(state);
        demo::draw_sectors_tab(state);
        demo::draw_mode_team_tab(state);
        demo::draw_mode_ffa_tab(state);
        demo::draw_game_tab(state);
        demo::draw_sample_menu(state);
      },
      [&] { draw_app_config_tile(state); }, ui_layout);
}

} // namespace

//////////////////////////////////////////////////////////// entry point

int main() {
  try {
    s::gui::select_tab("mode_team");
    s::gui::run<demo::demo_state>("coloror", [](demo::demo_state &state, bool &running) {
      demo::update_state(state);
      draw_app(state, running);
    });
  } catch (const std::exception &e) {
    s::log::error("{}", e.what());
    return EXIT_FAILURE;
  } catch (...) {
    s::log::error("unknown error");
    return EXIT_FAILURE;
  }
  return EXIT_SUCCESS;
}
