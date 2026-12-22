// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#ifndef S_GUI_
#define S_GUI_

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <format>
#include <initializer_list>
#include <memory>
#include <numbers>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include "ig.h"
#include "log.h"
#include "sdl2.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace s::gui {

//////////////////////////////////////////////////////////// layout and spacing

namespace detail {

// active styling target selecting between user_area and visual_area
enum class area { user, visual };

// clamps a finite float to [lo, hi] (normalizing inverted bounds), or returns fallback
[[nodiscard]] inline float clamp_finite(float value, float lo, float hi, float fallback) noexcept {
  if (!std::isfinite(value))
    return fallback;
  if (lo > hi)
    std::swap(lo, hi);
  return std::clamp(value, lo, hi);
}

// clamps a finite float to at least min_val, or returns fallback
[[nodiscard]] inline float min_finite(float value, float min_val, float fallback) noexcept {
  return std::isfinite(value) ? std::max(min_val, value) : fallback;
}

// converts a nullable C-string pointer to a valid non-null pointer
[[nodiscard]] inline const char *safe_cstr(const char *s) noexcept { return s ? s : ""; }

// returns true if a float is finite
[[nodiscard]] inline bool finite(float v) noexcept { return std::isfinite(v); }
// returns true if a double is finite
[[nodiscard]] inline bool finite(double v) noexcept { return std::isfinite(v); }
// returns true if both components of v are finite
[[nodiscard]] inline bool finite(ImVec2 v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y); }

// returns true if every floating-point or ImVec2 argument is finite
template <typename... Ts> [[nodiscard]] inline bool all_finite(Ts... values) noexcept {
  return (finite(values) && ...);
}

// returns pixel size of a string_view using Dear ImGui's active font
[[nodiscard]] inline ImVec2 text_size(std::string_view content) {
  return ImGui::CalcTextSize(content.data(), content.data() + content.size());
}

// renders an unformatted string_view into the current Dear ImGui window
inline void text_unformatted(std::string_view content) {
  ImGui::TextUnformatted(content.data(), content.data() + content.size());
}

// draws a string_view into draw at pos in color
inline void add_text(ImDrawList *draw, ImVec2 pos, ImU32 color, std::string_view content) {
  draw->AddText(pos, color, content.data(), content.data() + content.size());
}

} // namespace detail

// outer tab geometry configuration
struct layout {
  float user_width{404.0f};  // user_area tile content width excluding insets
  float name_width{156.0f};  // global name column width in fields and tooltips
  float number_width{56.0f}; // right-aligned numeric column width in fields
  float spacing{16.0f};      // base spacing unit deriving all margins and gaps
};

// golden-ratio spacing scale derived from a single base spacing value
struct spacing_metrics {
  float edge{};    // outer screen-edge margin and four-side tooltip padding
  float tile{};    // gap between adjacent tiles
  float section{}; // gap separating field groups and tile header rule and content
  float item{};    // inline gap between sibling items and notes
  float tight{};   // vertical field spacing and compact grid gap
  float micro{};   // minimal frame padding and scrollbar inset

  // right inset on user_area tiles splitting tile gap across the area boundary
  [[nodiscard]] float user_right() const noexcept { return std::floor(0.5f * tile); }

  // left inset on visual_area tiles complementing user_right to exact tile gap
  [[nodiscard]] float visual_left() const noexcept { return tile - user_right(); }
};

// derives golden-ratio spacing metrics from base spacing in pixels
[[nodiscard]] inline spacing_metrics make_spacing(float base) noexcept {
  constexpr float phi = std::numbers::phi_v<float>; // golden ratio
  const float p = std::round(detail::min_finite(base, 0.0f, 0.0f));
  const float s1 = p / phi;
  const float s2 = s1 / phi;
  const float s3 = s2 / phi;
  const float s4 = s3 / phi;
  return {p, std::round(p * phi), std::round(s1), std::round(s2), std::round(s3), std::round(s4)};
}

//////////////////////////////////////////////////////////// theme

namespace detail {

inline constexpr float TONE_STEP = 0.28f; // perceptual Oklab lightness step between tones

// converts Oklab lightness l in [0, 1] to an achromatic sRGB color
[[nodiscard]] inline ImVec4 oklab_gray(float l) noexcept {
  // achromatic Oklab (a = b = 0) maps l^3 to linear sRGB, then IEC 61966-2-1 sRGB OETF
  const float clamped_l = clamp_finite(l, 0.0f, 1.0f, 0.0f);
  const float lin = clamped_l * clamped_l * clamped_l;
  const float srgb = lin <= 0.0031308f ? 12.92f * lin : 1.055f * std::pow(lin, 1.0f / 2.4f) - 0.055f;
  const float v = std::clamp(srgb, 0.0f, 1.0f);
  return {v, v, v, 1.0f};
}

} // namespace detail

// four-tone monochrome UI palette plus ok, warn, and error accents derived from background lightness
struct theme {
  float bg_l{};      // background Oklab lightness
  float high_l{};    // highest-contrast tone Oklab lightness
  ImVec4 bg{};       // tone 0: background
  ImVec4 low{};      // tone 1: subtle chrome, visual_area text, tile header rules
  ImVec4 mid{};      // tone 2: user_area text, slider/checkbox selection, visual_area tile names
  ImVec4 high{};     // tone 3: user_area tile names, slider values, focus highlights
  ImVec4 ok{};       // accent tone: positive status, hits
  ImVec4 warn{};     // accent tone: warnings, clamped values, debug indicator
  ImVec4 error{};    // accent tone: errors, misses
  ImU32 bg_u32{};    // packed 32-bit bg tone
  ImU32 low_u32{};   // packed 32-bit low tone
  ImU32 mid_u32{};   // packed 32-bit mid tone
  ImU32 high_u32{};  // packed 32-bit high tone
  ImU32 ok_u32{};    // packed 32-bit ok tone
  ImU32 warn_u32{};  // packed 32-bit warn tone
  ImU32 error_u32{}; // packed 32-bit error tone

  // picks bg or high tone farthest in Oklab lightness from sample_l for legible overlays
  [[nodiscard]] ImU32 contrast_u32(float sample_l) const noexcept {
    return std::abs(sample_l - bg_l) >= std::abs(sample_l - high_l) ? bg_u32 : high_u32;
  }
};

// builds a four-tone monochrome theme around background lightness bg_lightness in [0, 1]
[[nodiscard]] inline theme make_theme(float bg_lightness) noexcept {
  // flip lightness ramp direction at 0.5 and cap tone step to fit remaining headroom
  const float bg_l = detail::clamp_finite(bg_lightness, 0.0f, 1.0f, 0.0f);
  const bool dark_bg = bg_l <= 0.50f;
  const float dir = dark_bg ? 1.0f : -1.0f;
  const float headroom = dark_bg ? (1.0f - bg_l) : bg_l;
  const float step = std::min(detail::TONE_STEP, headroom / 3.0f);

  const float low_l = bg_l + dir * step;
  const float mid_l = bg_l + dir * 2.0f * step;
  const float high_l = bg_l + dir * 3.0f * step;

  const ImVec4 bg = detail::oklab_gray(bg_l);
  const ImVec4 low = detail::oklab_gray(low_l);
  const ImVec4 mid = detail::oklab_gray(mid_l);
  const ImVec4 high = detail::oklab_gray(high_l);
  constexpr ImVec4 ok{115.0f / 255.0f, 225.0f / 255.0f, 125.0f / 255.0f, 1.0f};    // #73e17d ok accent
  constexpr ImVec4 warn{218.0f / 255.0f, 201.0f / 255.0f, 95.0f / 255.0f, 1.0f};   // #dac95f warn accent
  constexpr ImVec4 error{254.0f / 255.0f, 151.0f / 255.0f, 134.0f / 255.0f, 1.0f}; // #fe9786 error accent
  return {
      bg_l,
      high_l,
      bg,
      low,
      mid,
      high,
      ok,
      warn,
      error,
      ImGui::ColorConvertFloat4ToU32(bg),
      ImGui::ColorConvertFloat4ToU32(low),
      ImGui::ColorConvertFloat4ToU32(mid),
      ImGui::ColorConvertFloat4ToU32(high),
      ImGui::ColorConvertFloat4ToU32(ok),
      ImGui::ColorConvertFloat4ToU32(warn),
      ImGui::ColorConvertFloat4ToU32(error),
  };
}

namespace detail {

// applies a four-tone monochrome theme and spacing metrics to Dear ImGui style state
inline void apply_theme(const theme &t, const spacing_metrics &sp = make_spacing(layout{}.spacing)) {
  constexpr ImVec4 clear{0.0f, 0.0f, 0.0f, 0.0f}; // transparent fill for nested backgrounds
  ImGuiStyle &style = ImGui::GetStyle();
  style.FramePadding = ImVec2{sp.tight, sp.micro};
  style.ItemInnerSpacing = ImVec2{sp.tight, sp.tight};
  style.ItemSpacing = ImVec2{sp.item, sp.tight};
  style.CellPadding = ImVec2{sp.tight, sp.micro};
  style.ScrollbarPadding = sp.micro;
  style.ScrollbarRounding = 0.0f;
  style.WindowRounding = 0.0f;
  style.WindowBorderSize = 0.0f;
  style.ChildBorderSize = 0.0f;
  style.FrameBorderSize = 0.0f;
  style.PopupBorderSize = 1.0f;
  style.TabRounding = 0.0f;
  style.TabBarBorderSize = 0.0f;

  // reset every color slot to background so default ImGui colors cannot leak through
  auto &c = style.Colors;
  for (int i = 0; i < ImGuiCol_COUNT; ++i)
    c[i] = t.bg;

  for (ImGuiCol k : {ImGuiCol_ChildBg, ImGuiCol_BorderShadow, ImGuiCol_ScrollbarBg})
    c[k] = clear;

  for (ImGuiCol k :
       {ImGuiCol_Border, ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered, ImGuiCol_FrameBgActive, ImGuiCol_Button,
        ImGuiCol_ButtonHovered, ImGuiCol_ButtonActive, ImGuiCol_Header, ImGuiCol_HeaderHovered, ImGuiCol_HeaderActive,
        ImGuiCol_Separator, ImGuiCol_ScrollbarGrab, ImGuiCol_ScrollbarGrabHovered, ImGuiCol_ScrollbarGrabActive,
        ImGuiCol_TabSelected, ImGuiCol_TabDimmedSelected, ImGuiCol_CheckboxSelectedBg, ImGuiCol_TextSelectedBg})
    c[k] = t.low;

  for (ImGuiCol k :
       {ImGuiCol_Text, ImGuiCol_TextDisabled, ImGuiCol_CheckMark, ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive})
    c[k] = t.mid;

  for (ImGuiCol k : {ImGuiCol_TabSelectedOverline, ImGuiCol_InputTextCursor, ImGuiCol_NavCursor})
    c[k] = t.high;
}

} // namespace detail

//////////////////////////////////////////////////////////// formatting

namespace detail {

// joins fn(value) results with two-space separators
template <typename T, typename ElemFn>
[[nodiscard]] inline std::string join_vec(std::initializer_list<T> values, ElemFn &&fn) {
  std::string out;
  for (T v : values) {
    if (!out.empty())
      out += "  ";
    out += fn(v);
  }
  return out;
}

} // namespace detail

// formats an integer to fixed width with optional explicit plus sign
template <std::integral T>
  requires(!std::same_as<T, bool>)
[[nodiscard]] inline std::string fmt_int(T value, int width, bool show_sign = false) {
  const int w = std::max(1, width);
  if constexpr (std::signed_integral<T>) {
    if (show_sign)
      return std::format("{:+{}d}", value, w);
  }
  return std::format("{:{}d}", value, w);
}

// formats a floating-point number with aligned integer width and optional sign
[[nodiscard]] inline std::string fmt_float(double value, int int_digits, int frac_digits, bool show_sign = false) {
  const int frac = std::clamp(frac_digits, 0, 12);
  const int total_w = (show_sign ? 1 : 0) + std::max(1, int_digits) + (frac > 0 ? 1 + frac : 0);
  double clean = (value == 0.0) ? 0.0 : value;
  if (clean < 0.0) {
    const double eps = 0.5 * std::pow(10.0, -frac);
    // suppress -0.000 only when the formatted magnitude actually rounds to zero
    if (-clean <= eps * (1.0 + 1e-12)) {
      const std::string mag = std::format("{:.{}f}", -clean, frac);
      if (mag.find_first_not_of("0.") == std::string::npos)
        clean = 0.0;
    }
  }
  if (show_sign)
    return std::format("{:+{}.{}f}", clean, total_w, frac);
  return std::format("{:{}.{}f}", clean, total_w, frac);
}

// formats an integer vector with two-space separators and fixed column widths
template <std::integral T>
  requires(!std::same_as<T, bool>)
[[nodiscard]] inline std::string fmt_vec(std::initializer_list<T> values, int width, bool show_sign = false) {
  return detail::join_vec(values, [&](T v) { return fmt_int(v, width, show_sign); });
}

// formats a floating-point vector with two-space separators and fixed decimal alignment
template <std::floating_point T>
[[nodiscard]] inline std::string fmt_vec(std::initializer_list<T> values, int int_digits, int frac_digits,
                                         bool show_sign = false) {
  return detail::join_vec(values,
                          [&](T v) { return fmt_float(static_cast<double>(v), int_digits, frac_digits, show_sign); });
}

// joins preformatted vector elements with a two-space separator
template <std::convertible_to<std::string_view>... Parts>
  requires(sizeof...(Parts) > 0)
[[nodiscard]] inline std::string fmt_vec(const Parts &...parts) {
  return detail::join_vec<std::string_view>({parts...}, [](std::string_view p) { return p; });
}

//////////////////////////////////////////////////////////// state

namespace detail {

// RAII guard temporarily setting target and restoring its prior value on scope exit
template <typename T> class scoped_value {
  T &_ref;
  T _prev;

public:
  scoped_value(T &target, T next) : _ref(target), _prev(std::exchange(target, std::move(next))) {}
  ~scoped_value() { _ref = std::move(_prev); }
  scoped_value(const scoped_value &) = delete;
  scoped_value &operator=(const scoped_value &) = delete;
  scoped_value(scoped_value &&) = delete;
  scoped_value &operator=(scoped_value &&) = delete;
};

// per-side tile edge insets propagated across areas and splits
struct edge_insets {
  float left{};   // inset applied to the left side of a tile
  float right{};  // inset applied to the right side of a tile
  float top{};    // inset applied to the top side of a tile
  float bottom{}; // inset applied to the bottom side of a tile
};

// process-wide UI state shared across layout, tiles, widgets, and tabs
struct frame_state {
  theme current_theme{make_theme(0.0f)};                           // active frame four-tone theme
  area current_area{area::user};                                   // styling target for widgets and tiles
  layout current_layout{};                                         // active layout configuration
  spacing_metrics current_spacing{make_spacing(layout{}.spacing)}; // active golden-ratio spacing metrics
  edge_insets edges{};                                             // active per-side outer insets for the current slot
  int user_tile_count{0};                                          // submitted tile count in the active user_area
  float bg_lightness{0.0f};                                        // UI background lightness slider state
  std::string app_title{"log"};                                    // application name prefix for saved logs
  std::string active_tab{};                                        // currently selected tab name
  std::string pending_tab{};                                       // one-shot tab name to select next frame
  bool has_initial_mouse{false};                                   // true once initial mouse position is recorded
  bool mouse_moved{false};                                         // true after initial pointer movement or click
  bool follow{false};                                              // true to follow the newest log line
  bool in_run{false};                                              // true while run() owns the main loop
  bool in_frame{false};                                            // true while inside frame()
  bool in_tab_bar{false};                                          // true while inside the root tab bar
  bool in_tile{false};                                             // true while inside tile() or tooltip()
  bool in_field{false};                                            // true while inside field()
  bool last_item_editing{false};        // true if the last submitted field or slider is in keyboard edit mode
  int split_id{0};                      // per-frame counter preventing sibling hstack/vstack ID collisions
  ImGuiID slider_edit_id{0};            // active slider item ID in keyboard edit mode
  bool slider_edit_seen{false};         // true if slider_edit_id was rendered in the current frame
  float slider_grab_offset{0.0f};       // pointer offset from grab center while dragging a slider
  ImVec2 initial_mouse_pos{0.0f, 0.0f}; // pointer position at first valid sample
  ImVec2 tile_top_right{0.0f, 0.0f};    // top-right screen anchor of the active tile content area
};

// returns the process-wide UI state
[[nodiscard]] inline frame_state &state() noexcept {
  static frame_state st;
  return st;
}

// suppresses hover tooltips on startup until the pointer moves or clicks
inline void update_mouse_moved(frame_state &st) noexcept {
  if (st.mouse_moved)
    return;
  if (ImGui::IsAnyMouseDown()) {
    st.mouse_moved = true;
    return;
  }
  if (!ImGui::IsMousePosValid())
    return;
  const ImVec2 pos = ImGui::GetIO().MousePos;
  if (!st.has_initial_mouse) {
    st.initial_mouse_pos = pos;
    st.has_initial_mouse = true;
  } else if (std::abs(pos.x - st.initial_mouse_pos.x) > 0.5f || std::abs(pos.y - st.initial_mouse_pos.y) > 0.5f) {
    st.mouse_moved = true;
  }
}

} // namespace detail

// returns true while any ImGui popup is open at any stack level
[[nodiscard]] inline bool popup_open() noexcept { return ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup); }

// returns the active frame's four-tone theme
[[nodiscard]] inline const theme &current_theme() noexcept { return detail::state().current_theme; }

// returns the active frame's golden-ratio spacing metrics
[[nodiscard]] inline const spacing_metrics &current_spacing() noexcept { return detail::state().current_spacing; }

// returns true if the last submitted item is hovered after initial pointer activity
[[nodiscard]] inline bool hovered() noexcept { return detail::state().mouse_moved && ImGui::IsItemHovered(); }

// returns true if the last submitted item is active or in keyboard slider edit mode
[[nodiscard]] inline bool active() noexcept { return ImGui::IsItemActive() || detail::state().last_item_editing; }

//////////////////////////////////////////////////////////// tiles and splits

namespace detail {

// draws a tile name followed by a horizontal rule spanning width
inline void tile_header(const char *name, float width, ImU32 name_col, ImU32 line_col) {
  auto &st = state();
  const auto &sp = st.current_spacing;
  const char *safe_name = safe_cstr(name);
  const ImVec2 label_size = ImGui::CalcTextSize(safe_name);
  const float draw_w = std::max(width, label_size.x);

  const ImVec2 pos = ImGui::GetCursorScreenPos();
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{sp.item, sp.section});
  ImGui::Dummy(ImVec2{draw_w, label_size.y});
  ImGui::PopStyleVar();
  const ImVec2 content_pos = ImGui::GetCursorScreenPos();
  st.tile_top_right = ImVec2{content_pos.x + width, content_pos.y};
  ImDrawList *draw = ImGui::GetWindowDrawList();

  const float line_y = std::floor(pos.y + 0.5f * label_size.y) + 1.0f;
  const float sep_x1 = pos.x + label_size.x + sp.section;
  const float sep_x2 = pos.x + draw_w;

  draw->AddText(pos, name_col, safe_name);
  if (sep_x2 > sep_x1)
    draw->AddRectFilled(ImVec2{std::floor(sep_x1), line_y}, ImVec2{std::floor(sep_x2), line_y + 1.0f}, line_col);
}

// divides available width or height equally across child slots for hstack and vstack
template <bool Horizontal, typename... Fns>
  requires(sizeof...(Fns) > 0 && (std::invocable<Fns> && ...))
inline void split(Fns &&...fns) {
  constexpr int n = static_cast<int>(sizeof...(Fns));
  auto &st = state();
  const edge_insets outer = st.edges;
  scoped_value edges_guard(st.edges, outer);
  const float lead = Horizontal ? outer.left : outer.top;
  const float trail = Horizontal ? outer.right : outer.bottom;
  const float tile_gap = st.current_spacing.tile;

  const ImVec2 start = ImGui::GetCursorPos();
  const ImVec2 avail = ImGui::GetContentRegionAvail();
  const float span = Horizontal ? avail.x : avail.y;
  const float inner = std::max(static_cast<float>(n), span - lead - trail - static_cast<float>(n - 1) * tile_gap);
  const float cell = std::max(1.0f, std::floor(inner / static_cast<float>(n)));
  const edge_insets child_edges =
      Horizontal ? edge_insets{0.0f, 0.0f, outer.top, outer.bottom} : edge_insets{outer.left, outer.right, 0.0f, 0.0f};

  ImGui::PushID(Horizontal ? "hstack" : "vstack");
  ImGui::PushID(st.split_id++);
  int idx = 0;
  auto run_slot = [&](auto &&fn) {
    const float offset = lead + static_cast<float>(idx) * (cell + tile_gap);
    ImGui::SetCursorPos(Horizontal ? ImVec2{start.x + offset, start.y} : ImVec2{start.x, start.y + offset});
    ImGui::PushID(idx);
    // assign remainder pixels to the last slot so floor rounding leaves no trailing gap
    const float major = (idx + 1 == n) ? std::max(1.0f, inner - cell * static_cast<float>(n - 1)) : cell;
    const ImVec2 sz = Horizontal ? ImVec2{major, std::max(1.0f, avail.y)} : ImVec2{std::max(1.0f, avail.x), major};
    st.edges = child_edges;
    scoped_value count_guard(st.user_tile_count, 0);
    scoped_value in_tile_guard(st.in_tile, false);
    if (ImGui::BeginChild("##slot", sz, ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
      fn();
    ImGui::EndChild();
    ImGui::PopID();
    ++idx;
  };
  (run_slot(std::forward<Fns>(fns)), ...);
  ImGui::PopID();
  ImGui::PopID();
}

} // namespace detail

// draws right-aligned text in low tone at the top-right corner of the active tile content area
inline void overlay(std::string_view content) {
  auto &st = detail::state();
  if (content.empty() || !st.in_tile)
    return;
  const ImVec2 tsz = detail::text_size(content);
  detail::add_text(ImGui::GetWindowDrawList(),
                   ImVec2{std::floor(st.tile_top_right.x - tsz.x), std::floor(st.tile_top_right.y)},
                   st.current_theme.low_u32, content);
  st.tile_top_right.y += tsz.y + st.current_spacing.tight;
}

// renders a titled section with area-appropriate colors filling available tile width
template <std::invocable ContentFn> inline void tile(const char *name, ContentFn &&content_fn) {
  auto &st = detail::state();
  const theme &t = st.current_theme;
  const spacing_metrics &sp = st.current_spacing;
  const bool nested = st.in_tile;
  const detail::edge_insets e = st.edges;
  const char *safe_name = detail::safe_cstr(name);
  detail::scoped_value top_right_guard(st.tile_top_right, st.tile_top_right);
  detail::scoped_value in_tile_guard(st.in_tile, true);
  detail::scoped_value edges_guard(st.edges, detail::edge_insets{});
  ImGui::PushID(safe_name);
  if (st.current_area == detail::area::user) {
    if (st.user_tile_count == 0) {
      if (!nested)
        ImGui::SetCursorPosY(e.top);
    } else {
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() - sp.tight + sp.tile);
    }
    ++st.user_tile_count;
    if (!nested)
      ImGui::SetCursorPosX(e.left);

    const float w = std::max(1.0f, ImGui::GetContentRegionAvail().x - e.right);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2{0.0f, 0.0f});
    constexpr ImGuiTableFlags tflags = ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoPadOuterX |
                                       ImGuiTableFlags_NoPadInnerX | ImGuiTableFlags_NoSavedSettings |
                                       ImGuiTableFlags_NoClip;
    if (ImGui::BeginTable("##tile", 1, tflags, ImVec2{w, 0.0f})) {
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      // pop zero CellPadding after TableNextRow/Column so RowCellPaddingY matches zero
      ImGui::PopStyleVar();
      const float header_w = ImGui::GetContentRegionAvail().x;
      detail::tile_header(safe_name, header_w, t.high_u32, t.low_u32);
      detail::scoped_value count_guard(st.user_tile_count, 0);
      content_fn();
      ImGui::EndTable();
    } else {
      ImGui::PopStyleVar();
    }
  } else {
    const ImVec2 cur = ImGui::GetCursorPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const ImVec2 sz{std::max(1.0f, avail.x - e.left - e.right), std::max(1.0f, avail.y - e.top - e.bottom)};
    ImGui::SetCursorPos(ImVec2{cur.x + e.left, cur.y + e.top});
    if (ImGui::BeginChild("##tile", sz, ImGuiChildFlags_None)) {
      const float header_w = ImGui::GetContentRegionAvail().x;
      detail::tile_header(safe_name, header_w, t.mid_u32, t.low_u32);
      detail::scoped_value count_guard(st.user_tile_count, 0);
      content_fn();
    }
    ImGui::EndChild();
  }
  ImGui::PopID();
}

// splits available width equally across one child slot per callable
template <typename... Fns>
  requires(sizeof...(Fns) > 0 && (std::invocable<Fns> && ...))
inline void hstack(Fns &&...fns) {
  detail::split<true>(std::forward<Fns>(fns)...);
}

// splits available height equally across one child slot per callable
template <typename... Fns>
  requires(sizeof...(Fns) > 0 && (std::invocable<Fns> && ...))
inline void vstack(Fns &&...fns) {
  detail::split<false>(std::forward<Fns>(fns)...);
}

// renders a user_area styled tooltip tile when hovered after initial pointer activity
template <std::invocable ContentFn> inline void tooltip(const char *name, float width, ContentFn &&content_fn) {
  auto &st = detail::state();
  if (!st.mouse_moved || popup_open())
    return;
  // temporarily switch into user_area styling and restore previous state on scope exit
  detail::scoped_value area_guard(st.current_area, detail::area::user);
  detail::scoped_value top_right_guard(st.tile_top_right, st.tile_top_right);
  detail::scoped_value in_tile_guard(st.in_tile, true);
  detail::scoped_value edges_guard(st.edges, detail::edge_insets{});
  detail::scoped_value count_guard(st.user_tile_count, 0);
  const theme &t = st.current_theme;
  const char *safe_name = detail::safe_cstr(name);
  const float w = detail::min_finite(width, 1.0f, 1.0f);

  const float pad = st.current_spacing.edge;
  ImGui::SetNextWindowSize(ImVec2{w + 2.0f * pad, 0.0f});
  ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{pad, pad});
  ImGui::PushStyleColor(ImGuiCol_Text, t.mid);
  const bool open = ImGui::BeginTooltip();
  ImGui::PopStyleVar(2);
  if (open) {
    detail::tile_header(safe_name, w, t.high_u32, t.low_u32);
    content_fn();
    ImGui::EndTooltip();
  }
  ImGui::PopStyleColor();
}

//////////////////////////////////////////////////////////// fields

namespace detail {

// renders unformatted text in color, or in the current text color when color is null
inline void colored_text(std::string_view content, const ImVec4 *color) {
  if (color)
    ImGui::PushStyleColor(ImGuiCol_Text, *color);
  detail::text_unformatted(content);
  if (color)
    ImGui::PopStyleColor();
}

// draws single-line text pixel-snapped and centered on center
inline void draw_text_centered(ImDrawList *draw, ImVec2 center, ImU32 color, std::string_view content) {
  if (!draw || content.empty())
    return;
  const ImVec2 sz = text_size(content);
  add_text(draw, ImVec2{std::floor(center.x - 0.5f * sz.x), std::floor(center.y - 0.5f * sz.y)}, color, content);
}

} // namespace detail

// single color chip for inline swatch fields
struct swatch_item {
  ImU32 color{};            // packed 32-bit swatch fill color
  const char *tag{nullptr}; // optional centered label inside swatch
  ImU32 tag_color{0};       // packed 32-bit label color when tag is set
};

// inserts a vertical gap to group fields inside a tile or tooltip
inline void gap() {
  const auto &sp = detail::state().current_spacing;
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{sp.item, 0.0f});
  ImGui::Dummy(ImVec2{0.0f, std::max(0.0f, sp.section - sp.tight)});
  ImGui::PopStyleVar();
}

// renders a two-column name/content field inside the current tile
template <std::invocable ContentFn> inline decltype(auto) field(const char *name, ContentFn &&content_fn) {
  const float name_w = detail::state().current_layout.name_width;
  const float start_x = ImGui::GetCursorPosX();
  const char *safe_name = detail::safe_cstr(name);
  ImGui::PushID(safe_name);
  ImGui::AlignTextToFramePadding();
  ImGui::TextUnformatted(safe_name);
  ImGui::SameLine();
  ImGui::SetCursorPosX(start_x + name_w);
  ImGui::BeginGroup();
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  detail::state().last_item_editing = false;
  detail::scoped_value field_guard(detail::state().in_field, true);
  if constexpr (std::is_void_v<std::invoke_result_t<ContentFn>>) {
    content_fn();
    ImGui::EndGroup();
    ImGui::PopID();
  } else {
    decltype(auto) result = content_fn();
    ImGui::EndGroup();
    ImGui::PopID();
    return result;
  }
}

// renders a text field with left-aligned text and optional highlight color
inline void text(const char *name, std::string_view content, const ImVec4 *color = nullptr) {
  field(name, [&] { detail::colored_text(content, color); });
}

// renders a text field with left-aligned text and an inline warning note when active
inline void text_warn(const char *name, std::string_view content, bool warned, std::string_view note) {
  field(name, [&] {
    detail::colored_text(content, nullptr);
    if (warned && !note.empty()) {
      ImGui::SameLine(0.0f, detail::state().current_spacing.item);
      detail::colored_text(note, &current_theme().warn);
    }
  });
}

// renders a numeric field with text right-aligned within number_width and optional suffix
inline void number(const char *name, std::string_view content, const ImVec4 *color = nullptr,
                   std::string_view suffix = {}) {
  field(name, [&] {
    const float col_w = std::min(detail::state().current_layout.number_width, ImGui::GetContentRegionAvail().x);
    const float val_w = detail::text_size(content).x;
    const float pad = std::max(0.0f, col_w - val_w);
    if (pad > 0.0f)
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad);
    detail::colored_text(content, color);
    if (!suffix.empty()) {
      ImGui::SameLine(0.0f, 0.0f);
      detail::colored_text(suffix, color);
    }
  });
}

// renders a field with touching frame-height swatches and optional baseline-aligned note
inline void swatch(const char *name, std::initializer_list<swatch_item> items, float item_w = 0.0f,
                   std::string_view note = {}, const ImVec4 *note_color = nullptr) {
  field(name, [&] {
    const float h = ImGui::GetFrameHeight();
    const float w = (std::isfinite(item_w) && item_w > 0.0f) ? item_w : h * 2.0f;
    if (items.size() > 0) {
      const float total_w = w * static_cast<float>(items.size());
      const ImVec2 origin = ImGui::GetCursorScreenPos();
      ImGui::Dummy(ImVec2{total_w, h});
      ImDrawList *draw = ImGui::GetWindowDrawList();
      float x0 = origin.x;
      for (const auto &item : items) {
        draw->AddRectFilled(ImVec2{x0, origin.y}, ImVec2{x0 + w, origin.y + h}, item.color);
        if (item.tag && item.tag[0] != '\0')
          detail::draw_text_centered(draw, ImVec2{x0 + 0.5f * w, origin.y + 0.5f * h}, item.tag_color, item.tag);
        x0 += w;
      }
      if (!note.empty())
        ImGui::SameLine(0.0f, detail::state().current_spacing.item);
    }
    if (!note.empty()) {
      ImGui::AlignTextToFramePadding();
      detail::colored_text(note, note_color);
    }
  });
}

//////////////////////////////////////////////////////////// sliders

namespace detail {

// matches scalar value types supported by slider controls
template <typename T>
concept slider_scalar = std::same_as<T, float> || std::same_as<T, int>;

// validates that fmt has exactly one conversion matching T without dynamic width/precision or length modifiers
template <slider_scalar T> [[nodiscard]] inline bool valid_slider_fmt(const char *fmt) noexcept {
  if (!fmt || fmt[0] == '\0')
    return false;
  int specs = 0;
  for (const char *p = fmt; *p;) {
    if (*p != '%') {
      ++p;
      continue;
    }
    ++p;
    if (*p == '%') {
      ++p;
      continue;
    }
    if (specs > 0)
      return false;
    ++specs;
    while (*p == '-' || *p == '+' || *p == ' ' || *p == '0' || (!std::same_as<T, int> && *p == '#'))
      ++p;
    int width_digits = 0;
    while (*p >= '0' && *p <= '9') {
      if (++width_digits > 2)
        return false;
      ++p;
    }
    if (*p == '.') {
      ++p;
      int prec_digits = 0;
      while (*p >= '0' && *p <= '9') {
        if (++prec_digits > 2)
          return false;
        ++p;
      }
    }
    const char conv = *p;
    const bool ok = std::same_as<T, int>
                        ? (conv == 'd' || conv == 'i')
                        : (conv == 'f' || conv == 'F' || conv == 'g' || conv == 'G' || conv == 'e' || conv == 'E');
    if (!ok)
      return false;
    ++p;
  }
  return specs == 1;
}

// returns fmt when valid for T, otherwise the default scalar format
template <slider_scalar T> [[nodiscard]] inline const char *safe_slider_fmt(const char *fmt) noexcept {
  if (valid_slider_fmt<T>(fmt))
    return fmt;
  return std::is_integral_v<T> ? "%d" : "%.3f";
}

// extracts fixed-point fractional digit count from printf %f/%F format fmt, or -1 otherwise
[[nodiscard]] inline int format_precision(const char *fmt) noexcept {
  if (!fmt)
    return -1;
  const char *p = fmt;
  while (*p) {
    if (*p != '%') {
      ++p;
      continue;
    }
    if (p[1] == '%') {
      p += 2;
      continue;
    }
    break;
  }
  if (*p != '%')
    return -1;
  ++p;
  while (*p == '-' || *p == '+' || *p == ' ' || *p == '0' || *p == '#')
    ++p;
  while (*p >= '0' && *p <= '9')
    ++p;
  if (*p != '.')
    return -1;
  int prec = 0;
  for (++p; *p >= '0' && *p <= '9'; ++p) {
    if (prec < 9)
      prec = std::min(9, prec * 10 + (*p - '0'));
  }
  return (*p == 'f' || *p == 'F') ? prec : -1;
}

// rounds a float to the fractional precision of fmt and suppresses -0.0f
[[nodiscard]] inline float round_to_format(float value, const char *fmt) noexcept {
  const int prec = format_precision(fmt);
  if (prec < 0)
    return value == 0.0f ? 0.0f : value;
  const double scale = std::pow(10.0, static_cast<double>(prec));
  const float rounded = static_cast<float>(std::round(static_cast<double>(value) * scale) / scale);
  return rounded == 0.0f ? 0.0f : rounded;
}

// formats a slider scalar value with printf format fmt
template <slider_scalar T> [[nodiscard]] inline std::string format_slider_value(const char *fmt, T value) {
  const char *safe_fmt = safe_slider_fmt<T>(fmt);
  char buf[64]{};
  const int len = [&] {
    if constexpr (std::same_as<T, int>)
      return std::snprintf(buf, sizeof(buf), safe_fmt, value);
    else
      return std::snprintf(buf, sizeof(buf), safe_fmt, static_cast<double>(value));
  }();
  if (len <= 0)
    return {};
  return std::string(buf, static_cast<std::size_t>(std::min(len, static_cast<int>(sizeof(buf) - 1))));
}

// renders a horizontal or vertical slider with a full-height quadratic grab (vertical labels pin to top padding)
template <bool Vertical, slider_scalar T, typename LabelFn>
  requires std::invocable<LabelFn &, T> && std::constructible_from<std::string, std::invoke_result_t<LabelFn &, T>>
inline bool slider_control(ImVec2 size, T &value, T min, T max, const char *fmt, LabelFn &&label_fn) {
  auto &st = state();
  const char *safe_fmt = safe_slider_fmt<T>(fmt);
  if constexpr (std::same_as<T, float>) {
    if (!all_finite(min, max)) {
      min = 0.0f;
      max = 0.0f;
    }
  }
  if (min > max)
    std::swap(min, max);

  const ImGuiStyle &style = ImGui::GetStyle();
  const float frame_h = ImGui::GetFrameHeight();
  const ImVec2 sz{std::floor(min_finite(size.x, 1.0f, 1.0f)), std::floor(min_finite(size.y, 1.0f, 1.0f))};
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  const bool pressed = ImGui::InvisibleButton("##v", sz, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_EnableNav);
  const ImGuiID item_id = ImGui::GetItemID();
  const bool item_hovered = ImGui::IsItemHovered();
  const bool item_active = ImGui::IsItemActive();
  const bool item_focused = ImGui::IsItemFocused();
  const bool mouse_drag = item_active && ImGui::IsMouseDown(ImGuiMouseButton_Left);
  const bool nav_activate = pressed && item_active && !ImGui::IsMouseDown(ImGuiMouseButton_Left);

  const float span = Vertical ? sz.y : sz.x;
  const float grab = std::min(frame_h, span);
  const float travel = std::max(0.0f, span - grab);
  const double lo = static_cast<double>(min);
  const double hi = static_cast<double>(max);
  const double range = hi - lo;
  const ImGuiKey inc_key = Vertical ? ImGuiKey_UpArrow : ImGuiKey_RightArrow;
  const ImGuiKey dec_key = Vertical ? ImGuiKey_DownArrow : ImGuiKey_LeftArrow;
  bool entered_edit = false;
  if (st.slider_edit_id == item_id) {
    if (!item_focused || mouse_drag || range <= 0.0 || nav_activate || ImGui::Shortcut(ImGuiKey_Escape))
      st.slider_edit_id = 0;
    else
      st.slider_edit_seen = true;
  } else if (nav_activate && range > 0.0) {
    st.slider_edit_id = item_id;
    st.slider_edit_seen = true;
    entered_edit = true;
    // arm Escape and axis-arrow routes so the next frame keeps focus inside the slider
    (void)ImGui::Shortcut(ImGuiKey_Escape);
    (void)ImGui::Shortcut(inc_key, ImGuiInputFlags_Repeat);
    (void)ImGui::Shortcut(dec_key, ImGuiInputFlags_Repeat);
  }
  const bool editing = (st.slider_edit_id == item_id);
  if (st.in_field)
    st.last_item_editing |= editing;
  else
    st.last_item_editing = editing;

  const auto value_to_t = [&](T v) noexcept {
    if constexpr (std::same_as<T, float>) {
      if (!std::isfinite(v))
        return 0.0f;
    }
    if (range <= 0.0)
      return 0.0f;
    return static_cast<float>(std::clamp((static_cast<double>(v) - lo) / range, 0.0, 1.0));
  };

  const auto grab_pos_for = [&](T v) noexcept {
    const float tv = value_to_t(v);
    return (Vertical ? (1.0f - tv) : tv) * travel;
  };
  const auto grab_offset_for = [&](T v) noexcept { return std::round(grab_pos_for(v)); };
  bool changed = false;
  const auto apply_value = [&](double raw) {
    if (!std::isfinite(raw))
      return;
    T next = value;
    if constexpr (std::same_as<T, int>)
      next = static_cast<T>(std::llround(std::clamp(raw, lo, hi)));
    else
      next = std::clamp(round_to_format(static_cast<float>(raw), safe_fmt), min, max);
    if (next != value) {
      value = next;
      changed = true;
    }
  };
  if (mouse_drag && range > 0.0 && travel > 0.0f) {
    const float axis_min = Vertical ? origin.y : origin.x;
    const float mouse = Vertical ? ImGui::GetIO().MousePos.y : ImGui::GetIO().MousePos.x;
    if (ImGui::IsItemActivated()) {
      const float exact_pos = grab_pos_for(value);
      const float grab_min = axis_min + std::round(exact_pos);
      // anchor drag offset to unrounded grab center so clicking the grab without moving never shifts value
      st.slider_grab_offset =
          (mouse >= grab_min && mouse <= grab_min + grab) ? (mouse - (axis_min + exact_pos + 0.5f * grab)) : 0.0f;
    }
    float raw_t = std::clamp((mouse - st.slider_grab_offset - (axis_min + 0.5f * grab)) / travel, 0.0f, 1.0f);
    if (Vertical)
      raw_t = 1.0f - raw_t;
    apply_value(lo + static_cast<double>(raw_t) * range);
  } else if (editing && !entered_edit && range > 0.0) {
    const int dir = (ImGui::Shortcut(inc_key, ImGuiInputFlags_Repeat) ? 1 : 0) -
                    (ImGui::Shortcut(dec_key, ImGuiInputFlags_Repeat) ? 1 : 0);
    if (dir != 0) {
      if (!std::isfinite(static_cast<double>(value))) {
        apply_value(lo);
      } else {
        const int prec = std::same_as<T, int> ? 0 : format_precision(safe_fmt);
        const double step =
            std::same_as<T, int> ? 1.0 : (prec >= 0 ? std::pow(10.0, static_cast<double>(-prec)) : range * 0.01);
        apply_value(static_cast<double>(value) + static_cast<double>(dir) * step);
      }
    }
  }

  ImDrawList *draw = ImGui::GetWindowDrawList();
  const ImVec2 p1{origin.x + sz.x, origin.y + sz.y};
  const bool visual_active = item_active || editing;
  draw->AddRectFilled(origin, p1,
                      ImGui::GetColorU32(visual_active  ? ImGuiCol_FrameBgActive
                                         : item_hovered ? ImGuiCol_FrameBgHovered
                                                        : ImGuiCol_FrameBg));

  const float grab_pos = grab_offset_for(value);
  const ImVec2 gp0 = Vertical ? ImVec2{origin.x, origin.y + grab_pos} : ImVec2{origin.x + grab_pos, origin.y};
  // keep selector handle quadratic without inner track padding
  draw->AddRectFilled(gp0, ImVec2{gp0.x + grab, gp0.y + grab},
                      ImGui::GetColorU32(visual_active ? ImGuiCol_SliderGrabActive : ImGuiCol_SliderGrab));
  if (editing)
    draw->AddRect(origin, p1, st.current_theme.high_u32);

  const std::string label(label_fn(value));
  if (!label.empty()) {
    const ImVec2 tsz = text_size(label);
    const float tx = std::floor(origin.x + 0.5f * (sz.x - tsz.x));
    const float ty = Vertical ? (origin.y + style.FramePadding.y) : std::floor(origin.y + 0.5f * (sz.y - tsz.y));
    draw->PushClipRect(origin, p1, true);
    add_text(draw, ImVec2{tx, ty}, ImGui::GetColorU32(st.current_theme.high), label);
    draw->PopClipRect();
  }
  return changed;
}

} // namespace detail

// renders a full-width float or int slider with a custom label formatted from the live value
template <detail::slider_scalar T, typename LabelFn>
  requires std::invocable<LabelFn &, T> && std::constructible_from<std::string, std::invoke_result_t<LabelFn &, T>>
inline bool slider(const char *name, T &value, std::type_identity_t<T> min, std::type_identity_t<T> max,
                   const char *fmt, LabelFn &&label_fn) {
  const char *f = detail::safe_slider_fmt<T>(fmt);
  return field(name, [&] {
    return detail::slider_control<false>(ImVec2{ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight()}, value, min,
                                         max, f, label_fn);
  });
}

// renders a full-width float or int slider with a custom label using the default value format
template <detail::slider_scalar T, typename LabelFn>
  requires std::invocable<LabelFn &, T> && std::constructible_from<std::string, std::invoke_result_t<LabelFn &, T>>
inline bool slider(const char *name, T &value, std::type_identity_t<T> min, std::type_identity_t<T> max,
                   LabelFn &&label_fn) {
  return slider(name, value, min, max, nullptr, std::forward<LabelFn>(label_fn));
}

// renders a full-width float or int slider field and returns true if value changed
template <detail::slider_scalar T>
inline bool slider(const char *name, T &value, std::type_identity_t<T> min, std::type_identity_t<T> max,
                   const char *fmt = nullptr) {
  const char *f = detail::safe_slider_fmt<T>(fmt);
  return slider(name, value, min, max, f, [f](T v) { return detail::format_slider_value(f, v); });
}

// renders coupled min/max float or int slider fields enforcing lo <= hi and returns true if either changed
template <detail::slider_scalar T>
inline bool slider_range(const char *min_name, const char *max_name, T &lo, T &hi, std::type_identity_t<T> min,
                         std::type_identity_t<T> max, const char *fmt = nullptr) {
  if constexpr (std::same_as<T, float>) {
    if (!detail::all_finite(min, max)) {
      min = 0.0f;
      max = 0.0f;
    }
  }
  if (min > max)
    std::swap(min, max);
  bool changed = false;
  if (slider(min_name, lo, min, max, fmt)) {
    if (!(hi >= lo))
      hi = lo;
    changed = true;
  }
  if (slider(max_name, hi, min, max, fmt)) {
    if (!(lo <= hi))
      lo = hi;
    changed = true;
  }
  return changed;
}

// renders a fixed-height scrollable strip of labeled vertical int sliders with optional per-column enable checkboxes
inline bool slider_strip(const char *name, std::span<int> values, int min, int max, const char *prefix,
                         std::span<bool> enabled = {}, float height = 128.0f) {
  if (min > max)
    std::swap(min, max);
  const char *pfx = detail::safe_cstr(prefix);
  return field(name, [&] {
    const ImGuiStyle &style = ImGui::GetStyle();
    const float slider_w =
        ImGui::GetFrameHeight(); // match hslider height so vslider selector stays quadratic without padding
    const float h = detail::min_finite(height, slider_w, 128.0f);
    const float strip_gap = detail::state().current_spacing.tight;
    const bool has_toggle = !enabled.empty();
    const float toggle_h = has_toggle ? (slider_w + style.ItemSpacing.y) : 0.0f;
    // reserve fixed height including horizontal scrollbar so varying counts never jump layout
    const float box_h =
        toggle_h + h + ImGui::GetTextLineHeight() + style.ItemSpacing.y + style.ScrollbarSize + strip_gap;
    bool changed = false;
    if (ImGui::BeginChild("##vsliders", ImVec2{0.0f, box_h}, ImGuiChildFlags_None,
                          ImGuiWindowFlags_HorizontalScrollbar)) {
      float max_tag_w = 0.0f;
      for (std::size_t i = 0; i < values.size(); ++i) {
        const std::string tag = std::format("{}{}", pfx, i);
        max_tag_w = std::max(max_tag_w, ImGui::CalcTextSize(tag.c_str()).x);
      }
      const float col_w = std::max(slider_w, std::ceil(max_tag_w));
      const ImVec2 start = ImGui::GetCursorPos();
      for (std::size_t i = 0; i < values.size(); ++i) {
        const float col_x = start.x + static_cast<float>(i) * (col_w + strip_gap);
        const float slider_dx = std::floor(0.5f * (col_w - slider_w));
        ImGui::PushID(static_cast<int>(i));
        bool col_enabled = true;
        if (has_toggle && i < enabled.size()) {
          ImGui::SetCursorPos(ImVec2{col_x + slider_dx, start.y});
          changed |= ImGui::Checkbox("##en", &enabled[i]);
          col_enabled = enabled[i];
        }
        ImGui::SetCursorPos(ImVec2{col_x + slider_dx, start.y + toggle_h});
        ImGui::BeginDisabled(!col_enabled);
        changed |= detail::slider_control<true>(ImVec2{slider_w, h}, values[i], min, max, "%d",
                                                [](int v) { return detail::format_slider_value("%d", v); });
        ImGui::EndDisabled();
        ImGui::PopID();
        const std::string tag = std::format("{}{}", pfx, i);
        const float tag_w = ImGui::CalcTextSize(tag.c_str()).x;
        const float tag_dx = std::floor(0.5f * (col_w - tag_w));
        ImGui::SetCursorPos(ImVec2{col_x + tag_dx, start.y + toggle_h + h + style.ItemSpacing.y});
        ImGui::TextUnformatted(tag.c_str());
      }
    }
    ImGui::EndChild();
    return changed;
  });
}

//////////////////////////////////////////////////////////// controls

namespace detail {

// adapts an enum reference to an int-indexed widget callback
template <typename Enum, typename Fn>
  requires std::is_enum_v<Enum>
inline bool enum_select(Enum &value, Fn &&fn) {
  int idx = static_cast<int>(value);
  if (!fn(idx))
    return false;
  value = static_cast<Enum>(idx);
  return true;
}

} // namespace detail

// renders a checkbox field and returns true if value changed
inline bool checkbox(const char *name, bool &value) {
  return field(name, [&] { return ImGui::Checkbox("##v", &value); });
}

// renders a button field and returns true on press
[[nodiscard]] inline bool button(const char *name, const char *label) {
  return field(name, [&] { return ImGui::Button(detail::safe_cstr(label)); });
}

// renders a button_grid field of uniform fixed-width aligned buttons and returns clicked index or -1
[[nodiscard]] inline int button_grid(const char *name, std::span<const char *const> labels) {
  if (labels.empty())
    return -1;
  return field(name, [&] {
    const float avail_w = ImGui::GetContentRegionAvail().x;
    const float pad_x = ImGui::GetStyle().FramePadding.x * 2.0f;
    const float btn_gap = detail::state().current_spacing.tight;

    float max_label_w = 0.0f;
    for (const char *label : labels)
      max_label_w = std::max(max_label_w, ImGui::CalcTextSize(detail::safe_cstr(label)).x);

    // pick max column count fitting the widest label and spread buttons evenly across avail_w
    const float min_btn_w = std::max(1.0f, std::ceil(max_label_w + pad_x));
    const int cols = std::max(1, static_cast<int>(std::floor((avail_w + btn_gap) / (min_btn_w + btn_gap))));
    const float btn_w =
        std::max(min_btn_w, std::floor((avail_w - static_cast<float>(cols - 1) * btn_gap) / static_cast<float>(cols)));

    int clicked = -1;
    for (std::size_t i = 0; i < labels.size(); ++i) {
      if (i % static_cast<std::size_t>(cols) != 0)
        ImGui::SameLine(0.0f, btn_gap);
      ImGui::PushID(static_cast<int>(i));
      if (ImGui::Button(detail::safe_cstr(labels[i]), ImVec2{btn_w, 0.0f}))
        clicked = static_cast<int>(i);
      ImGui::PopID();
    }
    return clicked;
  });
}

// renders a button_grid field from a braced label list and returns clicked index or -1
[[nodiscard]] inline int button_grid(const char *name, std::initializer_list<const char *> labels) {
  return button_grid(name, std::span<const char *const>{labels.begin(), labels.size()});
}

// renders a combo box field and returns true if selection changed
inline bool combo(const char *name, int &value, std::span<const char *const> items) {
  return field(name, [&] {
    const bool valid_idx = value >= 0 && static_cast<std::size_t>(value) < items.size();
    const char *preview = valid_idx ? detail::safe_cstr(items[static_cast<std::size_t>(value)]) : "";
    bool changed = false;
    if (ImGui::BeginCombo("##v", preview)) {
      for (std::size_t i = 0; i < items.size(); ++i) {
        const int idx = static_cast<int>(i);
        const bool selected = (value == idx);
        ImGui::PushID(idx);
        if (ImGui::Selectable(detail::safe_cstr(items[i]), selected) && !selected) {
          value = idx;
          changed = true;
        }
        if (selected)
          ImGui::SetItemDefaultFocus();
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    return changed;
  });
}

// renders a combo box field from a braced item list and returns true if selection changed
inline bool combo(const char *name, int &value, std::initializer_list<const char *> items) {
  return combo(name, value, std::span<const char *const>{items.begin(), items.size()});
}

// renders an enum combo box field and returns true if selection changed
template <typename Enum>
  requires std::is_enum_v<Enum>
inline bool combo(const char *name, Enum &value, std::span<const char *const> items) {
  return detail::enum_select(value, [&](int &idx) { return combo(name, idx, items); });
}

// renders an enum combo box field from a braced item list and returns true if selection changed
template <typename Enum>
  requires std::is_enum_v<Enum>
inline bool combo(const char *name, Enum &value, std::initializer_list<const char *> items) {
  return combo(name, value, std::span<const char *const>{items.begin(), items.size()});
}

// renders an inline radio button field and returns true if selection changed
inline bool radio(const char *name, int &value, std::span<const char *const> items) {
  return field(name, [&] {
    bool changed = false;
    for (std::size_t i = 0; i < items.size(); ++i) {
      if (i > 0)
        ImGui::SameLine();
      const int idx = static_cast<int>(i);
      ImGui::PushID(idx);
      if (ImGui::RadioButton(detail::safe_cstr(items[i]), value == idx) && value != idx) {
        value = idx;
        changed = true;
      }
      ImGui::PopID();
    }
    return changed;
  });
}

// renders an inline radio button field from a braced item list and returns true if selection changed
inline bool radio(const char *name, int &value, std::initializer_list<const char *> items) {
  return radio(name, value, std::span<const char *const>{items.begin(), items.size()});
}

// renders an inline enum radio button field and returns true if selection changed
template <typename Enum>
  requires std::is_enum_v<Enum>
inline bool radio(const char *name, Enum &value, std::span<const char *const> items) {
  return detail::enum_select(value, [&](int &idx) { return radio(name, idx, items); });
}

// renders an inline enum radio button field from a braced item list and returns true if selection changed
template <typename Enum>
  requires std::is_enum_v<Enum>
inline bool radio(const char *name, Enum &value, std::initializer_list<const char *> items) {
  return radio(name, value, std::span<const char *const>{items.begin(), items.size()});
}

//////////////////////////////////////////////////////////// tabs and application

// queues a one-shot tab selection for the matching name on the next frame
inline void select_tab(std::string_view name) { detail::state().pending_tab = name; }

// renders a split tab with user_area and visual_area
template <std::invocable UserFn, std::invocable VisualFn>
inline void tab(const char *name, UserFn &&user_fn, VisualFn &&visual_fn) {
  auto &st = detail::state();
  if (!st.in_tab_bar)
    return;
  const theme &t = st.current_theme;
  const char *safe_name = detail::safe_cstr(name);
  const bool selected = (st.active_tab == safe_name);
  // clear pending_tab immediately after applying SetSelected so user tab switches stay free
  ImGuiTabItemFlags flags = ImGuiTabItemFlags_None;
  if (!st.pending_tab.empty() && st.pending_tab == safe_name) {
    flags |= ImGuiTabItemFlags_SetSelected;
    st.pending_tab.clear();
  }
  // push per-tab TabHovered so hovering never flashes active or inactive tab backgrounds
  ImGui::PushStyleColor(ImGuiCol_TabHovered, selected ? t.low : t.bg);
  const bool open = ImGui::BeginTabItem(safe_name, nullptr, flags);
  ImGui::PopStyleColor();
  if (!open)
    return;
  st.active_tab = safe_name;

  ImGui::PushID(safe_name);
  const spacing_metrics &sp = st.current_spacing;
  const float user_r = sp.user_right();
  const float user_w = st.current_layout.user_width + sp.edge + user_r;

  // user_area and visual_area stay flush; per-tile edge insets and half-gutters manage all margins
  detail::scoped_value area_guard(st.current_area, detail::area::user);
  detail::scoped_value edges_guard(st.edges, detail::edge_insets{sp.edge, user_r, sp.edge, sp.edge});
  st.user_tile_count = 0;
  if (ImGui::BeginChild("##user_area", ImVec2{user_w, 0.0f}, ImGuiChildFlags_None)) {
    user_fn();
    if (st.user_tile_count > 0 && sp.edge > 0.0f) {
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() - sp.tight);
      ImGui::Dummy(ImVec2{0.0f, sp.edge});
    }
  }
  ImGui::EndChild();

  ImGui::SameLine(0.0f, 0.0f);
  st.current_area = detail::area::visual;
  st.edges = {sp.visual_left(), sp.edge, sp.edge, sp.edge};
  ImGui::PushStyleColor(ImGuiCol_Text, t.low);
  if (ImGui::BeginChild("##visual_area", ImVec2{0.0f, 0.0f}, ImGuiChildFlags_None,
                        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
    visual_fn();
  ImGui::EndChild();
  ImGui::PopStyleColor();

  ImGui::PopID();
  ImGui::EndTabItem();
}

namespace detail {

// renders the built-in app tab with app_fn tiles, theme and log controls, and the log view
template <std::invocable AppFn> inline void draw_app_tab(AppFn &&app_fn) {
  tab(
      "app",
      [&] {
        app_fn();

        auto &st = state();
        tile("theme", [&] {
          if (button("reset", "default"))
            st.bg_lightness = 0.0f;
          slider("bg_lightness", st.bg_lightness, 0.0f, 1.0f, "%.3f");
        });

        tile("log", [&] {
          bool debug = log::debug_mode();
          if (checkbox("debug", debug))
            log::set_debug_mode(debug);
          bool paused = log::paused();
          if (checkbox("paused", paused))
            log::set_paused(paused);
          checkbox("follow", st.follow);
          field("actions", [&] {
            if (ImGui::Button("clear"))
              log::clear();
#ifndef __EMSCRIPTEN__
            ImGui::SameLine();
            if (ImGui::Button("save")) {
              if (const auto filename = log::save(st.app_title))
                log::info("saved {}", *filename);
              else
                log::error("failed to save log");
            }
#endif
          });
        });
      },
      [] {
        auto &st = state();
        tile("log", [&] {
          ImGui::PushStyleColor(ImGuiCol_Text, st.current_theme.mid);
          if (ImGui::BeginChild("##app_log_entries", ImVec2{0.0f, 0.0f}, ImGuiChildFlags_None)) {
            log::for_each([](std::string_view entry) { text_unformatted(entry); });
            if (st.follow)
              ImGui::SetScrollHereY(1.0f);
          }
          ImGui::EndChild();
          ImGui::PopStyleColor();
        });
      });
}

} // namespace detail

// renders the fullscreen root window, top tab bar, app tab, exit button, and debug corner badge
template <std::invocable TabsFn, std::invocable AppFn>
inline void frame(bool &running, TabsFn &&tabs_fn, AppFn &&app_fn, const layout &cfg = {}) {
  auto &st = detail::state();
  if (st.in_frame)
    return;
  detail::scoped_value frame_guard(st.in_frame, true);
  const layout safe_cfg{
      detail::min_finite(cfg.user_width, 1.0f, layout{}.user_width),
      detail::min_finite(cfg.name_width, 0.0f, layout{}.name_width),
      detail::min_finite(cfg.number_width, 0.0f, layout{}.number_width),
      detail::min_finite(cfg.spacing, 0.0f, layout{}.spacing),
  };
  const ImVec2 display = ImGui::GetIO().DisplaySize;
  const theme t = make_theme(st.bg_lightness);
  const spacing_metrics sp = make_spacing(safe_cfg.spacing);
  st.current_theme = t;
  st.current_layout = safe_cfg;
  st.current_spacing = sp;
  st.split_id = 0;
  st.last_item_editing = false;
  st.slider_edit_seen = false;
  detail::update_mouse_moved(st);
  detail::apply_theme(t, sp);

  ImGui::SetNextWindowPos(ImVec2{0.0f, 0.0f});
  ImGui::SetNextWindowSize(display);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0.0f, 0.0f});

  constexpr ImGuiWindowFlags root_flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
  const bool root_open = ImGui::Begin("##s_gui_root", nullptr, root_flags);
  // pop zero WindowPadding right after root Begin so tabs sit flush at the top edge
  ImGui::PopStyleVar();
  if (root_open) {
#ifndef __EMSCRIPTEN__
    const ImVec2 top_pos = ImGui::GetCursorPos();
    const float top_right_x = top_pos.x + ImGui::GetContentRegionAvail().x;
#endif

    // remove vertical tab-bar spacing so user_area and visual_area start flush beneath tabs
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{sp.item, 0.0f});
    const bool tab_bar_open = ImGui::BeginTabBar("##s_gui_tabs");
    ImGui::PopStyleVar();
    if (tab_bar_open) {
      detail::scoped_value tab_bar_guard(st.in_tab_bar, true);
      tabs_fn();
      detail::draw_app_tab(std::forward<AppFn>(app_fn));
      ImGui::EndTabBar();
    }

#ifndef __EMSCRIPTEN__
    const float exit_w = ImGui::CalcTextSize("exit").x + ImGui::GetStyle().FramePadding.x * 2.0f;
    ImGui::SetCursorPos(ImVec2{top_right_x - exit_w, top_pos.y});
    if (ImGui::Button("exit"))
      running = false;
#else
    (void)running;
#endif
  }
  ImGui::End();

  if (!st.slider_edit_seen)
    st.slider_edit_id = 0;

  if (log::debug_mode()) {
    constexpr const char *tag = "debug"; // corner badge label when debug logging is active
    const ImVec2 sz = ImGui::CalcTextSize(tag);
    const ImVec2 pos{display.x - sz.x - sp.edge, display.y - sz.y - sp.edge};
    ImGui::GetForegroundDrawList()->AddText(pos, t.warn_u32, tag);
  }
}

// renders the fullscreen root window with default empty app_fn
template <std::invocable TabsFn> inline void frame(bool &running, TabsFn &&tabs_fn, const layout &cfg = {}) {
  frame(running, std::forward<TabsFn>(tabs_fn), [] {}, cfg);
}

namespace detail {

// polls SDL2 events, handles F12/Escape, and renders one SDL2 + Dear ImGui frame
template <typename FrameFn> inline void tick_frame(sdl2 &sdl, ig &gui_ctx, bool &running, FrameFn &on_frame) {
  SDL_Event event{};
  while (sdl.poll_event(event)) {
    // intercept F12 before Dear ImGui to toggle info/debug log level globally
    if ((event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) && event.key.keysym.sym == SDLK_F12) {
      if (event.type == SDL_KEYDOWN && event.key.repeat == 0) {
        const bool next = !log::debug_mode();
        log::set_debug_mode(next);
        log::info("log level: {}", next ? "debug" : "info");
      }
      continue;
    }
    gui_ctx.process_event(event);
#ifndef __EMSCRIPTEN__
    if (event.type == SDL_QUIT ||
        (event.type == SDL_KEYDOWN && event.key.repeat == 0 && event.key.keysym.sym == SDLK_ESCAPE && !popup_open() &&
         state().slider_edit_id == 0 && !ImGui::GetIO().WantTextInput))
      running = false;
#endif
  }

  sdl.begin_frame();
  gui_ctx.begin_frame();

  on_frame(running);

  gui_ctx.end_frame();
  sdl.end_frame();
}

// resets session-scoped UI state at the start of run() without clearing pending_tab
inline void reset_session(frame_state &st) noexcept {
  st.has_initial_mouse = false;
  st.mouse_moved = false;
  st.active_tab.clear();
  st.slider_edit_id = 0;
  st.slider_edit_seen = false;
}

// owns SDL2, Dear ImGui, and app state for the lifetime of the native or browser loop
template <typename State, typename FrameFn, typename... StateArgs>
inline void run_loop(const char *title, FrameFn &&on_frame, StateArgs &&...state_args) {
  auto &st = state();
  if (st.in_run)
    throw std::logic_error("s::gui::run already active");
#ifdef __EMSCRIPTEN__
  // heap-allocated loop state that outlives run() when simulate_infinite_loop is false
  struct web_loop {
    sdl2 sdl;                       // SDL2 window and renderer
    ig gui_ctx;                     // Dear ImGui context and backends
    State app_state;                // user application state owned across browser frames
    std::decay_t<FrameFn> on_frame; // per-frame user callback
    bool running{true};             // loop running flag passed to on_frame

    web_loop(const char *t, FrameFn &&fn, StateArgs &&...args)
        : sdl(t), gui_ctx(sdl), app_state{std::forward<StateArgs>(args)...}, on_frame(std::forward<FrameFn>(fn)) {}
  };
  auto loop =
      std::make_unique<web_loop>(title, std::forward<FrameFn>(on_frame), std::forward<StateArgs>(state_args)...);
  st.app_title = (title && title[0] != '\0') ? title : "log";
  st.in_run = true;
  reset_session(st);
  web_loop *raw = loop.release();
  auto step = [](void *arg) {
    auto *ctx = static_cast<web_loop *>(arg);
    auto stop = [&] {
      emscripten_cancel_main_loop();
      auto &st_exit = state();
      st_exit.in_run = false;
      st_exit.slider_edit_id = 0;
      st_exit.slider_edit_seen = false;
      delete ctx;
    };
    try {
      auto call = [&](bool &r) { ctx->on_frame(ctx->app_state, r); };
      tick_frame(ctx->sdl, ctx->gui_ctx, ctx->running, call);
      if (!ctx->running)
        stop();
    } catch (const std::exception &e) {
      stop();
      log::error("{}", e.what());
    } catch (...) {
      stop();
      log::error("unknown error");
    }
  };
  emscripten_set_main_loop_arg(step, raw, 0, false);
#else
  scoped_value run_guard(st.in_run, true);
  reset_session(st);
  scoped_value edit_id_guard(st.slider_edit_id, ImGuiID{0});
  scoped_value edit_seen_guard(st.slider_edit_seen, false);
  sdl2 sdl(title);
  ig gui_ctx(sdl);
  State app_state{std::forward<StateArgs>(state_args)...};
  st.app_title = (title && title[0] != '\0') ? title : "log";
  bool running = true;
  auto call = [&](bool &r) { on_frame(app_state, r); };
  while (running)
    tick_frame(sdl, gui_ctx, running, call);
#endif
}

} // namespace detail

// opens the SDL2/Dear ImGui loop for a stateless callback
template <std::invocable<bool &> FrameFn> inline void run(const char *title, FrameFn &&on_frame) {
  struct empty_state {};
  detail::run_loop<empty_state>(
      title, [fn = std::forward<FrameFn>(on_frame)](empty_state &, bool &running) mutable { fn(running); });
}

// opens the SDL2/Dear ImGui loop owning a default-constructed State instance across frames
template <typename State, std::invocable<State &, bool &> FrameFn>
  requires std::default_initializable<State>
inline void run(const char *title, FrameFn &&on_frame) {
  detail::run_loop<State>(title, std::forward<FrameFn>(on_frame));
}

// opens the SDL2/Dear ImGui loop taking ownership of initial app_state across frames
template <typename State, std::invocable<std::decay_t<State> &, bool &> FrameFn>
  requires std::constructible_from<std::decay_t<State>, State>
inline void run(const char *title, State &&app_state, FrameFn &&on_frame) {
  detail::run_loop<std::decay_t<State>>(title, std::forward<FrameFn>(on_frame), std::forward<State>(app_state));
}

} // namespace s::gui

#endif // S_GUI_
