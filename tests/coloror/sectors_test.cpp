// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

#include "coloror/sectors.h"
#include "s/test.h"

namespace {

// verifies samples are sorted by ascending OkLCh (lightness, chroma, hue)
void check_oklch_sorted(const std::vector<coloror::sample> &samples) {
  for (std::size_t i = 1; i < samples.size(); ++i) {
    const auto &prev = samples[i - 1].oklch;
    const auto &curr = samples[i].oklch;
    const bool ok = (prev.l < curr.l) || (prev.l == curr.l && prev.c < curr.c) ||
                    (prev.l == curr.l && prev.c == curr.c && prev.h <= curr.h);
    CHECK(ok);
  }
}

// tests sector types, constructors, equality operators, and circular neighbor distance helper
void test_types_and_neighbor_helper() {
  const coloror::sector_spec s_def{};
  const coloror::sector_spec s_cnt(4);
  const coloror::sector_spec s_pin(4, 0.25f);
  const coloror::sector_spec s_opt_val(4, std::optional<float>{0.25f});
  const coloror::sector_spec s_opt_none(4, std::optional<float>{std::nullopt});
  CHECK(s_def.count == 0 && !s_def.hue.has_value());
  CHECK(s_cnt.count == 4 && !s_cnt.hue.has_value());
  CHECK(s_pin == s_opt_val);
  CHECK(s_cnt == s_opt_none);
  CHECK(s_pin != s_cnt);

  CHECK((coloror::sectors_config{} == coloror::sectors_config{}));
  CHECK((coloror::sectors_config{} != coloror::sectors_config{.max_fill_ratio = 0.5f}));
  CHECK(
      (coloror::hue_arc{0, 4, 0.1f, 0.2f, 0.3f, false, true} == coloror::hue_arc{0, 4, 0.1f, 0.2f, 0.3f, false, true}));
  CHECK(
      (coloror::hue_arc{0, 4, 0.1f, 0.2f, 0.3f, false, true} != coloror::hue_arc{0, 4, 0.1f, 0.2f, 0.3f, true, true}));

  // min_hue_neighbor_delta_e handles 0, 1, 2, 3+ entries and skips empty sample vectors
  const auto make_entry = [](float l) {
    coloror::sector sec;
    coloror::sample smp{};
    smp.oklab = {l, 0.0f, 0.0f};
    sec.samples.push_back(smp);
    return sec;
  };
  std::vector<coloror::sector> items;
  CHECK(coloror::detail::min_hue_neighbor_delta_e(items) == 0.0f);
  items.push_back(make_entry(0.2f));
  CHECK(coloror::detail::min_hue_neighbor_delta_e(items) == 0.0f);
  items.push_back(make_entry(0.5f));
  CHECK_NEAR(coloror::detail::min_hue_neighbor_delta_e(items), 0.3f, 1e-6f);
  items.push_back(make_entry(0.6f));
  CHECK_NEAR(coloror::detail::min_hue_neighbor_delta_e(items), 0.1f, 1e-6f);
  // wrapping pair (0.6 -> 0.55 -> 0.2): shortest neighbor gap is 0.05 via last-to-first skip of empty
  items.push_back(coloror::sector{});
  CHECK_NEAR(coloror::detail::min_hue_neighbor_delta_e(items), 0.1f, 1e-6f);
  items.back() = make_entry(0.25f);
  CHECK_NEAR(coloror::detail::min_hue_neighbor_delta_e(items), 0.05f, 1e-6f);
}

// tests hue wheel partitioning, arc membership, uniqueness, pinning, achromatic fallback, and validation
void test_sectors() {
  const coloror::grid palette_grid({
      .delta_e_step = 0.03f,
      .lightness_min = 0.40f,
      .lightness_max = 0.95f,
      .chroma_min = 0.08f,
  });

  // empty and all-zero counts
  const std::vector<int> zero_counts = {0, 0, 0};
  const coloror::sectors empty_s1(palette_grid, {});
  const coloror::sectors empty_s2(palette_grid, zero_counts);
  CHECK(empty_s1.empty() && empty_s1.size() == 0);
  CHECK(empty_s2.empty() && empty_s2.min_hue_gap() == 1.0f && empty_s2.min_hue_neighbor_delta_e() == 0.0f);

  // single active sector spans full wheel with zero inter-sector gap
  const int single_count[] = {8};
  const coloror::sectors one_sector(palette_grid, single_count);
  CHECK(one_sector.size() == 1);
  CHECK(one_sector.find(0) != nullptr);
  CHECK_NEAR(one_sector.find(0)->hue_width, 1.0f, 1e-6f);
  CHECK(one_sector.min_hue_gap() == 0.0f);
  CHECK(one_sector[0].hue_gap_next == 0.0f);
  CHECK_NEAR(one_sector[0].hue_end(), 0.0f, 1e-6f);
  CHECK(one_sector.sample_count() > 0);
  check_oklch_sorted(one_sector[0].samples);

  // braced initializer_list construction and bounds-checked at()
  const coloror::sectors brace_secs(palette_grid, {4, 4, 4, 4});
  CHECK(brace_secs.size() == 4);
  CHECK(brace_secs.at(0) == brace_secs[0]);
  CHECK_THROWS(std::out_of_range, (void)brace_secs.at(brace_secs.size()));

  // typical equal and unequal sector layouts
  const std::vector<std::vector<int>> layouts = {
      {2, 2}, {8, 8}, {16, 4}, {4, 4, 4, 4}, {8, 8, 8, 8}, {6, 0, 4},
  };
  for (const auto &counts : layouts) {
    const coloror::sectors secs(palette_grid, counts);

    int expected_active = 0;
    for (std::size_t i = 0; i < counts.size(); ++i) {
      if (counts[i] > 0) {
        ++expected_active;
        const auto *found = secs.find(static_cast<int>(i));
        CHECK(found != nullptr && found->count == counts[i]);
      } else {
        CHECK(secs.find(static_cast<int>(i)) == nullptr);
      }
    }
    CHECK(secs.size() == static_cast<std::size_t>(expected_active));
    CHECK(secs.find(99) == nullptr);

    double sum_width = 0.0;
    double sum_cycle = 0.0;
    std::set<std::tuple<int, int, int>> seen_coords;
    std::size_t sum_samples = 0;

    for (const auto &sec : secs) {
      sum_width += static_cast<double>(sec.hue_width);
      sum_cycle += static_cast<double>(sec.hue_width) + static_cast<double>(sec.hue_gap_next);
      CHECK(sec.hue_gap_next > 0.0f);
      CHECK(!sec.samples.empty());
      check_oklch_sorted(sec.samples);
      sum_samples += sec.samples.size();
      for (const auto &s : sec.samples) {
        CHECK(s.valid);
        CHECK(s.oklch.c >= coloror::ACHROMATIC_EPSILON);
        CHECK(coloror::hue_in_arc(s.oklch.h, sec.hue_begin, sec.hue_width));
        const bool inserted = seen_coords.emplace(s.coord.l, s.coord.a, s.coord.b).second;
        CHECK(inserted);
      }
    }
    CHECK_NEAR(static_cast<float>(sum_cycle), 1.0f, 1e-4f);
    CHECK(sum_width <= static_cast<double>(secs.config().max_fill_ratio) + 1e-4);
    CHECK(sum_samples == secs.sample_count());
    CHECK(secs.min_hue_gap() > 0.0f);
    CHECK(secs.min_hue_neighbor_delta_e() > 0.0f);
  }

  // pinning slot 0 shifts sector placement deterministically and centers slot 0 on its pinned hue
  const int pair_counts[] = {4, 4};
  const coloror::sectors rot_a(palette_grid, {{4, 0.0f}, 4});
  const coloror::sectors rot_b(palette_grid, {{4, 0.25f}, 4});
  CHECK(coloror::delta_h(rot_a[0].hue_center(), rot_b[0].hue_center()) > 0.1f);
  const coloror::sectors neg_pin(palette_grid, {{4, -0.25f}, 4});
  CHECK(coloror::delta_h(neg_pin.find(0)->hue_center(), 0.75f) < 1e-4f);

  const std::vector<std::vector<int>> manual_layouts = {{4, 4, 4, 4}, {4, 16, 4, 8}};
  for (const auto &counts : manual_layouts) {
    for (int step = 0; step < 20; ++step) {
      const float off = static_cast<float>(step) * 0.05f;
      std::vector<coloror::sector_spec> specs;
      specs.reserve(counts.size());
      specs.emplace_back(counts[0], off);
      for (std::size_t i = 1; i < counts.size(); ++i)
        specs.emplace_back(counts[i]);
      const coloror::sectors secs(palette_grid, specs);
      CHECK(secs[0].index == 0);
      CHECK(coloror::delta_h(secs[0].hue_center(), coloror::wrap_hue(off)) < 1e-4f);
    }
  }

  // touching sectors (max_fill_ratio = 1.0) never duplicate samples; huge oversample_ratio avoids overflow
  const coloror::sectors full_fill(palette_grid, pair_counts, {.max_fill_ratio = 1.0f, .oversample_ratio = 100.0f});
  std::set<std::tuple<int, int, int>> full_coords;
  for (const auto &sec : full_fill) {
    CHECK(sec.hue_gap_next >= 0.0f);
    for (const auto &s : sec.samples)
      CHECK(full_coords.emplace(s.coord.l, s.coord.a, s.coord.b).second);
  }
  const coloror::sectors huge_oversample(palette_grid, pair_counts, {.oversample_ratio = 1e30f});
  CHECK(huge_oversample.size() == 2);
  CHECK(huge_oversample.sample_count() > 0);

  // min_delta_e and sector::operator==
  CHECK_NEAR(coloror::min_delta_e(full_fill[0].samples, full_fill[1].samples), full_fill.min_hue_neighbor_delta_e(),
             1e-6f);
  const auto &s0 = full_fill[0];
  CHECK(s0 == s0);
  CHECK(s0 != full_fill[1]);

  // config and count validation
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  CHECK_THROWS(std::invalid_argument, (void)coloror::sectors(palette_grid, pair_counts, {.max_fill_ratio = 0.0f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::sectors(palette_grid, pair_counts, {.max_fill_ratio = 1.1f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::sectors(palette_grid, pair_counts, {.max_fill_ratio = qnan}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::sectors(palette_grid, pair_counts, {.oversample_ratio = 0.5f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::sectors(palette_grid, pair_counts, {.oversample_ratio = inf}));
  CHECK_THROWS(std::invalid_argument,
               (void)coloror::sectors(palette_grid, pair_counts, {.achromatic_threshold = -0.1f}));
  CHECK_THROWS(std::invalid_argument,
               (void)coloror::sectors(palette_grid, pair_counts, {.achromatic_threshold = qnan}));
  const int neg_counts[] = {4, -1};
  CHECK_THROWS(std::invalid_argument, (void)coloror::sectors(palette_grid, neg_counts));

  // achromatic_threshold fallback moves one non-zero sector to the achromatic axis and relaxes the chromatic wheel
  const int six_by_four[] = {4, 4, 4, 4, 4, 4};
  const coloror::sectors s6_chrom(palette_grid, six_by_four, {.achromatic_threshold = 0.0f});
  const coloror::sectors s6_gray(palette_grid, six_by_four, {.achromatic_threshold = 0.50f});
  CHECK(s6_gray.size() == 6);
  CHECK(s6_gray.min_hue_gap() > s6_chrom.min_hue_gap());
  CHECK(!s6_gray.find(0)->achromatic);
  CHECK(s6_gray[s6_gray.size() - 1].achromatic);
  CHECK(s6_gray[s6_gray.size() - 1].index == 5);
  check_oklch_sorted(s6_gray[s6_gray.size() - 1].samples);
  for (std::size_t i = 0; i + 1 < s6_gray.size(); ++i)
    CHECK(!s6_gray[i].achromatic);
  for (const auto &s : s6_gray[s6_gray.size() - 1].samples) {
    CHECK(s.in_srgb_gamut);
    CHECK(s.oklch.c < coloror::ACHROMATIC_EPSILON);
  }

  // unequal counts keep t0 chromatic and pick smallest count, tie-breaking by highest index
  const int unequal_4[] = {2, 8, 3, 6};
  const coloror::sectors s_unequal_gray(palette_grid, unequal_4, {.achromatic_threshold = 0.50f});
  CHECK(!s_unequal_gray.find(0)->achromatic);
  CHECK(s_unequal_gray.find(2)->achromatic);
  CHECK(s_unequal_gray[s_unequal_gray.size() - 1].index == 2);

  const int tie_4[] = {4, 3, 5, 3};
  const coloror::sectors s_tie_gray(palette_grid, tie_4, {.achromatic_threshold = 0.50f});
  CHECK(s_tie_gray[s_tie_gray.size() - 1].achromatic);
  CHECK(s_tie_gray[s_tie_gray.size() - 1].index == 3);

  // max_quant_ratio == 0 allows all in-gamut achromatic samples in the grayscale fallback pool
  const coloror::grid no_quant_grid({
      .delta_e_step = 0.03f,
      .lightness_min = 0.40f,
      .lightness_max = 0.95f,
      .chroma_min = 0.08f,
      .max_quant_ratio = 0.0f,
  });
  const coloror::sectors s_no_quant_gray(no_quant_grid, six_by_four, {.achromatic_threshold = 0.50f});
  CHECK(s_no_quant_gray[s_no_quant_gray.size() - 1].achromatic);
  CHECK(s_no_quant_gray[s_no_quant_gray.size() - 1].samples.size() >= s6_gray[s6_gray.size() - 1].samples.size());

  // do not assign grayscale sector when required count exceeds available grayscale samples
  CHECK(coloror::sectors_config{}.achromatic_threshold == 0.04f);
  const int too_many_gray[] = {4, 64};
  const coloror::sectors s_skip_gray(palette_grid, too_many_gray, {.achromatic_threshold = 0.50f});
  for (const auto &sec : s_skip_gray)
    CHECK(!sec.achromatic);

  // two-sector achromatic fallback keeps one full-wheel chromatic sector and one achromatic sector
  const int two_by_four[] = {4, 4};
  const coloror::sectors s2_gray(palette_grid, two_by_four, {.achromatic_threshold = 0.50f});
  CHECK(s2_gray.size() == 2);
  CHECK(!s2_gray[0].achromatic);
  CHECK_NEAR(s2_gray[0].hue_width, 1.0f, 1e-6f);
  CHECK(s2_gray[1].achromatic);

  // chroma_min == 0 marks achromatic samples valid while keeping chromatic and achromatic pools disjoint
  const coloror::grid zero_chroma_grid({
      .delta_e_step = 0.03f,
      .lightness_min = 0.40f,
      .lightness_max = 0.95f,
      .chroma_min = 0.0f,
  });
  const coloror::sectors s_zero_c_gray(zero_chroma_grid, six_by_four, {.achromatic_threshold = 0.50f});
  CHECK(s_zero_c_gray.size() == 6);
  CHECK(s_zero_c_gray[5].achromatic);
  std::set<std::tuple<int, int, int>> zero_c_coords;
  for (const auto &s : s_zero_c_gray[5].samples) {
    CHECK(s.valid);
    CHECK(s.oklch.c < coloror::ACHROMATIC_EPSILON);
    CHECK(zero_c_coords.emplace(s.coord.l, s.coord.a, s.coord.b).second);
  }
  for (std::size_t i = 0; i + 1 < s_zero_c_gray.size(); ++i) {
    CHECK(!s_zero_c_gray[i].achromatic);
    for (const auto &s : s_zero_c_gray[i].samples) {
      CHECK(s.oklch.c >= coloror::ACHROMATIC_EPSILON);
      CHECK(zero_c_coords.emplace(s.coord.l, s.coord.a, s.coord.b).second);
    }
  }

  // empty grid yields active sectors with zero candidate samples
  const coloror::grid empty_grid({.delta_e_step = 0.1f, .lightness_min = 0.22f, .lightness_max = 0.28f});
  const coloror::sectors empty_grid_secs(empty_grid, pair_counts);
  CHECK(empty_grid_secs.size() == 2);
  CHECK(empty_grid_secs.sample_count() == 0);
  CHECK(empty_grid_secs.min_hue_neighbor_delta_e() == 0.0f);

  // tightening preserves distinct (a, b) columns instead of collapsing onto a single lightness column
  const auto distinct_ab_cols = [](const coloror::sector &sec) {
    std::set<std::pair<int, int>> cols;
    for (const auto &s : sec.samples)
      cols.emplace(s.coord.a, s.coord.b);
    return cols.size();
  };
  const coloror::grid default_grid;
  for (const auto &counts : std::vector<std::vector<int>>{
           {4, 4, 4, 4},
           {4, 4, 4, 4, 4, 4},
           {4, 4, 4, 4, 4, 4, 4, 4},
       }) {
    const coloror::sectors secs(default_grid, counts);
    for (const auto &sec : secs) {
      if (!sec.achromatic)
        CHECK(distinct_ab_cols(sec) >= static_cast<std::size_t>(sec.count));
    }
  }
  const coloror::sectors manual_33(default_grid, {{4, 33.0f / 360.0f}, 4, 4, 4});
  for (const auto &sec : manual_33)
    CHECK(distinct_ab_cols(sec) >= 4);

  const coloror::grid fine_grid({.delta_e_step = 0.02f});
  const coloror::sectors fine_6x4(fine_grid, {4, 4, 4, 4, 4, 4});
  for (const auto &sec : fine_6x4)
    CHECK(distinct_ab_cols(sec) >= 4);

  // rotation ranking prefers stronger (a, b) column coverage on dense 4x16 sectors
  const coloror::sectors dense_4x16(default_grid, {16, 16, 16, 16});
  for (const auto &sec : dense_4x16)
    CHECK(distinct_ab_cols(sec) >= 12);

  // sector_spec span and initializer_list overloads pin requested hue centers cleanly
  const std::vector<coloror::sector_spec> spec_vec = {{4, 0.07f}, {4, 0.73f}, 4, 4};
  const coloror::sectors pinned_span(palette_grid, spec_vec);
  const coloror::sectors pinned_init(palette_grid, {{4, 0.07f}, {4, 0.73f}, 4, 4});
  CHECK(pinned_span.size() == 4);
  CHECK(pinned_init.size() == 4);
  std::set<std::tuple<int, int, int>> pinned_coords;
  for (std::size_t i = 0; i < pinned_span.size(); ++i) {
    CHECK(pinned_span[i] == pinned_init[i]);
    for (const auto &s : pinned_span[i].samples)
      CHECK(pinned_coords.emplace(s.coord.l, s.coord.a, s.coord.b).second);
  }
  CHECK(pinned_span.find(0)->pinned);
  CHECK(pinned_span.find(1)->pinned);
  CHECK(!pinned_span.find(2)->pinned);
  CHECK(!pinned_span.find(3)->pinned);
  CHECK(coloror::delta_h(pinned_span.find(0)->hue_center(), 0.07f) < 1e-4f);
  CHECK(coloror::delta_h(pinned_span.find(1)->hue_center(), 0.73f) < 1e-4f);

  // inactive duplicate pinned hue does not conflict with active pinned slots
  const coloror::sectors inactive_dup(palette_grid, {{0, 0.1f}, {4, 0.1f}, {4, 0.5f}});
  CHECK(inactive_dup.size() == 2);
  CHECK(coloror::delta_h(inactive_dup.find(1)->hue_center(), 0.1f) < 1e-4f);

  // single pinned sector centers on pinned hue within max_fill_ratio instead of spanning full wheel
  const coloror::sectors one_pinned(palette_grid, {{4, 0.07f}});
  CHECK(one_pinned.size() == 1);
  CHECK(one_pinned[0].pinned);
  CHECK(coloror::delta_h(one_pinned[0].hue_center(), 0.07f) < 1e-4f);
  CHECK(one_pinned[0].hue_width <= one_pinned.config().max_fill_ratio + 1e-4f);
  CHECK(one_pinned[0].hue_gap_next >= 0.0f);

  // largest-gap splitting places two unpinned sectors at 0.50 and 0.75 between pins at 0.00 and 0.25
  const coloror::sectors split_pinned(palette_grid, {{4, 0.0f}, {4, 0.25f}, 4, 4});
  CHECK(split_pinned.size() == 4);
  CHECK(coloror::delta_h(split_pinned[0].hue_center(), 0.0f) < 1e-4f);
  CHECK(coloror::delta_h(split_pinned[1].hue_center(), 0.25f) < 1e-4f);
  CHECK(coloror::delta_h(split_pinned[2].hue_center(), 0.50f) < 1e-4f);
  CHECK(coloror::delta_h(split_pinned[3].hue_center(), 0.75f) < 1e-4f);

  // asymmetric pin gap allocation maximizes resulting center spacing using alloc[g] + 2
  const coloror::sectors asym_2(palette_grid, {{4, 0.0f}, {4, 0.35f}, 4, 4}, {.achromatic_threshold = 0.0f});
  CHECK(asym_2.size() == 4);
  CHECK(coloror::delta_h(asym_2[0].hue_center(), 0.0f) < 1e-4f);
  CHECK(coloror::delta_h(asym_2[1].hue_center(), 0.35f) < 1e-4f);
  CHECK(coloror::delta_h(asym_2[2].hue_center(), 0.35f + 0.65f / 3.0f) < 1e-4f);
  CHECK(coloror::delta_h(asym_2[3].hue_center(), 0.35f + 2.0f * 0.65f / 3.0f) < 1e-4f);

  const coloror::sectors asym_3(palette_grid, {{4, 0.0f}, {4, 0.26f}, 4, 4, 4}, {.achromatic_threshold = 0.0f});
  CHECK(asym_3.size() == 5);
  CHECK(coloror::delta_h(asym_3[0].hue_center(), 0.0f) < 1e-4f);
  CHECK(coloror::delta_h(asym_3[1].hue_center(), 0.26f) < 1e-4f);
  CHECK(coloror::delta_h(asym_3[2].hue_center(), 0.26f + 0.74f / 4.0f) < 1e-4f);
  CHECK(coloror::delta_h(asym_3[3].hue_center(), 0.26f + 2.0f * 0.74f / 4.0f) < 1e-4f);
  CHECK(coloror::delta_h(asym_3[4].hue_center(), 0.26f + 3.0f * 0.74f / 4.0f) < 1e-4f);

  // close pinned hues cap symmetric half-widths so centers stay exact and pools remain disjoint
  const coloror::sectors close_pinned(palette_grid, {{4, 0.10f}, {4, 0.12f}, 4}, {.achromatic_threshold = 0.0f});
  CHECK(close_pinned.size() == 3);
  CHECK(coloror::delta_h(close_pinned.find(0)->hue_center(), 0.10f) < 1e-4f);
  CHECK(coloror::delta_h(close_pinned.find(1)->hue_center(), 0.12f) < 1e-4f);
  std::set<std::tuple<int, int, int>> close_coords;
  for (const auto &sec : close_pinned) {
    CHECK(sec.hue_gap_next > 0.0f);
    for (const auto &s : sec.samples)
      CHECK(close_coords.emplace(s.coord.l, s.coord.a, s.coord.b).second);
  }

  // achromatic fallback never overrides slot 0 or pinned sectors
  const coloror::sectors all_tail_pinned(palette_grid, {4, {4, 0.25f}, {4, 0.50f}}, {.achromatic_threshold = 0.50f});
  for (const auto &sec : all_tail_pinned)
    CHECK(!sec.achromatic);
  const coloror::sectors one_unpinned_tail(palette_grid, {4, {4, 0.25f}, 4}, {.achromatic_threshold = 0.50f});
  CHECK(!one_unpinned_tail.find(0)->achromatic);
  CHECK(!one_unpinned_tail.find(1)->achromatic);
  CHECK(one_unpinned_tail.find(2)->achromatic);
  CHECK(!one_unpinned_tail.find(2)->pinned);

  // abutting half-open arcs at max_fill_ratio = 1.0 assign boundary rays to hue_begin with zero drops
  const coloror::sectors abutting(palette_grid, {{4, 0.125f}, {4, 0.375f}, {4, 0.625f}, {4, 0.875f}},
                                  {.max_fill_ratio = 1.0f, .oversample_ratio = 1000.0f, .achromatic_threshold = 0.0f});
  std::size_t total_chromatic = 0;
  for (const auto &s : palette_grid.samples()) {
    if (s.valid && s.oklch.c >= coloror::ACHROMATIC_EPSILON)
      ++total_chromatic;
  }
  CHECK(abutting.size() == 4);
  CHECK(abutting.sample_count() == total_chromatic);
  for (const auto &sec : abutting) {
    CHECK_NEAR(sec.hue_width, 0.25f, 1e-6f);
    bool has_begin_ray = false;
    for (const auto &s : sec.samples) {
      if (std::abs(s.oklch.h - sec.hue_begin) <= 1e-6f)
        has_begin_ray = true;
      CHECK(std::abs(s.oklch.h - sec.hue_end()) > 1e-6f);
    }
    CHECK(has_begin_ray);
  }

  // pinned hue validation rejects duplicates (including wrapped), non-finite hues (even inactive), and negative counts
  CHECK_THROWS(std::invalid_argument, (void)coloror::sectors(palette_grid, {{4, 0.1f}, {4, 0.1f}}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::sectors(palette_grid, {{4, 0.1f}, {4, 1.1f}}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::sectors(palette_grid, {{4, 0.0f}, {4, 1.0f}}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::sectors(palette_grid, {{4, 0.9999999f}, {4, 0.0f}}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::sectors(palette_grid, {{0, qnan}, 4}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::sectors(palette_grid, {{4, inf}, 4}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::sectors(palette_grid, {{-1, 0.2f}, 4}));
}

} // namespace

int main() {
  test_types_and_neighbor_helper();
  test_sectors();
  return s::test::finish();
}
