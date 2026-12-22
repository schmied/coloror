// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <vector>

#include "demo.h"

namespace demo {
namespace {

//////////////////////////////////////////////////////////// state and caches

// persistent local cache owned by the mode_team tab
struct mode_team_tab_state {
  std::uint64_t cached_mode_team_rev{0}; // mode_team revision matching cached delta_e_matrix
  std::vector<float> delta_e_matrix;     // flattened min pairwise team delta_e matrix
  std::vector<std::size_t> order;        // chromatic sort order matching cached matrix
  std::vector<int> ids;                  // team slot indices parallel to mode_team
};

// rebuilds the min team-pair delta_e matrix with intra-team diagonal when mode_team changes
void ensure_mode_team_matrix(const demo_state &state, mode_team_tab_state &st) {
  if (st.cached_mode_team_rev == state.mode_team_rev)
    return;
  st.cached_mode_team_rev = state.mode_team_rev;

  const std::size_t n = state.mode_team.size();
  st.delta_e_matrix.assign(n * n, -1.0f);
  st.order = chromatic_order(state.mode_team);
  st.ids.resize(n);
  for (std::size_t i = 0; i < n; ++i) {
    st.ids[i] = state.mode_team[i].index;
    if (state.mode_team[i].players.size() >= 2)
      st.delta_e_matrix[i * n + i] = state.mode_team[i].min_intra_delta_e;
    for (std::size_t j = i + 1; j < n; ++j) {
      if (state.mode_team[i].players.empty() || state.mode_team[j].players.empty())
        continue;
      const float de = coloror::min_delta_e(state.mode_team[i].players, state.mode_team[j].players);
      st.delta_e_matrix[i * n + j] = de;
      st.delta_e_matrix[j * n + i] = de;
    }
  }
}

//////////////////////////////////////////////////////////// tiles

// draws the mode_team_config user tile
void draw_mode_team_config_tile(demo_state &state) {
  s::gui::tile("mode_team_config", [&] {
    if (s::gui::button("reset", "default")) {
      state.mode_team_cfg = coloror::mode_team_config{};
      state.mode_team_dirty = true;
    }
    state.mode_team_dirty |=
        s::gui::slider("inter_team_ratio", state.mode_team_cfg.inter_team_ratio, 0.50f, 3.00f, "%.2f");
    state.mode_team_dirty |= s::gui::slider("max_iterations", state.mode_team_cfg.max_iterations, 0, 32);
    state.mode_team_dirty |= draw_player_order_combo(state.mode_team_cfg.player_order);
  });
}

// draws one row per team with label, centroid swatch, and player swatches
void draw_team_palettes_tile(demo_state &state) {
  const auto &teams = state.mode_team;
  const auto &theme = s::gui::current_theme();
  s::gui::tile("team_palettes", [&] {
    if (teams.empty()) {
      ImGui::TextUnformatted("no active teams");
      return;
    }

    const float avail_w = ImGui::GetContentRegionAvail().x;
    const float swatch_px = make_sample_metrics(state.app_cfg.sample_size).swatch_px;
    const auto &sp = s::gui::current_spacing();
    // reserve fixed worst-case label width so swatch columns align across all teams
    const float label_w = ImGui::CalcTextSize("t31 64/64 intra=0.999").x + sp.section;
    const float team_offset = swatch_px + sp.section;
    const int per_row = std::max(1, static_cast<int>(std::floor((avail_w - label_w - team_offset) / swatch_px)));

    const std::vector<std::size_t> order = chromatic_order(teams);
    for (std::size_t k = 0; k < order.size(); ++k) {
      const auto &t = teams[order[k]];
      ImGui::PushID(t.index);

      const std::string label = t.players.size() >= 2
                                    ? std::format("t{} {}/{} intra={}", t.index, t.players.size(), t.count,
                                                  s::gui::fmt_float(t.min_intra_delta_e, 1, 3))
                                    : std::format("t{} {}/{}", t.index, t.players.size(), t.count);
      const ImVec2 row_pos = ImGui::GetCursorScreenPos();
      const int n_players = static_cast<int>(t.players.size());
      const int n_rows = std::max(1, (n_players + per_row - 1) / per_row);
      const float total_h = static_cast<float>(n_rows) * swatch_px;
      const float text_y = std::floor(row_pos.y + 0.5f * std::max(0.0f, swatch_px - ImGui::GetTextLineHeight()));
      ImGui::GetWindowDrawList()->AddText(ImVec2{row_pos.x, text_y}, theme.low_u32, label.c_str());

      const ImVec2 team_pos{row_pos.x + label_w, row_pos.y};
      ImGui::SetCursorScreenPos(team_pos);
      const auto tcv = s::gui::make_canvas("##centroid", ImVec2{swatch_px, swatch_px});
      if (t.players.empty()) {
        tcv.draw->AddRect(tcv.origin, ImVec2{tcv.origin.x + swatch_px, tcv.origin.y + swatch_px}, theme.low_u32);
        s::gui::draw_text_centered(tcv.draw, ImVec2{tcv.origin.x + 0.5f * swatch_px, tcv.origin.y + 0.5f * swatch_px},
                                   theme.low_u32, std::format("t{}", t.index));
      } else {
        const coloror::srgb8 tc_rgb = coloror::srgb8_from_oklab(t.centroid);
        tcv.draw->AddRectFilled(tcv.origin, ImVec2{tcv.origin.x + swatch_px, tcv.origin.y + swatch_px}, to_u32(tc_rgb));
        s::gui::draw_text_centered(tcv.draw, ImVec2{tcv.origin.x + 0.5f * swatch_px, tcv.origin.y + 0.5f * swatch_px},
                                   theme.contrast_u32(display_lightness(t.centroid, tc_rgb)),
                                   std::format("t{}", t.index));
        if (tcv.hovered) {
          tcv.draw->AddRect(tcv.origin, ImVec2{tcv.origin.x + swatch_px, tcv.origin.y + swatch_px}, theme.high_u32,
                            0.0f, 0, 1.5f);
          const auto tc_lch = coloror::oklch_from_oklab(t.centroid);
          const bool in_gamut = coloror::in_srgb_gamut(coloror::srgb_linear_from_oklab(t.centroid));
          s::gui::tooltip("centroid", TOOLTIP_WIDTH_WIDE, [&] {
            s::gui::swatch("swatch", {{to_u32(tc_rgb)}}, 0.0f, in_gamut ? "" : "clamped", &theme.warn);
            s::gui::text("team", std::format("t{}", t.index));
            s::gui::text("oklab", fmt_oklab(t.centroid));
            s::gui::text("oklch", fmt_oklch(tc_lch));
            s::gui::text_warn("srgb8", fmt_srgb8(tc_rgb), !in_gamut, "clamped");
            s::gui::gap();
            s::gui::text("click", "copy to probe");
          });
          if (tcv.clicked)
            request_sample_menu(state, tc_lch);
        }
      }

      const ImVec2 grid_pos{row_pos.x + label_w + team_offset, row_pos.y};
      ImGui::SetCursorScreenPos(grid_pos);
      draw_sample_grid(state, "##swatches", t.players, swatch_px, per_row, t.index, t.achromatic);

      // extend parent scroll bounds without adding a trailing gap after the last row
      const float extra_y = (k + 1 < order.size()) ? std::max(0.0f, sp.section - sp.tight) : 0.0f;
      ImGui::SetCursorScreenPos(ImVec2{row_pos.x, row_pos.y + total_h + extra_y});
      ImGui::Dummy(ImVec2{0.0f, 0.0f});
      ImGui::PopID();
    }
  });
}

} // namespace

//////////////////////////////////////////////////////////// tab

void draw_mode_team_tab(demo_state &state) {
  static mode_team_tab_state st{};

  s::gui::tab(
      "mode_team",
      [&] {
        ensure_mode_team_matrix(state, st);
        s::gui::tile("mode_team", [&] {
          const auto &theme = s::gui::current_theme();
          s::gui::number("teams", s::gui::fmt_int(state.mode_team.size(), 2));
          s::gui::number("player_count", s::gui::fmt_int(state.mode_team.player_count(), 3));
          s::gui::number("min_intra_delta_e", s::gui::fmt_float(state.mode_team.min_intra_delta_e(), 1, 4));
          s::gui::number("min_inter_delta_e", s::gui::fmt_float(state.mode_team.min_inter_delta_e(), 1, 4));
          s::gui::number("min_hue_neighbor_delta_e",
                         s::gui::fmt_float(state.mode_team.min_hue_neighbor_delta_e(), 1, 4));
          s::gui::number("min_delta_e", s::gui::fmt_float(state.mode_team.min_delta_e(), 1, 4));
          s::gui::text("complete", state.mode_team.complete() ? "true" : "false (decrease delta_e_step)",
                       state.mode_team.complete() ? nullptr : &theme.warn);
          s::gui::gap();
          draw_delta_e_matrix_field(state.mode_team.size(), st.delta_e_matrix, st.order, st.ids,
                                    {'t', "team", "teams", "min_intra_delta_e", "min_delta_e"});
        });

        draw_mode_team_config_tile(state);
        draw_sectors_config_tile(state);
        draw_grid_config_tile(state);
      },
      [&] { s::gui::vstack([&] { draw_team_palettes_tile(state); }, [&] { draw_hue_leaves_tile(state, true); }); });
}

} // namespace demo
