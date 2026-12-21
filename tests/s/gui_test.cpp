// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

#include "s/gui.h"
#include "test.h"

namespace {

// RAII harness owning a headless SDL2 window/renderer and Dear ImGui context
class headless_gui {
  s::sdl2 _sdl{"gui_test"};
  s::ig _ig{_sdl};

public:
  headless_gui() { SDL_SetWindowSize(_sdl.window(), 1280, 720); }

  // runs one complete headless SDL2 + Dear ImGui frame invoking fn
  template <typename Fn> void run_frame(Fn &&fn) {
    _sdl.begin_frame();
    _ig.begin_frame();
    fn();
    _ig.end_frame();
    _sdl.end_frame();
  }
};

// tests golden-ratio spacing metrics and non-finite/negative input guards
void test_spacing() {
  const auto sp = s::gui::make_spacing(16.0f);
  CHECK(sp.edge == 16.0f);
  CHECK(sp.tile == 26.0f);
  CHECK(sp.section == 10.0f);
  CHECK(sp.item == 6.0f);
  CHECK(sp.tight == 4.0f);
  CHECK(sp.micro == 2.0f);
  CHECK(sp.user_right() + sp.visual_left() == sp.tile);

  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  for (float bad : {0.0f, -8.0f, qnan, inf, -inf}) {
    const auto z = s::gui::make_spacing(bad);
    CHECK(z.edge == 0.0f && z.tile == 0.0f && z.section == 0.0f);
    CHECK(z.item == 0.0f && z.tight == 0.0f && z.micro == 0.0f);
    CHECK(z.user_right() == 0.0f && z.visual_left() == 0.0f);
  }
}

// tests monochrome four-tone theme generation, clamping, contrast choice, and accents
void test_theme() {
  const auto dark = s::gui::make_theme(0.0f);
  CHECK_NEAR(dark.bg_l, 0.0f, 1e-6f);
  CHECK(dark.high_l > dark.bg_l);
  CHECK(dark.contrast_u32(0.0f) == dark.high_u32);
  CHECK(dark.contrast_u32(1.0f) == dark.bg_u32);
  CHECK_NEAR(dark.ok.x, 115.0f / 255.0f, 1e-6f);
  CHECK_NEAR(dark.ok.y, 225.0f / 255.0f, 1e-6f);
  CHECK_NEAR(dark.ok.z, 125.0f / 255.0f, 1e-6f);
  CHECK_NEAR(dark.warn.x, 218.0f / 255.0f, 1e-6f);
  CHECK_NEAR(dark.error.x, 254.0f / 255.0f, 1e-6f);

  const auto mid = s::gui::make_theme(0.50f);
  CHECK(mid.high_l > mid.bg_l);

  const auto light = s::gui::make_theme(1.0f);
  CHECK_NEAR(light.bg_l, 1.0f, 1e-6f);
  CHECK(light.high_l < light.bg_l);
  CHECK(light.contrast_u32(1.0f) == light.high_u32);
  CHECK(light.contrast_u32(0.0f) == light.bg_u32);

  const float qnan = std::numeric_limits<float>::quiet_NaN();
  CHECK_NEAR(s::gui::make_theme(-1.0f).bg_l, 0.0f, 1e-6f);
  CHECK_NEAR(s::gui::make_theme(2.0f).bg_l, 1.0f, 1e-6f);
  CHECK_NEAR(s::gui::make_theme(qnan).bg_l, 0.0f, 1e-6f);
}

// tests fmt_int, fmt_float, and fmt_vec alignment and -0.0 suppression
void test_formatting() {
  CHECK(s::gui::fmt_int(7, 3) == "  7");
  CHECK(s::gui::fmt_int(7, 3, true) == " +7");
  CHECK(s::gui::fmt_int(-7, 3, true) == " -7");
  CHECK(s::gui::fmt_int(7, 0) == "7");
  CHECK(s::gui::fmt_int(std::size_t{42}, 4) == "  42");

  CHECK(s::gui::fmt_float(1.25, 2, 2) == " 1.25");
  CHECK(s::gui::fmt_float(-1e-9, 1, 3) == "0.000");
  CHECK(s::gui::fmt_float(0.5, 1, 2, true) == "+0.50");
  CHECK(s::gui::fmt_float(1.0, 1, -3) == "1");
  CHECK(s::gui::fmt_float(1.0, 1, 20).size() == 14);

  CHECK(s::gui::fmt_vec({1, 2, 3}, 2) == " 1   2   3");
  CHECK(s::gui::fmt_vec({0.5f, -1.0f}, 1, 2, true) == "+0.50  -1.00");
  CHECK(s::gui::fmt_vec("a", "b", "c") == "a  b  c");
}

// tests slider format validation, precision overflow cap, rounding, and scoped_value RAII
void test_slider_fmt_and_scoped_value() {
  CHECK(s::gui::detail::valid_slider_fmt<int>("%d"));
  CHECK(s::gui::detail::valid_slider_fmt<int>("%02dpx"));
  CHECK(!s::gui::detail::valid_slider_fmt<int>("%.2f"));
  CHECK(!s::gui::detail::valid_slider_fmt<int>("%d %d"));
  CHECK(!s::gui::detail::valid_slider_fmt<int>(nullptr));
  CHECK(!s::gui::detail::valid_slider_fmt<int>(""));

  CHECK(s::gui::detail::valid_slider_fmt<float>("%.3f"));
  CHECK(s::gui::detail::valid_slider_fmt<float>("%% %.2f%%"));
  CHECK(!s::gui::detail::valid_slider_fmt<float>("%d"));
  CHECK(!s::gui::detail::valid_slider_fmt<float>("%.2147483648f"));
  CHECK(!s::gui::detail::valid_slider_fmt<float>("%123f"));

  CHECK(std::string{s::gui::detail::safe_slider_fmt<int>("%.2f")} == "%d");
  CHECK(std::string{s::gui::detail::safe_slider_fmt<float>("%.2147483648f")} == "%.3f");

  CHECK(s::gui::detail::format_precision("%f") == -1);
  CHECK(s::gui::detail::format_precision("%.3f") == 3);
  CHECK(s::gui::detail::format_precision("%% %.2f") == 2);
  CHECK(s::gui::detail::format_precision("%.2147483648f") == 9);

  const float r0 = s::gui::detail::round_to_format(-0.0001f, "%.2f");
  CHECK(r0 == 0.0f && !std::signbit(r0));
  CHECK_NEAR(s::gui::detail::round_to_format(1.236f, "%.2f"), 1.24f, 1e-6f);
  CHECK(s::gui::detail::format_slider_value("%.2f", 1.5f) == "1.50");
  CHECK(s::gui::detail::format_slider_value("%d", 12) == "12");

  int value = 10;
  {
    s::gui::detail::scoped_value guard(value, 42);
    CHECK(value == 42);
  }
  CHECK(value == 10);
  try {
    s::gui::detail::scoped_value guard(value, 99);
    CHECK(value == 99);
    throw std::runtime_error("unwind");
  } catch (const std::runtime_error &) {
  }
  CHECK(value == 10);
}

// tests frame, tabs, nested tiles, splits, overlay, tooltip gating, and popup_open across levels
void test_layout_and_popups(headless_gui &gui) {
  auto &st = s::gui::detail::state();

  // tab() outside frame() and overlay() outside tile() are safe no-ops
  bool ran_outside = false;
  s::gui::tab("outside", [&] { ran_outside = true; }, [] {});
  CHECK(!ran_outside);
  const float before_y = st.tile_top_right.y;
  s::gui::overlay("ignored");
  CHECK(st.tile_top_right.y == before_y);

  // select_tab switches to "second" on the following frame; re-entrant frame() is ignored
  bool running = true;
  bool reentrant_ran = false;
  auto draw_two_tabs = [&] {
    s::gui::frame(running, [&] {
      s::gui::frame(running, [&] { reentrant_ran = true; });
      s::gui::tab("first", [&] {}, [&] {});
      s::gui::tab(
          "second",
          [&] {
            s::gui::tile("outer", [&] {
              CHECK(st.edges.left == 0.0f && st.edges.right == 0.0f);
              CHECK(st.edges.top == 0.0f && st.edges.bottom == 0.0f);
              const float top_y = st.tile_top_right.y;
              s::gui::overlay("info");
              CHECK(st.tile_top_right.y > top_y);
              s::gui::tile("inner", [&] {
                CHECK(st.edges.left == 0.0f && st.edges.top == 0.0f);
                CHECK(st.user_tile_count == 0);
              });
              CHECK(st.user_tile_count == 1);
              s::gui::hstack(
                  [&] {
                    CHECK(st.edges.left == 0.0f && st.edges.right == 0.0f);
                    CHECK(st.edges.top == 0.0f && st.edges.bottom == 0.0f);
                  },
                  [&] { CHECK(st.edges.left == 0.0f && st.edges.right == 0.0f); });
            });
          },
          [&] { s::gui::vstack([&] { s::gui::tile("v1", [] {}); }, [&] { s::gui::tile("v2", [] {}); }); });
    });
  };
  s::gui::select_tab("second");
  gui.run_frame(draw_two_tabs);
  gui.run_frame(draw_two_tabs);
  CHECK(!reentrant_ran);
  CHECK(st.active_tab == "second");

  // tooltip gating with mouse_moved and popup_open across root and nested popup levels
  {
    s::gui::detail::scoped_value mv_guard(st.mouse_moved, false);
    bool tip_ran = false;
    gui.run_frame([&] {
      s::gui::frame(running, [&] {
        s::gui::tab(
            "tip", [&] { s::gui::tile("t", [&] { s::gui::tooltip("tip", 200.0f, [&] { tip_ran = true; }); }); }, [] {});
      });
    });
    CHECK(!tip_ran);
  }
  {
    s::gui::detail::scoped_value mv_guard(st.mouse_moved, true);
    bool tip_ran = false;
    gui.run_frame([&] {
      s::gui::frame(running, [&] {
        s::gui::tab(
            "tip", [&] { s::gui::tile("t", [&] { s::gui::tooltip("tip", 200.0f, [&] { tip_ran = true; }); }); }, [] {});
      });
    });
    CHECK(tip_ran);
  }

  // popup_open returns true both at root level and inside BeginPopup
  bool open_at_root = false;
  bool open_in_popup = false;
  bool tip_during_popup = false;
  auto draw_pop = [&] {
    s::gui::frame(running, [&] {
      s::gui::tab(
          "pop",
          [&] {
            CHECK(!s::gui::popup_open());
            ImGui::OpenPopup("##test_popup");
            open_at_root = s::gui::popup_open();
            if (ImGui::BeginPopup("##test_popup")) {
              open_in_popup = s::gui::popup_open();
              s::gui::tooltip("blocked", 160.0f, [&] { tip_during_popup = true; });
              ImGui::EndPopup();
            }
          },
          [] {});
    });
  };
  s::gui::select_tab("pop");
  gui.run_frame(draw_pop);
  if (!open_at_root)
    gui.run_frame(draw_pop);
  CHECK(open_at_root);
  CHECK(open_in_popup);
  CHECK(!tip_during_popup);
}

// tests widgets, edge-case bounds, keyboard slider edit mode, and run() re-entrancy guard
void test_controls_and_slider_nav(headless_gui &gui) {
  auto &st = s::gui::detail::state();
  enum class mode { alpha, beta };

  bool running = true;
  bool flag = false;
  int int_val = 5;
  float flt_val = 0.5f;
  float lo = 0.2f;
  float hi = 0.8f;
  int strip_vals[3] = {10, 20, 30};
  bool strip_en[2] = {true, false};
  int combo_i = 99;
  mode combo_e = mode::alpha;
  int radio_i = 0;
  mode radio_e = mode::beta;
  const float qnan = std::numeric_limits<float>::quiet_NaN();

  auto draw_widgets = [&] {
    s::gui::frame(running, [&] {
      s::gui::tab(
          "widgets",
          [&] {
            s::gui::tile("w", [&] {
              s::gui::text("t", "value");
              s::gui::text_warn("tw", "val", true, "clamped");
              s::gui::number("n", "42", nullptr, "  (ok)");
              s::gui::swatch("sw", {{IM_COL32(255, 0, 0, 255), "r", IM_COL32(255, 255, 255, 255)}}, 0.0f, "note");
              s::gui::gap();
              (void)s::gui::checkbox("cb", flag);
              (void)s::gui::button("btn", "press");
              CHECK(s::gui::button_grid("bg_empty", std::span<const char *const>{}) == -1);
              CHECK(s::gui::button_grid("bg", {"a", nullptr, "c"}) == -1);
              (void)s::gui::combo("ci", combo_i, {"x", "y"});
              (void)s::gui::combo("ce", combo_e, {"alpha", "beta"});
              (void)s::gui::radio("ri", radio_i, {"x", "y"});
              (void)s::gui::radio("re", radio_e, {"alpha", "beta"});
              (void)s::gui::slider("si", int_val, 10, 0);
              (void)s::gui::slider("sf", flt_val, qnan, qnan);
              (void)s::gui::slider("sc", flt_val, 0.0f, 1.0f, [](float v) { return s::gui::fmt_float(v, 1, 2); });
              (void)s::gui::slider_range("lo", "hi", lo, hi, qnan, 1.0f);
              (void)s::gui::slider_strip("st", strip_vals, 0, 100, "s");
              (void)s::gui::slider_strip("ste", strip_vals, 0, 100, "s", strip_en);
            });
          },
          [] {});
    });
  };
  s::gui::select_tab("widgets");
  gui.run_frame(draw_widgets);
  gui.run_frame(draw_widgets);

  // verify Enter/Space locks edit mode and axis arrows adjust value without losing focus
  auto check_keyboard_slider = [&](bool vertical, ImGuiKey activate_key) {
    int v = 5;
    int other = 5;
    st.slider_edit_id = 0;
    st.slider_edit_seen = false;
    auto render_one = [&](bool focus_now) {
      gui.run_frame([&] {
        s::gui::frame(running, [&] {
          s::gui::tab(
              "nav",
              [&] {
                s::gui::tile("nav_t", [&] {
                  const auto fmt_fn = [](int x) { return std::to_string(x); };
                  (void)s::gui::detail::slider_control<false>(ImVec2{120.0f, 24.0f}, other, 0, 10, "%d", fmt_fn);
                  ImGui::PushID(vertical ? 2 : 1);
                  if (focus_now) {
                    ImGui::SetKeyboardFocusHere();
                    ImGui::SetNavCursorVisible(true);
                  }
                  if (vertical)
                    (void)s::gui::detail::slider_control<true>(ImVec2{24.0f, 100.0f}, v, 0, 10, "%d", fmt_fn);
                  else
                    (void)s::gui::detail::slider_control<false>(ImVec2{120.0f, 24.0f}, v, 0, 10, "%d", fmt_fn);
                  ImGui::PopID();
                });
              },
              [] {});
        });
      });
    };

    s::gui::select_tab("nav");
    render_one(false);
    render_one(true);
    render_one(false);
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(activate_key, true);
    render_one(false);
    const ImGuiID locked_id = st.slider_edit_id;
    CHECK(locked_id != 0);
    io.AddKeyEvent(activate_key, false);
    render_one(false);
    CHECK(st.slider_edit_id == locked_id);

    const ImGuiKey inc_key = vertical ? ImGuiKey_UpArrow : ImGuiKey_RightArrow;
    const ImGuiKey dec_key = vertical ? ImGuiKey_DownArrow : ImGuiKey_LeftArrow;
    io.AddKeyEvent(inc_key, true);
    render_one(false);
    io.AddKeyEvent(inc_key, false);
    render_one(false);
    CHECK(v == 6);
    CHECK(other == 5);
    CHECK(st.slider_edit_id == locked_id);

    io.AddKeyEvent(dec_key, true);
    render_one(false);
    io.AddKeyEvent(dec_key, false);
    render_one(false);
    CHECK(v == 5);
    CHECK(other == 5);
    CHECK(st.slider_edit_id == locked_id);

    io.AddKeyEvent(ImGuiKey_Escape, true);
    render_one(false);
    io.AddKeyEvent(ImGuiKey_Escape, false);
    render_one(false);
    CHECK(st.slider_edit_id == 0);
  };

  check_keyboard_slider(false, ImGuiKey_Enter);
  check_keyboard_slider(false, ImGuiKey_Space);
  check_keyboard_slider(true, ImGuiKey_Enter);
  check_keyboard_slider(true, ImGuiKey_Space);

  {
    s::gui::detail::scoped_value run_guard(st.in_run, true);
    CHECK_THROWS(std::logic_error, s::gui::run("nested", [](bool &) {}));
  }
}

} // namespace

int main() {
  SDL_SetHint(SDL_HINT_VIDEODRIVER, "dummy");
  test_spacing();
  test_theme();
  test_formatting();
  test_slider_fmt_and_scoped_value();
  {
    headless_gui gui;
    test_layout_and_popups(gui);
    test_controls_and_slider_nav(gui);
  }
  return test::finish();
}
