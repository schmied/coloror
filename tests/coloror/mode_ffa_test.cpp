// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <algorithm>
#include <cstddef>
#include <limits>
#include <set>
#include <stdexcept>
#include <tuple>
#include <vector>

#include "coloror/mode_ffa.h"
#include "s/test.h"

namespace {

// tests free-for-all color selection, ordering modes, refinement, shortage, and fixed colors
void test_mode_ffa() {
  CHECK((coloror::mode_ffa_config{} == coloror::mode_ffa_config{}));
  CHECK((coloror::mode_ffa_config{} != coloror::mode_ffa_config{.max_iterations = 4}));

  const coloror::grid palette_grid({
      .delta_e_step = 0.03f,
      .lightness_min = 0.40f,
      .lightness_max = 0.95f,
      .chroma_min = 0.08f,
  });

  // zero and single player counts
  const coloror::mode_ffa p_zero(palette_grid, 0);
  CHECK(p_zero.empty() && p_zero.size() == 0 && p_zero.count() == 0);
  CHECK(p_zero.complete());
  CHECK(p_zero.min_delta_e() == 0.0f);

  const coloror::mode_ffa p_one(palette_grid, 1);
  CHECK(p_one.size() == 1 && p_one.count() == 1);
  CHECK(p_one.complete());
  CHECK(p_one[0].valid);
  CHECK(p_one.min_delta_e() == 0.0f);

  // typical counts produce unique valid samples matching pairwise min_delta_e
  for (int cnt : {2, 8, 16, 64}) {
    const coloror::mode_ffa pl(palette_grid, cnt);
    CHECK(pl.size() == static_cast<std::size_t>(cnt));
    CHECK(pl.players().size() == pl.size());
    CHECK(pl.player_count() == pl.size());
    CHECK(pl.complete());
    CHECK(pl.min_delta_e() > 0.0f);

    std::set<std::tuple<int, int, int>> seen_coords;
    float brute_min = std::numeric_limits<float>::infinity();
    for (std::size_t i = 0; i < pl.size(); ++i) {
      CHECK(pl[i].valid);
      CHECK(seen_coords.emplace(pl[i].coord.l, pl[i].coord.a, pl[i].coord.b).second);
      for (std::size_t j = i + 1; j < pl.size(); ++j)
        brute_min = std::min(brute_min, coloror::delta_e(pl[i].oklab, pl[j].oklab));
    }
    CHECK_NEAR(pl.min_delta_e(), brute_min, 1e-6f);
  }

  // refinement improves or preserves min_delta_e and is deterministic
  const coloror::mode_ffa p_seed(palette_grid, 8, {.max_iterations = 0});
  const coloror::mode_ffa p_ref_a(palette_grid, 8, {.max_iterations = 16});
  const coloror::mode_ffa p_ref_b(palette_grid, 8, {.max_iterations = 16});
  CHECK(p_ref_a.min_delta_e() >= p_seed.min_delta_e() - 1e-6f);
  CHECK(p_ref_a.players().size() == p_ref_b.players().size());
  for (std::size_t i = 0; i < p_ref_a.size(); ++i)
    CHECK(p_ref_a[i] == p_ref_b[i]);

  // default chroma_desc keeps decreasing chroma across indices
  CHECK(p_ref_a.config().player_order == coloror::player_order::chroma_desc);
  for (std::size_t i = 1; i < p_ref_a.size(); ++i)
    CHECK(p_ref_a[i - 1].oklch.c >= p_ref_a[i].oklch.c - 1e-6f);

  // all player_order modes preserve identical sample set and satisfy ordering
  std::set<std::tuple<int, int, int>> ref_coords;
  for (const auto &s : p_ref_a)
    ref_coords.emplace(s.coord.l, s.coord.a, s.coord.b);

  const coloror::mode_ffa p_farthest(palette_grid, 8,
                                     {.max_iterations = 16, .player_order = coloror::player_order::farthest});
  std::set<std::tuple<int, int, int>> farthest_coords;
  for (const auto &s : p_farthest)
    farthest_coords.emplace(s.coord.l, s.coord.a, s.coord.b);
  CHECK(farthest_coords == ref_coords);
  const float d01 = coloror::delta_e(p_farthest[0].oklab, p_farthest[1].oklab);
  for (std::size_t j = 1; j < p_farthest.size(); ++j)
    CHECK(d01 >= coloror::delta_e(p_farthest[0].oklab, p_farthest[j].oklab) - 1e-6f);

  const coloror::player_order orders[] = {
      coloror::player_order::lightness_asc,
      coloror::player_order::lightness_desc,
      coloror::player_order::chroma_asc,
      coloror::player_order::chroma_desc,
  };
  for (const auto ord : orders) {
    const coloror::mode_ffa p_ord(palette_grid, 8, {.max_iterations = 16, .player_order = ord});
    std::set<std::tuple<int, int, int>> ord_coords;
    for (const auto &s : p_ord)
      ord_coords.emplace(s.coord.l, s.coord.a, s.coord.b);
    CHECK(ord_coords == ref_coords);
    for (std::size_t i = 1; i < p_ord.size(); ++i) {
      const auto &prev = p_ord[i - 1].oklch;
      const auto &curr = p_ord[i].oklch;
      if (ord == coloror::player_order::lightness_asc)
        CHECK(prev.l <= curr.l + 1e-6f);
      else if (ord == coloror::player_order::lightness_desc)
        CHECK(prev.l >= curr.l - 1e-6f);
      else if (ord == coloror::player_order::chroma_asc)
        CHECK(prev.c <= curr.c + 1e-6f);
      else
        CHECK(prev.c >= curr.c - 1e-6f);
    }
  }

  // shortage and empty grid degrade gracefully
  const coloror::grid coarse_grid({.delta_e_step = 0.14f, .lightness_min = 0.4f, .lightness_max = 0.8f});
  const coloror::mode_ffa p_short(coarse_grid, 64);
  CHECK(!p_short.complete());
  CHECK(p_short.size() == coarse_grid.valid_count());

  const coloror::grid empty_grid({.delta_e_step = 0.1f, .lightness_min = 0.22f, .lightness_max = 0.28f});
  const coloror::mode_ffa p_empty(empty_grid, 4);
  CHECK(p_empty.empty());
  CHECK(!p_empty.complete());
  CHECK(p_empty.min_delta_e() == 0.0f);

  // bounds-checked access and config validation
  CHECK(p_one.at(0) == p_one[0]);
  CHECK_THROWS(std::out_of_range, (void)p_one.at(p_one.size()));
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_ffa(palette_grid, -1));
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_ffa(palette_grid, 4, {.max_iterations = -1}));
  CHECK_THROWS(std::invalid_argument,
               (void)coloror::mode_ffa(palette_grid, 4, {.player_order = static_cast<coloror::player_order>(99)}));

  // fixed colors via span and initializer_list repel new players without mutating invariants
  const coloror::oklab fixed_a{0.70f, 0.14f, 0.08f};
  const coloror::oklab fixed_b{0.50f, -0.10f, -0.15f};
  const std::vector<coloror::oklab> fixed_vec = {fixed_a, fixed_b};
  const coloror::mode_ffa p_fix_zero(palette_grid, 0, fixed_vec);
  CHECK(p_fix_zero.empty() && p_fix_zero.complete() && p_fix_zero.min_delta_e() == 0.0f);

  const coloror::mode_ffa p_fix_span(palette_grid, 4, fixed_vec);
  const coloror::mode_ffa p_fix_init(palette_grid, 4, {fixed_a, fixed_b});
  CHECK(p_fix_span.size() == 4);
  CHECK(p_fix_span.complete());
  CHECK(p_fix_span.players().size() == p_fix_init.players().size());
  const auto brute_fix_min = [&](const coloror::mode_ffa &pl) {
    double best = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < pl.size(); ++i) {
      for (const auto &f : fixed_vec)
        best = std::min(best, static_cast<double>(coloror::delta_e(pl[i].oklab, f)));
      for (std::size_t j = i + 1; j < pl.size(); ++j)
        best = std::min(best, static_cast<double>(coloror::delta_e(pl[i].oklab, pl[j].oklab)));
    }
    return static_cast<float>(best);
  };
  for (std::size_t i = 0; i < p_fix_span.size(); ++i) {
    CHECK(p_fix_span[i] == p_fix_init[i]);
    CHECK(p_fix_span[i].valid);
  }
  CHECK_NEAR(p_fix_span.min_delta_e(), brute_fix_min(p_fix_span), 1e-6f);

  // full-pool exact fit and shortage with fixed colors report brute-force min_delta_e
  const int pool_sz = static_cast<int>(coarse_grid.valid_count());
  const coloror::mode_ffa p_fix_exact(coarse_grid, pool_sz, fixed_vec);
  CHECK(p_fix_exact.complete() && p_fix_exact.size() == coarse_grid.valid_count());
  CHECK_NEAR(p_fix_exact.min_delta_e(), brute_fix_min(p_fix_exact), 1e-6f);

  const coloror::mode_ffa p_fix_over(coarse_grid, pool_sz + 5, fixed_vec);
  CHECK(!p_fix_over.complete() && p_fix_over.size() == coarse_grid.valid_count());
  CHECK_NEAR(p_fix_over.min_delta_e(), brute_fix_min(p_fix_over), 1e-6f);

  // count == 1 with fixed colors reports nearest new-fixed distance and supports swap refinement
  const coloror::mode_ffa p_fix_one_0(palette_grid, 1, {fixed_a}, {.max_iterations = 0});
  const coloror::mode_ffa p_fix_one(palette_grid, 1, {fixed_a}, {.max_iterations = 16});
  CHECK(p_fix_one.size() == 1);
  CHECK(p_fix_one.min_delta_e() > 0.0f);
  CHECK(p_fix_one.min_delta_e() >= p_fix_one_0.min_delta_e() - 1e-6f);
  CHECK_NEAR(p_fix_one.min_delta_e(), coloror::delta_e(p_fix_one[0].oklab, fixed_a), 1e-6f);

  // fixed-fixed pairs are excluded from min_delta_e
  const coloror::oklab close_1{0.60f, 0.10f, 0.05f};
  const coloror::oklab close_2{0.601f, 0.10f, 0.05f};
  const coloror::mode_ffa p_fix_close(palette_grid, 2, {close_1, close_2});
  CHECK(p_fix_close.min_delta_e() > 0.10f);

  // farthest ordering seeds players[0] farthest from fixed colors
  const coloror::mode_ffa p_fix_far(palette_grid, 4, fixed_vec, {.player_order = coloror::player_order::farthest});
  const auto min_dist_to_fixed = [&](const coloror::oklab &c) {
    float best = std::numeric_limits<float>::infinity();
    for (const auto &f : fixed_vec)
      best = std::min(best, coloror::delta_e(c, f));
    return best;
  };
  const float d0_fix = min_dist_to_fixed(p_fix_far[0].oklab);
  for (std::size_t i = 1; i < p_fix_far.size(); ++i)
    CHECK(d0_fix >= min_dist_to_fixed(p_fix_far[i].oklab) - 1e-6f);

  // non-finite fixed color throws even when count == 0
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_ffa(palette_grid, 0, {coloror::oklab{qnan, 0.0f, 0.0f}}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_ffa(palette_grid, 2, {coloror::oklab{0.5f, inf, 0.0f}}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_ffa(palette_grid, 2, {coloror::oklab{0.5f, 0.0f, qnan}}));
}

} // namespace

int main() {
  test_mode_ffa();
  return s::test::finish();
}
