// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <utility>

#include "demo.h"

namespace demo {
namespace {

//////////////////////////////////////////////////////////// hue arcs

// returns mean Oklab color of a sector's samples, or a neutral/hue-centered fallback when empty
[[nodiscard]] coloror::oklab sector_centroid(const coloror::sector &sec) noexcept {
  if (sec.samples.empty())
    return sec.achromatic ? coloror::oklab{0.55f, 0.0f, 0.0f}
                          : coloror::oklab_from_oklch({0.72f, 0.14f, sec.hue_center()});
  double sum_l = 0.0;
  double sum_a = 0.0;
  double sum_b = 0.0;
  for (const auto &s : sec.samples) {
    sum_l += static_cast<double>(s.oklab.l);
    sum_a += static_cast<double>(s.oklab.a);
    sum_b += static_cast<double>(s.oklab.b);
  }
  const double inv_n = 1.0 / static_cast<double>(sec.samples.size());
  return {static_cast<float>(sum_l * inv_n), static_cast<float>(sum_a * inv_n), static_cast<float>(sum_b * inv_n)};
}

// draws the hue wheel with sector arcs, labels, achromatic center, and hover tooltips
void draw_hue_arcs_tile(const coloror::sectors &sectors) {
  const auto &theme = s::gui::current_theme();
  s::gui::tile("hue_arcs", [&] {
    const auto cv = s::gui::make_square_canvas("##hue_arcs");
    const float wheel_box = cv.size.x;
    const float r_max = 0.5f * wheel_box;
    const ImVec2 lsz = ImGui::CalcTextSize("s31");
    const float label_half = 0.5f * std::hypot(lsz.x, lsz.y);
    const float r_label = std::max(1.0f, r_max - label_half);
    const float r_band_out = std::max(1.0f, r_label - label_half - s::gui::current_spacing().micro);
    const float r_band_in = r_band_out * 0.83f;
    const float r_wheel_out = r_band_out * 0.77f;
    const float r_wheel_in = r_band_out * 0.54f;
    constexpr int wheel_steps = 72;                // discrete hue ring quads around circle
    constexpr float min_arc_width = 1.0f / 360.0f; // minimum 1-degree visible arc width
    const ImVec2 center{cv.origin.x + r_max, cv.origin.y + r_max};

    const float wheel_pad =
        std::min(0.5f / static_cast<float>(wheel_steps), 0.5f / (TWO_PI * std::max(1.0f, r_wheel_in)));
    for (int i = 0; i < wheel_steps; ++i) {
      const float h0 = static_cast<float>(i) / static_cast<float>(wheel_steps);
      const float h1 = static_cast<float>(i + 1) / static_cast<float>(wheel_steps);
      const auto rgb = coloror::srgb8_from_oklab(coloror::oklab_from_oklch({0.72f, 0.14f, 0.5f * (h0 + h1)}));
      s::gui::draw_arc_quad(cv.draw, center, r_wheel_in, r_wheel_out, h0, h1 + wheel_pad, to_u32(rgb));
    }

    std::size_t chrom_n = sectors.size();
    while (chrom_n > 0 && sectors[chrom_n - 1].achromatic)
      --chrom_n;

    // clamp thin-arc expansion to half of each adjacent gap so inflated bands never overlap neighbors
    const auto visual_arc = [&](std::size_t idx) noexcept -> std::pair<float, float> {
      const auto &sec = sectors[idx];
      if (sec.hue_width >= min_arc_width || chrom_n == 0)
        return {sec.hue_begin, sec.hue_width};
      const float gap_prev = sectors[(idx + chrom_n - 1) % chrom_n].hue_gap_next;
      const float gap_next = sec.hue_gap_next;
      const float half_need = 0.5f * (min_arc_width - sec.hue_width);
      const float exp_l = std::min(half_need, 0.5f * std::max(0.0f, gap_prev));
      const float exp_r = std::min(half_need, 0.5f * std::max(0.0f, gap_next));
      return {coloror::wrap_hue(sec.hue_begin - exp_l), sec.hue_width + exp_l + exp_r};
    };

    const float r_center = r_wheel_in * 0.65f;
    const coloror::sector *achrom = chrom_n < sectors.size() ? &sectors[chrom_n] : nullptr;
    for (std::size_t i = 0; i < chrom_n; ++i) {
      const auto &sec = sectors[i];
      const ImU32 band_color = to_u32(coloror::srgb8_from_oklab(sector_centroid(sec)));
      const auto [vis_b, vis_w] = visual_arc(i);
      const int segs = std::max(4, static_cast<int>(std::ceil(vis_w * 72.0f)));
      const float seg_w = vis_w / static_cast<float>(segs);
      const float band_pad = std::min(0.5f * seg_w, 0.5f / (TWO_PI * std::max(1.0f, r_band_in)));
      for (int j = 0; j < segs; ++j) {
        const float h0 = vis_b + seg_w * static_cast<float>(j);
        const float h1 = vis_b + seg_w * static_cast<float>(j + 1);
        const float pad = (j + 1 < segs || vis_w >= 1.0f) ? band_pad : 0.0f;
        s::gui::draw_arc_quad(cv.draw, center, r_band_in, r_band_out, h0, h1 + pad, band_color);
      }

      const float am = TWO_PI * sec.hue_center();
      s::gui::draw_text_centered(cv.draw, ImVec2{center.x + r_label * std::cos(am), center.y - r_label * std::sin(am)},
                                 theme.low_u32, std::format("s{}", sec.index));
    }

    if (achrom != nullptr) {
      const coloror::oklab cent = sector_centroid(*achrom);
      const coloror::srgb8 rgb = coloror::srgb8_from_oklab(cent);
      cv.draw->AddCircleFilled(center, r_center, to_u32(rgb));
      s::gui::draw_text_centered(cv.draw, center, theme.contrast_u32(display_lightness(cent, rgb)),
                                 std::format("s{}", achrom->index));
    }

    if (cv.hovered) {
      const ImVec2 mouse = ImGui::GetIO().MousePos;
      const float dx = mouse.x - center.x;
      const float dy = center.y - mouse.y;
      const float dist = std::hypot(dx, dy);
      const coloror::sector *hovered_sec = nullptr;
      if (achrom != nullptr && dist <= r_center) {
        hovered_sec = achrom;
      } else if (dist >= r_wheel_out && dist <= r_max) {
        const float mh = coloror::wrap_hue(std::atan2(dy, dx) / TWO_PI);
        // prefer true arcs before falling back to gap-clamped visual arcs
        for (std::size_t i = 0; i < chrom_n; ++i) {
          if (coloror::hue_in_arc(mh, sectors[i].hue_begin, sectors[i].hue_width)) {
            hovered_sec = &sectors[i];
            break;
          }
        }
        if (hovered_sec == nullptr) {
          for (std::size_t i = 0; i < chrom_n; ++i) {
            const auto [vis_b, vis_w] = visual_arc(i);
            if (coloror::hue_in_arc(mh, vis_b, vis_w)) {
              hovered_sec = &sectors[i];
              break;
            }
          }
        }
      }
      if (hovered_sec != nullptr) {
        s::gui::tooltip("sector", TOOLTIP_WIDTH_COMPACT, [&] {
          if (hovered_sec->samples.empty()) {
            s::gui::swatch("swatch", {}, 0.0f, "empty", &theme.warn);
          } else {
            const coloror::oklab cent = sector_centroid(*hovered_sec);
            const coloror::srgb8 rgb = coloror::srgb8_from_oklab(cent);
            const bool in_gamut = coloror::in_srgb_gamut(coloror::srgb_linear_from_oklab(cent));
            s::gui::swatch("swatch", {{to_u32(rgb)}}, 0.0f, in_gamut ? "" : "clamped", &theme.warn);
          }
          s::gui::number("index", s::gui::fmt_int(hovered_sec->index, 2));
          s::gui::number("count", s::gui::fmt_int(hovered_sec->count, 2));
          s::gui::number("samples", s::gui::fmt_int(hovered_sec->samples.size(), 4));
          s::gui::text("pinned", hovered_sec->pinned ? "true" : "false");
          if (hovered_sec->achromatic) {
            s::gui::text("achromatic", "true");
          } else {
            draw_hue_field("hue_begin", hovered_sec->hue_begin);
            draw_hue_field("hue_end", hovered_sec->hue_end());
            draw_hue_field("hue_width", hovered_sec->hue_width);
            draw_hue_field("hue_gap_next", hovered_sec->hue_gap_next);
          }
        });
      }
    }
  });
}

} // namespace

//////////////////////////////////////////////////////////// tab

void draw_sectors_tab(demo_state &state) {
  s::gui::tab(
      "sectors",
      [&] {
        s::gui::tile("sectors", [&] {
          s::gui::number("sectors", s::gui::fmt_int(state.sectors.size(), 2));
          s::gui::number("sample_count", s::gui::fmt_int(state.sectors.sample_count(), 4));
          draw_hue_field("min_hue_gap", state.sectors.min_hue_gap(), 4);
          s::gui::number("min_hue_neighbor_delta_e", s::gui::fmt_float(state.sectors.min_hue_neighbor_delta_e(), 1, 4));
        });

        draw_sectors_config_tile(state);
        draw_grid_config_tile(state);
      },
      [&] { s::gui::vstack([&] { draw_hue_arcs_tile(state.sectors); }, [&] { draw_hue_leaves_tile(state, false); }); });
}

} // namespace demo
