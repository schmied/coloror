// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <string_view>

#include "demo.h"

namespace demo {
namespace {

//////////////////////////////////////////////////////////// state and caches

constexpr int PROBE_RES = 64; // texture resolution for probe slices

// cached 2D slice textures for a single probe
struct probe_cache {
  float cached_ab_l{-1.0f};                                   // last rendered Oklab lightness slice
  float cached_cl_h{-1.0f};                                   // last rendered OkLCh hue slice
  std::array<ImU32, PROBE_RES * PROBE_RES> ab_plane_pixels{}; // cached (a, b) gamut pixels
  std::array<ImU32, PROBE_RES * PROBE_RES> cl_leaf_pixels{};  // cached (c, l) gamut pixels
};

// persistent local caches owned by the color tab
struct color_tab_state {
  probe_cache cache_1{}; // cached 2D gamut slices for probe_1
  probe_cache cache_2{}; // cached 2D gamut slices for probe_2
};

// evaluated Oklab color with linear, companded, and 8-bit sRGB channels
struct probe_eval {
  coloror::oklab lab{};       // target Oklab color
  coloror::srgb_linear lin{}; // unclamped linear-light sRGB
  coloror::srgb srgb{};       // clamped companded sRGB in [0, 1]
  coloror::srgb8 srgb8{};     // quantized 8-bit sRGB
  bool in_srgb_gamut{false};  // true if linear-light sRGB lies within gamut
};

// evaluates lab into linear, clamped companded, and 8-bit sRGB with gamut status
[[nodiscard]] probe_eval eval_oklab(coloror::oklab lab) noexcept {
  const auto lin = coloror::srgb_linear_from_oklab(lab);
  const bool in_srgb_gamut = coloror::in_srgb_gamut(lin);
  const auto enc = coloror::srgb_from_srgb_linear(coloror::clamp_srgb_linear(lin));
  return {lab, lin, enc, coloror::srgb8_from_srgb(enc), in_srgb_gamut};
}

// samples cell centers and stores 0 for out-of-gamut pixels so draw_pixel_grid skips them and axes stay visible
void fill_pixel_grid(std::array<ImU32, PROBE_RES * PROBE_RES> &dst, auto &&lab_at) {
  for (int row = 0; row < PROBE_RES; ++row) {
    const float v = (static_cast<float>(row) + 0.5f) / static_cast<float>(PROBE_RES);
    for (int col = 0; col < PROBE_RES; ++col) {
      const float u = (static_cast<float>(col) + 0.5f) / static_cast<float>(PROBE_RES);
      const coloror::oklab lab = lab_at(u, v);
      const auto lin = coloror::srgb_linear_from_oklab(lab);
      dst[static_cast<std::size_t>(row) * PROBE_RES + static_cast<std::size_t>(col)] =
          coloror::in_srgb_gamut(lin)
              ? to_u32(coloror::srgb8_from_srgb(coloror::srgb_from_srgb_linear(coloror::clamp_srgb_linear(lin))))
              : 0;
    }
  }
}

// lazily rebuilds 2D probe slice textures only when probe lightness or hue changes
void ensure_probe_cache(const coloror::oklch &probe, probe_cache &cache) {
  if (std::abs(probe.l - cache.cached_ab_l) > 1e-6f) {
    cache.cached_ab_l = probe.l;
    fill_pixel_grid(cache.ab_plane_pixels, [&](float u, float v) {
      const float a = coloror::SRGB_OKLAB_A_MIN + u * OKLAB_A_SPAN;
      const float b = coloror::SRGB_OKLAB_B_MAX - v * OKLAB_B_SPAN;
      return coloror::oklab{probe.l, a, b};
    });
  }

  if (std::abs(probe.h - cache.cached_cl_h) > 1e-6f) {
    cache.cached_cl_h = probe.h;
    fill_pixel_grid(cache.cl_leaf_pixels, [&](float u, float v) {
      return coloror::oklab_from_oklch({1.0f - v, u * coloror::SRGB_OKLAB_CHROMA_MAX, probe.h});
    });
  }
}

//////////////////////////////////////////////////////////// probe controls and tooltips

// renders srgb_linear, srgb, and srgb8 fields with clamped warnings
void draw_srgb_fields(const probe_eval &ev) {
  s::gui::text("srgb_linear", s::gui::fmt_vec({ev.lin.r, ev.lin.g, ev.lin.b}, 1, 3, true));
  s::gui::text_warn("srgb", s::gui::fmt_vec({ev.srgb.r, ev.srgb.g, ev.srgb.b}, 1, 3), !ev.in_srgb_gamut, "clamped");
  s::gui::text_warn("srgb8", fmt_srgb8(ev.srgb8), !ev.in_srgb_gamut, "clamped");
}

// draws a tooltip describing lab with an optional click hint
void draw_probe_tooltip(coloror::oklab lab, const char *name, const char *hint = nullptr) {
  const auto lch = coloror::oklch_from_oklab(lab);
  const auto ev = eval_oklab(lab);

  s::gui::tooltip(name, TOOLTIP_WIDTH_WIDE, [&] {
    if (ev.in_srgb_gamut)
      s::gui::swatch("swatch", {{to_u32(ev.srgb8)}});
    else
      s::gui::swatch("swatch", {}, 0.0f, "out of sRGB gamut", &s::gui::current_theme().warn);
    s::gui::text("oklab", fmt_oklab(lab));
    s::gui::text("oklch", fmt_oklch(lch));
    draw_srgb_fields(ev);
    if (hint) {
      s::gui::gap();
      s::gui::text("click", hint);
    }
  });
}

// draws a swatch field for both probes with a clamped note
void draw_probe_swatches_field(coloror::oklab lab_1, coloror::oklab lab_2) {
  const auto &theme = s::gui::current_theme();
  const auto ev1 = eval_oklab(lab_1);
  const auto ev2 = eval_oklab(lab_2);
  const std::string_view note = (!ev1.in_srgb_gamut && !ev2.in_srgb_gamut)
                                    ? "1, 2 clamped"
                                    : (!ev1.in_srgb_gamut ? "1 clamped" : (!ev2.in_srgb_gamut ? "2 clamped" : ""));

  const float l1 = ev1.in_srgb_gamut ? lab_1.l : coloror::oklab_from_srgb8(ev1.srgb8).l;
  const float l2 = ev2.in_srgb_gamut ? lab_2.l : coloror::oklab_from_srgb8(ev2.srgb8).l;
  constexpr float probe_swatch_w = 56.0f; // matches layout::number_width for column alignment
  s::gui::swatch("probes",
                 {{to_u32(ev1.srgb8), "1", theme.contrast_u32(l1)}, {to_u32(ev2.srgb8), "2", theme.contrast_u32(l2)}},
                 probe_swatch_w, note, &theme.warn);
}

// draws the OkLCh sliders and derived color fields for one probe
void draw_probe_controls_tile(const char *name, coloror::oklch &probe) {
  const auto lab = coloror::oklab_from_oklch(probe);
  const auto ev = eval_oklab(lab);

  s::gui::tile(name, [&] {
    s::gui::slider("lightness", probe.l, 0.0f, 1.0f, "%.3f");
    s::gui::slider("chroma", probe.c, 0.0f, coloror::SRGB_OKLAB_CHROMA_MAX, "%.3f");
    draw_hue_slider("hue", probe.h);
    s::gui::gap();

    s::gui::text("oklab", fmt_oklab(lab));
    draw_srgb_fields(ev);
  });
}

//////////////////////////////////////////////////////////// plots

// draws a probe tag centered on pos, clamped inside pl, in contrast against bg_l
void draw_probe_marker(const s::gui::plot &pl, ImVec2 pos, const char *tag, float bg_l) {
  const ImVec2 tsz = ImGui::CalcTextSize(tag);
  const float max_x = std::max(pl.origin.x, pl.origin.x + pl.size.x - tsz.x);
  const float max_y = std::max(pl.origin.y, pl.origin.y + pl.size.y - tsz.y);
  const float x = std::clamp(std::floor(pos.x - 0.5f * tsz.x), pl.origin.x, max_x);
  const float y = std::clamp(std::floor(pos.y - 0.5f * tsz.y), pl.origin.y, max_y);
  pl.cv.draw->AddText(ImVec2{x, y}, s::gui::current_theme().contrast_u32(bg_l), tag);
}

// draws markers for both probes using plot mapping to_pos and background lightness bg_l_of
void draw_probe_pair(const s::gui::plot &pl, const demo_state &state, auto &&to_pos, auto &&bg_l_of) {
  draw_probe_marker(pl, to_pos(state.probe_1), "1", bg_l_of(state.probe_1));
  draw_probe_marker(pl, to_pos(state.probe_2), "2", bg_l_of(state.probe_2));
}

// draws the interactive (a x b) gamut slice at the probe lightness
void draw_oklab_ab_plane_tile(demo_state &state, const probe_cache &cache, bool second) {
  auto &target = second ? state.probe_2 : state.probe_1;
  const char *name = second ? "probe_2 oklab (a x b)" : "probe_1 oklab (a x b)";
  const char *cv_id = second ? "##ab_plane_2" : "##ab_plane_1";
  const char *hint = second ? "set probe_2" : "set probe_1";

  s::gui::tile(name, [&] {
    const auto pl = s::gui::make_fitted_plot(cv_id, OKLAB_A_SPAN, OKLAB_B_SPAN, "a", "b", OKLAB_AB_ORIGIN);

    s::gui::draw_pixel_grid(pl.cv.draw, pl.origin, pl.size, PROBE_RES, cache.ab_plane_pixels);
    const float ui_bg_l = s::gui::current_theme().bg_l;
    draw_probe_pair(
        pl, state, [&](const coloror::oklch &p) { return ab_to_screen(pl, coloror::oklab_from_oklch(p)); },
        [&](const coloror::oklch &p) {
          const auto lab = coloror::oklab_from_oklch(p);
          const coloror::oklab slice_lab{target.l, lab.a, lab.b};
          return coloror::in_srgb_gamut(coloror::srgb_linear_from_oklab(slice_lab)) ? target.l : ui_bg_l;
        });

    if (pl.cv.hovered || pl.cv.active) {
      const ImVec2 uv = pl.mouse_uv();
      const float a = coloror::SRGB_OKLAB_A_MIN + uv.x * OKLAB_A_SPAN;
      const float b = coloror::SRGB_OKLAB_B_MIN + uv.y * OKLAB_B_SPAN;
      const coloror::oklab mlab{target.l, a, b};
      if (pl.cv.active && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const auto mlch = coloror::oklch_from_oklab(mlab);
        target.c = std::clamp(mlch.c, 0.0f, coloror::SRGB_OKLAB_CHROMA_MAX);
        target.h = mlch.h;
      }
      if (pl.cv.hovered)
        draw_probe_tooltip(mlab, name, hint);
    }

    s::gui::overlay(std::format("lightness {}", s::gui::fmt_float(target.l, 1, 3)));
  });
}

// draws the interactive (chroma x lightness) gamut slice at the probe hue
void draw_oklch_hue_leaf_tile(demo_state &state, const probe_cache &cache, bool second) {
  auto &target = second ? state.probe_2 : state.probe_1;
  const char *name = second ? "probe_2 oklch (chroma x lightness)" : "probe_1 oklch (chroma x lightness)";
  const char *cv_id = second ? "##cl_leaf_2" : "##cl_leaf_1";
  const char *hint = second ? "set probe_2" : "set probe_1";

  s::gui::tile(name, [&] {
    const auto pl = s::gui::make_fitted_plot(cv_id, coloror::SRGB_OKLAB_CHROMA_MAX, 1.0f, "c", "l");

    s::gui::draw_pixel_grid(pl.cv.draw, pl.origin, pl.size, PROBE_RES, cache.cl_leaf_pixels);
    const float ui_bg_l = s::gui::current_theme().bg_l;
    draw_probe_pair(
        pl, state, [&](const coloror::oklch &p) { return cl_to_screen(pl, p); },
        [&](const coloror::oklch &p) {
          const auto slice_lab = coloror::oklab_from_oklch({p.l, p.c, target.h});
          return coloror::in_srgb_gamut(coloror::srgb_linear_from_oklab(slice_lab)) ? p.l : ui_bg_l;
        });

    if (pl.cv.hovered || pl.cv.active) {
      const ImVec2 uv = pl.mouse_uv();
      const float c = uv.x * coloror::SRGB_OKLAB_CHROMA_MAX;
      const float l = uv.y;
      if (pl.cv.active && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        target.c = c;
        target.l = l;
      }
      if (pl.cv.hovered)
        draw_probe_tooltip(coloror::oklab_from_oklch({l, c, target.h}), name, hint);
    }

    s::gui::overlay(std::format("hue {}", fmt_hue(target.h, 3)));
  });
}

// plots srgb_eotf and srgb_oetf with probe channel markers
void draw_transfer_curves_tile(const demo_state &state) {
  constexpr int segs = 64; // piecewise linear segments for EOTF/OETF curves
  const auto &theme = s::gui::current_theme();

  s::gui::tile("srgb_eotf / srgb_oetf", [&] {
    s::gui::field("IEC 61966-2-1", [&] {
      const float plot_px = std::max(1.0f, std::floor(ImGui::GetContentRegionAvail().x));
      const auto cv = s::gui::make_canvas("##transfer", ImVec2{plot_px, plot_px});
      const auto pl = s::gui::make_plot(cv, "x", "y");

      const ImVec2 data_max{pl.origin.x + pl.size.x, pl.origin.y + pl.size.y};
      pl.cv.draw->PushClipRect(pl.origin, data_max, true);

      // y = x identity reference stays solid so dotted lines remain coordinate axes only
      pl.cv.draw->AddLine(pl.to_screen(0.0f, 0.0f), pl.to_screen(1.0f, 1.0f), theme.low_u32);

      for (int i = 0; i < segs; ++i) {
        const float x0 = static_cast<float>(i) / static_cast<float>(segs);
        const float x1 = static_cast<float>(i + 1) / static_cast<float>(segs);
        pl.cv.draw->AddLine(pl.to_screen(x0, coloror::srgb_eotf(x0)), pl.to_screen(x1, coloror::srgb_eotf(x1)),
                            theme.mid_u32, 1.0f);
        pl.cv.draw->AddLine(pl.to_screen(x0, coloror::srgb_oetf(x0)), pl.to_screen(x1, coloror::srgb_oetf(x1)),
                            theme.mid_u32, 1.0f);
      }

      const auto draw_channel_dots = [&](const coloror::oklch &probe, bool filled, ImU32 color) {
        const auto enc = coloror::srgb_from_oklab(coloror::oklab_from_oklch(probe));
        const float channels[3] = {enc.r, enc.g, enc.b};
        for (float raw : channels) {
          const float ch = std::clamp(raw, 0.0f, 1.0f);
          const ImVec2 pt = pl.to_screen(ch, coloror::srgb_eotf(ch));
          if (filled)
            pl.cv.draw->AddCircleFilled(pt, 3.5f, color);
          else
            pl.cv.draw->AddCircle(pt, 4.5f, color, 0, 1.5f);
        }
      };

      draw_channel_dots(state.probe_1, true, theme.high_u32);
      draw_channel_dots(state.probe_2, false, theme.high_u32);
      pl.cv.draw->PopClipRect();

      const ImVec2 oetf_pos = pl.to_screen(0.08f, 0.84f);
      pl.cv.draw->AddText(ImVec2{std::floor(oetf_pos.x), std::floor(oetf_pos.y)}, theme.mid_u32, "srgb_oetf");
      const ImVec2 eotf_sz = ImGui::CalcTextSize("srgb_eotf");
      const ImVec2 eotf_pos = pl.to_screen(0.94f, 0.18f);
      pl.cv.draw->AddText(ImVec2{std::floor(eotf_pos.x - eotf_sz.x), std::floor(eotf_pos.y)}, theme.mid_u32,
                          "srgb_eotf");

      if (pl.cv.hovered) {
        const float x = pl.mouse_uv().x;
        pl.cv.draw->AddLine(pl.to_screen(x, 0.0f), pl.to_screen(x, 1.0f), theme.low_u32);
        s::gui::tooltip("srgb_eotf / srgb_oetf", TOOLTIP_WIDTH_COMPACT, [&] {
          s::gui::number("x", s::gui::fmt_float(x, 1, 4));
          s::gui::number("srgb_eotf", s::gui::fmt_float(coloror::srgb_eotf(x), 1, 4));
          s::gui::number("srgb_oetf", s::gui::fmt_float(coloror::srgb_oetf(x), 1, 4));
        });
      }
    });
  });
}

// draws Oklab and linear-light sRGB gray ramps with probe lightness ticks
void draw_lightness_ramp_tile(const demo_state &state) {
  constexpr int steps = 16; // swatch count along gradient strip
  const float sw_h = ImGui::GetFrameHeight();

  const auto draw_ramp_field = [&](const char *name, const char *id, const char *tip_name, bool show_ticks,
                                   auto &&swatch_u32, auto &&tip_lab) {
    s::gui::field(name, [&] {
      const float total_w = std::max(1.0f, std::floor(ImGui::GetContentRegionAvail().x));
      const float sw_w = total_w / static_cast<float>(steps);
      const auto cv = s::gui::make_canvas(id, ImVec2{total_w, sw_h});

      for (int i = 0; i < steps; ++i) {
        const float v = static_cast<float>(i) / static_cast<float>(steps - 1);
        const float x0 = std::floor(cv.origin.x + static_cast<float>(i) * sw_w);
        const float x1 = std::floor(cv.origin.x + static_cast<float>(i + 1) * sw_w);
        cv.draw->AddRectFilled(ImVec2{x0, cv.origin.y}, ImVec2{x1, cv.origin.y + sw_h}, swatch_u32(v));
      }

      if (show_ticks) {
        const auto &theme = s::gui::current_theme();
        const auto draw_l_tick = [&](float l_val, const char *tag) {
          const float tx = std::floor(cv.origin.x + std::clamp(l_val, 0.0f, 1.0f) * total_w);
          const ImU32 color = theme.contrast_u32(l_val);
          cv.draw->AddLine(ImVec2{tx, cv.origin.y}, ImVec2{tx, cv.origin.y + sw_h}, color, 1.5f);
          const ImVec2 tsz = ImGui::CalcTextSize(tag);
          const float tag_gap = std::max(2.0f, s::gui::current_spacing().micro);
          const float tag_x = (tx + tag_gap + tsz.x > cv.origin.x + total_w) ? (tx - tag_gap - tsz.x) : (tx + tag_gap);
          const float tag_y = std::floor(cv.origin.y + 0.5f * (sw_h - tsz.y));
          cv.draw->AddText(ImVec2{tag_x, tag_y}, color, tag);
        };
        draw_l_tick(state.probe_1.l, "1");
        draw_l_tick(state.probe_2.l, "2");
      }

      if (cv.hovered) {
        const int col = std::clamp(static_cast<int>(cv.mouse_rel().x / sw_w), 0, steps - 1);
        const float v = static_cast<float>(col) / static_cast<float>(steps - 1);
        draw_probe_tooltip(tip_lab(v), tip_name);
      }
    });
  };

  s::gui::tile("lightness", [&] {
    draw_ramp_field(
        "oklab", "##ramp_oklab", "oklab", true,
        [](float v) { return to_u32(coloror::srgb8_from_oklab({v, 0.0f, 0.0f})); },
        [](float v) { return coloror::oklab{v, 0.0f, 0.0f}; });
    draw_ramp_field(
        "srgb_linear", "##ramp_srgb_linear", "srgb_linear", false,
        [](float v) { return to_u32(coloror::srgb8_from_srgb(coloror::srgb_from_srgb_linear({v, v, v}))); },
        [](float v) { return coloror::oklab_from_srgb_linear({v, v, v}); });
  });
}

} // namespace

//////////////////////////////////////////////////////////// tab

void draw_color_tab(demo_state &state) {
  static color_tab_state st{};

  s::gui::tab(
      "color",
      [&] {
        s::gui::tile("probes", [&] {
          const auto lab_1 = coloror::oklab_from_oklch(state.probe_1);
          const auto lab_2 = coloror::oklab_from_oklch(state.probe_2);
          const float de = coloror::delta_e(lab_1, lab_2);
          const float dh = coloror::delta_h(state.probe_1.h, state.probe_2.h);
          draw_probe_swatches_field(lab_1, lab_2);
          s::gui::number("delta_e", s::gui::fmt_float(de, 1, 4));
          draw_hue_field("delta_h", dh, 4);
        });

        draw_probe_controls_tile("probe_1", state.probe_1);
        draw_probe_controls_tile("probe_2", state.probe_2);
        draw_transfer_curves_tile(state);
        draw_lightness_ramp_tile(state);
      },
      [&] {
        ensure_probe_cache(state.probe_1, st.cache_1);
        ensure_probe_cache(state.probe_2, st.cache_2);
        s::gui::vstack(
            [&] {
              s::gui::hstack([&] { draw_oklab_ab_plane_tile(state, st.cache_1, false); },
                             [&] { draw_oklch_hue_leaf_tile(state, st.cache_1, false); });
            },
            [&] {
              s::gui::hstack([&] { draw_oklab_ab_plane_tile(state, st.cache_2, true); },
                             [&] { draw_oklch_hue_leaf_tile(state, st.cache_2, true); });
            });
      });
}

} // namespace demo
