// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <vector>

#include "coloror/grid.h"
#include "s/test.h"

namespace {

// tests 3D Oklab grid construction, neighbor spacing, quantization guard, bounds, and min_delta_e
void test_uniform_grid() {
  // verify default high-floor configuration
  const coloror::grid default_grid;
  CHECK(default_grid.config().delta_e_step == 0.035f);
  CHECK(default_grid.config().lightness_min == 0.25f);
  CHECK(default_grid.config().chroma_min == 0.05f);
  CHECK(default_grid.config().chroma_max == coloror::SRGB_OKLAB_CHROMA_MAX);
  CHECK(default_grid.valid_count() > 0);
  for (const auto &s : default_grid.samples()) {
    if (s.valid) {
      CHECK(s.oklch.l >= 0.25f - 1e-5f);
      CHECK(s.oklch.c >= 0.05f - 1e-5f);
    }
  }

  // struct equality operators
  CHECK((coloror::grid_config{} == coloror::grid_config{}));
  CHECK((coloror::grid_config{} != coloror::grid_config{.delta_e_step = 0.05f}));
  CHECK((coloror::grid_coord{1, 2, 3} == coloror::grid_coord{1, 2, 3}));
  CHECK((coloror::grid_coord{1, 2, 3} != coloror::grid_coord{1, 2, 4}));

  const coloror::grid grid({.delta_e_step = 0.05f, .lightness_min = 0.0f, .chroma_min = 0.0f});
  CHECK(!grid.empty());
  CHECK(grid.lightness_size() == 21);
  CHECK(grid.a_size() == 10);
  CHECK(grid.b_size() == 10);
  CHECK(grid.size() == 2100);
  CHECK(grid.in_srgb_gamut_count() > 0);
  CHECK(grid.valid_count() > 0);
  CHECK(grid.valid_count() <= grid.in_srgb_gamut_count());
  CHECK(grid.in_bounds(0, 0, 0));
  CHECK(grid.in_bounds(coloror::grid_coord{0, 0, 0}));
  CHECK(!grid.in_bounds(-1, 0, 0));
  CHECK(!grid.in_bounds(grid.lightness_size(), 0, 0));
  CHECK(!grid.in_bounds(0, -1, 0));
  CHECK(!grid.in_bounds(0, grid.a_size(), 0));
  CHECK(!grid.in_bounds(0, 0, -1));
  CHECK(!grid.in_bounds(0, 0, grid.b_size()));
  CHECK(grid.samples()[0] == grid(0, 0, 0));
  CHECK(grid.samples()[0] != grid(0, 1, 0));

  const float step = grid.config().delta_e_step;

  // axis-aligned neighbors differ by delta_e_step and storage order is row-major (l, b, a)
  std::size_t idx = 0;
  for (int l = 0; l < grid.lightness_size(); ++l) {
    for (int b = 0; b < grid.b_size(); ++b) {
      for (int a = 0; a < grid.a_size(); ++a) {
        const auto &cur = grid(l, a, b);
        CHECK(grid.samples()[idx] == cur);
        ++idx;
        if (l + 1 < grid.lightness_size())
          CHECK_NEAR(coloror::delta_e(cur.oklab, grid(l + 1, a, b).oklab), step, 1e-5f);
        if (a + 1 < grid.a_size())
          CHECK_NEAR(coloror::delta_e(cur.oklab, grid(l, a + 1, b).oklab), step, 1e-5f);
        if (b + 1 < grid.b_size())
          CHECK_NEAR(coloror::delta_e(cur.oklab, grid(l, a, b + 1).oklab), step, 1e-5f);
      }
    }
  }
  CHECK(idx == grid.size());

  // neutral gray axis (a = 0, b = 0) must sit exactly on grid samples
  const coloror::sample *origin_sample = nullptr;
  const coloror::sample *dark_sample = nullptr;
  for (const auto &s : grid.samples()) {
    if (std::abs(s.oklab.a) < 1e-6f && std::abs(s.oklab.b) < 1e-6f) {
      if (std::abs(s.oklab.l - 0.5f) < 1e-6f)
        origin_sample = &s;
      if (std::abs(s.oklab.l - 0.05f) < 1e-6f)
        dark_sample = &s;
    }
  }
  CHECK(origin_sample != nullptr);
  if (origin_sample) {
    CHECK_NEAR(grid.lightness_at(origin_sample->coord.l), 0.5f, 1e-6f);
    CHECK_NEAR(grid.a_at(origin_sample->coord.a), 0.0f, 1e-6f);
    CHECK_NEAR(grid.b_at(origin_sample->coord.b), 0.0f, 1e-6f);
    CHECK(grid.at(origin_sample->coord) == *origin_sample);
    CHECK(grid.at(origin_sample->coord.l, origin_sample->coord.a, origin_sample->coord.b) == *origin_sample);
  }

  // dark-end 8-bit collapse guard: (l=0.05, a=0, b=0) quantizes to sRGB(0,0,0) with delta_e=0.05
  CHECK(dark_sample != nullptr);
  if (dark_sample) {
    CHECK(dark_sample->in_srgb_gamut);
    CHECK(!dark_sample->valid);
    CHECK(dark_sample->srgb8 == coloror::srgb8{0, 0, 0});
  }

  // disabling quantization filter admits the dark sample; tiny positive ratio keeps it rejected
  coloror::grid_config no_quant_cfg = grid.config();
  no_quant_cfg.max_quant_ratio = 0.0f;
  const coloror::grid no_quant_grid(no_quant_cfg);
  if (dark_sample)
    CHECK(no_quant_grid(dark_sample->coord).valid);

  coloror::grid_config tiny_quant_cfg = grid.config();
  tiny_quant_cfg.max_quant_ratio = 1e-40f;
  const coloror::grid tiny_quant_grid(tiny_quant_cfg);
  if (dark_sample)
    CHECK(!tiny_quant_grid(dark_sample->coord).valid);

  // chroma_max excludes higher-chroma in-gamut samples
  const coloror::grid low_chroma_grid({.delta_e_step = 0.05f, .chroma_min = 0.0f, .chroma_max = 0.10f});
  std::size_t excluded_high_chroma = 0;
  for (const auto &s : low_chroma_grid.samples()) {
    if (s.valid)
      CHECK(s.oklch.c <= 0.10f + coloror::GAMUT_EPSILON);
    else if (s.in_srgb_gamut && s.oklch.c > 0.10f + coloror::GAMUT_EPSILON)
      ++excluded_high_chroma;
  }
  CHECK(excluded_high_chroma > 0);

  // valid count matches samples() count and every valid sample respects tolerance
  std::size_t sum_valid = 0;
  for (const auto &s : grid.samples()) {
    if (s.valid) {
      ++sum_valid;
      CHECK(s.in_srgb_gamut);
      CHECK(s.quant_delta_e <= step * grid.config().max_quant_ratio + 1e-6f);
    }
  }
  CHECK(sum_valid == grid.valid_count());
  CHECK(grid.max_quant_delta_e() >= 0.0f);

  // bounds checks and config validation
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  CHECK_THROWS(std::out_of_range, (void)grid.at(-1, 0, 0));
  CHECK_THROWS(std::out_of_range, (void)grid.at(grid.lightness_size(), 0, 0));
  CHECK_THROWS(std::out_of_range, (void)grid.at(0, -1, 0));
  CHECK_THROWS(std::out_of_range, (void)grid.at(0, grid.a_size(), 0));
  CHECK_THROWS(std::out_of_range, (void)grid.at(0, 0, -1));
  CHECK_THROWS(std::out_of_range, (void)grid.at(0, 0, grid.b_size()));
  CHECK_THROWS(std::out_of_range, (void)grid.at(coloror::grid_coord{-1, 0, 0}));
  CHECK_THROWS(std::out_of_range, (void)grid.lightness_at(-1));
  CHECK_THROWS(std::out_of_range, (void)grid.lightness_at(grid.lightness_size()));
  CHECK_THROWS(std::out_of_range, (void)grid.a_at(-1));
  CHECK_THROWS(std::out_of_range, (void)grid.a_at(grid.a_size()));
  CHECK_THROWS(std::out_of_range, (void)grid.b_at(-1));
  CHECK_THROWS(std::out_of_range, (void)grid.b_at(grid.b_size()));

  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.delta_e_step = 0.0f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.delta_e_step = -0.05f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.delta_e_step = 1e-12f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.delta_e_step = 0.0049f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.delta_e_step = inf}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.delta_e_step = qnan}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.lightness_min = -0.1f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.lightness_min = qnan}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.lightness_max = 1.1f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.lightness_max = qnan}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.lightness_min = 0.8f, .lightness_max = 0.2f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.chroma_min = -0.1f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.chroma_min = qnan}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.chroma_max = qnan}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.chroma_min = 0.2f, .chroma_max = 0.1f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.max_quant_ratio = -0.1f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.max_quant_ratio = qnan}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::grid({.max_quant_ratio = inf}));

  // quant_delta_e_limit scales delta_e_step and returns 0 when disabled or invalid
  CHECK_NEAR(grid.config().quant_delta_e_limit(), step * grid.config().max_quant_ratio, 1e-7f);
  CHECK(no_quant_cfg.quant_delta_e_limit() == 0.0f);
  CHECK((coloror::grid_config{.delta_e_step = -0.1f}).quant_delta_e_limit() == 0.0f);
  CHECK((coloror::grid_config{.max_quant_ratio = -0.5f}).quant_delta_e_limit() == 0.0f);
  CHECK((coloror::grid_config{.delta_e_step = qnan}).quant_delta_e_limit() == 0.0f);
  CHECK((coloror::grid_config{.max_quant_ratio = qnan}).quant_delta_e_limit() == 0.0f);

  // narrow lightness interval or large step excluding [lightness_min, lightness_max] builds an empty grid cleanly
  const coloror::grid empty_grid({.delta_e_step = 0.1f, .lightness_min = 0.22f, .lightness_max = 0.28f});
  CHECK(empty_grid.empty());
  CHECK(empty_grid.lightness_size() == 0);
  CHECK(empty_grid.size() == 0);
  CHECK_THROWS(std::out_of_range, (void)empty_grid.lightness_at(0));
  CHECK_THROWS(std::out_of_range, (void)empty_grid.a_at(0));
  CHECK_THROWS(std::out_of_range, (void)empty_grid.b_at(0));

  const coloror::grid large_step_grid({.delta_e_step = 1e6f, .lightness_min = 0.5f, .lightness_max = 1.0f});
  CHECK(large_step_grid.empty());
  CHECK(large_step_grid.size() == 0);
}

// tests single-set and cross-set min_delta_e overloads on empty, identical, and disjoint sets
void test_min_delta_e() {
  const coloror::grid grid({.delta_e_step = 0.05f, .lightness_min = 0.4f, .lightness_max = 0.7f});
  CHECK(coloror::min_delta_e({}) == 0.0f);
  CHECK(coloror::min_delta_e(grid.samples().subspan(0, 1)) == 0.0f);
  const auto pair_span = grid.samples().subspan(0, 2);
  CHECK_NEAR(coloror::min_delta_e(pair_span), coloror::delta_e(pair_span[0].oklab, pair_span[1].oklab), 1e-6f);

  const auto set_a = grid.samples().subspan(0, 5);
  const auto set_b = grid.samples().subspan(10, 5);
  CHECK(coloror::min_delta_e({}, {}) == 0.0f);
  CHECK(coloror::min_delta_e({}, set_b) == 0.0f);
  CHECK(coloror::min_delta_e(set_a, {}) == 0.0f);
  CHECK(coloror::min_delta_e(set_a, set_a) == 0.0f);

  float brute = std::numeric_limits<float>::infinity();
  for (const auto &p : set_a) {
    for (const auto &q : set_b)
      brute = std::min(brute, coloror::delta_e(p.oklab, q.oklab));
  }
  CHECK_NEAR(coloror::min_delta_e(set_a, set_b), brute, 1e-6f);
  CHECK_NEAR(coloror::min_delta_e(set_b, set_a), brute, 1e-6f);
}

} // namespace

int main() {
  test_uniform_grid();
  test_min_delta_e();
  return s::test::finish();
}
