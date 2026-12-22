// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <set>
#include <span>
#include <stdexcept>
#include <tuple>
#include <vector>

#include "coloror/mode_team.h"
#include "s/test.h"

namespace {

// extracts the set of grid coordinates from a span of samples
[[nodiscard]] std::set<std::tuple<int, int, int>> coord_set(std::span<const coloror::sample> samples) {
  std::set<std::tuple<int, int, int>> out;
  for (const auto &p : samples)
    out.emplace(p.coord.l, p.coord.a, p.coord.b);
  return out;
}

// verifies samples obey the given player_order policy
void check_player_order(std::span<const coloror::sample> samples, coloror::player_order ord) {
  if (ord == coloror::player_order::farthest) {
    if (samples.size() >= 2) {
      const float d01 = coloror::delta_e(samples[0].oklab, samples[1].oklab);
      for (std::size_t j = 1; j < samples.size(); ++j)
        CHECK(d01 >= coloror::delta_e(samples[0].oklab, samples[j].oklab) - 1e-6f);
    }
    return;
  }
  for (std::size_t i = 1; i < samples.size(); ++i) {
    const auto &prev = samples[i - 1].oklch;
    const auto &curr = samples[i].oklch;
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

// tests team player color selection, ordering modes, refinement metrics, achromatic fallback, and fixed players
void test_mode_team() {
  // struct equality operators
  CHECK((coloror::mode_team_config{} == coloror::mode_team_config{}));
  CHECK((coloror::mode_team_config{} != coloror::mode_team_config{.inter_team_ratio = 2.0f}));
  CHECK((coloror::fixed_player{0, {0.5f, 0.1f, -0.1f}} == coloror::fixed_player{0, {0.5f, 0.1f, -0.1f}}));
  CHECK((coloror::fixed_player{0, {0.5f, 0.1f, -0.1f}} != coloror::fixed_player{1, {0.5f, 0.1f, -0.1f}}));
  coloror::team empty_t{};
  CHECK(empty_t == coloror::team{});
  empty_t.min_intra_delta_e = 0.1f;
  CHECK(empty_t != coloror::team{});

  const coloror::grid palette_grid({
      .delta_e_step = 0.03f,
      .lightness_min = 0.40f,
      .lightness_max = 0.95f,
      .chroma_min = 0.08f,
  });

  // empty sectors produce empty complete teams
  const coloror::sectors empty_secs(palette_grid, {});
  const coloror::mode_team empty_teams(empty_secs);
  CHECK(empty_teams.empty() && empty_teams.size() == 0);
  CHECK(empty_teams.complete());
  CHECK(empty_teams.player_count() == 0);
  CHECK(empty_teams.min_intra_delta_e() == 0.0f);
  CHECK(empty_teams.min_inter_delta_e() == 0.0f);
  CHECK(empty_teams.min_hue_neighbor_delta_e() == 0.0f);
  CHECK(empty_teams.min_delta_e() == 0.0f);

  // single team with 1 player
  const int one_by_one[] = {1};
  const coloror::mode_team t_1x1(coloror::sectors(palette_grid, one_by_one));
  CHECK(t_1x1.size() == 1);
  CHECK(t_1x1[0].players.size() == 1);
  CHECK(t_1x1.complete());
  CHECK(t_1x1.min_intra_delta_e() == 0.0f);
  CHECK(t_1x1.min_inter_delta_e() == 0.0f);
  CHECK(t_1x1.min_delta_e() == 0.0f);

  // single team with 6 players
  const int one_by_six[] = {6};
  const coloror::mode_team t_1x6(coloror::sectors(palette_grid, one_by_six));
  CHECK(t_1x6.size() == 1);
  CHECK(t_1x6[0].players.size() == 6);
  CHECK(t_1x6.complete());
  CHECK(t_1x6.min_intra_delta_e() > 0.0f);
  CHECK(t_1x6.min_inter_delta_e() == 0.0f);
  CHECK_NEAR(t_1x6.min_delta_e(), t_1x6.min_intra_delta_e(), 1e-6f);

  // two teams with 1 player each
  const int two_by_one[] = {1, 1};
  const coloror::mode_team t_2x1(coloror::sectors(palette_grid, two_by_one));
  CHECK(t_2x1.size() == 2);
  CHECK(t_2x1.min_intra_delta_e() == 0.0f);
  CHECK(t_2x1.min_inter_delta_e() > 0.0f);
  CHECK_NEAR(t_2x1.min_delta_e(), t_2x1.min_inter_delta_e(), 1e-6f);

  // typical equal and unequal multi-team layouts
  const std::vector<std::vector<int>> layouts = {
      {2, 2}, {8, 8}, {16, 4}, {4, 4, 4, 4}, {6, 0, 4},
  };
  for (const auto &counts : layouts) {
    const coloror::sectors secs(palette_grid, counts);
    const coloror::mode_team tms(secs);

    std::size_t expected_players = 0;
    std::set<std::tuple<int, int, int>> seen_coords;
    for (std::size_t i = 0; i < counts.size(); ++i) {
      if (counts[i] > 0) {
        expected_players += static_cast<std::size_t>(counts[i]);
        const auto *found = tms.find(static_cast<int>(i));
        CHECK(found != nullptr);
        CHECK(found->count == counts[i]);
        CHECK(found->players.size() == static_cast<std::size_t>(counts[i]));
        CHECK(found->complete());
      } else {
        CHECK(tms.find(static_cast<int>(i)) == nullptr);
      }
    }
    CHECK(tms.find(99) == nullptr);
    CHECK(tms.size() == secs.size());
    CHECK(tms.complete());
    CHECK(tms.player_count() == expected_players);

    for (std::size_t k = 0; k < tms.size(); ++k) {
      const auto &tm = tms[k];
      const auto &sec = secs[k];
      for (const auto &p : tm.players) {
        CHECK(p.valid);
        CHECK(coloror::hue_in_arc(p.oklch.h, sec.hue_begin, sec.hue_width));
        const bool inserted = seen_coords.emplace(p.coord.l, p.coord.a, p.coord.b).second;
        CHECK(inserted);
      }
    }

    CHECK(tms.min_intra_delta_e() > 0.0f);
    CHECK(tms.min_inter_delta_e() > 0.0f);
    CHECK(tms.min_hue_neighbor_delta_e() >= tms.min_inter_delta_e() - 1e-6f);
    CHECK_NEAR(tms.min_delta_e(), std::min(tms.min_intra_delta_e(), tms.min_inter_delta_e()), 1e-6f);
  }

  // refinement improves or preserves weighted min distance and is deterministic
  const int layout_8x8[] = {8, 8, 8, 8};
  const coloror::sectors secs_ref(palette_grid, layout_8x8);
  const coloror::mode_team t_seed(secs_ref, {.inter_team_ratio = 1.25f, .max_iterations = 0});
  const coloror::mode_team t_ref_a(secs_ref, {.inter_team_ratio = 1.25f, .max_iterations = 16});
  const coloror::mode_team t_ref_b(secs_ref, {.inter_team_ratio = 1.25f, .max_iterations = 16});
  const auto weighted_min = [](const coloror::mode_team &tms, float w) {
    return std::min(tms.min_intra_delta_e(), tms.min_inter_delta_e() / w);
  };
  CHECK(weighted_min(t_ref_a, 1.25f) >= weighted_min(t_seed, 1.25f) - 1e-6f);
  CHECK(t_ref_a[0] == t_ref_b[0]);
  CHECK(t_ref_a[1] == t_ref_b[1]);

  // higher inter_team_ratio emphasizes inter-team separation over intra-team separation
  const coloror::mode_team t_low_w(secs_ref, {.inter_team_ratio = 0.5f, .max_iterations = 16});
  const coloror::mode_team t_high_w(secs_ref, {.inter_team_ratio = 2.5f, .max_iterations = 16});
  CHECK(t_high_w.min_inter_delta_e() >= t_low_w.min_inter_delta_e() - 1e-6f);

  // inter_team_ratio also takes effect during greedy construction when max_iterations == 0
  const coloror::mode_team t_low_0(secs_ref, {.inter_team_ratio = 0.5f, .max_iterations = 0});
  const coloror::mode_team t_high_0(secs_ref, {.inter_team_ratio = 2.5f, .max_iterations = 0});
  CHECK(t_high_0.min_inter_delta_e() >= t_low_0.min_inter_delta_e() - 1e-6f);
  CHECK(t_low_0[1] != t_high_0[1] || t_high_0.min_inter_delta_e() > t_low_0.min_inter_delta_e());

  // full-pool sector pre-filling repels earlier non-full teams during greedy construction at max_iterations == 0
  const coloror::grid slice_grid(
      {.delta_e_step = 0.05f, .lightness_min = 0.70f, .lightness_max = 0.70f, .chroma_min = 0.05f});
  const coloror::sectors secs_full(slice_grid, {{1, 0.10f}, {4, 0.50f}, {4, 0.54f}},
                                   {.max_fill_ratio = 1.0f, .oversample_ratio = 100.0f, .achromatic_threshold = 0.0f});
  const coloror::mode_team t_full_0(secs_full, {.inter_team_ratio = 2.5f, .max_iterations = 0});
  CHECK(secs_full.size() == 3);
  const auto *sec_single = secs_full.find(0);
  const auto *tm_single = t_full_0.find(0);
  CHECK(sec_single != nullptr && tm_single != nullptr);
  if (sec_single && tm_single) {
    std::vector<coloror::sample> full_samples;
    for (int idx : {1, 2}) {
      const auto *s = secs_full.find(idx);
      const auto *t = t_full_0.find(idx);
      CHECK(s != nullptr && t != nullptr);
      if (s && t) {
        CHECK(t->players.size() == s->samples.size());
        full_samples.insert(full_samples.end(), t->players.begin(), t->players.end());
      }
    }
    CHECK(!full_samples.empty() && sec_single->samples.size() > 1);
    CHECK(tm_single->players.size() == 1);
    float best_dist = 0.0f;
    for (const auto &cand : sec_single->samples) {
      float d = std::numeric_limits<float>::infinity();
      for (const auto &other : full_samples)
        d = std::min(d, coloror::delta_e(cand.oklab, other.oklab));
      best_dist = std::max(best_dist, d);
    }
    const float got_dist = coloror::min_delta_e(tm_single->players, full_samples);
    CHECK_NEAR(got_dist, best_dist, 1e-6f);
  }

  // all player_order modes keep identical player sets and satisfy their sort order
  const coloror::mode_team t_farthest_a(
      secs_ref, {.inter_team_ratio = 1.25f, .max_iterations = 16, .player_order = coloror::player_order::farthest});
  const coloror::mode_team t_farthest_b(
      secs_ref, {.inter_team_ratio = 1.25f, .max_iterations = 16, .player_order = coloror::player_order::farthest});
  for (std::size_t k = 0; k < t_ref_a.size(); ++k) {
    CHECK(t_farthest_a[k] == t_farthest_b[k]);
    CHECK(coord_set(t_ref_a[k].players) == coord_set(t_farthest_a[k].players));
    check_player_order(t_farthest_a[k].players, coloror::player_order::farthest);
  }

  const coloror::player_order orders[] = {
      coloror::player_order::lightness_asc,
      coloror::player_order::lightness_desc,
      coloror::player_order::chroma_asc,
      coloror::player_order::chroma_desc,
  };
  for (const auto ord : orders) {
    const coloror::mode_team t_ord(secs_ref, {.inter_team_ratio = 1.25f, .max_iterations = 16, .player_order = ord});
    for (std::size_t k = 0; k < t_ref_a.size(); ++k) {
      CHECK(coord_set(t_ref_a[k].players) == coord_set(t_ord[k].players));
      check_player_order(t_ord[k].players, ord);
    }
  }

  // coarse grid shortage degrades gracefully with complete() == false
  const coloror::grid coarse_grid({.delta_e_step = 0.12f, .lightness_min = 0.4f, .lightness_max = 0.8f});
  const int large_req[] = {64, 64};
  const coloror::sectors secs_coarse(coarse_grid, large_req);
  const coloror::mode_team t_short(secs_coarse);
  CHECK(!t_short.complete());
  for (std::size_t k = 0; k < t_short.size(); ++k)
    CHECK(t_short[k].players.size() == secs_coarse[k].samples.size());

  // default-config regression checks including 4x4 (h = 0 wrap), 12x12, and 4x64
  const coloror::grid default_grid;
  CHECK(coloror::sectors_config{}.max_fill_ratio == 0.70f);
  CHECK(coloror::mode_team_config{}.player_order == coloror::player_order::chroma_desc);
  {
    const int c4x4[] = {4, 4, 4, 4};
    const coloror::mode_team t_4x4(coloror::sectors(default_grid, c4x4));
    CHECK(t_4x4.complete());
    CHECK(t_4x4.player_count() == 16);
    for (const auto &tm : t_4x4)
      CHECK(tm.players.size() == 4);

    const std::vector<int> c12x12(12, 12);
    const coloror::mode_team t_12x12(coloror::sectors(default_grid, c12x12));
    CHECK(t_12x12.complete());
    CHECK(t_12x12.player_count() == 144);

    const int c4x64[] = {64, 64, 64, 64};
    const coloror::mode_team t_4x64(coloror::sectors(default_grid, c4x64));
    CHECK(t_4x64.complete());
    CHECK(t_4x64.player_count() == 256);
  }

  // bounds-checked access, teams() span, and config validation
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  CHECK(t_1x1.at(0) == t_1x1[0]);
  CHECK(t_1x1.teams().size() == t_1x1.size());
  CHECK(t_1x1.teams()[0] == t_1x1[0]);
  CHECK_THROWS(std::out_of_range, (void)t_1x1.at(t_1x1.size()));
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_team(secs_ref, {.inter_team_ratio = 0.0f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_team(secs_ref, {.inter_team_ratio = -1.0f}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_team(secs_ref, {.inter_team_ratio = qnan}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_team(secs_ref, {.inter_team_ratio = inf}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_team(secs_ref, {.inter_team_ratio = -inf}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_team(secs_ref, {.max_iterations = -1}));
  CHECK_THROWS(std::invalid_argument,
               (void)coloror::mode_team(secs_ref, {.player_order = static_cast<coloror::player_order>(99)}));

  // empty grid degrades cleanly through sectors to mode_team and team helpers handle boundary values
  const coloror::grid empty_grid({.delta_e_step = 0.1f, .lightness_min = 0.22f, .lightness_max = 0.28f});
  const coloror::mode_team t_empty_grid(coloror::sectors(empty_grid, two_by_one));
  CHECK(!t_empty_grid.complete());
  CHECK(t_empty_grid.player_count() == 0);
  CHECK(t_empty_grid.min_delta_e() == 0.0f);
  CHECK_NEAR(t_empty_grid[0].hue_center(),
             coloror::wrap_hue(t_empty_grid[0].hue_begin + 0.5f * t_empty_grid[0].hue_width), 1e-6f);
  CHECK_NEAR(t_empty_grid[0].hue_end(), coloror::wrap_hue(t_empty_grid[0].hue_begin + t_empty_grid[0].hue_width),
             1e-6f);
  coloror::team neg_team{};
  neg_team.count = -1;
  CHECK(neg_team.complete());

  // mode_team handles grayscale fallback sector at end and keeps t0 chromatic
  const int six_by_four[] = {4, 4, 4, 4, 4, 4};
  const coloror::sectors s6_gray(palette_grid, six_by_four, {.achromatic_threshold = 0.50f});
  const coloror::mode_team t6_gray(s6_gray);
  CHECK(t6_gray.size() == 6);
  CHECK(t6_gray.complete());
  CHECK(!t6_gray.find(0)->achromatic);
  CHECK(t6_gray[t6_gray.size() - 1].achromatic);
  CHECK(t6_gray[t6_gray.size() - 1].hue_width == 0.0f);
  // achromatic players are in gamut but fail chroma_min, so valid is false
  for (const auto &p : t6_gray[t6_gray.size() - 1].players) {
    CHECK(p.oklch.c < coloror::ACHROMATIC_EPSILON);
    CHECK(p.in_srgb_gamut);
    CHECK(!p.valid);
  }
  CHECK(t6_gray.min_intra_delta_e() > 0.0f);
  CHECK(t6_gray.min_inter_delta_e() > 0.0f);
  CHECK(t6_gray.min_delta_e() > 0.0f);

  // team::centroid matches the Oklab mean of team::players across multi-player, single-player, and empty teams
  for (const auto &tm : t6_gray) {
    double sl = 0.0;
    double sa = 0.0;
    double sb = 0.0;
    for (const auto &p : tm.players) {
      sl += static_cast<double>(p.oklab.l);
      sa += static_cast<double>(p.oklab.a);
      sb += static_cast<double>(p.oklab.b);
    }
    const double inv_n = 1.0 / static_cast<double>(tm.players.size());
    CHECK_NEAR(tm.centroid.l, static_cast<float>(sl * inv_n), 1e-6f);
    CHECK_NEAR(tm.centroid.a, static_cast<float>(sa * inv_n), 1e-6f);
    CHECK_NEAR(tm.centroid.b, static_cast<float>(sb * inv_n), 1e-6f);
  }
  const auto &gray_tm = t6_gray[t6_gray.size() - 1];
  CHECK(std::abs(gray_tm.centroid.a) < 1e-6f && std::abs(gray_tm.centroid.b) < 1e-6f);

  CHECK_NEAR(t_2x1[0].centroid.l, t_2x1[0].players[0].oklab.l, 1e-6f);
  CHECK_NEAR(t_2x1[0].centroid.a, t_2x1[0].players[0].oklab.a, 1e-6f);
  CHECK_NEAR(t_2x1[0].centroid.b, t_2x1[0].players[0].oklab.b, 1e-6f);
  CHECK(t_empty_grid[0].centroid.l == 0.0f && t_empty_grid[0].centroid.a == 0.0f && t_empty_grid[0].centroid.b == 0.0f);

  // two-team achromatic fallback and zero chroma_min achromatic teams
  const int two_by_four[] = {4, 4};
  const coloror::mode_team t2_gray(coloror::sectors(palette_grid, two_by_four, {.achromatic_threshold = 0.50f}));
  CHECK(t2_gray.size() == 2);
  CHECK(!t2_gray[0].achromatic);
  CHECK(t2_gray[1].achromatic);
  CHECK(t2_gray.complete());
  CHECK(t2_gray.min_inter_delta_e() > 0.0f);

  const coloror::grid zero_chroma_grid({
      .delta_e_step = 0.03f,
      .lightness_min = 0.40f,
      .lightness_max = 0.95f,
      .chroma_min = 0.0f,
  });
  const coloror::mode_team t_zero_c_gray(
      coloror::sectors(zero_chroma_grid, six_by_four, {.achromatic_threshold = 0.50f}));
  CHECK(t_zero_c_gray.size() == 6);
  CHECK(t_zero_c_gray.complete());
  CHECK(t_zero_c_gray[5].achromatic);
  for (const auto &p : t_zero_c_gray[5].players) {
    CHECK(p.valid);
    CHECK(p.oklch.c < coloror::ACHROMATIC_EPSILON);
  }

  // achromatic team preserves identical sample set and obeys every player_order mode
  const coloror::player_order all_orders[] = {
      coloror::player_order::farthest,   coloror::player_order::lightness_asc, coloror::player_order::lightness_desc,
      coloror::player_order::chroma_asc, coloror::player_order::chroma_desc,
  };
  const auto gray_ref_coords = coord_set(gray_tm.players);
  for (const auto ord : all_orders) {
    const coloror::mode_team t_gray_ord(s6_gray, {.player_order = ord});
    const auto &gtm = t_gray_ord[t_gray_ord.size() - 1];
    CHECK(gtm.achromatic);
    CHECK(coord_set(gtm.players) == gray_ref_coords);
    check_player_order(gtm.players, ord);
  }

  // fixed_player support: span/initializer_list parity, pinned propagation, centroid, metrics, and farthest order
  const coloror::sectors pinned_secs(palette_grid, {{3, 0.07f}, {3, 0.55f}});
  const coloror::oklab f0_a = coloror::oklab_from_oklch({0.65f, 0.14f, 0.07f});
  const coloror::oklab f0_b = coloror::oklab_from_oklch({0.651f, 0.14f, 0.07f});
  const coloror::oklab f1_a = coloror::oklab_from_oklch({0.70f, 0.12f, 0.55f});
  const std::vector<coloror::fixed_player> fp_vec = {{0, f0_a}, {0, f0_b}, {1, f1_a}};
  const coloror::mode_team t_fix_span(pinned_secs, fp_vec);
  const coloror::mode_team t_fix_init(pinned_secs, {{0, f0_a}, {0, f0_b}, {1, f1_a}});
  CHECK(t_fix_span.size() == 2);
  CHECK(t_fix_span.complete());
  CHECK(t_fix_span.player_count() == 6);
  for (std::size_t k = 0; k < t_fix_span.size(); ++k) {
    CHECK(t_fix_span[k] == t_fix_init[k]);
    CHECK(t_fix_span[k].pinned);
  }
  // centroid includes both generated players and matching fixed players
  {
    const auto *t0 = t_fix_span.find(0);
    double sl = static_cast<double>(f0_a.l) + static_cast<double>(f0_b.l);
    double sa = static_cast<double>(f0_a.a) + static_cast<double>(f0_b.a);
    double sb = static_cast<double>(f0_a.b) + static_cast<double>(f0_b.b);
    for (const auto &p : t0->players) {
      sl += static_cast<double>(p.oklab.l);
      sa += static_cast<double>(p.oklab.a);
      sb += static_cast<double>(p.oklab.b);
    }
    const double inv_n = 1.0 / static_cast<double>(t0->players.size() + 2);
    CHECK_NEAR(t0->centroid.l, static_cast<float>(sl * inv_n), 1e-6f);
    CHECK_NEAR(t0->centroid.a, static_cast<float>(sa * inv_n), 1e-6f);
    CHECK_NEAR(t0->centroid.b, static_cast<float>(sb * inv_n), 1e-6f);
    // fixed-fixed pair (f0_a, f0_b at delta_e = 0.001) must not collapse min_intra_delta_e
    CHECK(t0->min_intra_delta_e > 0.05f);
  }
  CHECK_NEAR(t_fix_span.min_hue_neighbor_delta_e(), t_fix_span.min_inter_delta_e(), 1e-6f);
  CHECK_NEAR(t_fix_span.min_delta_e(), std::min(t_fix_span.min_intra_delta_e(), t_fix_span.min_inter_delta_e()), 1e-6f);

  // empty candidate pool with own fixed player keeps centroid equal to fixed mean and zero metrics
  const coloror::mode_team t_empty_fix(coloror::sectors(empty_grid, two_by_one), {{0, f0_a}});
  const auto *t_ef0 = t_empty_fix.find(0);
  CHECK(t_ef0 != nullptr && t_ef0->players.empty());
  CHECK(t_ef0->centroid == f0_a);
  CHECK(t_ef0->min_intra_delta_e == 0.0f);
  CHECK(t_empty_fix.min_inter_delta_e() == 0.0f);

  // cross-team fixed-fixed pair does not collapse min_inter_delta_e or min_hue_neighbor_delta_e
  const coloror::oklab close_a = coloror::oklab_from_oklch({0.65f, 0.14f, 0.30f});
  const coloror::oklab close_b = coloror::oklab_from_oklch({0.651f, 0.14f, 0.30f});
  const coloror::mode_team t_cross_fix(pinned_secs, {{0, close_a}, {1, close_b}});
  CHECK(t_cross_fix.min_inter_delta_e() > 0.05f);
  CHECK(t_cross_fix.min_hue_neighbor_delta_e() > 0.05f);

  // trailing achromatic team is excluded from min_hue_neighbor_delta_e including new-fixed neighbor pairs
  const std::vector<coloror::fixed_player> gray_nb_fixed = {
      {0, coloror::oklab_from_oklch({0.65f, 0.14f, s6_gray[0].hue_center()})},
      {1, coloror::oklab_from_oklch({0.70f, 0.12f, s6_gray[1].hue_center()})},
      {s6_gray[5].index, coloror::oklab{0.62f, 0.0f, 0.0f}},
  };
  const coloror::mode_team t6_fix(s6_gray, gray_nb_fixed);
  const std::size_t chrom_n = t6_fix.size() - 1;
  CHECK(t6_fix[chrom_n].achromatic);
  float brute_nb = std::numeric_limits<float>::infinity();
  for (std::size_t i = 0; i < chrom_n; ++i) {
    const std::size_t j = (i + 1) % chrom_n;
    brute_nb = std::min(brute_nb, coloror::min_delta_e(t6_fix[i].players, t6_fix[j].players));
    for (const auto &fp : gray_nb_fixed) {
      if (fp.index == t6_fix[j].index) {
        for (const auto &p : t6_fix[i].players)
          brute_nb = std::min(brute_nb, coloror::delta_e(p.oklab, fp.color));
      } else if (fp.index == t6_fix[i].index) {
        for (const auto &q : t6_fix[j].players)
          brute_nb = std::min(brute_nb, coloror::delta_e(q.oklab, fp.color));
      }
    }
  }
  CHECK_NEAR(t6_fix.min_hue_neighbor_delta_e(), brute_nb, 1e-6f);

  // count == 1 with 1 own fixed player reports new-fixed intra distance
  const coloror::sectors one_per_team(palette_grid, {1, 1});
  const coloror::mode_team t_one_fix(one_per_team, {{one_per_team[0].index, f0_a}});
  const auto *tm_with_fix = t_one_fix.find(one_per_team[0].index);
  CHECK_NEAR(tm_with_fix->min_intra_delta_e, coloror::delta_e(tm_with_fix->players[0].oklab, f0_a), 1e-6f);
  CHECK_NEAR(t_one_fix.min_intra_delta_e(), tm_with_fix->min_intra_delta_e, 1e-6f);

  // inactive full team (count == 0) fixed players still repel active teams and count in min_inter_delta_e
  const coloror::sectors inactive_team_secs(palette_grid, {0, 4, 4});
  const coloror::oklab f_inactive = coloror::oklab_from_oklch({0.68f, 0.14f, 0.30f});
  const coloror::mode_team t_inactive_repel(inactive_team_secs, {{0, f_inactive}});
  CHECK(t_inactive_repel.size() == 2);
  CHECK(t_inactive_repel.find(0) == nullptr);
  float brute_inter = std::numeric_limits<float>::infinity();
  for (std::size_t i = 0; i < t_inactive_repel.size(); ++i) {
    for (const auto &p : t_inactive_repel[i].players)
      brute_inter = std::min(brute_inter, coloror::delta_e(p.oklab, f_inactive));
    for (std::size_t j = i + 1; j < t_inactive_repel.size(); ++j)
      brute_inter =
          std::min(brute_inter, coloror::min_delta_e(t_inactive_repel[i].players, t_inactive_repel[j].players));
  }
  CHECK_NEAR(t_inactive_repel.min_inter_delta_e(), brute_inter, 1e-6f);

  // farthest ordering within a team seeds players[0] farthest from that team's fixed players
  const coloror::mode_team t_fix_far(pinned_secs, fp_vec, {.player_order = coloror::player_order::farthest});
  const auto *tf0 = t_fix_far.find(0);
  const auto dist_to_t0_fixed = [&](const coloror::oklab &c) {
    return std::min(coloror::delta_e(c, f0_a), coloror::delta_e(c, f0_b));
  };
  const float d0_t0 = dist_to_t0_fixed(tf0->players[0].oklab);
  for (std::size_t i = 1; i < tf0->players.size(); ++i)
    CHECK(d0_t0 >= dist_to_t0_fixed(tf0->players[i].oklab) - 1e-6f);

  // invalid fixed_player entries throw even on empty sectors
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_team(empty_secs, {{-1, f0_a}}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_team(empty_secs, {{0, coloror::oklab{qnan, 0.0f, 0.0f}}}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_team(empty_secs, {{0, coloror::oklab{0.5f, qnan, 0.0f}}}));
  CHECK_THROWS(std::invalid_argument, (void)coloror::mode_team(empty_secs, {{0, coloror::oklab{0.5f, 0.0f, inf}}}));
}

} // namespace

int main() {
  test_mode_team();
  return s::test::finish();
}
