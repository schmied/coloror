// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#ifndef DEMO_DEMO_
#define DEMO_DEMO_

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <string>
#include <vector>

#include "coloror/coloror.h"
#include "s/gui.h"
#include "s/gui_canvas.h"

namespace demo {

//////////////////////////////////////////////////////////// constants

inline constexpr float TWO_PI = 2.0f * std::numbers::pi_v<float>; // full turn in radians
inline constexpr float TOOLTIP_WIDTH_COMPACT = 280.0f;            // tooltip width for numeric and metric readouts
inline constexpr float TOOLTIP_WIDTH_WIDE = 380.0f;               // tooltip width for full color breakdowns
inline constexpr float OKLAB_A_SPAN = coloror::SRGB_OKLAB_A_MAX - coloror::SRGB_OKLAB_A_MIN; // sRGB Oklab a-axis extent
inline constexpr float OKLAB_B_SPAN = coloror::SRGB_OKLAB_B_MAX - coloror::SRGB_OKLAB_B_MIN; // sRGB Oklab b-axis extent
inline constexpr ImVec2 OKLAB_AB_ORIGIN{(0.0f - coloror::SRGB_OKLAB_A_MIN) / OKLAB_A_SPAN,
                                        (0.0f - coloror::SRGB_OKLAB_B_MIN) /
                                            OKLAB_B_SPAN};            // normalized (0, 0) origin in Oklab (a x b)
inline constexpr std::size_t MAX_SECTORS = 32;                        // max interactive teams or sectors
inline constexpr const char *DEG = "\xC2\xB0";                        // UTF-8 degree sign (U+00B0)
inline constexpr coloror::oklch DEFAULT_PROBE_1{0.72f, 0.15f, 0.12f}; // initial primary probe color
inline constexpr coloror::oklch DEFAULT_PROBE_2{0.58f, 0.15f, 0.70f}; // initial secondary probe color

//////////////////////////////////////////////////////////// state

// global visual display settings shown in the app tab
struct app_config {
  float spacing{16.0f};         // base UI spacing in pixels deriving all margins and gaps
  float sample_size{10.0f};     // square sample size in pixels (palettes use 4x sample_size)
  bool show_filtered{true};     // draws filtered in-gamut samples in grid visuals
  bool animate{true};           // enables automatic animations across 3D views, grid slices, and game units
  float animation_period{6.0f}; // full animation cycle duration in seconds
};

// mutable application state shared across demo tabs
struct demo_state {
  coloror::grid_config grid_cfg{};                           // active grid generation settings
  coloror::grid grid{grid_cfg};                              // active 3D Oklab sample grid
  coloror::mode_ffa_config mode_ffa_cfg{};                   // active free-for-all selection settings
  int ffa_count{8};                                          // requested mode_ffa count
  coloror::mode_ffa mode_ffa{grid, ffa_count, mode_ffa_cfg}; // current free-for-all palette
  coloror::sectors_config sectors_cfg{};                     // active hue sector partitioning settings
  coloror::mode_team_config mode_team_cfg{};                 // active team palette solver settings
  int sector_count{4};                                       // number of active sectors/teams
  std::array<int, MAX_SECTORS> sector_counts{4, 4, 4, 4};    // requested sample counts per slot
  std::array<bool, MAX_SECTORS> sector_pinned{};             // per-slot pinned hue toggle
  std::array<int, MAX_SECTORS> sector_hues{};                // per-slot hue in integer degrees [0, 359]
  coloror::sectors sectors{grid, std::span<const int>(sector_counts.data(), static_cast<std::size_t>(sector_count)),
                           sectors_cfg};                // current hue sectors
  coloror::mode_team mode_team{sectors, mode_team_cfg}; // solved team color palettes
  bool grid_dirty{false};                               // rebuilds grid and downstream stages when true
  bool mode_ffa_dirty{false};                           // rebuilds free-for-all palette when true
  bool sectors_dirty{false};                            // rebuilds sectors and downstream stages when true
  bool mode_team_dirty{false};                          // rebuilds team palette when true
  std::uint64_t grid_rev{1};                            // incremented whenever grid rebuilds
  std::uint64_t mode_ffa_rev{1};                        // incremented whenever mode_ffa rebuilds
  std::uint64_t mode_team_rev{1};                       // incremented whenever mode_team rebuilds
  app_config app_cfg{};                                 // global visual display settings
  coloror::oklch probe_1{DEFAULT_PROBE_1};              // primary interactive probe color
  coloror::oklch probe_2{DEFAULT_PROBE_2};              // secondary interactive probe color
  coloror::oklch sample_menu_color{};                   // clicked sample pending copy to probe
  bool sample_menu_open{false};                         // opens probe copy popup on next frame
};

// returns true when continuous animations should run (enabled and no modal popup open)
[[nodiscard]] inline bool animating(const demo_state &state) noexcept {
  return state.app_cfg.animate && !s::gui::popup_open();
}

// propagates dirty flags downstream and bumps stage revision counters
void update_state(demo_state &state);

//////////////////////////////////////////////////////////// formatting and helpers

// packs an 8-bit sRGB triplet and optional alpha into an ImGui 32-bit color
[[nodiscard]] constexpr ImU32 to_u32(coloror::srgb8 c, std::uint8_t a = 255) noexcept {
  return IM_COL32(c.r, c.g, c.b, a);
}

// returns rendered Oklab lightness of lab after sRGB gamut clamping when out of gamut
[[nodiscard]] inline float display_lightness(coloror::oklab lab, coloror::srgb8 rgb) noexcept {
  return coloror::in_srgb_gamut(coloror::srgb_linear_from_oklab(lab)) ? lab.l : coloror::oklab_from_srgb8(rgb).l;
}

// pixel sizes derived from app_config::sample_size for consistent rendering across plots
struct sample_metrics {
  float px{};        // valid or selected sample square side length in pixels
  float half_px{};   // half side length of a valid or selected sample square
  float dot_px{};    // filtered or background sample square side length in pixels
  float half_dot{};  // half side length of a filtered or background sample square
  float swatch_px{}; // palette swatch square side length in pixels (4x sample_size)
};

// derives consistent pixel sizes from configured sample_size
[[nodiscard]] inline sample_metrics make_sample_metrics(float sample_size) noexcept {
  const float px = std::max(1.0f, std::floor(sample_size));
  const float dot_px = std::max(2.0f, std::floor(0.36f * px));
  return {px, 0.5f * px, dot_px, 0.5f * dot_px, 4.0f * px};
}

// maps Oklab (a, b) into screen pixels on a fixed sRGB (a x b) plot
[[nodiscard]] inline ImVec2 ab_to_screen(const s::gui::plot &pl, coloror::oklab lab) noexcept {
  return pl.to_screen(std::clamp((lab.a - coloror::SRGB_OKLAB_A_MIN) / OKLAB_A_SPAN, 0.0f, 1.0f),
                      std::clamp((lab.b - coloror::SRGB_OKLAB_B_MIN) / OKLAB_B_SPAN, 0.0f, 1.0f));
}

// maps OkLCh (chroma, lightness) into screen pixels on a fixed sRGB (c x l) plot
[[nodiscard]] inline ImVec2 cl_to_screen(const s::gui::plot &pl, coloror::oklch lch) noexcept {
  return pl.to_screen(std::clamp(lch.c / coloror::SRGB_OKLAB_CHROMA_MAX, 0.0f, 1.0f), std::clamp(lch.l, 0.0f, 1.0f));
}

// maps OkLCh (hue, lightness) into screen pixels on a [0, 1]^2 (h x l) plot
[[nodiscard]] inline ImVec2 hl_to_screen(const s::gui::plot &pl, coloror::oklch lch) noexcept {
  return pl.to_screen(std::clamp(lch.h, 0.0f, 1.0f), std::clamp(lch.l, 0.0f, 1.0f));
}

// returns indices sorted with chromatic items first by slot index and achromatic at the end
template <typename Vec> [[nodiscard]] std::vector<std::size_t> chromatic_order(const Vec &items) {
  std::vector<std::size_t> order(items.size());
  for (std::size_t i = 0; i < items.size(); ++i)
    order[i] = i;
  std::ranges::sort(order, [&](std::size_t a, std::size_t b) {
    if (items[a].achromatic != items[b].achromatic)
      return !items[a].achromatic;
    return items[a].index < items[b].index;
  });
  return order;
}

// formats hue turns followed by degrees
[[nodiscard]] std::string fmt_hue(float turns, int frac_digits = 3);

// formats an Oklab triplet for display
[[nodiscard]] std::string fmt_oklab(coloror::oklab lab);

// formats an OkLCh triplet for display
[[nodiscard]] std::string fmt_oklch(coloror::oklch lch);

// formats an 8-bit sRGB triplet alongside its hex code
[[nodiscard]] std::string fmt_srgb8(coloror::srgb8 c);

// renders a number field displaying hue turns and degrees
void draw_hue_field(const char *name, float turns, int frac_digits = 3);

// renders a hue slider in [0, 1) displaying both turns and degrees
bool draw_hue_slider(const char *name, float &turns);

//////////////////////////////////////////////////////////// sample inspection

// draws an interactive tooltip for a grid sample
void draw_sample_tooltip(const coloror::sample &s, int team_index = -1, int player_index = -1, bool achromatic = false);

// queues the probe copy popup for an OkLCh color
void request_sample_menu(demo_state &state, coloror::oklch lch) noexcept;

// queues the probe copy popup for a clicked sample
void request_sample_menu(demo_state &state, const coloror::sample &s) noexcept;

// highlights a hovered sample cell, shows its tooltip, and opens the probe copy menu on click
void handle_hovered_sample(demo_state &state, const s::gui::canvas &cv, ImVec2 p0, ImVec2 p1, const coloror::sample &s,
                           int team_index = -1, int player_index = -1, bool achromatic = false);

// renders the shared probe copy popup menu when requested
void draw_sample_menu(demo_state &state);

//////////////////////////////////////////////////////////// shared tiles and plots

// labels describing rows, columns, and tooltip metrics for a delta_e matrix
struct delta_e_matrix_labels {
  char prefix{};        // row header prefix ('t' or 'p')
  const char *single{}; // tooltip field name for diagonal entry ("team" or "player")
  const char *pair{};   // tooltip field name for off-diagonal entry ("teams" or "players")
  const char *diag{};   // tooltip metric name for diagonal entry ("min_intra_delta_e" or "min_delta_e")
  const char *off{};    // tooltip metric name for off-diagonal entry ("min_delta_e" or "delta_e")
};

// draws a square pairwise delta_e heatmap matrix inside a GUI field (negative entries render as missing)
void draw_delta_e_matrix_field(std::size_t n, std::span<const float> matrix, std::span<const std::size_t> order,
                               std::span<const int> ids, const delta_e_matrix_labels &labels);

// draws the player_order combo selector
bool draw_player_order_combo(coloror::player_order &order);

// draws the shared grid_config user tile
void draw_grid_config_tile(demo_state &state);

// draws the shared sectors_config user tile
void draw_sectors_config_tile(demo_state &state);

// draws a wrapping grid of sample swatches with hover tooltips and click-to-probe support
void draw_sample_grid(demo_state &state, const char *id, std::span<const coloror::sample> samples, float swatch_px,
                      int per_row, int team_index = -1, bool achromatic = false, bool show_tags = false);

// plotted sample entry reused for depth-sorted 3D and 2D sample rendering
struct sample_point {
  float depth{};                // sort key drawn back-to-front (larger is on top)
  float x{};                    // screen x coordinate in pixels
  float y{};                    // screen y coordinate in pixels
  float half_sz{};              // half side length in pixels
  ImU32 color{};                // packed sRGB display color
  const coloror::sample *src{}; // source sample for hover tooltip and copy menu
  int player_index{-1};         // player slot index when drawn from players, or -1
  bool marker{false};           // draws a contrast center square on top of the sample
};

// sorts sample points back-to-front, draws them, and handles click/hover inspection
void draw_sorted_points(demo_state &state, std::vector<sample_point> &points, const s::gui::canvas &cv,
                        bool allow_hover, int team_index = -1, bool achromatic = false);

// shared canvas, orbit projection, and hover permission for 3D Oklab plots
struct oklab_3d_frame {
  s::gui::canvas cv;       // interactive canvas backing the 3D plot
  s::gui::orbit_view view; // orthographic view rotated by active yaw and pitch
  bool allow_hover{};      // true when sample hover inspection and picking are enabled

  // projects an Oklab color centered at lightness 0.5 into screen space
  [[nodiscard]] s::gui::point_3d project(coloror::oklab lab) const noexcept {
    return view.project(lab.a, lab.l - 0.5f, lab.b);
  }
};

// advances camera and renders Oklab axes for a 3D view
[[nodiscard]] oklab_3d_frame begin_oklab_3d(const demo_state &state, s::gui::orbit_3d &orbit, const char *id);

// draws the yaw/pitch overlay over a 3D Oklab plot
void draw_oklab_3d_overlay(const s::gui::orbit_3d &orbit);

// draws (chroma x lightness) hue leaves for sectors or teams
void draw_hue_leaves_tile(demo_state &state, bool show_players);

//////////////////////////////////////////////////////////// tabs

// draws the interactive color probe tab
void draw_color_tab(demo_state &state);

// draws the 3D Oklab grid exploration tab
void draw_grid_tab(demo_state &state);

// draws the hue sectors partitioning tab
void draw_sectors_tab(demo_state &state);

// draws the team palette generation tab
void draw_mode_team_tab(demo_state &state);

// draws the free-for-all palette generation tab
void draw_mode_ffa_tab(demo_state &state);

// draws the strategy game simulation tab
void draw_game_tab(demo_state &state);

} // namespace demo

#endif // DEMO_DEMO_
