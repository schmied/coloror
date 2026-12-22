// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <cmath>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>

#include "s/gui.h"
#include "s/test.h"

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

// non-copyable, non-movable state verifying in-place construction in s::gui::run
struct non_movable {
  int count{7}; // initial counter value
  non_movable() = default;
  non_movable(const non_movable &) = delete;
  non_movable &operator=(const non_movable &) = delete;
  non_movable(non_movable &&) = delete;
  non_movable &operator=(non_movable &&) = delete;
};

// taps a keyboard key across two rendered frames (down then up)
template <typename RenderFn> void tap_key(ImGuiIO &io, ImGuiKey key, RenderFn &&render) {
  io.AddKeyEvent(key, true);
  render();
  io.AddKeyEvent(key, false);
  render();
}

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
  CHECK(s::gui::fmt_float(-0.0, 1, 3) == "0.000");
  CHECK(s::gui::fmt_float(0.0005, 1, 3) == "0.001");
  CHECK(s::gui::fmt_float(-0.0005, 1, 3) == "-0.001");
  CHECK(s::gui::fmt_float(-0.00049, 1, 3) == "0.000");
  CHECK(s::gui::fmt_float(-0.5, 1, 0) == "0");
  CHECK(s::gui::fmt_float(-0.5, 1, 0, true) == "+0");
  CHECK(s::gui::fmt_float(-5e-7, 1, 6) == "0.000000");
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
  CHECK(!s::gui::detail::valid_slider_fmt<int>("%#d"));
  CHECK(!s::gui::detail::valid_slider_fmt<int>("%#i"));
  CHECK(!s::gui::detail::valid_slider_fmt<int>(nullptr));
  CHECK(!s::gui::detail::valid_slider_fmt<int>(""));

  CHECK(s::gui::detail::valid_slider_fmt<float>("%.3f"));
  CHECK(s::gui::detail::valid_slider_fmt<float>("%#.0f"));
  CHECK(s::gui::detail::valid_slider_fmt<float>("%% %.2f%%"));
  CHECK(!s::gui::detail::valid_slider_fmt<float>("%d"));
  CHECK(!s::gui::detail::valid_slider_fmt<float>("%.2147483648f"));
  CHECK(!s::gui::detail::valid_slider_fmt<float>("%123f"));

  CHECK(std::string{s::gui::detail::safe_slider_fmt<int>("%.2f")} == "%d");
  CHECK(std::string{s::gui::detail::safe_slider_fmt<float>("%.2147483648f")} == "%.3f");

  CHECK(s::gui::detail::format_precision("%f") == -1);
  CHECK(s::gui::detail::format_precision("%.3f") == 3);
  CHECK(s::gui::detail::format_precision("%.2e") == -1);
  CHECK(s::gui::detail::format_precision("%.2E") == -1);
  CHECK(s::gui::detail::format_precision("%.2g") == -1);
  CHECK(s::gui::detail::format_precision("%.2G") == -1);
  CHECK(s::gui::detail::format_precision("%% %.2f") == 2);
  CHECK(s::gui::detail::format_precision("%d.2f") == -1);
  CHECK(s::gui::detail::format_precision("%+06.2f") == 2);
  CHECK(s::gui::detail::format_precision("%.f") == 0);
  CHECK(s::gui::detail::format_precision("%.2147483648f") == 9);

  const float r0 = s::gui::detail::round_to_format(-0.0001f, "%.2f");
  CHECK(r0 == 0.0f && !std::signbit(r0));
  CHECK_NEAR(s::gui::detail::round_to_format(1.236f, "%.2f"), 1.24f, 1e-6f);
  CHECK_NEAR(s::gui::detail::round_to_format(0.0005f, "%.2e"), 0.0005f, 1e-7f);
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

  // hstack in user_area resets user_tile_count per slot and aligns sibling tiles
  int slot0_count = -1;
  int slot1_count = -1;
  float slot0_y = -1.0f;
  float slot1_y = -2.0f;
  auto draw_user_hstack = [&] {
    s::gui::frame(running, [&] {
      s::gui::tab(
          "user_split",
          [&] {
            s::gui::tile("top", [] {});
            s::gui::hstack(
                [&] {
                  slot0_count = st.user_tile_count;
                  s::gui::tile("left", [&] { slot0_y = ImGui::GetCursorScreenPos().y; });
                },
                [&] {
                  slot1_count = st.user_tile_count;
                  s::gui::tile("right", [&] { slot1_y = ImGui::GetCursorScreenPos().y; });
                });
          },
          [] {});
    });
  };
  s::gui::select_tab("user_split");
  gui.run_frame(draw_user_hstack);
  gui.run_frame(draw_user_hstack);
  CHECK(slot0_count == 0);
  CHECK(slot1_count == 0);
  CHECK_NEAR(slot0_y, slot1_y, 1e-4f);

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
              s::gui::checkbox("cb", flag);
              (void)s::gui::button("btn", "press");
              CHECK(s::gui::button_grid("bg_empty", std::span<const char *const>{}) == -1);
              CHECK(s::gui::button_grid("bg", {"a", nullptr, "c"}) == -1);
              s::gui::combo("ci", combo_i, {"x", "y"});
              s::gui::combo("ce", combo_e, {"alpha", "beta"});
              s::gui::radio("ri", radio_i, {"x", "y"});
              s::gui::radio("re", radio_e, {"alpha", "beta"});
              s::gui::slider("si", int_val, 10, 0);
              s::gui::slider("sf", flt_val, qnan, qnan);
              s::gui::slider("sc", flt_val, 0.0f, 1.0f, [](float v) { return s::gui::fmt_float(v, 1, 2); });
              s::gui::slider_range("lo", "hi", lo, hi, qnan, 1.0f);
              s::gui::slider_strip("st", strip_vals, 0, 100, "s");
              s::gui::slider_strip("ste", strip_vals, 0, 100, "s", strip_en);
            });
          },
          [] {});
    });
  };
  s::gui::select_tab("widgets");
  gui.run_frame(draw_widgets);
  gui.run_frame(draw_widgets);

  // button_grid with zero spacing and empty/null labels avoids division by zero
  auto draw_zero_spacing_buttons = [&] {
    s::gui::frame(
        running,
        [&] {
          s::gui::tab(
              "zero_bg",
              [&] {
                s::gui::tile("t", [&] {
                  CHECK(s::gui::button_grid("empty_str", {""}) == -1);
                  CHECK(s::gui::button_grid("null_str", {nullptr}) == -1);
                });
              },
              [] {});
        },
        s::gui::layout{.spacing = 0.0f});
  };
  s::gui::select_tab("zero_bg");
  gui.run_frame(draw_zero_spacing_buttons);
  gui.run_frame(draw_zero_spacing_buttons);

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
                  s::gui::detail::slider_control<false>(ImVec2{120.0f, 24.0f}, other, 0, 10, "%d", fmt_fn);
                  ImGui::PushID(vertical ? 2 : 1);
                  if (focus_now) {
                    ImGui::SetKeyboardFocusHere();
                    ImGui::SetNavCursorVisible(true);
                  }
                  if (vertical)
                    s::gui::detail::slider_control<true>(ImVec2{24.0f, 100.0f}, v, 0, 10, "%d", fmt_fn);
                  else
                    s::gui::detail::slider_control<false>(ImVec2{120.0f, 24.0f}, v, 0, 10, "%d", fmt_fn);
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
    tap_key(io, inc_key, [&] { render_one(false); });
    CHECK(v == 6);
    CHECK(other == 5);
    CHECK(st.slider_edit_id == locked_id);

    tap_key(io, dec_key, [&] { render_one(false); });
    CHECK(v == 5);
    CHECK(other == 5);
    CHECK(st.slider_edit_id == locked_id);

    tap_key(io, ImGuiKey_Escape, [&] { render_one(false); });
    CHECK(st.slider_edit_id == 0);
  };

  check_keyboard_slider(false, ImGuiKey_Enter);
  check_keyboard_slider(false, ImGuiKey_Space);
  check_keyboard_slider(true, ImGuiKey_Enter);
  check_keyboard_slider(true, ImGuiKey_Space);

  // verify s::gui::active() reflects keyboard edit mode on s::gui::slider and resets on non-editing fields
  {
    int fv = 5;
    bool slider_active = false;
    bool text_active = true;
    st.slider_edit_id = 0;
    st.slider_edit_seen = false;
    auto render_field = [&](bool focus_now) {
      gui.run_frame([&] {
        s::gui::frame(running, [&] {
          s::gui::tab(
              "field_nav",
              [&] {
                s::gui::tile("field_nav_t", [&] {
                  if (focus_now) {
                    ImGui::SetKeyboardFocusHere();
                    ImGui::SetNavCursorVisible(true);
                  }
                  s::gui::slider("fslider", fv, 0, 10);
                  slider_active = s::gui::active();
                  s::gui::text("ftext", "plain");
                  text_active = s::gui::active();
                });
              },
              [] {});
        });
      });
    };
    s::gui::select_tab("field_nav");
    render_field(false);
    render_field(true);
    render_field(false);
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_Enter, true);
    render_field(false);
    const ImGuiID locked_id = st.slider_edit_id;
    CHECK(locked_id != 0);
    io.AddKeyEvent(ImGuiKey_Enter, false);
    render_field(false);
    CHECK(st.slider_edit_id == locked_id);
    CHECK(slider_active);
    CHECK(!text_active);
    tap_key(io, ImGuiKey_Escape, [&] { render_field(false); });
    CHECK(st.slider_edit_id == 0);
    CHECK(!slider_active);
    CHECK(!text_active);
  }

  // verify int slider keyboard stepping clamps at INT_MAX/INT_MIN without 32-bit long overflow
  {
    const auto check_int_bound = [&](int init, int min_v, int max_v, ImGuiKey key) {
      int iv = init;
      st.slider_edit_id = 0;
      st.slider_edit_seen = false;
      auto render_bound = [&](bool focus_now) {
        gui.run_frame([&] {
          s::gui::frame(running, [&] {
            s::gui::tab(
                "int_bound",
                [&] {
                  s::gui::tile("int_bound_t", [&] {
                    if (focus_now) {
                      ImGui::SetKeyboardFocusHere();
                      ImGui::SetNavCursorVisible(true);
                    }
                    s::gui::slider("bound", iv, min_v, max_v);
                  });
                },
                [] {});
          });
        });
      };
      s::gui::select_tab("int_bound");
      render_bound(false);
      render_bound(true);
      render_bound(false);
      ImGuiIO &io = ImGui::GetIO();
      io.AddKeyEvent(ImGuiKey_Enter, true);
      render_bound(false);
      CHECK(st.slider_edit_id != 0);
      io.AddKeyEvent(ImGuiKey_Enter, false);
      render_bound(false);
      tap_key(io, key, [&] { render_bound(false); });
      CHECK(iv == init);
      tap_key(io, ImGuiKey_Escape, [&] { render_bound(false); });
      CHECK(st.slider_edit_id == 0);
    };
    check_int_bound(std::numeric_limits<int>::max(), 0, std::numeric_limits<int>::max(), ImGuiKey_RightArrow);
    check_int_bound(std::numeric_limits<int>::min(), std::numeric_limits<int>::min(), 0, ImGuiKey_LeftArrow);
  }

  // verify slider_edit_id clears at the end of the same frame a locked slider disappears on tab switch
  {
    int tv = 5;
    st.slider_edit_id = 0;
    st.slider_edit_seen = false;
    auto render_switch = [&](bool focus_now) {
      gui.run_frame([&] {
        s::gui::frame(running, [&] {
          s::gui::tab(
              "edit_tab",
              [&] {
                s::gui::tile("edit_tab_t", [&] {
                  if (focus_now) {
                    ImGui::SetKeyboardFocusHere();
                    ImGui::SetNavCursorVisible(true);
                  }
                  s::gui::slider("tslider", tv, 0, 10);
                });
              },
              [] {});
          s::gui::tab("other_tab", [] {}, [] {});
        });
      });
    };
    s::gui::select_tab("edit_tab");
    render_switch(false);
    render_switch(true);
    render_switch(false);
    ImGuiIO &io = ImGui::GetIO();
    io.AddKeyEvent(ImGuiKey_Enter, true);
    render_switch(false);
    io.AddKeyEvent(ImGuiKey_Enter, false);
    CHECK(st.slider_edit_id != 0);
    s::gui::select_tab("other_tab");
    render_switch(false);
    if (st.active_tab != "other_tab")
      render_switch(false);
    CHECK(st.active_tab == "other_tab");
    CHECK(st.slider_edit_id == 0);
  }

  // verify slider_range recovers cleanly when the partner endpoint starts as NaN
  {
    const auto check_range_nan = [&](float init_lo, float init_hi, bool edit_hi, ImGuiKey step_key) {
      float rlo = init_lo;
      float rhi = init_hi;
      st.slider_edit_id = 0;
      st.slider_edit_seen = false;
      auto render_range = [&](bool focus_now) {
        gui.run_frame([&] {
          s::gui::frame(running, [&] {
            s::gui::tab(
                "range_nan",
                [&] {
                  s::gui::tile("range_nan_t", [&] {
                    if (focus_now) {
                      ImGui::SetKeyboardFocusHere();
                      ImGui::SetNavCursorVisible(true);
                    }
                    s::gui::slider_range("rlo", "rhi", rlo, rhi, 0.0f, 1.0f, "%.2f");
                  });
                },
                [] {});
          });
        });
      };
      s::gui::select_tab("range_nan");
      render_range(false);
      render_range(true);
      render_range(false);
      ImGuiIO &io = ImGui::GetIO();
      if (edit_hi)
        tap_key(io, ImGuiKey_Tab, [&] { render_range(false); });
      io.AddKeyEvent(ImGuiKey_Enter, true);
      render_range(false);
      CHECK(st.slider_edit_id != 0);
      io.AddKeyEvent(ImGuiKey_Enter, false);
      render_range(false);
      tap_key(io, step_key, [&] { render_range(false); });
      CHECK(std::isfinite(rlo) && std::isfinite(rhi));
      CHECK(rlo <= rhi);
      tap_key(io, ImGuiKey_Escape, [&] { render_range(false); });
      CHECK(st.slider_edit_id == 0);
    };
    check_range_nan(0.2f, qnan, false, ImGuiKey_RightArrow);
    check_range_nan(qnan, 0.8f, true, ImGuiKey_LeftArrow);
  }

  // verify clicking directly on a grab handle without moving never shifts value
  {
    int v_int = 180;
    float v_flt = 0.500f;
    bool v_int_changed = false;
    bool v_flt_changed = false;
    ImVec2 v_origin{};
    ImVec2 h_origin{};
    float frame_h = 0.0f;
    auto render_grab_click = [&] {
      gui.run_frame([&] {
        s::gui::frame(running, [&] {
          s::gui::tab(
              "grab_click",
              [&] {
                s::gui::tile("grab_click_t", [&] {
                  frame_h = ImGui::GetFrameHeight();
                  v_origin = ImGui::GetCursorScreenPos();
                  ImGui::PushID(1);
                  v_int_changed = s::gui::detail::slider_control<true>(ImVec2{frame_h, 128.0f}, v_int, 0, 359, "%d",
                                                                       [](int x) { return std::to_string(x); });
                  ImGui::PopID();
                  h_origin = ImGui::GetCursorScreenPos();
                  ImGui::PushID(2);
                  v_flt_changed =
                      s::gui::detail::slider_control<false>(ImVec2{frame_h + 201.0f, frame_h}, v_flt, 0.0f, 1.0f,
                                                            "%.3f", [](float x) { return s::gui::fmt_float(x, 1, 3); });
                  ImGui::PopID();
                });
              },
              [] {});
        });
      });
    };
    s::gui::select_tab("grab_click");
    render_grab_click();
    render_grab_click();

    ImGuiIO &io = ImGui::GetIO();
    const float v_travel = std::max(0.0f, 128.0f - frame_h);
    const float v_grab_y = std::round((1.0f - 180.0f / 359.0f) * v_travel);
    io.AddMousePosEvent(v_origin.x + 0.5f * frame_h, v_origin.y + v_grab_y + 0.5f * frame_h);
    render_grab_click();
    io.AddMouseButtonEvent(0, true);
    render_grab_click();
    CHECK(!v_int_changed);
    CHECK(v_int == 180);
    io.AddMouseButtonEvent(0, false);
    render_grab_click();

    const float h_grab_x = std::round(0.5f * 201.0f);
    io.AddMousePosEvent(h_origin.x + h_grab_x + 0.5f * frame_h, h_origin.y + 0.5f * frame_h);
    render_grab_click();
    io.AddMouseButtonEvent(0, true);
    render_grab_click();
    CHECK(!v_flt_changed);
    CHECK_NEAR(v_flt, 0.500f, 1e-6f);
    io.AddMouseButtonEvent(0, false);
    render_grab_click();
  }

  {
    s::gui::detail::scoped_value run_guard(st.in_run, true);
    CHECK_THROWS(std::logic_error, s::gui::run("nested", [](bool &) {}));
    CHECK_THROWS(std::logic_error, s::gui::run<non_movable>("nested_default", [](non_movable &, bool &) {}));
    CHECK_THROWS(std::logic_error, s::gui::run("nested_value", 0.5f, [](float &, bool &) {}));
  }
}

// tests stateful s::gui::run overloads with in-place non-movable state and initial value state
void test_run_stateful() {
  auto &st = s::gui::detail::state();
  st.has_initial_mouse = true;
  st.mouse_moved = true;
  st.active_tab = "stale";
  s::gui::select_tab("expected");
  bool reset_ok = false;
  int seen_default = 0;
  s::gui::run<non_movable>("run_default", [&](non_movable &state, bool &running) {
    if (seen_default == 0)
      reset_ok = !st.has_initial_mouse && !st.mouse_moved && st.active_tab.empty() && st.pending_tab == "expected";
    seen_default = state.count;
    s::gui::frame(running, [] {});
    running = false;
  });
  CHECK(seen_default == 7);
  CHECK(reset_ok);

  float seen_value = 0.0f;
  s::gui::run("run_value", 0.5f, [&](float &value, bool &running) {
    seen_value = value;
    s::gui::frame(running, [] {});
    running = false;
  });
  CHECK_NEAR(seen_value, 0.5f, 1e-6f);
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
  test_run_stateful();
  return s::test::finish();
}
