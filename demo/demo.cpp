// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include "demo.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace demo {

//////////////////////////////////////////////////////////// formatting and hue controls

namespace {

// formats hue turns in degrees
[[nodiscard]] std::string fmt_deg(float turns) {
  return std::format("{}{}", s::gui::fmt_float(coloror::hue_degrees(turns), 3, 1), DEG);
}

// formats hue turns as a degree suffix
[[nodiscard]] std::string fmt_deg_suffix(float turns) { return "  " + fmt_deg(turns); }

} // namespace

std::string fmt_hue(float turns, int frac_digits) {
  return s::gui::fmt_float(turns, 1, frac_digits) + fmt_deg_suffix(turns);
}

std::string fmt_oklab(coloror::oklab lab) {
  return s::gui::fmt_vec(s::gui::fmt_float(lab.l, 1, 3), s::gui::fmt_float(lab.a, 1, 3, true),
                         s::gui::fmt_float(lab.b, 1, 3, true));
}

std::string fmt_oklch(coloror::oklch lch) {
  return s::gui::fmt_vec(s::gui::fmt_float(lch.l, 1, 3), s::gui::fmt_float(lch.c, 1, 3), fmt_hue(lch.h, 3));
}

std::string fmt_srgb8(coloror::srgb8 c) {
  return std::format("{}  #{:02X}{:02X}{:02X}", s::gui::fmt_vec({c.r, c.g, c.b}, 3), c.r, c.g, c.b);
}

void draw_hue_field(const char *name, float turns, int frac_digits) {
  s::gui::number(name, s::gui::fmt_float(turns, 1, frac_digits), nullptr, fmt_deg_suffix(turns));
}

bool draw_hue_slider(const char *name, float &turns) {
  return s::gui::slider(name, turns, 0.0f, 0.999f, "%.3f", [](float v) {
    const float wrapped = coloror::wrap_hue(v);
    const float snapped = std::round(wrapped * 1000.0f) >= 1000.0f ? 0.0f : wrapped;
    return std::format("{:.3f}  {:.1f}{}", snapped, coloror::hue_degrees(snapped), DEG);
  });
}

//////////////////////////////////////////////////////////// sample inspection

void draw_sample_tooltip(const coloror::sample &s, int team_index, int player_index, bool achromatic) {
  s::gui::tooltip("sample", TOOLTIP_WIDTH_WIDE, [&] {
    if (achromatic && s.in_srgb_gamut)
      s::gui::swatch("swatch", {{to_u32(s.srgb8)}}, 0.0f, "achromatic");
    else if (s.valid)
      s::gui::swatch("swatch", {{to_u32(s.srgb8)}});
    else if (s.in_srgb_gamut)
      s::gui::swatch("swatch", {{to_u32(s.srgb8)}}, 0.0f, "filtered", &s::gui::current_theme().warn);
    else
      s::gui::swatch("swatch", {}, 0.0f, "out of sRGB gamut", &s::gui::current_theme().warn);
    if (team_index >= 0 && player_index >= 0) {
      s::gui::text("team", std::format("t{}", team_index));
      s::gui::text("player", std::format("p{}", player_index));
    } else if (player_index >= 0)
      s::gui::text("player", std::format("p{}", player_index));
    s::gui::text("coord", s::gui::fmt_vec({s.coord.l, s.coord.a, s.coord.b}, 2));
    s::gui::text("oklab", fmt_oklab(s.oklab));
    s::gui::text("oklch", fmt_oklch(s.oklch));
    if (s.in_srgb_gamut) {
      s::gui::text("srgb8", fmt_srgb8(s.srgb8));
      s::gui::number("quant_delta_e", s::gui::fmt_float(s.quant_delta_e, 1, 5));
    }
    s::gui::gap();
    s::gui::text("click", "copy to probe");
  });
}

void request_sample_menu(demo_state &state, coloror::oklch lch) noexcept {
  state.sample_menu_color = lch;
  state.sample_menu_open = true;
}

void request_sample_menu(demo_state &state, const coloror::sample &s) noexcept { request_sample_menu(state, s.oklch); }

void handle_hovered_sample(demo_state &state, const s::gui::canvas &cv, ImVec2 p0, ImVec2 p1, const coloror::sample &s,
                           int team_index, int player_index, bool achromatic) {
  cv.draw->AddRect(p0, p1, s::gui::current_theme().high_u32, 0.0f, 0, 1.5f);
  draw_sample_tooltip(s, team_index, player_index, achromatic);
  if (cv.clicked)
    request_sample_menu(state, s);
}

void draw_sample_menu(demo_state &state) {
  if (state.sample_menu_open) {
    ImGui::OpenPopup("##sample_menu");
    state.sample_menu_open = false;
  }
  if (ImGui::BeginPopup("##sample_menu")) {
    if (ImGui::MenuItem("copy to probe_1"))
      state.probe_1 = state.sample_menu_color;
    if (ImGui::MenuItem("copy to probe_2"))
      state.probe_2 = state.sample_menu_color;
    ImGui::EndPopup();
  }
}

//////////////////////////////////////////////////////////// shared config tiles

namespace {

// quick preset mapping button label to uniform sector counts
struct count_preset {
  const char *label;                   // button text rendered in button_grid
  int count;                           // active sector count
  std::array<int, MAX_SECTORS> counts; // requested colors per sector
};

// returns counts with the first n slots set to value and the rest zero
[[nodiscard]] constexpr std::array<int, MAX_SECTORS> make_uniform_counts(int n, int value) {
  std::array<int, MAX_SECTORS> arr{};
  for (int i = 0; i < n && i < static_cast<int>(MAX_SECTORS); ++i)
    arr[static_cast<std::size_t>(i)] = value;
  return arr;
}

// built-in uniform team/sector count presets
constexpr count_preset PRESETS[] = {
    {"2x1", 2, make_uniform_counts(2, 1)},    {"3x1", 3, make_uniform_counts(3, 1)},
    {"4x1", 4, make_uniform_counts(4, 1)},    {"8x1", 8, make_uniform_counts(8, 1)},
    {"16x1", 16, make_uniform_counts(16, 1)}, {"2x2", 2, make_uniform_counts(2, 2)},
    {"2x3", 2, make_uniform_counts(2, 3)},    {"2x4", 2, make_uniform_counts(2, 4)},
    {"2x5", 2, make_uniform_counts(2, 5)},    {"2x6", 2, make_uniform_counts(2, 6)},
    {"2x8", 2, make_uniform_counts(2, 8)},    {"2x12", 2, make_uniform_counts(2, 12)},
    {"2x16", 2, make_uniform_counts(2, 16)},  {"2x32", 2, make_uniform_counts(2, 32)},
    {"2x64", 2, make_uniform_counts(2, 64)},  {"4x2", 4, make_uniform_counts(4, 2)},
    {"4x4", 4, make_uniform_counts(4, 4)},    {"4x6", 4, make_uniform_counts(4, 6)},
    {"4x8", 4, make_uniform_counts(4, 8)},    {"4x16", 4, make_uniform_counts(4, 16)},
    {"4x24", 4, make_uniform_counts(4, 24)},  {"4x32", 4, make_uniform_counts(4, 32)},
    {"4x64", 4, make_uniform_counts(4, 64)},  {"8x2", 8, make_uniform_counts(8, 2)},
    {"8x4", 8, make_uniform_counts(8, 4)},    {"8x8", 8, make_uniform_counts(8, 8)},
    {"8x16", 8, make_uniform_counts(8, 16)},  {"8x32", 8, make_uniform_counts(8, 32)},
    {"12x8", 12, make_uniform_counts(12, 8)}, {"12x16", 12, make_uniform_counts(12, 16)},
};

// returns clamped active sector count as size_t
[[nodiscard]] std::size_t active_sector_count(const demo_state &state) noexcept {
  return static_cast<std::size_t>(std::clamp(state.sector_count, 0, static_cast<int>(MAX_SECTORS)));
}

// converts hue turns to an integer degree in [0, 359]
[[nodiscard]] int hue_deg_int(float turns) noexcept {
  return ((static_cast<int>(std::lround(coloror::hue_degrees(turns))) % 360) + 360) % 360;
}

// syncs unpinned active slot hues from current sector centers for dimmed live previews
void sync_unpinned_hues(demo_state &state) noexcept {
  const std::size_t active_n = active_sector_count(state);
  for (std::size_t i = 0; i < active_n; ++i) {
    if (state.sector_pinned[i])
      continue;
    const auto *sec = state.sectors.find(static_cast<int>(i));
    if (sec != nullptr && !sec->achromatic)
      state.sector_hues[i] = hue_deg_int(sec->hue_center());
  }
}

// nudges slot idx in direction dir until its degree differs from other pinned slots in [0, limit)
void nudge_duplicate_hue(demo_state &state, std::size_t limit, std::size_t idx, int dir,
                         bool active_only = false) noexcept {
  const int step = dir < 0 ? -1 : 1;
  for (int iter = 0; iter < 360; ++iter) {
    bool clash = false;
    for (std::size_t j = 0; j < limit; ++j) {
      if (j != idx && (!active_only || state.sector_counts[j] > 0) && state.sector_pinned[j] &&
          state.sector_hues[j] == state.sector_hues[idx]) {
        clash = true;
        break;
      }
    }
    if (!clash)
      return;
    state.sector_hues[idx] = (state.sector_hues[idx] + step + 360) % 360;
  }
}

// draws preset uniform layout buttons controlling sector count and counts
void draw_preset_buttons(demo_state &state) {
  static constexpr auto labels = [] {
    std::array<const char *, std::size(PRESETS)> out{};
    for (std::size_t i = 0; i < std::size(PRESETS); ++i)
      out[i] = PRESETS[i].label;
    return out;
  }();
  if (const int clicked = s::gui::button_grid("presets", labels); clicked >= 0) {
    const auto &preset = PRESETS[static_cast<std::size_t>(clicked)];
    state.sector_count = preset.count;
    state.sector_counts = preset.counts;
    state.sectors_dirty = true;
  }
}

// draws sector_count slider and vertical sector_counts and sector_hues strips
void draw_sector_sliders(demo_state &state) {
  state.sectors_dirty |= s::gui::slider("sector_count", state.sector_count, 0, static_cast<int>(MAX_SECTORS));
  const std::size_t active_n = active_sector_count(state);
  state.sectors_dirty |=
      s::gui::slider_strip("sector_counts", std::span<int>(state.sector_counts.data(), active_n), 0, 64, "s");

  sync_unpinned_hues(state);
  const auto prev_pinned = state.sector_pinned;
  const auto prev_hues = state.sector_hues;
  if (s::gui::slider_strip("sector_hues", std::span<int>(state.sector_hues.data(), active_n), 0, 359, "s",
                           std::span<bool>(state.sector_pinned.data(), active_n))) {
    for (std::size_t i = 0; i < active_n; ++i) {
      if (state.sector_pinned[i] && (!prev_pinned[i] || state.sector_hues[i] != prev_hues[i]))
        nudge_duplicate_hue(state, active_n, i, state.sector_hues[i] < prev_hues[i] ? -1 : 1);
    }
    state.sectors_dirty = true;
  }
}

} // namespace

bool draw_player_order_combo(coloror::player_order &order) {
  return s::gui::combo("player_order", order,
                       {"farthest", "lightness_asc", "lightness_desc", "chroma_asc", "chroma_desc"});
}

void draw_grid_config_tile(demo_state &state) {
  s::gui::tile("grid_config", [&] {
    if (s::gui::button("reset", "default")) {
      state.grid_cfg = coloror::grid_config{};
      state.grid_dirty = true;
    }
    state.grid_dirty |= s::gui::slider("delta_e_step", state.grid_cfg.delta_e_step, 0.02f, 0.20f, "%.3f");
    state.grid_dirty |= s::gui::slider_range("lightness_min", "lightness_max", state.grid_cfg.lightness_min,
                                             state.grid_cfg.lightness_max, 0.0f, 1.0f);
    state.grid_dirty |= s::gui::slider_range("chroma_min", "chroma_max", state.grid_cfg.chroma_min,
                                             state.grid_cfg.chroma_max, 0.0f, coloror::SRGB_OKLAB_CHROMA_MAX);
    state.grid_dirty |= s::gui::slider("max_quant_ratio", state.grid_cfg.max_quant_ratio, 0.0f, 1.0f, "%.2f");
  });
}

void draw_sectors_config_tile(demo_state &state) {
  s::gui::tile("sectors_config", [&] {
    if (s::gui::button("reset", "default")) {
      state.sectors_cfg = coloror::sectors_config{};
      state.sector_pinned.fill(false);
      state.sectors_dirty = true;
    }
    state.sectors_dirty |= s::gui::slider("max_fill_ratio", state.sectors_cfg.max_fill_ratio, 0.05f, 1.00f, "%.2f");
    state.sectors_dirty |= s::gui::slider("oversample_ratio", state.sectors_cfg.oversample_ratio, 1.0f, 10.0f, "%.1f");
    state.sectors_dirty |=
        s::gui::slider("achromatic_threshold", state.sectors_cfg.achromatic_threshold, 0.0f, 0.30f, "%.3f");
    s::gui::gap();
    draw_preset_buttons(state);
    s::gui::gap();
    draw_sector_sliders(state);
  });
}

//////////////////////////////////////////////////////////// shared plots and grids

namespace {

// draws dotted Oklab l, a, and b axes with equal span [-axis_r, +axis_r]
void draw_oklab_3d_axes(ImDrawList *draw, const s::gui::orbit_view &view, float axis_r) {
  view.draw_axis(draw, view.project(0.0f, -axis_r, 0.0f), view.project(0.0f, axis_r, 0.0f), "l");
  view.draw_axis(draw, view.project(-axis_r, 0.0f, 0.0f), view.project(axis_r, 0.0f, 0.0f), "a");
  view.draw_axis(draw, view.project(0.0f, 0.0f, -axis_r), view.project(0.0f, 0.0f, axis_r), "b");
}

} // namespace

void draw_delta_e_matrix_field(std::size_t n, std::span<const float> matrix, std::span<const std::size_t> order,
                               std::span<const int> ids, const delta_e_matrix_labels &labels) {
  const auto &theme = s::gui::current_theme();
  s::gui::field("delta_e_matrix", [&] {
    constexpr float max_box = 220.0f; // fits inside user_area even with scrollbar so layout never flickers
    const float avail_w = std::max(1.0f, std::floor(ImGui::GetContentRegionAvail().x));
    const float box_px = std::min(avail_w, max_box);
    const auto cv = s::gui::make_canvas("##de_matrix", ImVec2{box_px, box_px});
    if (n == 0 || matrix.size() != n * n || (!order.empty() && order.size() != n) ||
        (!ids.empty() && ids.size() != n)) {
      cv.draw->AddText(cv.origin, theme.mid_u32, "(empty)");
      return;
    }

    const auto index_at = [&](std::size_t k) noexcept { return order.empty() ? k : order[k]; };
    const auto id_of = [&](std::size_t idx) noexcept { return ids.empty() ? static_cast<int>(idx) : ids[idx]; };

    float max_de = 0.25f;
    for (float v : matrix)
      max_de = std::max(max_de, v);

    const float nf = static_cast<float>(n);
    const float label_gap = s::gui::current_spacing().micro;
    const float pad_l_full = std::ceil(ImGui::CalcTextSize(std::format("{}31", labels.prefix).c_str()).x + label_gap);
    const float pad_t_full = std::ceil(ImGui::GetTextLineHeight() + label_gap);
    const bool show_labels = std::floor((box_px - std::max(pad_l_full, pad_t_full)) / nf) >= ImGui::GetTextLineHeight();
    const float pad_l = show_labels ? pad_l_full : 0.0f;
    const float pad_t = show_labels ? pad_t_full : 0.0f;
    const float cell_px = std::max(1.0f, std::floor((box_px - std::max(pad_l, pad_t)) / nf));
    const ImVec2 mat_pos{cv.origin.x + pad_l, cv.origin.y + pad_t};

    for (std::size_t r = 0; r < n; ++r) {
      const std::size_t ir = index_at(r);
      if (show_labels) {
        const int id_r = id_of(ir);
        const float offset_r = static_cast<float>(r) * cell_px;
        cv.draw->AddText(ImVec2{cv.origin.x, mat_pos.y + offset_r + label_gap}, theme.mid_u32,
                         std::format("{}{}", labels.prefix, id_r).c_str());
        cv.draw->AddText(ImVec2{mat_pos.x + offset_r + label_gap, cv.origin.y}, theme.mid_u32,
                         std::format("{}", id_r).c_str());
      }
      for (std::size_t c = 0; c < n; ++c) {
        const std::size_t ic = index_at(c);
        const float de = matrix[ir * n + ic];
        const float x0 = mat_pos.x + static_cast<float>(c) * cell_px;
        const float y0 = mat_pos.y + static_cast<float>(r) * cell_px;
        if (de < 0.0f) {
          cv.draw->AddRect(ImVec2{x0, y0}, ImVec2{x0 + cell_px, y0 + cell_px}, theme.low_u32);
        } else {
          const float norm = std::clamp(de / max_de, 0.0f, 1.0f);
          const float l = 0.22f + 0.68f * norm;
          cv.draw->AddRectFilled(ImVec2{x0, y0}, ImVec2{x0 + cell_px, y0 + cell_px},
                                 to_u32(coloror::srgb8_from_oklab({l, 0.0f, 0.0f})));
          if (ir == ic && cell_px >= 4.0f) {
            cv.draw->AddCircleFilled(ImVec2{x0 + 0.5f * cell_px, y0 + 0.5f * cell_px}, std::max(1.5f, cell_px * 0.14f),
                                     theme.contrast_u32(l));
          }
        }
      }
    }

    if (cv.hovered) {
      const ImVec2 mouse = ImGui::GetIO().MousePos;
      const int hr = static_cast<int>(std::floor((mouse.y - mat_pos.y) / cell_px));
      const int hc = static_cast<int>(std::floor((mouse.x - mat_pos.x) / cell_px));
      if (hr >= 0 && hr < static_cast<int>(n) && hc >= 0 && hc < static_cast<int>(n)) {
        const std::size_t ur = index_at(static_cast<std::size_t>(hr));
        const std::size_t uc = index_at(static_cast<std::size_t>(hc));
        const float x0 = mat_pos.x + static_cast<float>(hc) * cell_px;
        const float y0 = mat_pos.y + static_cast<float>(hr) * cell_px;
        cv.draw->AddRect(ImVec2{x0, y0}, ImVec2{x0 + cell_px, y0 + cell_px}, theme.high_u32, 0.0f, 0, 1.5f);
        const float de = matrix[ur * n + uc];
        const int id_r = id_of(ur);
        const int id_c = id_of(uc);
        const std::string val = de < 0.0f ? std::string{"-"} : s::gui::fmt_float(de, 1, 4);
        s::gui::tooltip("delta_e_matrix", TOOLTIP_WIDTH_COMPACT, [&] {
          if (ur == uc) {
            s::gui::text(labels.single, std::format("{}{}", labels.prefix, id_r));
            s::gui::number(labels.diag, val);
          } else {
            s::gui::text(labels.pair, std::format("{}{} vs {}{}", labels.prefix, id_r, labels.prefix, id_c));
            s::gui::number(labels.off, val);
          }
        });
      }
    }
  });
}

void draw_sample_grid(demo_state &state, const char *id, std::span<const coloror::sample> samples, float swatch_px,
                      int per_row, int team_index, bool achromatic, bool show_tags) {
  const int n = static_cast<int>(samples.size());
  const int cols = std::min(per_row, std::max(1, n));
  const int rows = std::max(1, (n + per_row - 1) / per_row);
  const auto cv =
      s::gui::make_canvas(id, ImVec2{static_cast<float>(cols) * swatch_px, static_cast<float>(rows) * swatch_px});
  const auto &theme = s::gui::current_theme();

  for (int i = 0; i < n; ++i) {
    const auto &p = samples[static_cast<std::size_t>(i)];
    const int col = i % per_row;
    const int row = i / per_row;
    const float x0 = cv.origin.x + static_cast<float>(col) * swatch_px;
    const float y0 = cv.origin.y + static_cast<float>(row) * swatch_px;
    cv.draw->AddRectFilled(ImVec2{x0, y0}, ImVec2{x0 + swatch_px, y0 + swatch_px}, to_u32(p.srgb8));
    if (show_tags) {
      s::gui::draw_text_centered(cv.draw, ImVec2{x0 + 0.5f * swatch_px, y0 + 0.5f * swatch_px},
                                 theme.contrast_u32(p.oklab.l), std::format("p{}", i));
    }
  }

  if (cv.hovered && n > 0) {
    const ImVec2 rel = cv.mouse_rel();
    const int hcol = std::clamp(static_cast<int>(rel.x / swatch_px), 0, cols - 1);
    const int hrow = std::clamp(static_cast<int>(rel.y / swatch_px), 0, rows - 1);
    const int hidx = hrow * per_row + hcol;
    if (hidx >= 0 && hidx < n) {
      const float hx0 = cv.origin.x + static_cast<float>(hcol) * swatch_px;
      const float hy0 = cv.origin.y + static_cast<float>(hrow) * swatch_px;
      handle_hovered_sample(state, cv, ImVec2{hx0, hy0}, ImVec2{hx0 + swatch_px, hy0 + swatch_px},
                            samples[static_cast<std::size_t>(hidx)], team_index, hidx, achromatic);
    }
  }
}

void draw_sorted_points(demo_state &state, std::vector<sample_point> &points, const s::gui::canvas &cv,
                        bool allow_hover, int team_index, bool achromatic) {
  const auto &theme = s::gui::current_theme();
  std::ranges::stable_sort(points, [](const sample_point &pa, const sample_point &pb) { return pa.depth < pb.depth; });

  for (const auto &pt : points) {
    const float sz = std::max(2.0f, 2.0f * pt.half_sz);
    s::gui::draw_square_centered(cv.draw, ImVec2{pt.x, pt.y}, sz, pt.color);
    if (pt.marker && pt.src)
      s::gui::draw_square_centered(cv.draw, ImVec2{pt.x, pt.y}, std::max(2.0f, 0.40f * sz),
                                   theme.contrast_u32(pt.src->oklab.l));
  }

  if (!allow_hover || !cv.hovered)
    return;
  const ImVec2 mouse = ImGui::GetIO().MousePos;
  for (auto it = points.rbegin(); it != points.rend(); ++it) {
    if (!it->src)
      continue;
    const float hit = std::max(it->half_sz, 4.0f);
    if (std::abs(mouse.x - it->x) <= hit && std::abs(mouse.y - it->y) <= hit) {
      const auto [p0, p1] = s::gui::centered_rect(ImVec2{it->x, it->y}, std::max(2.0f, 2.0f * it->half_sz));
      handle_hovered_sample(state, cv, p0, p1, *it->src, team_index, it->player_index, achromatic);
      break;
    }
  }
}

oklab_3d_frame begin_oklab_3d(const demo_state &state, s::gui::orbit_3d &orbit, const char *id) {
  auto cv = s::gui::make_canvas(id);
  orbit.auto_rotate = animating(state);
  const bool released_click = orbit.update(cv);
  orbit.advance(cv, s::gui::frame_dt(), state.app_cfg.animation_period);
  constexpr float oklab_3d_diameter = 1.028f; // max sRGB Oklab 3D diameter around l = 0.5
  const float pad = std::ceil(make_sample_metrics(state.app_cfg.sample_size).half_px);
  const ImVec2 lbl_sz = ImGui::CalcTextSize("l");
  const float avail_w = std::max(1.0f, cv.size.x - 2.0f * (pad + lbl_sz.x));
  const float avail_h = std::max(1.0f, cv.size.y - 2.0f * (pad + lbl_sz.y));
  const float scale = std::min(avail_w, avail_h) / oklab_3d_diameter;
  const auto view = orbit.view(cv, scale);
  const float axis_r = 0.5f + (pad + 1.0f) / std::max(1.0f, scale);
  draw_oklab_3d_axes(cv.draw, view, axis_r);
  const bool allow_hover = !state.app_cfg.animate && !cv.active;
  cv.clicked = released_click;
  return {cv, view, allow_hover};
}

void draw_oklab_3d_overlay(const s::gui::orbit_3d &orbit) {
  s::gui::overlay(std::format("yaw {}{}  pitch {}{}", s::gui::fmt_float(orbit.yaw, 3, 1), DEG,
                              s::gui::fmt_float(orbit.pitch, 2, 1, true), DEG));
}

//////////////////////////////////////////////////////////// hue leaves

namespace {

// sector sample placed on a hue leaf
struct leaf_entry {
  const coloror::sample *sample{}; // pointer into sector::samples
  int player_index{-1};            // index in team::players or -1
};

// candidate samples of one sector plotted in a hue leaf
using hue_leaf = std::vector<leaf_entry>;

// lazily cached hue leaves shared between sectors and mode_team tabs
struct hue_leaves_cache {
  std::uint64_t cached_mode_team_rev{0}; // mode_team revision matching cached leaves
  std::vector<hue_leaf> leaves;          // samples per sector, parallel to sectors
  std::vector<sample_point> points;      // scratch buffer for depth-sorted leaf rendering
};

// records each sector sample and its team player index when mode_team changes
void ensure_hue_leaves(const demo_state &state, hue_leaves_cache &cache) {
  if (cache.cached_mode_team_rev == state.mode_team_rev)
    return;
  cache.cached_mode_team_rev = state.mode_team_rev;
  cache.leaves.clear();
  if (state.sectors.empty())
    return;

  cache.leaves.resize(state.sectors.size());
  for (std::size_t idx = 0; idx < state.sectors.size(); ++idx) {
    const auto &sec = state.sectors[idx];
    const coloror::team *tm = idx < state.mode_team.size() ? &state.mode_team[idx] : nullptr;
    auto &leaf = cache.leaves[idx];
    leaf.reserve(sec.samples.size());

    const auto find_player_index = [tm](const coloror::grid_coord &coord) {
      if (!tm)
        return -1;
      for (std::size_t pi = 0; pi < tm->players.size(); ++pi) {
        if (tm->players[pi].coord == coord)
          return static_cast<int>(pi);
      }
      return -1;
    };

    for (const auto &s : sec.samples)
      leaf.push_back({&s, find_player_index(s.coord)});
  }
}

// draws one sector on the fixed sRGB (chroma x lightness) frame
void draw_hue_leaf(demo_state &state, const hue_leaf &leaf, std::vector<sample_point> &points, int push_id,
                   int team_index, const std::string &header, float plot_w, float plot_h, const sample_metrics &sm,
                   float tile_w, bool show_players, bool achromatic = false) {
  ImGui::PushID(push_id);
  const auto cv = s::gui::make_canvas("##leaf", ImVec2{tile_w, plot_h});

  // c = 0 and l = 0 axes; the frame spans SRGB_OKLAB_CHROMA_MAX by lightness 1
  const float pad = std::ceil(sm.half_px);
  const s::gui::plot pl = s::gui::make_plot(cv, ImVec2{plot_w, plot_h}, "c", "l", {0.0f, 0.0f}, pad);

  points.clear();
  points.reserve(leaf.size());
  for (const auto &entry : leaf) {
    const auto *s = entry.sample;
    const bool sel = show_players && entry.player_index >= 0;
    const ImVec2 p = cl_to_screen(pl, s->oklch);
    points.push_back(
        {sel ? 1.0f : 0.0f, p.x, p.y, sm.half_px, to_u32(s->srgb8), s, sel ? entry.player_index : -1, sel});
  }
  draw_sorted_points(state, points, pl.cv, true, team_index, achromatic);

  const ImVec2 hsz = ImGui::CalcTextSize(header.c_str());
  cv.draw->AddText(ImVec2{std::floor(cv.origin.x + tile_w - hsz.x), cv.origin.y}, s::gui::current_theme().low_u32,
                   header.c_str());

  ImGui::PopID();
}

} // namespace

void draw_hue_leaves_tile(demo_state &state, bool show_players) {
  static hue_leaves_cache cache{};
  ensure_hue_leaves(state, cache);

  s::gui::tile("hue_leaves", [&] {
    if (cache.leaves.empty()) {
      ImGui::TextUnformatted(show_players ? "no active teams" : "no active sectors");
      return;
    }

    const float avail_w = ImGui::GetContentRegionAvail().x;
    const float avail_h = ImGui::GetContentRegionAvail().y;
    const auto sm = make_sample_metrics(state.app_cfg.sample_size);
    const float pad = std::ceil(sm.half_px);
    const ImVec2 plot_sz =
        s::gui::fit_plot(ImVec2{avail_w, avail_h}, coloror::SRGB_OKLAB_CHROMA_MAX, 1.0f, "c", "l", {0.0f, 0.0f}, pad);
    const float plot_w = plot_sz.x;
    const float plot_h = plot_sz.y;
    const float degree_w = ImGui::CalcTextSize(std::format("s31 64/999 (359+180){}", DEG).c_str()).x;
    const float achromatic_w = ImGui::CalcTextSize("s31 64/999 (achromatic)").x;
    float header_w = std::max(degree_w, achromatic_w);

    const std::vector<std::size_t> order = chromatic_order(state.sectors);
    std::vector<std::string> headers;
    headers.reserve(order.size());
    for (std::size_t idx : order) {
      const auto &sec = state.sectors[idx];
      const std::size_t num = (show_players && idx < state.mode_team.size()) ? state.mode_team[idx].players.size()
                                                                             : static_cast<std::size_t>(sec.count);
      const std::size_t denom = show_players ? static_cast<std::size_t>(sec.count) : sec.samples.size();
      if (sec.achromatic) {
        headers.push_back(std::format("{}{} {}/{} (achromatic)", show_players ? 't' : 's', sec.index, num, denom));
      } else {
        const int begin_deg = hue_deg_int(sec.hue_begin);
        const int width_deg = static_cast<int>(std::lround(coloror::hue_degrees(sec.hue_width)));
        headers.push_back(std::format("{}{} {}/{} ({}+{}){}", show_players ? 't' : 's', sec.index, num, denom,
                                      begin_deg, width_deg, DEG));
      }
      header_w = std::max(header_w, ImGui::CalcTextSize(headers.back().c_str()).x);
    }

    const float l_label_w = ImGui::CalcTextSize("l").x;
    const float tile_w = std::max(plot_w, l_label_w + s::gui::current_spacing().item + header_w);
    const float leaf_gap_x = s::gui::current_spacing().edge;

    float cursor_x = 0.0f;
    for (std::size_t k = 0; k < order.size(); ++k) {
      const std::size_t idx = order[k];
      const auto &sec = state.sectors[idx];
      const auto &leaf = cache.leaves[idx];
      if (k > 0) {
        if (cursor_x + leaf_gap_x + tile_w <= avail_w) {
          ImGui::SameLine(0.0f, leaf_gap_x);
          cursor_x += leaf_gap_x;
        } else {
          s::gui::gap();
          cursor_x = 0.0f;
        }
      }
      draw_hue_leaf(state, leaf, cache.points, sec.index, show_players ? sec.index : -1, headers[k], plot_w, plot_h, sm,
                    tile_w, show_players, sec.achromatic);
      cursor_x += tile_w;
    }
  });
}

//////////////////////////////////////////////////////////// state

void update_state(demo_state &state) {
  if (state.grid_dirty) {
    state.grid = coloror::grid{state.grid_cfg};
    state.grid_dirty = false;
    ++state.grid_rev;
    state.mode_ffa_dirty = true;
    state.sectors_dirty = true;
  }
  if (state.mode_ffa_dirty) {
    state.mode_ffa = coloror::mode_ffa{state.grid, state.ffa_count, state.mode_ffa_cfg};
    state.mode_ffa_dirty = false;
    ++state.mode_ffa_rev;
  }
  if (state.sectors_dirty) {
    const std::size_t active_n = active_sector_count(state);
    std::vector<coloror::sector_spec> specs;
    specs.reserve(active_n);
    for (std::size_t i = 0; i < active_n; ++i) {
      if (state.sector_counts[i] > 0 && state.sector_pinned[i]) {
        // defensively deduplicate pinned degrees so sectors never throws
        nudge_duplicate_hue(state, i, i, 1, true);
        specs.emplace_back(state.sector_counts[i], static_cast<float>(state.sector_hues[i]) / 360.0f);
      } else {
        specs.emplace_back(state.sector_counts[i]);
      }
    }
    state.sectors = coloror::sectors{state.grid, specs, state.sectors_cfg};
    state.sectors_dirty = false;
    state.mode_team_dirty = true;
  }
  if (state.mode_team_dirty) {
    state.mode_team = coloror::mode_team{state.sectors, state.mode_team_cfg};
    state.mode_team_dirty = false;
    ++state.mode_team_rev;
  }
}

} // namespace demo
