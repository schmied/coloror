// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <vector>

#include "demo.h"

namespace demo {
namespace {

//////////////////////////////////////////////////////////// state and caches

constexpr int CHROMA_BINS = 16;              // histogram bins along OkLCh chroma
constexpr int HUE_BINS = 24;                 // histogram bins along OkLCh hue
constexpr std::uint8_t FILTERED_ALPHA = 180; // alpha for filtered in-gamut grid samples

// per-bin gamut count, valid count, and max quant_delta_e for one slice axis
struct slice_profile {
  std::vector<int> gamut;   // in-gamut sample count per bin
  std::vector<int> valid;   // valid sample count per bin
  std::vector<float> quant; // max quant_delta_e per bin
};

// persistent local state and caches owned by the grid tab
struct grid_tab_state {
  std::uint64_t cached_grid_rev{0};                      // grid revision matching cached profiles
  int slice_l{10};                                       // selected grid lightness slice index
  float slice_c{0.12f};                                  // selected grid chroma slab value
  float slice_h{0.08f};                                  // selected grid hue slab turn
  float phase_l{0.5f};                                   // ping-pong phase in [0, 2) for lightness_slice
  float phase_c{0.12f / coloror::SRGB_OKLAB_CHROMA_MAX}; // ping-pong phase in [0, 2) for chroma_slice
  bool hold_l{false};                                    // pauses lightness_slice animation while hovered or dragged
  bool hold_c{false};                                    // pauses chroma_slice animation while hovered or dragged
  bool hold_h{false};                                    // pauses hue_slice animation while hovered or dragged
  s::gui::orbit_3d orbit{};                              // 3D grid view orbit camera state
  slice_profile l_profile{};                             // per-lightness-slice sample histogram
  slice_profile c_profile{};                             // per-chroma-bin sample histogram
  slice_profile h_profile{};                             // per-hue-bin sample histogram
  std::vector<sample_point> points;                      // scratch buffer for depth-sorted 3D and 2D projections
};

// rebuilds per-slice and per-bin sample histograms when the grid revision changes
void ensure_grid_profile(const demo_state &state, grid_tab_state &st) {
  if (st.cached_grid_rev == state.grid_rev)
    return;
  st.cached_grid_rev = state.grid_rev;

  const int ls = state.grid.lightness_size();
  const int as = state.grid.a_size();
  const int bs = state.grid.b_size();
  const auto reset_profile = [](slice_profile &p, std::size_t n) {
    p.gamut.assign(n, 0);
    p.valid.assign(n, 0);
    p.quant.assign(n, 0.0f);
  };
  reset_profile(st.l_profile, static_cast<std::size_t>(std::max(0, ls)));
  reset_profile(st.c_profile, static_cast<std::size_t>(CHROMA_BINS));
  reset_profile(st.h_profile, static_cast<std::size_t>(HUE_BINS));

  if (ls <= 0) {
    st.slice_l = 0;
    return;
  }
  st.slice_l = std::clamp(st.slice_l, 0, ls - 1);

  const auto accum = [](slice_profile &p, std::size_t idx, const coloror::sample &s) {
    ++p.gamut[idx];
    p.quant[idx] = std::max(p.quant[idx], s.quant_delta_e);
    if (s.valid)
      ++p.valid[idx];
  };

  for (int l = 0; l < ls; ++l) {
    const auto ul = static_cast<std::size_t>(l);
    for (int b = 0; b < bs; ++b) {
      for (int a = 0; a < as; ++a) {
        const auto &s = state.grid(l, a, b);
        if (!s.in_srgb_gamut)
          continue;
        accum(st.l_profile, ul, s);
        const std::size_t cb = static_cast<std::size_t>(
            std::clamp(static_cast<int>((s.oklch.c / coloror::SRGB_OKLAB_CHROMA_MAX) * static_cast<float>(CHROMA_BINS)),
                       0, CHROMA_BINS - 1));
        accum(st.c_profile, cb, s);
        if (s.oklch.c >= coloror::ACHROMATIC_EPSILON) {
          const std::size_t hb = static_cast<std::size_t>(std::clamp(
              static_cast<int>(coloror::wrap_hue(s.oklch.h) * static_cast<float>(HUE_BINS)), 0, HUE_BINS - 1));
          accum(st.h_profile, hb, s);
        }
      }
    }
  }
}

//////////////////////////////////////////////////////////// sample views

// visits every in-gamut grid sample visible under the current show_filtered toggle
void for_each_visible_grid_sample(const demo_state &state, auto &&fn) {
  const auto &g = state.grid;
  const int ls = g.lightness_size();
  const int as = g.a_size();
  const int bs = g.b_size();
  for (int l = 0; l < ls; ++l) {
    for (int b = 0; b < bs; ++b) {
      for (int a = 0; a < as; ++a) {
        const auto &s = g(l, a, b);
        if (s.in_srgb_gamut && (s.valid || state.app_cfg.show_filtered))
          fn(s);
      }
    }
  }
}

// packs a visible grid sample into a depth-sorted sample_point at screen position pos
[[nodiscard]] sample_point make_grid_point(const sample_metrics &sm, const coloror::sample &s, float depth,
                                           ImVec2 pos) noexcept {
  return {depth, pos.x, pos.y, s.valid ? sm.half_px : sm.half_dot, to_u32(s.srgb8, s.valid ? 255 : FILTERED_ALPHA), &s};
}

// draws the selected grid lightness slice on the fixed sRGB Oklab (a x b) frame
void draw_grid_lightness_slice_tile(demo_state &state, grid_tab_state &st) {
  const auto &g = state.grid;
  const int ls = g.lightness_size();
  const int as = g.a_size();
  const int bs = g.b_size();

  s::gui::tile("lightness_slice (a x b)", [&] {
    if (ls <= 0 || as <= 0 || bs <= 0) {
      ImGui::TextUnformatted("(empty)");
      return;
    }

    const int l = std::clamp(st.slice_l, 0, ls - 1);

    // a and b span the sRGB Oklab cube so delta_e_step cannot move the axes
    const auto sm = make_sample_metrics(state.app_cfg.sample_size);
    const auto pl = s::gui::make_fitted_plot("##grid_slice", OKLAB_A_SPAN, OKLAB_B_SPAN, "a", "b", OKLAB_AB_ORIGIN,
                                             std::ceil(sm.half_px));

    st.points.clear();
    for (int b = 0; b < bs; ++b) {
      for (int a = 0; a < as; ++a) {
        const auto &s = g(l, a, b);
        if (!s.in_srgb_gamut || (!s.valid && !state.app_cfg.show_filtered))
          continue;
        st.points.push_back(make_grid_point(sm, s, s.valid ? 1.0f : 0.0f, ab_to_screen(pl, s.oklab)));
      }
    }

    draw_sorted_points(state, st.points, pl.cv, !state.app_cfg.animate);
    s::gui::overlay(std::format("lightness {}  ({}/{})", s::gui::fmt_float(g.lightness_at(l), 1, 3),
                                s::gui::fmt_int(l, 2), ls - 1));
  });
}

// draws all visible grid samples in an orbiting 3D Oklab view
void draw_grid_3d_tile(demo_state &state, grid_tab_state &st) {
  const auto &g = state.grid;

  s::gui::tile("grid_3d (oklab)", [&] {
    if (g.empty()) {
      ImGui::TextUnformatted("(empty)");
      return;
    }

    const auto f = begin_oklab_3d(state, st.orbit, "##grid_3d");
    const auto sm = make_sample_metrics(state.app_cfg.sample_size);

    st.points.clear();
    for_each_visible_grid_sample(state, [&](const coloror::sample &s) {
      const auto p = f.project(s.oklab);
      st.points.push_back(make_grid_point(sm, s, p.depth, ImVec2{p.x, p.y}));
    });

    draw_sorted_points(state, st.points, f.cv, f.allow_hover);
    draw_oklab_3d_overlay(st.orbit);
  });
}

// draws grid samples within one step of the selected chroma as (hue x lightness)
void draw_grid_chroma_slice_tile(demo_state &state, grid_tab_state &st) {
  const auto &g = state.grid;

  s::gui::tile("chroma_slice (hue x lightness)", [&] {
    if (g.empty()) {
      ImGui::TextUnformatted("(empty)");
      return;
    }

    const float step = g.config().delta_e_step;
    const float half_slab = 0.5f * step;
    const auto sm = make_sample_metrics(state.app_cfg.sample_size);
    const auto pl =
        s::gui::make_fitted_plot("##grid_chroma_slice", 1.0f, 1.0f, "h", "l", {0.0f, 0.0f}, std::ceil(sm.half_px));

    st.points.clear();
    for_each_visible_grid_sample(state, [&](const coloror::sample &s) {
      const float dc = std::abs(s.oklch.c - st.slice_c);
      if (dc > half_slab)
        return;
      st.points.push_back(make_grid_point(sm, s, (s.valid ? 1.0f : 0.0f) - dc, hl_to_screen(pl, s.oklch)));
    });

    draw_sorted_points(state, st.points, pl.cv, !state.app_cfg.animate);
    s::gui::overlay(std::format("chroma {}", s::gui::fmt_float(st.slice_c, 1, 3)));
  });
}

// draws grid samples within one step of the selected hue plane as (chroma x lightness)
void draw_grid_hue_slice_tile(demo_state &state, grid_tab_state &st) {
  const auto &g = state.grid;

  s::gui::tile("hue_slice (chroma x lightness)", [&] {
    if (g.empty()) {
      ImGui::TextUnformatted("(empty)");
      return;
    }

    const float step = g.config().delta_e_step;
    const float half_slab = 0.5f * step;
    const float angle = TWO_PI * st.slice_h;
    const float ux = std::cos(angle);
    const float uy = std::sin(angle);
    const auto sm = make_sample_metrics(state.app_cfg.sample_size);
    const auto pl = s::gui::make_fitted_plot("##grid_hue_slice", coloror::SRGB_OKLAB_CHROMA_MAX, 1.0f, "c", "l",
                                             {0.0f, 0.0f}, std::ceil(sm.half_px));

    st.points.clear();
    for_each_visible_grid_sample(state, [&](const coloror::sample &s) {
      const float proj_c = s.oklab.a * ux + s.oklab.b * uy;
      const float perp = std::abs(s.oklab.a * uy - s.oklab.b * ux);
      if (proj_c < 0.0f || perp > half_slab)
        return;
      st.points.push_back(make_grid_point(sm, s, (s.valid ? 1.0f : 0.0f) - perp, cl_to_screen(pl, s.oklch)));
    });

    draw_sorted_points(state, st.points, pl.cv, !state.app_cfg.animate);
    s::gui::overlay(std::format("hue {}", fmt_hue(st.slice_h, 3)));
  });
}

//////////////////////////////////////////////////////////// profile charts

// draws sample count and quant_delta_e bar charts for a slice profile and returns true if hovered
bool draw_slice_profile_charts(const demo_state &state, const slice_profile &prof, int sel_bin, const char *id_samples,
                               const char *id_quant, const char *x_label, const char *tip_name, auto &&on_click,
                               auto &&tip_header_fn) {
  const int n_bins = static_cast<int>(prof.gamut.size());
  const auto &theme = s::gui::current_theme();
  if (n_bins <= 0)
    return false;

  bool hovered_any = false;

  int max_count = 1;
  for (int cnt : prof.gamut)
    max_count = std::max(max_count, cnt);

  const float threshold = state.grid.config().quant_delta_e_limit();
  float max_quant = std::max(threshold * 1.25f, 1e-4f);
  for (float q : prof.quant)
    max_quant = std::max(max_quant, q);

  const auto draw_bar_field = [&](const char *name, const char *id, const char *y_label, float ref_norm,
                                  auto &&draw_bin_fn) {
    s::gui::field(name, [&] {
      constexpr float field_h = 56.0f; // bar chart field height including selection tick
      const float chart_w = std::max(1.0f, std::floor(ImGui::GetContentRegionAvail().x));
      const float chart_h = field_h - 5.0f;
      const auto cv = s::gui::make_canvas(id, ImVec2{chart_w, field_h});
      const auto pl = s::gui::make_plot(cv, ImVec2{chart_w, chart_h}, x_label, y_label);
      const float bar_w = pl.size.x / static_cast<float>(n_bins);
      const float base_y = pl.origin.y + pl.size.y;

      if (ref_norm > 0.0f) {
        const float ty = std::floor(base_y - ref_norm * pl.size.y);
        cv.draw->AddLine(ImVec2{pl.origin.x, ty}, ImVec2{pl.origin.x + pl.size.x, ty}, theme.low_u32, 1.0f);
      }

      for (int bin = 0; bin < n_bins; ++bin) {
        const float x0 = pl.origin.x + static_cast<float>(bin) * bar_w + 1.0f;
        const float x1 = std::min(pl.origin.x + pl.size.x,
                                  std::max(x0 + 1.0f, pl.origin.x + static_cast<float>(bin + 1) * bar_w - 1.0f));
        const bool sel = (bin == sel_bin);
        draw_bin_fn(cv.draw, static_cast<std::size_t>(bin), x0, x1, base_y, pl.size.y, sel);
        if (sel) {
          const float mx = 0.5f * (x0 + x1);
          cv.draw->AddLine(ImVec2{mx, cv.origin.y + chart_h + 1.0f}, ImVec2{mx, cv.origin.y + chart_h + 4.0f},
                           theme.high_u32, 2.0f);
        }
      }

      if (cv.hovered) {
        hovered_any = true;
        const int hb = std::clamp(static_cast<int>(pl.mouse_uv().x * static_cast<float>(n_bins)), 0, n_bins - 1);
        if (cv.clicked)
          on_click(hb);
        const auto ub = static_cast<std::size_t>(hb);
        s::gui::tooltip(tip_name, TOOLTIP_WIDTH_COMPACT, [&] {
          tip_header_fn(hb);
          s::gui::number("valid_count", s::gui::fmt_int(prof.valid[ub], 4));
          s::gui::number("in_srgb_gamut_count", s::gui::fmt_int(prof.gamut[ub], 4));
          s::gui::number("quant_delta_e", s::gui::fmt_float(prof.quant[ub], 1, 5));
        });
      }
    });
  };

  draw_bar_field("samples_per_slice", id_samples, "n", -1.0f,
                 [&](ImDrawList *draw, std::size_t ub, float x0, float x1, float base_y, float bar_max_h, bool sel) {
                   const float hg = (static_cast<float>(prof.gamut[ub]) / static_cast<float>(max_count)) * bar_max_h;
                   const float hv = (static_cast<float>(prof.valid[ub]) / static_cast<float>(max_count)) * bar_max_h;
                   if (hg > 0.0f)
                     draw->AddRectFilled(ImVec2{x0, base_y - hg}, ImVec2{x1, base_y}, theme.low_u32);
                   if (hv > 0.0f)
                     draw->AddRectFilled(ImVec2{x0, base_y - hv}, ImVec2{x1, base_y},
                                         sel ? theme.high_u32 : theme.mid_u32);
                 });

  const float quant_ref = threshold > 0.0f ? threshold / max_quant : -1.0f;
  draw_bar_field("quant_delta_e", id_quant, "dE", quant_ref,
                 [&](ImDrawList *draw, std::size_t ub, float x0, float x1, float base_y, float bar_max_h, bool sel) {
                   const float hq = (prof.quant[ub] / max_quant) * bar_max_h;
                   if (hq > 0.0f) {
                     const bool over = threshold > 0.0f && prof.quant[ub] > threshold;
                     draw->AddRectFilled(ImVec2{x0, base_y - hq}, ImVec2{x1, base_y},
                                         sel ? theme.high_u32 : (over ? theme.mid_u32 : theme.low_u32));
                   }
                 });
  return hovered_any;
}

} // namespace

//////////////////////////////////////////////////////////// tab

void draw_grid_tab(demo_state &state) {
  static grid_tab_state st{};

  s::gui::tab(
      "grid",
      [&] {
        ensure_grid_profile(state, st);
        const int ls = state.grid.lightness_size();
        if (animating(state)) {
          const float dt = s::gui::frame_dt();
          const float period = state.app_cfg.animation_period;
          if (!st.hold_l && ls > 1) {
            const float t = s::gui::advance_ping_pong(st.phase_l, dt, period);
            st.slice_l = std::clamp(static_cast<int>(std::lround(t * static_cast<float>(ls - 1))), 0, ls - 1);
          }
          if (!st.hold_c)
            st.slice_c = s::gui::advance_ping_pong(st.phase_c, dt, period) * coloror::SRGB_OKLAB_CHROMA_MAX;
          if (!st.hold_h)
            s::gui::advance_cycle(st.slice_h, dt, period);
        }
        st.hold_l = false;
        st.hold_c = false;
        st.hold_h = false;

        s::gui::tile("grid", [&] {
          s::gui::number("lightness_size", s::gui::fmt_int(ls, 2));
          s::gui::number("a_size", s::gui::fmt_int(state.grid.a_size(), 2));
          s::gui::number("b_size", s::gui::fmt_int(state.grid.b_size(), 2));
          s::gui::number("valid_count", s::gui::fmt_int(state.grid.valid_count(), 5));
          s::gui::number("in_srgb_gamut_count", s::gui::fmt_int(state.grid.in_srgb_gamut_count(), 5));
          s::gui::number("sample_count", s::gui::fmt_int(state.grid.size(), 5));
          s::gui::number("delta_e_step", s::gui::fmt_float(state.grid.config().delta_e_step, 1, 3));
          s::gui::number("max_quant_delta_e", s::gui::fmt_float(state.grid.max_quant_delta_e(), 1, 5));
        });

        draw_grid_config_tile(state);

        s::gui::tile("lightness_slice", [&] {
          const int max_l = std::max(0, ls - 1);
          st.slice_l = std::clamp(st.slice_l, 0, max_l);
          ImGui::BeginDisabled(ls <= 1);
          const bool changed = s::gui::slider("lightness", st.slice_l, 0, max_l, [&](int v) {
            return ls <= 0 ? std::string{"empty"}
                           : std::format("{}  (l={})", v, s::gui::fmt_float(state.grid.lightness_at(v), 1, 3));
          });
          if (changed)
            st.phase_l = max_l > 0 ? static_cast<float>(st.slice_l) / static_cast<float>(max_l) : 0.0f;
          st.hold_l |= ImGui::IsItemActive() || ImGui::IsItemHovered();
          ImGui::EndDisabled();
          st.hold_l |= draw_slice_profile_charts(
              state, st.l_profile, st.slice_l, "##grid_l_samples", "##grid_l_quant", "l", "lightness_slice",
              [&](int bin) {
                st.slice_l = bin;
                st.phase_l = max_l > 0 ? static_cast<float>(st.slice_l) / static_cast<float>(max_l) : 0.0f;
              },
              [&](int bin) {
                s::gui::number("slice", s::gui::fmt_int(bin, 2));
                s::gui::number("lightness", s::gui::fmt_float(state.grid.lightness_at(bin), 1, 3));
              });
        });

        s::gui::tile("chroma_slice", [&] {
          if (s::gui::slider("chroma", st.slice_c, 0.0f, coloror::SRGB_OKLAB_CHROMA_MAX, "%.3f"))
            st.phase_c = st.slice_c / coloror::SRGB_OKLAB_CHROMA_MAX;
          st.hold_c |= ImGui::IsItemActive() || ImGui::IsItemHovered();
          const int sel_c = std::clamp(
              static_cast<int>((st.slice_c / coloror::SRGB_OKLAB_CHROMA_MAX) * static_cast<float>(CHROMA_BINS)), 0,
              CHROMA_BINS - 1);
          st.hold_c |= draw_slice_profile_charts(
              state, st.c_profile, sel_c, "##grid_c_samples", "##grid_c_quant", "c", "chroma_slice",
              [&](int bin) {
                st.slice_c = ((static_cast<float>(bin) + 0.5f) / static_cast<float>(CHROMA_BINS)) *
                             coloror::SRGB_OKLAB_CHROMA_MAX;
                st.phase_c = st.slice_c / coloror::SRGB_OKLAB_CHROMA_MAX;
              },
              [](int bin) {
                const float c_lo =
                    (static_cast<float>(bin) / static_cast<float>(CHROMA_BINS)) * coloror::SRGB_OKLAB_CHROMA_MAX;
                const float c_hi =
                    (static_cast<float>(bin + 1) / static_cast<float>(CHROMA_BINS)) * coloror::SRGB_OKLAB_CHROMA_MAX;
                s::gui::text("range",
                             std::format("{} - {}", s::gui::fmt_float(c_lo, 1, 3), s::gui::fmt_float(c_hi, 1, 3)));
              });
        });

        s::gui::tile("hue_slice", [&] {
          draw_hue_slider("hue", st.slice_h);
          st.hold_h |= ImGui::IsItemActive() || ImGui::IsItemHovered();
          const int sel_h = std::clamp(static_cast<int>(coloror::wrap_hue(st.slice_h) * static_cast<float>(HUE_BINS)),
                                       0, HUE_BINS - 1);
          st.hold_h |= draw_slice_profile_charts(
              state, st.h_profile, sel_h, "##grid_h_samples", "##grid_h_quant", "h", "hue_slice",
              [&](int bin) { st.slice_h = (static_cast<float>(bin) + 0.5f) / static_cast<float>(HUE_BINS); },
              [](int bin) {
                const float h_mid = (static_cast<float>(bin) + 0.5f) / static_cast<float>(HUE_BINS);
                draw_hue_field("hue", h_mid, 3);
              });
        });
      },
      [&] {
        s::gui::vstack(
            [&] {
              s::gui::hstack([&] { draw_grid_3d_tile(state, st); }, [&] { draw_grid_lightness_slice_tile(state, st); });
            },
            [&] {
              s::gui::hstack([&] { draw_grid_chroma_slice_tile(state, st); },
                             [&] { draw_grid_hue_slice_tile(state, st); });
            });
      });
}

} // namespace demo
