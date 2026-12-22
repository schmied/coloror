// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

#include "coloror/selection.h"
#include "s/test.h"

namespace {

// builds a valid synthetic sample with matching Oklab and OkLCh coordinates
coloror::sample make_sample(float l, float a, float b) {
  coloror::sample s{};
  s.oklab = {l, a, b};
  s.oklch = coloror::oklch_from_oklab(s.oklab);
  s.valid = true;
  return s;
}

// tests player_order and Oklab validity helpers
void test_validation_helpers() {
  CHECK(coloror::detail::valid_player_order(coloror::player_order::farthest));
  CHECK(coloror::detail::valid_player_order(coloror::player_order::lightness_asc));
  CHECK(coloror::detail::valid_player_order(coloror::player_order::lightness_desc));
  CHECK(coloror::detail::valid_player_order(coloror::player_order::chroma_asc));
  CHECK(coloror::detail::valid_player_order(coloror::player_order::chroma_desc));
  CHECK(!coloror::detail::valid_player_order(static_cast<coloror::player_order>(-1)));
  CHECK(!coloror::detail::valid_player_order(static_cast<coloror::player_order>(5)));
  CHECK(!coloror::detail::valid_player_order(static_cast<coloror::player_order>(99)));

  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  CHECK(coloror::detail::valid_oklab({0.5f, -0.1f, 0.2f}));
  CHECK(!coloror::detail::valid_oklab({qnan, 0.0f, 0.0f}));
  CHECK(!coloror::detail::valid_oklab({inf, 0.0f, 0.0f}));
  CHECK(!coloror::detail::valid_oklab({-inf, 0.0f, 0.0f}));
  CHECK(!coloror::detail::valid_oklab({0.5f, qnan, 0.0f}));
  CHECK(!coloror::detail::valid_oklab({0.5f, inf, 0.0f}));
  CHECK(!coloror::detail::valid_oklab({0.5f, -inf, 0.0f}));
  CHECK(!coloror::detail::valid_oklab({0.5f, 0.0f, qnan}));
  CHECK(!coloror::detail::valid_oklab({0.5f, 0.0f, inf}));
  CHECK(!coloror::detail::valid_oklab({0.5f, 0.0f, -inf}));
}

// tests min_delta_e_sq_between, better_dist, better_candidate, and push_smallest_two
void test_distance_helpers() {
  const double inf = std::numeric_limits<double>::infinity();
  const std::vector<coloror::sample> items = {make_sample(0.2f, 0.0f, 0.0f), make_sample(0.8f, 0.0f, 0.0f)};
  const std::vector<coloror::oklab> colors = {{0.5f, 0.0f, 0.0f}, {0.7f, 0.0f, 0.0f}};

  CHECK(!std::isfinite(coloror::detail::min_delta_e_sq_between({}, colors)));
  CHECK(!std::isfinite(coloror::detail::min_delta_e_sq_between(items, {})));
  const double expected_sq = coloror::detail::delta_e_sq_d(items[1].oklab, colors[1]);
  CHECK_NEAR(static_cast<float>(coloror::detail::min_delta_e_sq_between(items, colors)),
             static_cast<float>(expected_sq), 1e-6f);

  // better_dist treats +inf as outranking any finite value and applies TIE_EPS
  CHECK(!coloror::detail::better_dist(inf, inf));
  CHECK(coloror::detail::better_dist(inf, 100.0));
  CHECK(!coloror::detail::better_dist(100.0, inf));
  CHECK(!coloror::detail::better_dist(1.0 + 0.5 * coloror::detail::TIE_EPS, 1.0));
  CHECK(coloror::detail::better_dist(1.0 + 2.0 * coloror::detail::TIE_EPS, 1.0));

  // better_candidate ranks lexicographically by (m1, m2, pref)
  CHECK(coloror::detail::better_candidate(inf, 0.1, 0.0, 10.0, 10.0, 10.0));
  CHECK(!coloror::detail::better_candidate(10.0, 10.0, 10.0, inf, 0.1, 0.0));
  CHECK(coloror::detail::better_candidate(2.0, 0.1, 0.0, 1.0, 9.0, 9.0));
  CHECK(!coloror::detail::better_candidate(1.0, 9.0, 9.0, 2.0, 0.1, 0.0));
  CHECK(coloror::detail::better_candidate(1.0, 3.0, 0.0, 1.0, 2.0, 9.0));
  CHECK(!coloror::detail::better_candidate(1.0, 2.0, 9.0, 1.0, 3.0, 0.0));
  CHECK(coloror::detail::better_candidate(1.0, 2.0, 0.5, 1.0, 2.0, 0.1));
  CHECK(!coloror::detail::better_candidate(1.0, 2.0, 0.1, 1.0, 2.0, 0.1));

  // push_smallest_two keeps the two smallest values across insertion orders
  double m1 = inf;
  double m2 = inf;
  coloror::detail::push_smallest_two(3.0, m1, m2);
  CHECK(m1 == 3.0 && !std::isfinite(m2));
  coloror::detail::push_smallest_two(5.0, m1, m2);
  CHECK(m1 == 3.0 && m2 == 5.0);
  coloror::detail::push_smallest_two(4.0, m1, m2);
  CHECK(m1 == 3.0 && m2 == 4.0);
  coloror::detail::push_smallest_two(1.0, m1, m2);
  CHECK(m1 == 1.0 && m2 == 3.0);
  coloror::detail::push_smallest_two(1.0, m1, m2);
  CHECK(m1 == 1.0 && m2 == 1.0);
  coloror::detail::push_smallest_two(9.0, m1, m2);
  CHECK(m1 == 1.0 && m2 == 1.0);
}

// tests greedy farthest-point selection with and without initial distance constraints
void test_select_farthest() {
  const auto score_c = [](const coloror::sample &s) noexcept { return static_cast<double>(s.oklch.c); };
  const std::vector<coloror::sample> pool = {
      make_sample(0.0f, 0.0f, 0.0f),
      make_sample(0.5f, 0.2f, 0.0f),
      make_sample(0.5f, 0.2f, 0.0f),
      make_sample(1.0f, 0.0f, 0.0f),
  };

  CHECK(coloror::detail::select_farthest({}, 3, score_c).empty());
  CHECK(coloror::detail::select_farthest(pool, 0, score_c).empty());
  CHECK(coloror::detail::select_farthest(pool, 10, score_c).size() == pool.size());

  // without init_min_sq: highest score wins, equal score keeps earliest index, next is farthest
  const auto order = coloror::detail::select_farthest(pool, 3, score_c);
  CHECK(order.size() == 3);
  CHECK(order[0] == 1);
  CHECK(order[1] == 0);
  CHECK(order[2] == 3);

  // with init_min_sq: +inf outranks finite distances, ties break by score_of
  const double inf = std::numeric_limits<double>::infinity();
  const std::vector<coloror::sample> tie_pool = {
      make_sample(0.2f, 0.05f, 0.0f),
      make_sample(0.8f, 0.15f, 0.0f),
      make_sample(0.5f, 0.01f, 0.0f),
  };
  const std::vector<double> init_sq = {1.0, 1.0, inf};
  const auto seeded = coloror::detail::select_farthest(tie_pool, 3, score_c, init_sq);
  CHECK(seeded.size() == 3);
  CHECK(seeded[0] == 2);
  CHECK(seeded[1] == 1);
  CHECK(seeded[2] == 0);
}

// tests 1-swap improvement, fixed-point convergence, and base_m1/base_m2 constraints
void test_swap_pass() {
  const auto zero_score = [](const coloror::sample &) noexcept { return 0.0; };
  const std::vector<coloror::sample> pool = {
      make_sample(0.0f, 0.0f, 0.0f),
      make_sample(0.1f, 0.0f, 0.0f),
      make_sample(0.5f, 0.0f, 0.0f),
      make_sample(1.0f, 0.0f, 0.0f),
  };

  // suboptimal pair {0, 1} swaps 0->3 then 1->0 to endpoints {3, 0} with mask kept in sync
  std::vector<std::size_t> selected = {0, 1};
  std::vector<std::uint8_t> mask = {1, 1, 0, 0};
  CHECK(coloror::detail::swap_pass(pool, selected, mask, {}, {}, zero_score));
  CHECK(selected[0] == 3 && selected[1] == 0);
  CHECK(mask[0] == 1 && mask[1] == 0 && mask[2] == 0 && mask[3] == 1);
  CHECK(!coloror::detail::swap_pass(pool, selected, mask, {}, {}, zero_score));

  // single selected element respects base_m1 and breaks m1 ties using base_m2
  std::vector<std::size_t> single_sel = {0};
  std::vector<std::uint8_t> single_mask = {1, 0, 0, 0};
  const std::vector<double> base_m1 = {0.1, 0.5, 0.5, 0.2};
  const std::vector<double> base_m2 = {0.9, 0.6, 0.8, 0.9};
  CHECK(coloror::detail::swap_pass(pool, single_sel, single_mask, base_m1, base_m2, zero_score));
  CHECK(single_sel[0] == 2);
  CHECK(single_mask[0] == 0 && single_mask[2] == 1);
  CHECK(!coloror::detail::swap_pass(pool, single_sel, single_mask, base_m1, base_m2, zero_score));
}

// tests order_players across all policies, secondary/tertiary tie-breaks, and fixed seeding
void test_order_players() {
  const auto score_c = [](const coloror::sample &s) noexcept { return static_cast<double>(s.oklch.c); };
  const coloror::player_order all_orders[] = {
      coloror::player_order::farthest,   coloror::player_order::lightness_asc, coloror::player_order::lightness_desc,
      coloror::player_order::chroma_asc, coloror::player_order::chroma_desc,
  };

  for (const auto ord : all_orders) {
    std::vector<coloror::sample> empty;
    coloror::detail::order_players(empty, ord, score_c);
    CHECK(empty.empty());

    std::vector<coloror::sample> one = {make_sample(0.5f, 0.1f, 0.0f)};
    const coloror::sample orig = one[0];
    coloror::detail::order_players(one, ord, score_c);
    CHECK(one.size() == 1 && one[0] == orig);
  }

  // lightness ordering breaks primary ties by chroma, then ascending hue
  const coloror::sample l_hi_c_h0{.oklab = {0.5f, 0.2f, 0.0f}, .oklch = {0.5f, 0.2f, 0.1f}, .valid = true};
  const coloror::sample l_hi_c_h1{.oklab = {0.5f, 0.2f, 0.0f}, .oklch = {0.5f, 0.2f, 0.8f}, .valid = true};
  const coloror::sample l_lo_c{.oklab = {0.5f, 0.1f, 0.0f}, .oklch = {0.5f, 0.1f, 0.9f}, .valid = true};
  const coloror::sample l_bright{.oklab = {0.8f, 0.05f, 0.0f}, .oklch = {0.8f, 0.05f, 0.5f}, .valid = true};

  std::vector<coloror::sample> items = {l_bright, l_hi_c_h1, l_lo_c, l_hi_c_h0};
  coloror::detail::order_players(items, coloror::player_order::lightness_asc, score_c);
  CHECK(items[0] == l_lo_c);
  CHECK(items[1] == l_hi_c_h0);
  CHECK(items[2] == l_hi_c_h1);
  CHECK(items[3] == l_bright);

  coloror::detail::order_players(items, coloror::player_order::lightness_desc, score_c);
  CHECK(items[0] == l_bright);
  CHECK(items[1] == l_hi_c_h0);
  CHECK(items[2] == l_hi_c_h1);
  CHECK(items[3] == l_lo_c);

  // chroma ordering breaks primary ties by lightness, then ascending hue
  const coloror::sample c_hi_l_h0{.oklab = {0.7f, 0.2f, 0.0f}, .oklch = {0.7f, 0.2f, 0.2f}, .valid = true};
  const coloror::sample c_hi_l_h1{.oklab = {0.7f, 0.2f, 0.0f}, .oklch = {0.7f, 0.2f, 0.6f}, .valid = true};
  const coloror::sample c_lo_l{.oklab = {0.3f, 0.2f, 0.0f}, .oklch = {0.3f, 0.2f, 0.9f}, .valid = true};
  const coloror::sample c_low{.oklab = {0.9f, 0.05f, 0.0f}, .oklch = {0.9f, 0.05f, 0.1f}, .valid = true};

  std::vector<coloror::sample> citems = {c_low, c_hi_l_h1, c_lo_l, c_hi_l_h0};
  coloror::detail::order_players(citems, coloror::player_order::chroma_asc, score_c);
  CHECK(citems[0] == c_low);
  CHECK(citems[1] == c_lo_l);
  CHECK(citems[2] == c_hi_l_h0);
  CHECK(citems[3] == c_hi_l_h1);

  coloror::detail::order_players(citems, coloror::player_order::chroma_desc, score_c);
  CHECK(citems[0] == c_hi_l_h0);
  CHECK(citems[1] == c_hi_l_h1);
  CHECK(citems[2] == c_lo_l);
  CHECK(citems[3] == c_low);

  // farthest without fixed picks highest score first; with fixed picks farthest from fixed first
  std::vector<coloror::sample> fitems = {
      make_sample(0.1f, 0.0f, 0.0f),
      make_sample(0.5f, 0.2f, 0.0f),
      make_sample(0.95f, 0.0f, 0.0f),
  };
  coloror::detail::order_players(fitems, coloror::player_order::farthest, score_c);
  CHECK_NEAR(fitems[0].oklab.l, 0.5f, 1e-6f);
  CHECK_NEAR(fitems[1].oklab.l, 0.95f, 1e-6f);
  CHECK_NEAR(fitems[2].oklab.l, 0.1f, 1e-6f);

  const coloror::oklab fixed[] = {{0.1f, 0.0f, 0.0f}};
  coloror::detail::order_players(fitems, coloror::player_order::farthest, score_c, fixed);
  CHECK_NEAR(fitems[0].oklab.l, 0.95f, 1e-6f);
  CHECK_NEAR(fitems[1].oklab.l, 0.5f, 1e-6f);
  CHECK_NEAR(fitems[2].oklab.l, 0.1f, 1e-6f);
}

} // namespace

int main() {
  test_validation_helpers();
  test_distance_helpers();
  test_select_farthest();
  test_swap_pass();
  test_order_players();
  return s::test::finish();
}
