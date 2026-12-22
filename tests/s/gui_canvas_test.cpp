// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <array>
#include <cmath>
#include <limits>
#include <vector>

#include "s/gui_canvas.h"
#include "s/test.h"

namespace {

// RAII harness owning a headless SDL2 window/renderer and Dear ImGui context
class headless_canvas {
  s::sdl2 _sdl{"gui_canvas_test"};
  s::ig _ig{_sdl};

public:
  headless_canvas() { SDL_SetWindowSize(_sdl.window(), 1280, 720); }

  // runs one complete headless SDL2 + Dear ImGui frame invoking fn
  template <typename Fn> void run_frame(Fn &&fn) {
    _sdl.begin_frame();
    _ig.begin_frame();
    fn();
    _ig.end_frame();
    _sdl.end_frame();
  }
};

// tests centered_rect pixel snapping and invalid size fallbacks
void test_centered_rect() {
  const auto [p0, p1] = s::gui::centered_rect({10.5f, 20.5f}, 10.0f);
  CHECK(p0.x == 5.0f && p0.y == 15.0f);
  CHECK(p1.x == 15.0f && p1.y == 25.0f);

  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const auto [n0, n1] = s::gui::centered_rect({4.0f, 4.0f}, -5.0f);
  CHECK(n1.x - n0.x == 1.0f && n1.y - n0.y == 1.0f);
  const auto [q0, q1] = s::gui::centered_rect({4.0f, 4.0f}, qnan);
  CHECK(q1.x - q0.x == 1.0f && q1.y - q0.y == 1.0f);
}

// tests fit_plot aspect ratios and invalid input guards
void test_fit_plot_pure() {
  const ImVec2 sq = s::gui::fit_plot({200.0f, 100.0f}, 1.0f, 1.0f);
  CHECK(sq.x == 100.0f && sq.y == 100.0f);

  const ImVec2 wide = s::gui::fit_plot({200.0f, 200.0f}, 2.0f, 1.0f);
  CHECK(wide.x == 200.0f && wide.y == 100.0f);

  const ImVec2 tall = s::gui::fit_plot({200.0f, 300.0f}, 0.5f, 1.0f);
  CHECK(tall.x == 150.0f && tall.y == 300.0f);

  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const ImVec2 bad1 = s::gui::fit_plot({200.0f, 200.0f}, 0.0f, 1.0f);
  const ImVec2 bad2 = s::gui::fit_plot({200.0f, 200.0f}, qnan, 1.0f);
  CHECK(bad1.x == 1.0f && bad1.y == 1.0f);
  CHECK(bad2.x == 1.0f && bad2.y == 1.0f);
}

// tests animation wrapping, delta calculation, triangle waves, and cycle stepping
void test_animation() {
  CHECK_NEAR(s::gui::wrap_period(7.5f, 6.0f), 1.5f, 1e-6f);
  CHECK_NEAR(s::gui::wrap_period(-1.5f, 6.0f), 4.5f, 1e-6f);
  CHECK_NEAR(s::gui::wrap_period(6.0f, 6.0f), 0.0f, 1e-6f);
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  CHECK(s::gui::wrap_period(1.0f, 0.0f) == 0.0f);
  CHECK(s::gui::wrap_period(qnan, 6.0f) == 0.0f);

  CHECK_NEAR(s::gui::cycle_delta(1.5f, 6.0f, 2.0f), 0.5f, 1e-6f);
  CHECK(s::gui::cycle_delta(-1.0f, 6.0f, 2.0f) == 0.0f);
  CHECK(s::gui::cycle_delta(1.0f, 0.0f, 2.0f) == 0.0f);
  CHECK(s::gui::cycle_delta(qnan, 6.0f, 2.0f) == 0.0f);

  CHECK_NEAR(s::gui::ping_pong(0.0f), 0.0f, 1e-6f);
  CHECK_NEAR(s::gui::ping_pong(0.5f), 0.5f, 1e-6f);
  CHECK_NEAR(s::gui::ping_pong(1.0f), 1.0f, 1e-6f);
  CHECK_NEAR(s::gui::ping_pong(1.5f), 0.5f, 1e-6f);
  CHECK_NEAR(s::gui::ping_pong(2.0f), 0.0f, 1e-6f);
  CHECK_NEAR(s::gui::ping_pong(-0.5f), 0.5f, 1e-6f);

  float value = 5.0f;
  s::gui::advance_cycle(value, 2.0f, 6.0f, 6.0f);
  CHECK_NEAR(value, 1.0f, 1e-6f);

  float phase = 0.0f;
  CHECK_NEAR(s::gui::advance_ping_pong(phase, 3.0f, 4.0f), 0.5f, 1e-6f);
  CHECK_NEAR(phase, 1.5f, 1e-6f);
}

// tests orthographic 3D projection, angle wrapping, auto_rotate, and NaN guards
void test_orbit_projection() {
  const s::gui::canvas cv{{100.0f, 200.0f}, {300.0f, 300.0f}, nullptr, false, false, false, false};
  s::gui::orbit_3d orbit{0.0f, 0.0f, true, false};
  const auto v0 = orbit.view(cv, 100.0f);
  const auto p0 = v0.project(1.0f, 0.5f, 0.0f);
  CHECK_NEAR(p0.x, 350.0f, 1e-4f);
  CHECK_NEAR(p0.y, 300.0f, 1e-4f);
  CHECK_NEAR(p0.depth, 0.0f, 1e-4f);

  orbit.yaw = 90.0f;
  const auto v90 = orbit.view(cv, 100.0f);
  const auto p90 = v90.project(1.0f, 0.0f, 0.0f);
  CHECK_NEAR(p90.x, 250.0f, 1e-4f);
  CHECK_NEAR(p90.depth, -1.0f, 1e-4f);

  orbit.yaw = 0.0f;
  orbit.advance(cv, 1.5f, 6.0f);
  CHECK_NEAR(orbit.yaw, 90.0f, 1e-4f);
  orbit.auto_rotate = false;
  orbit.advance(cv, 1.5f, 6.0f);
  CHECK_NEAR(orbit.yaw, 90.0f, 1e-4f);

  const float qnan = std::numeric_limits<float>::quiet_NaN();
  orbit.yaw = qnan;
  orbit.pitch = qnan;
  const auto vn = orbit.view(cv, qnan);
  CHECK(vn.scale == 0.0f && std::isfinite(vn.cyaw) && std::isfinite(vn.cpitch));
  vn.draw_axis(nullptr, p0, p90, "x");
}

// tests canvas/plot helpers, null guards, pixel-grid merging, and draw_axis_line bounds termination
void test_canvas_and_draw_primitives(headless_canvas &gui) {
  // null drawlist guards are safe no-ops
  const std::array<ImU32, 4> px = {IM_COL32(255, 0, 0, 255), IM_COL32(255, 0, 0, 255), 0, IM_COL32(0, 0, 255, 255)};
  s::gui::draw_text_centered(nullptr, {0, 0}, 0, "x");
  s::gui::draw_square_centered(nullptr, {0, 0}, 10.0f, 0);
  s::gui::draw_arc_quad(nullptr, {0, 0}, 10.0f, 20.0f, 0.0f, 0.25f, 0);
  s::gui::draw_pixel_grid(nullptr, {0, 0}, {10, 10}, 2, px);
  s::gui::draw_axis_line(nullptr, {0, 0}, {10, 0}, "x");

  gui.run_frame([&] {
    ImGui::SetNextWindowPos({0.0f, 0.0f});
    ImGui::SetNextWindowSize({600.0f, 400.0f});
    ImGui::Begin("cv_test", nullptr, ImGuiWindowFlags_NoDecoration);

    const auto cv = s::gui::make_canvas("##c", {120.0f, 80.0f});
    CHECK(cv.draw != nullptr);
    CHECK(cv.size.x == 120.0f && cv.size.y == 80.0f);
    (void)cv.mouse_rel();

    const auto sq = s::gui::make_square_canvas("##sq", true);
    CHECK(sq.size.x == sq.size.y && sq.size.x >= 1.0f);

    const auto pl = s::gui::make_fitted_plot("##fp", 2.0f, 1.0f, "x", "y", {0.0f, 0.0f}, 2.0f);
    const ImVec2 p00 = pl.to_screen(0.0f, 0.0f);
    const ImVec2 p11 = pl.to_screen(1.0f, 1.0f);
    CHECK_NEAR(p00.x, pl.origin.x, 1e-4f);
    CHECK_NEAR(p00.y, pl.origin.y + pl.size.y, 1e-4f);
    CHECK_NEAR(p11.x, pl.origin.x + pl.size.x, 1e-4f);
    CHECK_NEAR(p11.y, pl.origin.y, 1e-4f);
    const ImVec2 uv = pl.mouse_uv();
    CHECK(uv.x >= 0.0f && uv.x <= 1.0f && uv.y >= 0.0f && uv.y <= 1.0f);

    // bad inputs emit zero geometry
    const int vtx_bad0 = cv.draw->VtxBuffer.Size;
    const float qnan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    s::gui::draw_pixel_grid(cv.draw, {0, 0}, {20, 20}, 0, px);
    s::gui::draw_pixel_grid(cv.draw, {0, 0}, {20, 20}, 3, px);
    s::gui::draw_pixel_grid(cv.draw, {0, 0}, {0, 20}, 2, px);
    s::gui::draw_pixel_grid(cv.draw, {qnan, 0}, {20, 20}, 2, px);
    s::gui::draw_pixel_grid(cv.draw, {0, inf}, {20, 20}, 2, px);
    s::gui::draw_arc_quad(cv.draw, {qnan, 0}, 10.0f, 20.0f, 0.0f, 0.1f, IM_COL32(255, 0, 0, 255));
    s::gui::draw_arc_quad(cv.draw, {0, 0}, 10.0f, inf, 0.0f, 0.1f, IM_COL32(255, 0, 0, 255));
    s::gui::draw_arc_quad(cv.draw, {0, 0}, -1.0f, 20.0f, 0.0f, 0.1f, IM_COL32(255, 0, 0, 255));
    s::gui::draw_arc_quad(cv.draw, {0, 0}, 10.0f, 10.0f, 0.0f, 0.1f, IM_COL32(255, 0, 0, 255));
    s::gui::draw_arc_quad(cv.draw, {0, 0}, 10.0f, 20.0f, 0.2f, 0.2f, IM_COL32(255, 0, 0, 255));
    s::gui::draw_axis_line(cv.draw, {0, 0}, {10, 0}, "x", {10, 0}, {5, 10});
    s::gui::draw_axis_line(cv.draw, {qnan, 0}, {10, 0}, "x");
    CHECK(cv.draw->VtxBuffer.Size == vtx_bad0);

    // draw_arc_quad keeps AA fringes outside [r_in, r_out] for normal and swapped inputs
    const auto check_arc_aa = [&](float r_in, float r_out, float t0, float t1) {
      const ImVec2 center{200.0f, 200.0f};
      const int vtx_arc0 = cv.draw->VtxBuffer.Size;
      s::gui::draw_arc_quad(cv.draw, center, r_in, r_out, t0, t1, IM_COL32(255, 0, 0, 255));
      const int vtx_arc1 = cv.draw->VtxBuffer.Size;
      CHECK(vtx_arc1 > vtx_arc0);
      bool has_aa_in = false;
      bool has_aa_out = false;
      for (int i = vtx_arc0; i < vtx_arc1; ++i) {
        const ImDrawVert &v = cv.draw->VtxBuffer[i];
        const float r = std::hypot(v.pos.x - center.x, v.pos.y - center.y);
        if ((v.col & IM_COL32_A_MASK) != 0) {
          CHECK(r > 50.0f && r < 100.0f);
        } else {
          if (r < 50.0f)
            has_aa_in = true;
          if (r > 100.0f)
            has_aa_out = true;
        }
      }
      CHECK(has_aa_in && has_aa_out);
    };
    check_arc_aa(50.0f, 100.0f, 0.0f, 0.1f);
    check_arc_aa(100.0f, 50.0f, 0.1f, 0.0f);

    // 2x2 {red, red, 0, blue} merges top row into 1 quad and skips 0 -> 2 quads (8 verts, 12 indices)
    const int vtx_px0 = cv.draw->VtxBuffer.Size;
    const int idx_px0 = cv.draw->IdxBuffer.Size;
    s::gui::draw_pixel_grid(cv.draw, cv.origin, {20.0f, 20.0f}, 2, px);
    CHECK(cv.draw->VtxBuffer.Size - vtx_px0 == 8);
    CHECK(cv.draw->IdxBuffer.Size - idx_px0 == 12);

    // size < res skips zero-area rects: 1x1 over 2x2 distinct colors at integer origin emits 1 quad
    const std::array<ImU32, 4> distinct = {IM_COL32(255, 0, 0, 255), IM_COL32(0, 255, 0, 255), IM_COL32(0, 0, 255, 255),
                                           IM_COL32(255, 255, 0, 255)};
    const int vtx_small0 = cv.draw->VtxBuffer.Size;
    const int idx_small0 = cv.draw->IdxBuffer.Size;
    s::gui::draw_pixel_grid(cv.draw, {10.0f, 10.0f}, {1.0f, 1.0f}, 2, distinct);
    CHECK(cv.draw->VtxBuffer.Size - vtx_small0 == 4);
    CHECK(cv.draw->IdxBuffer.Size - idx_small0 == 6);

    // multiply-before-divide avoids 1 px right/bottom shortfalls on non-power-of-2 grids
    const std::vector<ImU32> filled_35(35u * 35u, IM_COL32(255, 0, 0, 255));
    const int vtx_35 = cv.draw->VtxBuffer.Size;
    s::gui::draw_pixel_grid(cv.draw, {420.0f, 100.0f}, {579.0f, 579.0f}, 35, filled_35);
    float max_x = 0.0f;
    float max_y = 0.0f;
    for (int i = vtx_35; i < cv.draw->VtxBuffer.Size; ++i) {
      max_x = std::max(max_x, cv.draw->VtxBuffer[i].pos.x);
      max_y = std::max(max_y, cv.draw->VtxBuffer[i].pos.y);
    }
    CHECK(max_x == 999.0f);
    CHECK(max_y == 679.0f);

    // extreme coordinates and default +/-1e9 bounds terminate immediately with bounded geometry
    const int vtx_ax0 = cv.draw->VtxBuffer.Size;
    s::gui::draw_axis_line(cv.draw, {0.0f, 0.0f}, {1e8f, 0.0f}, "x");
    s::gui::draw_axis_line(cv.draw, {-1e8f, 0.0f}, {1e8f, 0.0f}, "x");
    const int emitted = cv.draw->VtxBuffer.Size - vtx_ax0;
    CHECK(emitted > 0 && emitted < 20000);

    ImGui::End();
  });
}

} // namespace

int main() {
  SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
  test_centered_rect();
  test_fit_plot_pure();
  test_animation();
  test_orbit_projection();
  {
    headless_canvas gui;
    test_canvas_and_draw_primitives(gui);
  }
  return s::test::finish();
}
