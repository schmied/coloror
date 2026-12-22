// SPDX-FileCopyrightText: 2024-2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#ifndef COLOROR_GRID_
#define COLOROR_GRID_

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>

#include "color.h"

namespace coloror {

//////////////////////////////////////////////////////////// types and queries

// zero-based integer indices into a 3D Oklab grid
struct grid_coord {
  int l{}; // lightness axis index
  int a{}; // green-red axis index
  int b{}; // blue-yellow axis index

  bool operator==(const grid_coord &) const = default;
};

// single sample in the 3D Oklab grid
struct sample {
  grid_coord coord{};        // grid index coordinates
  coloror::oklab oklab{};    // target Oklab color
  coloror::oklch oklch{};    // target OkLCh coordinates
  coloror::srgb8 srgb8{};    // 8-bit quantized sRGB triplet
  float quant_delta_e{};     // Oklab delta_e from target to srgb8
  bool in_srgb_gamut{false}; // true if inside linear-light sRGB gamut
  bool valid{false};         // true if gamut, chroma, and quantization pass

  bool operator==(const sample &) const = default;
};

namespace detail {

// minimum squared Oklab delta_e between two sample sets (+inf if either is empty)
[[nodiscard]] inline double min_sample_delta_e_sq(std::span<const sample> a, std::span<const sample> b) noexcept {
  double min_sq = std::numeric_limits<double>::infinity();
  for (const auto &p : a) {
    for (const auto &q : b)
      min_sq = std::min(min_sq, delta_e_sq_d(p.oklab, q.oklab));
  }
  return min_sq;
}

} // namespace detail

// minimum pairwise Oklab delta_e among items (0 if fewer than two)
[[nodiscard]] inline float min_delta_e(std::span<const sample> items) noexcept {
  if (items.size() < 2)
    return 0.0f;
  double min_sq = std::numeric_limits<double>::infinity();
  for (std::size_t i = 0; i < items.size(); ++i) {
    for (std::size_t j = i + 1; j < items.size(); ++j)
      min_sq = std::min(min_sq, detail::delta_e_sq_d(items[i].oklab, items[j].oklab));
  }
  return static_cast<float>(std::sqrt(min_sq));
}

// minimum Oklab delta_e between any pair of samples across two sets (0 if either is empty)
[[nodiscard]] inline float min_delta_e(std::span<const sample> a, std::span<const sample> b) noexcept {
  const double min_sq = detail::min_sample_delta_e_sq(a, b);
  return std::isfinite(min_sq) ? static_cast<float>(std::sqrt(min_sq)) : 0.0f;
}

// configuration for a uniform 3D cartesian Oklab grid
struct grid_config {
  float delta_e_step{0.035f};              // spacing between axis-aligned neighbors
  float lightness_min{0.25f};              // inclusive min lightness in [0, 1]
  float lightness_max{1.0f};               // inclusive max lightness in [0, 1]
  float chroma_min{0.05f};                 // inclusive min OkLCh chroma
  float chroma_max{SRGB_OKLAB_CHROMA_MAX}; // inclusive max OkLCh chroma
  float max_quant_ratio{0.25f};            // max quant_delta_e / delta_e_step (0 disables)

  // max allowed quant_delta_e of valid samples (0 if disabled or parameters are invalid)
  [[nodiscard]] float quant_delta_e_limit() const noexcept {
    if (!detail::all_finite(delta_e_step, max_quant_ratio) || delta_e_step <= 0.0f || max_quant_ratio <= 0.0f)
      return 0.0f;
    return delta_e_step * max_quant_ratio;
  }

  bool operator==(const grid_config &) const = default;
};

//////////////////////////////////////////////////////////// grid

// contiguous 3D cartesian grid in Oklab (l, a, b) where axis-aligned neighbors differ by delta_e_step
class grid {

  //////////////////////////////////////////////////////////// state and helpers

private:
  static constexpr float MIN_DELTA_E_STEP = 5e-3f; // minimum allowed step bounding grid sample count and memory

  grid_config _config{};
  int _il_min{0};
  int _ia_min{0};
  int _ib_min{0};
  int _lightness_size{0};
  int _a_size{0};
  int _b_size{0};
  std::size_t _in_srgb_gamut_count{0};
  std::size_t _valid_count{0};
  float _max_quant_delta_e{0.0f};
  std::vector<sample> _samples;

  // row-major (l, b, a) linear index matching constructor loop order
  [[nodiscard]] std::size_t flat_index(int l, int a, int b) const noexcept {
    return (static_cast<std::size_t>(l) * static_cast<std::size_t>(_b_size) + static_cast<std::size_t>(b)) *
               static_cast<std::size_t>(_a_size) +
           static_cast<std::size_t>(a);
  }

  // throws std::invalid_argument if cfg is non-finite or out of range
  static void validate_config(const grid_config &cfg) {
    if (!detail::all_finite(cfg.delta_e_step, cfg.lightness_min, cfg.lightness_max, cfg.chroma_min, cfg.chroma_max,
                            cfg.max_quant_ratio))
      throw std::invalid_argument("grid_config contains non-finite value");
    if (cfg.delta_e_step <= 0.0f)
      throw std::invalid_argument("grid_config delta_e_step must be positive");
    if (cfg.delta_e_step < MIN_DELTA_E_STEP)
      throw std::invalid_argument("grid_config delta_e_step is too small");
    if (cfg.lightness_min < 0.0f || cfg.lightness_max > 1.0f || cfg.lightness_min > cfg.lightness_max)
      throw std::invalid_argument("grid_config lightness range is invalid");
    if (cfg.chroma_min < 0.0f || cfg.chroma_min > cfg.chroma_max)
      throw std::invalid_argument("grid_config chroma range is invalid");
    if (cfg.max_quant_ratio < 0.0f)
      throw std::invalid_argument("grid_config max_quant_ratio must be non-negative");
  }

  //////////////////////////////////////////////////////////// construction

public:
  // constructs and populates the 3D Oklab grid from the given configuration
  explicit grid(const grid_config &cfg = {}) : _config(cfg) {
    validate_config(_config);

    const double step = static_cast<double>(_config.delta_e_step);
    constexpr double BOUND_TOL = 1e-6; // Oklab rounding slack preserving exact bounds like l = 1.0

    const int il_min =
        std::max(0, static_cast<int>(std::ceil((static_cast<double>(_config.lightness_min) - BOUND_TOL) / step)));
    const int il_max = static_cast<int>(std::floor((static_cast<double>(_config.lightness_max) + BOUND_TOL) / step));
    const int ia_min = static_cast<int>(std::ceil((static_cast<double>(SRGB_OKLAB_A_MIN) - BOUND_TOL) / step));
    const int ia_max = static_cast<int>(std::floor((static_cast<double>(SRGB_OKLAB_A_MAX) + BOUND_TOL) / step));
    const int ib_min = static_cast<int>(std::ceil((static_cast<double>(SRGB_OKLAB_B_MIN) - BOUND_TOL) / step));
    const int ib_max = static_cast<int>(std::floor((static_cast<double>(SRGB_OKLAB_B_MAX) + BOUND_TOL) / step));

    if (il_min > il_max || ia_min > ia_max || ib_min > ib_max)
      return;

    _il_min = il_min;
    _ia_min = ia_min;
    _ib_min = ib_min;
    _lightness_size = il_max - il_min + 1;
    _a_size = ia_max - ia_min + 1;
    _b_size = ib_max - ib_min + 1;

    _samples.reserve(static_cast<std::size_t>(_lightness_size) * static_cast<std::size_t>(_b_size) *
                     static_cast<std::size_t>(_a_size));

    const float quant_limit = _config.quant_delta_e_limit();

    for (int l = 0; l < _lightness_size; ++l) {
      const float ok_l = static_cast<float>((_il_min + l) * step);

      for (int b = 0; b < _b_size; ++b) {
        const float ok_b = static_cast<float>((_ib_min + b) * step);

        for (int a = 0; a < _a_size; ++a) {
          const float ok_a = static_cast<float>((_ia_min + a) * step);
          const oklab lab_val{ok_l, ok_a, ok_b};
          const oklch lch_val = oklch_from_oklab(lab_val);
          const srgb_linear lin_val = srgb_linear_from_oklab(lab_val);
          const bool gamut_ok = in_srgb_gamut(lin_val);

          srgb8 srgb8_val{};
          float quant_delta_e = 0.0f;
          bool valid = false;

          if (gamut_ok) {
            ++_in_srgb_gamut_count;
            const srgb srgb_val = srgb_from_srgb_linear(clamp_srgb_linear(lin_val));
            srgb8_val = srgb8_from_srgb(srgb_val);
            quant_delta_e = delta_e(lab_val, oklab_from_srgb8(srgb8_val));

            // allow GAMUT_EPSILON chroma slack and skip quantization filter when max_quant_ratio is 0
            const bool chroma_ok =
                lch_val.c >= _config.chroma_min - GAMUT_EPSILON && lch_val.c <= _config.chroma_max + GAMUT_EPSILON;
            const bool quant_ok = _config.max_quant_ratio <= 0.0f || quant_delta_e <= quant_limit;
            if (chroma_ok && quant_ok) {
              valid = true;
              ++_valid_count;
              if (quant_delta_e > _max_quant_delta_e)
                _max_quant_delta_e = quant_delta_e;
            }
          }

          _samples.push_back({{l, a, b}, lab_val, lch_val, srgb8_val, quant_delta_e, gamut_ok, valid});
        }
      }
    }
  }

  //////////////////////////////////////////////////////////// accessors

  // returns configuration used to build this grid
  [[nodiscard]] const grid_config &config() const noexcept { return _config; }
  // number of grid slices along lightness axis l
  [[nodiscard]] int lightness_size() const noexcept { return _lightness_size; }
  // number of grid slices along green-red axis a
  [[nodiscard]] int a_size() const noexcept { return _a_size; }
  // number of grid slices along blue-yellow axis b
  [[nodiscard]] int b_size() const noexcept { return _b_size; }
  // total number of samples stored in the grid
  [[nodiscard]] std::size_t size() const noexcept { return _samples.size(); }
  // returns true if the grid contains no samples
  [[nodiscard]] bool empty() const noexcept { return _samples.empty(); }
  // number of samples inside the linear-light sRGB gamut
  [[nodiscard]] std::size_t in_srgb_gamut_count() const noexcept { return _in_srgb_gamut_count; }
  // number of samples passing gamut, chroma, and quantization checks
  [[nodiscard]] std::size_t valid_count() const noexcept { return _valid_count; }
  // maximum quant_delta_e observed across valid samples
  [[nodiscard]] float max_quant_delta_e() const noexcept { return _max_quant_delta_e; }
  // contiguous view over all samples in (l, b, a) order
  [[nodiscard]] std::span<const sample> samples() const noexcept { return _samples; }

  //////////////////////////////////////////////////////////// indexing

  // bounds-checked target Oklab lightness value for index l
  [[nodiscard]] float lightness_at(int l) const {
    if (l < 0 || l >= _lightness_size)
      throw std::out_of_range("grid::lightness_at index out of range");
    return static_cast<float>((_il_min + l) * static_cast<double>(_config.delta_e_step));
  }

  // bounds-checked target Oklab a value for index a
  [[nodiscard]] float a_at(int a) const {
    if (a < 0 || a >= _a_size)
      throw std::out_of_range("grid::a_at index out of range");
    return static_cast<float>((_ia_min + a) * static_cast<double>(_config.delta_e_step));
  }

  // bounds-checked target Oklab b value for index b
  [[nodiscard]] float b_at(int b) const {
    if (b < 0 || b >= _b_size)
      throw std::out_of_range("grid::b_at index out of range");
    return static_cast<float>((_ib_min + b) * static_cast<double>(_config.delta_e_step));
  }

  // returns true when (l, a, b) lies within grid bounds
  [[nodiscard]] bool in_bounds(int l, int a, int b) const noexcept {
    return l >= 0 && l < _lightness_size && a >= 0 && a < _a_size && b >= 0 && b < _b_size;
  }

  // returns true when coord lies within grid bounds
  [[nodiscard]] bool in_bounds(grid_coord coord) const noexcept { return in_bounds(coord.l, coord.a, coord.b); }

  // unchecked sample lookup at (l, a, b)
  [[nodiscard]] const sample &operator()(int l, int a, int b) const noexcept { return _samples[flat_index(l, a, b)]; }

  // unchecked sample lookup at coord
  [[nodiscard]] const sample &operator()(grid_coord coord) const noexcept { return (*this)(coord.l, coord.a, coord.b); }

  // bounds-checked sample lookup at (l, a, b)
  [[nodiscard]] const sample &at(int l, int a, int b) const {
    if (!in_bounds(l, a, b))
      throw std::out_of_range("grid::at index out of range");
    return (*this)(l, a, b);
  }

  // bounds-checked sample lookup at coord
  [[nodiscard]] const sample &at(grid_coord coord) const { return at(coord.l, coord.a, coord.b); }
};

} // namespace coloror

#endif // COLOROR_GRID_
