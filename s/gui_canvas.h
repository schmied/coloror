// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#ifndef S_GUI_CANVAS_
#define S_GUI_CANVAS_

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
#include <string_view>
#include <utility>

#include "gui.h"

namespace s::gui {

//////////////////////////////////////////////////////////// canvas

// interactive drawing surface returned by make_canvas
struct canvas {
  ImVec2 origin{};         // top-left canvas origin in screen pixels
  ImVec2 size{};           // canvas dimensions in pixels
  ImDrawList *draw{};      // target ImGui window draw list
  bool hovered{false};     // true when hovered after pointer activity
  bool active{false};      // true while mouse drag/click is held inside
  bool clicked{false};     // true on left mouse button click
  bool deactivated{false}; // true on the frame the canvas item stops being active

  // pointer position relative to canvas top-left origin in pixels
  [[nodiscard]] ImVec2 mouse_rel() const noexcept {
    const ImVec2 m = ImGui::GetIO().MousePos;
    return {m.x - origin.x, m.y - origin.y};
  }
};

// allocates an interactive canvas of explicit pixel size
[[nodiscard]] inline canvas make_canvas(const char *id, ImVec2 size,
                                        ImGuiButtonFlags flags = ImGuiButtonFlags_MouseButtonLeft) {
  const char *safe_id = (id && id[0] != '\0') ? id : "##canvas";
  const ImVec2 sz{detail::min_finite(size.x, 1.0f, 1.0f), detail::min_finite(size.y, 1.0f, 1.0f)};
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton(safe_id, sz, flags);
  const bool hov = hovered();
  return {
      origin,
      sz,
      ImGui::GetWindowDrawList(),
      hov,
      ImGui::IsItemActive(),
      ImGui::IsItemClicked(ImGuiMouseButton_Left),
      ImGui::IsItemDeactivated(),
  };
}

// allocates an interactive canvas sized to the remaining available region
[[nodiscard]] inline canvas make_canvas(const char *id, ImGuiButtonFlags flags = ImGuiButtonFlags_MouseButtonLeft) {
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  return make_canvas(id, ImVec2{std::floor(avail.x), std::floor(avail.y)}, flags);
}

// allocates the largest square interactive canvas fitting the remaining available region
[[nodiscard]] inline canvas make_square_canvas(const char *id, bool center = true,
                                               ImGuiButtonFlags flags = ImGuiButtonFlags_MouseButtonLeft) {
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const float side = std::max(1.0f, std::floor(std::min(avail.x, avail.y)));
  if (center) {
    const ImVec2 cur = ImGui::GetCursorPos();
    const float dx = std::floor(0.5f * std::max(0.0f, avail.x - side));
    const float dy = std::floor(0.5f * std::max(0.0f, avail.y - side));
    ImGui::SetCursorPos(ImVec2{cur.x + dx, cur.y + dy});
  }
  return make_canvas(id, ImVec2{side, side}, flags);
}

//////////////////////////////////////////////////////////// primitives

// computes pixel-snapped top-left and bottom-right corners for a centered square of side size
[[nodiscard]] inline std::pair<ImVec2, ImVec2> centered_rect(ImVec2 center, float size) noexcept {
  const float sz = std::floor(detail::min_finite(size, 1.0f, 1.0f));
  const float x0 = std::floor(center.x - 0.5f * sz);
  const float y0 = std::floor(center.y - 0.5f * sz);
  return {{x0, y0}, {x0 + sz, y0 + sz}};
}

// draws single-line text pixel-snapped and centered on center
inline void draw_text_centered(ImDrawList *draw, ImVec2 center, ImU32 color, std::string_view content) {
  detail::draw_text_centered(draw, center, color, content);
}

// draws a pixel-snapped filled square centered on center
inline void draw_square_centered(ImDrawList *draw, ImVec2 center, float size, ImU32 color) {
  if (!draw)
    return;
  const auto [p0, p1] = centered_rect(center, size);
  draw->AddRectFilled(p0, p1, color);
}

// draws a filled annular-sector quad centered at center over turn interval [t0, t1]
inline void draw_arc_quad(ImDrawList *draw, ImVec2 center, float r_in, float r_out, float t0, float t1, ImU32 color) {
  if (!draw || !detail::all_finite(center, r_in, r_out, t0, t1))
    return;
  if (r_in > r_out)
    std::swap(r_in, r_out);
  if (t0 > t1)
    std::swap(t0, t1);
  if (r_in < 0.0f || r_out <= r_in || t1 <= t0)
    return;
  constexpr float two_pi = 2.0f * std::numbers::pi_v<float>; // full turn in radians
  const float a0 = two_pi * t0;
  const float a1 = two_pi * t1;
  const ImVec2 p0{center.x + r_in * std::cos(a0), center.y - r_in * std::sin(a0)};
  const ImVec2 p1{center.x + r_out * std::cos(a0), center.y - r_out * std::sin(a0)};
  const ImVec2 p2{center.x + r_out * std::cos(a1), center.y - r_out * std::sin(a1)};
  const ImVec2 p3{center.x + r_in * std::cos(a1), center.y - r_in * std::sin(a1)};
  // emit clockwise order in screen space (y downward) so Dear ImGui AA fringes point outward
  draw->AddQuadFilled(p0, p3, p2, p1, color);
}

// draws a rectangular res x res packed 32-bit pixel buffer snapped to integer pixels, skipping 0 entries
inline void draw_pixel_grid(ImDrawList *draw, ImVec2 origin, ImVec2 size, int res, std::span<const ImU32> pixels) {
  if (!draw || res <= 0 || !detail::all_finite(origin, size) || size.x <= 0.0f || size.y <= 0.0f)
    return;
  const auto ures = static_cast<std::size_t>(res);
  if (pixels.size() / ures < ures)
    return;
  const double ox = static_cast<double>(origin.x);
  const double oy = static_cast<double>(origin.y);
  const double sx = static_cast<double>(size.x);
  const double sy = static_cast<double>(size.y);
  const double dres = static_cast<double>(res);
  const auto grid_x = [&](int idx) noexcept {
    return static_cast<float>(std::floor(ox + (static_cast<double>(idx) * sx) / dres));
  };
  const auto grid_y = [&](int idx) noexcept {
    return static_cast<float>(std::floor(oy + (static_cast<double>(idx) * sy) / dres));
  };
  for (int r = 0; r < res; ++r) {
    const float y0 = grid_y(r);
    const float y1 = grid_y(r + 1);
    if (y1 <= y0)
      continue;
    const std::size_t row_off = static_cast<std::size_t>(r) * ures;
    int c = 0;
    while (c < res) {
      const ImU32 px = pixels[row_off + static_cast<std::size_t>(c)];
      if (px == 0) {
        ++c;
        continue;
      }
      int c_end = c + 1;
      while (c_end < res && pixels[row_off + static_cast<std::size_t>(c_end)] == px)
        ++c_end;
      const float x0 = grid_x(c);
      const float x1 = grid_x(c_end);
      if (x1 > x0)
        draw->AddRectFilled(ImVec2{x0, y0}, ImVec2{x1, y1}, px);
      c = c_end;
    }
  }
}

namespace detail {

// distance along unit ray (ux, uy) to exit an axis-aligned box of extents (wx, wy)
[[nodiscard]] inline float ray_box_extent(float ux, float uy, float wx, float wy) noexcept {
  const float dx_lim = std::abs(ux) > 1e-5f ? (wx / std::abs(ux)) : std::numeric_limits<float>::max();
  const float dy_lim = std::abs(uy) > 1e-5f ? (wy / std::abs(uy)) : std::numeric_limits<float>::max();
  return std::min(dx_lim, dy_lim);
}

} // namespace detail

// draws a dotted directed coordinate axis from a to b stopping at the inline tip label
inline void draw_axis_line(ImDrawList *draw, ImVec2 a, ImVec2 b, std::string_view label = {},
                           ImVec2 bounds_min = {-1e9f, -1e9f}, ImVec2 bounds_max = {1e9f, 1e9f}) {
  if (!draw)
    return;
  if (!detail::all_finite(a, b, bounds_min, bounds_max) || bounds_min.x >= bounds_max.x || bounds_min.y >= bounds_max.y)
    return;
  constexpr double step = 3.0;              // pixel stride between 1x1 dots (1 px dot, 2 px gap)
  constexpr std::int64_t max_dots = 100000; // safety cap bounding dot iterations on extreme segments
  const double dx = static_cast<double>(b.x) - static_cast<double>(a.x);
  const double dy = static_cast<double>(b.y) - static_cast<double>(a.y);
  const double len = std::hypot(dx, dy);
  if (!std::isfinite(len) || len < 1.0)
    return;
  const double ux = dx / len;
  const double uy = dy / len;

  bool has_box = false;
  ImVec2 p0{};
  ImVec2 p1{};
  if (!label.empty()) {
    const float ux_f = static_cast<float>(ux);
    const float uy_f = static_cast<float>(uy);
    const ImVec2 box = detail::text_size(label);
    const float hw = 0.5f * box.x;
    const float hh = 0.5f * box.y;
    const float d_edge = detail::ray_box_extent(ux_f, uy_f, hw, hh);
    const float max_lx = std::max(bounds_min.x, bounds_max.x - box.x);
    const float max_ly = std::max(bounds_min.y, bounds_max.y - box.y);
    p0 = ImVec2{std::clamp(std::round(b.x - ux_f * d_edge - hw), bounds_min.x, max_lx),
                std::clamp(std::round(b.y - uy_f * d_edge - hh), bounds_min.y, max_ly)};
    p1 = ImVec2{p0.x + box.x, p0.y + box.y};
    has_box = true;
  }

  double dot_min_x = static_cast<double>(bounds_min.x);
  double dot_min_y = static_cast<double>(bounds_min.y);
  double dot_max_x = static_cast<double>(bounds_max.x);
  double dot_max_y = static_cast<double>(bounds_max.y);
  if (!draw->_ClipRectStack.empty()) {
    const ImVec2 cr_min = draw->GetClipRectMin();
    const ImVec2 cr_max = draw->GetClipRectMax();
    if (detail::all_finite(cr_min, cr_max)) {
      dot_min_x = std::max(dot_min_x, static_cast<double>(cr_min.x));
      dot_min_y = std::max(dot_min_y, static_cast<double>(cr_min.y));
      dot_max_x = std::min(dot_max_x, static_cast<double>(cr_max.x));
      dot_max_y = std::min(dot_max_y, static_cast<double>(cr_max.y));
    }
  }

  double t_lo = 0.0;
  double t_hi = len;
  const auto clip_axis = [&](double orig, double dir, double lo, double hi) noexcept {
    if (std::abs(dir) < 1e-12)
      return orig >= lo && orig <= hi;
    double t0 = (lo - orig) / dir;
    double t1 = (hi - orig) / dir;
    if (t0 > t1)
      std::swap(t0, t1);
    t_lo = std::max(t_lo, t0);
    t_hi = std::min(t_hi, t1);
    return t_lo <= t_hi;
  };

  const theme &t = current_theme();
  if (dot_min_x < dot_max_x && dot_min_y < dot_max_y &&
      clip_axis(static_cast<double>(a.x), ux, dot_min_x - 1.0, dot_max_x + 1.0) &&
      clip_axis(static_cast<double>(a.y), uy, dot_min_y - 1.0, dot_max_y + 1.0)) {
    const double safe_lo = std::max(0.0, t_lo);
    const double safe_hi = std::min(t_hi, safe_lo + static_cast<double>(max_dots) * step);
    const double start_idx_d = std::floor(safe_lo / step);
    const double end_idx_d = std::floor(safe_hi / step);
    constexpr double max_idx_d = 1e18; // keeps double-to-int64 conversion strictly within range
    if (detail::all_finite(start_idx_d, end_idx_d) && start_idx_d <= max_idx_d && end_idx_d <= max_idx_d) {
      const auto i_begin = static_cast<std::int64_t>(start_idx_d);
      const auto i_end = std::min(static_cast<std::int64_t>(end_idx_d), i_begin + max_dots);
      for (std::int64_t i = i_begin; i <= i_end; ++i) {
        const double pos = static_cast<double>(i) * step;
        if (pos > len)
          break;
        const float x = static_cast<float>(std::floor(static_cast<double>(a.x) + ux * pos));
        const float y = static_cast<float>(std::floor(static_cast<double>(a.y) + uy * pos));
        if (has_box && x + 1.0f > p0.x && x < p1.x && y + 1.0f > p0.y && y < p1.y)
          break;
        if (x >= bounds_min.x && x < bounds_max.x && y >= bounds_min.y && y < bounds_max.y)
          draw->AddRectFilled(ImVec2{x, y}, ImVec2{x + 1.0f, y + 1.0f}, t.low_u32);
      }
    }
  }
  if (has_box) {
    detail::add_text(draw, ImVec2{std::floor(p0.x), std::floor(p0.y)}, t.low_u32, label);
  }
}

//////////////////////////////////////////////////////////// 2D plots

namespace detail {

// outer edge reserves keeping plot data strictly within axes and axis labels
struct plot_insets {
  float left{};   // clearance to the right of the left-edge vertical axis
  float top{};    // clearance below a vertical axis label
  float right{};  // clearance to the left of a horizontal axis label
  float bottom{}; // clearance above the bottom-edge horizontal axis
};

// computes outer axis and label reserves from axis labels and normalized origin
[[nodiscard]] inline plot_insets make_plot_insets(std::string_view x_label, std::string_view y_label,
                                                  ImVec2 origin_uv) {
  constexpr float axis_gap = 2.0f; // 1 px dotted axis plus 1 px clearance
  return {
      origin_uv.x <= 0.0f ? axis_gap : 0.0f,
      y_label.empty() ? 0.0f : text_size(y_label).y,
      x_label.empty() ? 0.0f : text_size(x_label).x,
      origin_uv.y <= 0.0f ? axis_gap : 0.0f,
  };
}

} // namespace detail

// 2D coordinate plot over a canvas with axes and normalized [0, 1] mapping within axis bounds
struct plot {
  canvas cv{};     // underlying interactive canvas
  ImVec2 origin{}; // top-left corner of the bounded data area in screen pixels
  ImVec2 size{};   // width and height of the bounded data area in pixels

  // maps normalized (u, v) in [0, 1]^2 (v upward) to screen pixels inside the data area
  [[nodiscard]] ImVec2 to_screen(float u, float v) const noexcept {
    return {origin.x + u * size.x, origin.y + (1.0f - v) * size.y};
  }

  // normalized pointer coordinates in [0, 1]^2 (v upward) clamped to the data area
  [[nodiscard]] ImVec2 mouse_uv() const noexcept {
    const ImVec2 m = ImGui::GetIO().MousePos;
    const float u = size.x > 0.0f ? std::clamp((m.x - origin.x) / size.x, 0.0f, 1.0f) : 0.0f;
    const float v = size.y > 0.0f ? std::clamp(1.0f - (m.y - origin.y) / size.y, 0.0f, 1.0f) : 0.0f;
    return {u, v};
  }
};

// computes the largest pixel-snapped (span_x x span_y) size fitting in avail
[[nodiscard]] inline ImVec2 fit_plot(ImVec2 avail, float span_x, float span_y) noexcept {
  if (!detail::all_finite(span_x, span_y) || span_x <= 0.0f || span_y <= 0.0f)
    return {1.0f, 1.0f};
  const float inner_w = std::floor(detail::min_finite(avail.x, 1.0f, 1.0f));
  const float inner_h = std::floor(detail::min_finite(avail.y, 1.0f, 1.0f));
  const float scale = std::min(inner_w / span_x, inner_h / span_y);
  return {std::max(1.0f, std::floor(span_x * scale)), std::max(1.0f, std::floor(span_y * scale))};
}

// computes total canvas size fitting a (span_x x span_y) inner data box with axis and label reserves inside avail
[[nodiscard]] inline ImVec2 fit_plot(ImVec2 avail, float span_x, float span_y, std::string_view x_label,
                                     std::string_view y_label, ImVec2 origin_uv = {0.0f, 0.0f}, float pad = 0.0f) {
  const ImVec2 uv{detail::clamp_finite(origin_uv.x, 0.0f, 1.0f, 0.0f),
                  detail::clamp_finite(origin_uv.y, 0.0f, 1.0f, 0.0f)};
  const detail::plot_insets in = detail::make_plot_insets(x_label, y_label, uv);
  const float p = detail::min_finite(pad, 0.0f, 0.0f);
  const float extra_x = in.left + in.right + 2.0f * p;
  const float extra_y = in.top + in.bottom + 2.0f * p;
  const float max_w = std::floor(detail::min_finite(avail.x, 1.0f, 1.0f));
  const float max_h = std::floor(detail::min_finite(avail.y, 1.0f, 1.0f));
  const ImVec2 data_sz =
      fit_plot(ImVec2{std::max(1.0f, max_w - extra_x), std::max(1.0f, max_h - extra_y)}, span_x, span_y);
  return {std::min(max_w, data_sz.x + extra_x), std::min(max_h, data_sz.y + extra_y)};
}

// creates a 2D plot over frame_size with axes at origin_uv and optional inner sample padding pad
[[nodiscard]] inline plot make_plot(canvas cv, ImVec2 frame_size, std::string_view x_label = {},
                                    std::string_view y_label = {}, ImVec2 origin_uv = {0.0f, 0.0f}, float pad = 0.0f) {
  const ImVec2 uv{detail::clamp_finite(origin_uv.x, 0.0f, 1.0f, 0.0f),
                  detail::clamp_finite(origin_uv.y, 0.0f, 1.0f, 0.0f)};
  const detail::plot_insets in = detail::make_plot_insets(x_label, y_label, uv);
  const float fw = detail::min_finite(frame_size.x, 1.0f, 1.0f);
  const float fh = detail::min_finite(frame_size.y, 1.0f, 1.0f);
  const ImVec2 bounds_max{cv.origin.x + fw, cv.origin.y + fh};

  const float box_w = std::max(1.0f, fw - in.left - in.right);
  const float box_h = std::max(1.0f, fh - in.top - in.bottom);
  const float p = detail::min_finite(pad, 0.0f, 0.0f);
  const float px = std::min(p, 0.5f * std::max(0.0f, box_w - 1.0f));
  const float py = std::min(p, 0.5f * std::max(0.0f, box_h - 1.0f));
  const ImVec2 data_origin{cv.origin.x + in.left + px, cv.origin.y + in.top + py};
  const ImVec2 data_size{std::max(1.0f, box_w - 2.0f * px), std::max(1.0f, box_h - 2.0f * py)};

  const float max_x = cv.origin.x + std::max(0.0f, fw - 1.0f);
  const float max_y = cv.origin.y + std::max(0.0f, fh - 1.0f);
  const float ax =
      uv.x <= 0.0f ? cv.origin.x : std::clamp(std::floor(data_origin.x + uv.x * data_size.x), cv.origin.x, max_x);
  const float ay =
      uv.y <= 0.0f ? max_y : std::clamp(std::floor(data_origin.y + (1.0f - uv.y) * data_size.y), cv.origin.y, max_y);
  draw_axis_line(cv.draw, ImVec2{ax, max_y}, ImVec2{ax, cv.origin.y}, y_label, cv.origin, bounds_max);
  draw_axis_line(cv.draw, ImVec2{cv.origin.x, ay}, ImVec2{bounds_max.x, ay}, x_label, cv.origin, bounds_max);
  return {cv, data_origin, data_size};
}

// creates a 2D plot over the full canvas bounds with axes at origin_uv and optional inner padding pad
[[nodiscard]] inline plot make_plot(canvas cv, std::string_view x_label = {}, std::string_view y_label = {},
                                    ImVec2 origin_uv = {0.0f, 0.0f}, float pad = 0.0f) {
  return make_plot(cv, cv.size, x_label, y_label, origin_uv, pad);
}

// horizontally centers the largest (span_x x span_y) plot top-aligned inside the remaining available region
[[nodiscard]] inline plot make_fitted_plot(const char *id, float span_x, float span_y, std::string_view x_label = {},
                                           std::string_view y_label = {}, ImVec2 origin_uv = {0.0f, 0.0f},
                                           float pad = 0.0f) {
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const ImVec2 cv_sz = fit_plot(avail, span_x, span_y, x_label, y_label, origin_uv, pad);
  const ImVec2 cur = ImGui::GetCursorPos();
  ImGui::SetCursorPos(ImVec2{cur.x + std::floor(0.5f * std::max(0.0f, avail.x - cv_sz.x)), cur.y});
  return make_plot(make_canvas(id, cv_sz), x_label, y_label, origin_uv, pad);
}

//////////////////////////////////////////////////////////// animation

// returns clamped per-frame delta time in seconds for smooth animations
[[nodiscard]] inline float frame_dt() noexcept {
  return detail::clamp_finite(ImGui::GetIO().DeltaTime, 0.0f, 0.1f, 0.0f);
}

// wraps value into [0, period)
[[nodiscard]] inline float wrap_period(float value, float period) noexcept {
  if (!detail::all_finite(value, period) || period <= 0.0f)
    return 0.0f;
  float r = std::fmod(value, period);
  if (r < 0.0f)
    r += period;
  if (r >= period)
    r -= period;
  return r;
}

// computes the incremental change over dt for a full cycle of duration period and extent span
[[nodiscard]] inline float cycle_delta(float dt, float period, float span = 1.0f) noexcept {
  const bool valid = detail::all_finite(dt, period, span);
  return (valid && dt > 0.0f && period > 0.0f && span > 0.0f) ? (dt / period) * span : 0.0f;
}

// maps phase in [0, 2) to a triangle wave in [0, 1]
[[nodiscard]] inline float ping_pong(float phase) noexcept {
  const float p = wrap_period(phase, 2.0f);
  return p <= 1.0f ? p : 2.0f - p;
}

// advances value cyclically in [0, span) over a full cycle of duration period
inline void advance_cycle(float &value, float dt, float period, float span = 1.0f) noexcept {
  const float delta = cycle_delta(dt, period, span);
  if (delta > 0.0f)
    value = wrap_period(value + delta, span);
}

// advances phase in [0, 2) for a full round-trip of duration period and returns ping_pong(phase)
[[nodiscard]] inline float advance_ping_pong(float &phase, float dt, float period) noexcept {
  advance_cycle(phase, dt, period, 2.0f);
  return ping_pong(phase);
}

//////////////////////////////////////////////////////////// 3D orbit

// orthographic 3D projection result in screen pixels with depth for sorting
struct point_3d {
  float x{};     // projected x coordinate in pixels
  float y{};     // projected y coordinate in pixels
  float depth{}; // camera depth for back-to-front sorting
};

// precomputed per-frame orthographic 3D projection for an orbit_3d camera on a canvas
struct orbit_view {
  ImVec2 center{};     // screen center of the projection in pixels
  float scale{1.0f};   // world-to-pixel scale factor
  float cyaw{1.0f};    // cos(yaw)
  float syaw{0.0f};    // sin(yaw)
  float cpitch{1.0f};  // cos(pitch)
  float spitch{0.0f};  // sin(pitch)
  ImVec2 bounds_min{}; // top-left canvas clip bound in pixels
  ImVec2 bounds_max{}; // bottom-right canvas clip bound in pixels

  // projects world (x, y, z) with y upward to screen pixels and camera depth
  [[nodiscard]] point_3d project(float x, float y, float z) const noexcept {
    const float x1 = x * cyaw + z * syaw;
    const float z1 = -x * syaw + z * cyaw;
    const float y2 = y * cpitch - z1 * spitch;
    const float z2 = y * spitch + z1 * cpitch;
    return {center.x + x1 * scale, center.y - y2 * scale, z2};
  }

  // draws a dotted 3D coordinate axis extending past p1 to hold its tip label outside data bounds
  void draw_axis(ImDrawList *draw, point_3d p0, point_3d p1, std::string_view label = {}) const {
    if (!draw)
      return;
    ImVec2 end{p1.x, p1.y};
    if (!label.empty()) {
      const float dx = p1.x - p0.x;
      const float dy = p1.y - p0.y;
      const float len = std::hypot(dx, dy);
      if (std::isfinite(len) && len >= 1.0f) {
        const float ux = dx / len;
        const float uy = dy / len;
        const ImVec2 box = detail::text_size(label);
        const float ext = detail::ray_box_extent(ux, uy, box.x, box.y);
        end = ImVec2{p1.x + ux * ext, p1.y + uy * ext};
      }
    }
    draw_axis_line(draw, ImVec2{p0.x, p0.y}, end, label, bounds_min, bounds_max);
  }
};

// interactive yaw/pitch orthographic 3D camera bound to a canvas
struct orbit_3d {
  static constexpr float PITCH_MAX = 89.0f; // manual drag pitch limit in degrees

  float yaw{35.0f};       // horizontal orbit angle in degrees
  float pitch{22.0f};     // vertical tilt angle in degrees
  bool auto_rotate{true}; // enables automatic rotation around the vertical axis
  bool dragged{false};    // true if current press exceeded drag threshold

  // updates yaw/pitch from left-button drag and returns true on a non-drag click release
  [[nodiscard]] bool update(const canvas &cv, float drag_threshold = 3.0f, float sensitivity = 0.5f) noexcept {
    if (!std::isfinite(yaw))
      yaw = 0.0f;
    if (!std::isfinite(pitch))
      pitch = 0.0f;
    if (cv.clicked)
      dragged = false;
    const bool deactivated = cv.deactivated;
    const bool released_click = deactivated && !dragged;
    if (deactivated)
      dragged = false;
    const float thresh = detail::min_finite(drag_threshold, 0.0f, 3.0f);
    const float sens = std::isfinite(sensitivity) ? sensitivity : 0.5f;
    if (cv.active && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
      if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, thresh))
        dragged = true;
      if (dragged) {
        const ImVec2 delta = ImGui::GetIO().MouseDelta;
        yaw = wrap_period(yaw + delta.x * sens, 360.0f);
        pitch = detail::clamp_finite(pitch + delta.y * sens, -PITCH_MAX, PITCH_MAX, pitch);
      }
    }
    return released_click;
  }

  // advances yaw around the vertical axis while not held
  void advance(const canvas &cv, float dt, float yaw_period = 6.0f) noexcept {
    if (!auto_rotate)
      return;
    if (cv.active && ImGui::IsMouseDown(ImGuiMouseButton_Left))
      return;
    advance_cycle(yaw, dt, yaw_period, 360.0f);
  }

  // builds a precomputed per-frame orthographic projection centered in cv
  [[nodiscard]] orbit_view view(const canvas &cv, float scale) const noexcept {
    constexpr float deg_to_rad = std::numbers::pi_v<float> / 180.0f; // degrees to radians factor
    const float safe_scale = detail::min_finite(scale, 0.0f, 0.0f);
    const float safe_yaw = std::isfinite(yaw) ? yaw : 0.0f;
    const float safe_pitch = std::isfinite(pitch) ? pitch : 0.0f;
    return {
        ImVec2{cv.origin.x + 0.5f * cv.size.x, cv.origin.y + 0.5f * cv.size.y},
        safe_scale,
        std::cos(safe_yaw * deg_to_rad),
        std::sin(safe_yaw * deg_to_rad),
        std::cos(safe_pitch * deg_to_rad),
        std::sin(safe_pitch * deg_to_rad),
        cv.origin,
        ImVec2{cv.origin.x + cv.size.x, cv.origin.y + cv.size.y},
    };
  }
};

} // namespace s::gui

#endif // S_GUI_CANVAS_
