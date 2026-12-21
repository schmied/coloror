// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "demo.h"

namespace demo {
namespace {

//////////////////////////////////////////////////////////// state and caches

constexpr int MAX_PLAYERS = 128;              // max interactive free-for-all player count
constexpr std::uint8_t FAINT_GRID_ALPHA = 64; // alpha for valid candidate grid samples in mode_ffa plots

// persistent local state and caches owned by the mode_ffa tab
struct mode_ffa_tab_state {
  std::uint64_t cached_mode_ffa_rev{0}; // mode_ffa revision matching cached delta_e_matrix
  std::vector<float> delta_e_matrix;    // flattened pairwise player delta_e matrix
  s::gui::orbit_3d orbit{};             // 3D mode_ffa view orbit camera state
  std::vector<sample_point> points;     // scratch buffer for depth-sorted 3D and 2D projections
};

// rebuilds the pairwise player delta_e matrix with nearest-neighbor diagonal when mode_ffa changes
void ensure_mode_ffa_matrix(const demo_state &state, mode_ffa_tab_state &st) {
  if (st.cached_mode_ffa_rev == state.mode_ffa_rev)
    return;
  st.cached_mode_ffa_rev = state.mode_ffa_rev;

  const std::size_t n = state.mode_ffa.size();
  st.delta_e_matrix.assign(n * n, 0.0f);
  for (std::size_t i = 0; i < n; ++i) {
    float nearest = -1.0f;
    for (std::size_t j = 0; j < n; ++j) {
      if (i == j)
        continue;
      const float de = coloror::delta_e(state.mode_ffa[i].oklab, state.mode_ffa[j].oklab);
      st.delta_e_matrix[i * n + j] = de;
      nearest = nearest < 0.0f ? de : std::min(nearest, de);
    }
    st.delta_e_matrix[i * n + i] = nearest < 0.0f ? 0.0f : nearest;
  }
}

//////////////////////////////////////////////////////////// tiles

// draws the mode_ffa_config user tile and requested player count
void draw_mode_ffa_config_tile(demo_state &state) {
  s::gui::tile("mode_ffa_config", [&] {
    if (s::gui::button("reset", "default")) {
      state.mode_ffa_cfg = coloror::mode_ffa_config{};
      state.mode_ffa_dirty = true;
    }
    state.mode_ffa_dirty |= s::gui::slider("max_iterations", state.mode_ffa_cfg.max_iterations, 0, 32);
    state.mode_ffa_dirty |= draw_player_order_combo(state.mode_ffa_cfg.player_order);
    state.mode_ffa_dirty |= s::gui::slider("ffa_count", state.ffa_count, 0, MAX_PLAYERS);
  });
}

// draws the tagged free-for-all player swatches
void draw_ffa_palette_tile(demo_state &state) {
  s::gui::tile("ffa_palette", [&] {
    if (state.mode_ffa.empty()) {
      ImGui::TextUnformatted("no active players");
      return;
    }

    const float avail_w = ImGui::GetContentRegionAvail().x;
    const float swatch_px = make_sample_metrics(state.app_cfg.sample_size).swatch_px;
    const int per_row = std::max(1, static_cast<int>(std::floor(avail_w / swatch_px)));
    draw_sample_grid(state, "##ffa_swatches", state.mode_ffa.players(), swatch_px, per_row, -1, false, true);
  });
}

// draws selected players over faint valid grid samples in an orbiting 3D Oklab view
void draw_ffa_3d_tile(demo_state &state, mode_ffa_tab_state &st) {
  s::gui::tile("ffa_3d (oklab)", [&] {
    if (state.grid.empty()) {
      ImGui::TextUnformatted("(empty)");
      return;
    }

    const auto f = begin_oklab_3d(state, st.orbit, "##ffa_3d");
    const auto sm = make_sample_metrics(state.app_cfg.sample_size);

    st.points.clear();
    for (const auto &s : state.grid.samples()) {
      if (!s.valid)
        continue;
      const auto p = f.project(s.oklab);
      st.points.push_back({p.depth, p.x, p.y, sm.half_dot, to_u32(s.srgb8, FAINT_GRID_ALPHA), &s});
    }
    draw_sorted_points(state, st.points, f.cv, false);

    st.points.clear();
    for (std::size_t i = 0; i < state.mode_ffa.size(); ++i) {
      const auto &s = state.mode_ffa[i];
      const auto p = f.project(s.oklab);
      st.points.push_back({p.depth, p.x, p.y, sm.half_px, to_u32(s.srgb8), &s, static_cast<int>(i)});
    }
    draw_sorted_points(state, st.points, f.cv, f.allow_hover);
    draw_oklab_3d_overlay(st.orbit);
  });
}

// draws selected players over faint valid grid samples as (hue x lightness)
void draw_ffa_oklch_tile(demo_state &state, mode_ffa_tab_state &st) {
  s::gui::tile("ffa_oklch (hue x lightness)", [&] {
    if (state.grid.empty()) {
      ImGui::TextUnformatted("(empty)");
      return;
    }

    const auto sm = make_sample_metrics(state.app_cfg.sample_size);
    const auto pl = s::gui::make_fitted_plot("##ffa_oklch", 1.0f, 1.0f, "h", "l", {0.0f, 0.0f}, std::ceil(sm.half_px));

    for (const auto &s : state.grid.samples()) {
      if (!s.valid)
        continue;
      s::gui::draw_square_centered(pl.cv.draw, hl_to_screen(pl, s.oklch), sm.dot_px, to_u32(s.srgb8, FAINT_GRID_ALPHA));
    }

    st.points.clear();
    for (std::size_t i = 0; i < state.mode_ffa.size(); ++i) {
      const auto &s = state.mode_ffa[i];
      const ImVec2 pt = hl_to_screen(pl, s.oklch);
      st.points.push_back({s.oklch.c, pt.x, pt.y, sm.half_px, to_u32(s.srgb8), &s, static_cast<int>(i)});
    }
    draw_sorted_points(state, st.points, pl.cv, true);
  });
}

} // namespace

//////////////////////////////////////////////////////////// tab

void draw_mode_ffa_tab(demo_state &state) {
  static mode_ffa_tab_state st{};

  s::gui::tab(
      "mode_ffa",
      [&] {
        ensure_mode_ffa_matrix(state, st);
        s::gui::tile("mode_ffa", [&] {
          const auto &theme = s::gui::current_theme();
          s::gui::number("player_count", s::gui::fmt_int(state.mode_ffa.player_count(), 3));
          s::gui::number("min_delta_e", s::gui::fmt_float(state.mode_ffa.min_delta_e(), 1, 4));
          s::gui::text("complete", state.mode_ffa.complete() ? "true" : "false (decrease delta_e_step)",
                       state.mode_ffa.complete() ? nullptr : &theme.warn);
          s::gui::gap();
          draw_delta_e_matrix_field(state.mode_ffa.size(), st.delta_e_matrix, {}, {},
                                    {'p', "player", "players", "min_delta_e", "delta_e"});
        });

        draw_mode_ffa_config_tile(state);
        draw_grid_config_tile(state);
      },
      [&] {
        s::gui::vstack(
            [&] { draw_ffa_palette_tile(state); },
            [&] { s::gui::hstack([&] { draw_ffa_3d_tile(state, st); }, [&] { draw_ffa_oklch_tile(state, st); }); });
      });
}

} // namespace demo
