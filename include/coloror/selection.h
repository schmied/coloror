// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#ifndef COLOROR_SELECTION_
#define COLOROR_SELECTION_

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#include "grid.h"

namespace coloror {

//////////////////////////////////////////////////////////// ordering

// ordering policy for selected player colors
enum class player_order { farthest, lightness_asc, lightness_desc, chroma_asc, chroma_desc };

namespace detail {

// returns true if order is one of the defined player_order enumerators
[[nodiscard]] inline constexpr bool valid_player_order(player_order order) noexcept {
  switch (order) {
  case player_order::farthest:
  case player_order::lightness_asc:
  case player_order::lightness_desc:
  case player_order::chroma_asc:
  case player_order::chroma_desc:
    return true;
  }
  return false;
}

} // namespace detail

//////////////////////////////////////////////////////////// distance metrics

namespace detail {

inline constexpr double TIE_EPS = 1e-8; // squared delta_e and preference tie margin above float32 noise

// returns true if all Oklab channels are finite
[[nodiscard]] inline bool valid_oklab(oklab c) noexcept { return all_finite(c.l, c.a, c.b); }

// minimum squared Oklab delta_e between samples and Oklab colors (+inf if either is empty)
[[nodiscard]] inline double min_delta_e_sq_between(std::span<const sample> items,
                                                   std::span<const oklab> colors) noexcept {
  double min_sq = std::numeric_limits<double>::infinity();
  for (const auto &s : items) {
    for (const auto &c : colors)
      min_sq = std::min(min_sq, delta_e_sq_d(s.oklab, c));
  }
  return min_sq;
}

// minimum Oklab delta_e across pairwise items and item-fixed pairs (0 if no pairs)
[[nodiscard]] inline float min_delta_e_with_fixed(std::span<const sample> items,
                                                  std::span<const oklab> fixed) noexcept {
  double min_sq = min_delta_e_sq_between(items, fixed);
  for (std::size_t i = 0; i < items.size(); ++i) {
    for (std::size_t j = i + 1; j < items.size(); ++j)
      min_sq = std::min(min_sq, delta_e_sq_d(items[i].oklab, items[j].oklab));
  }
  return std::isfinite(min_sq) ? static_cast<float>(std::sqrt(min_sq)) : 0.0f;
}

// treats +inf as an empty constraint that outranks any finite distance
[[nodiscard]] inline bool better_dist(double a, double b) noexcept {
  if (!std::isfinite(a) && !std::isfinite(b))
    return false;
  if (!std::isfinite(a))
    return true;
  if (!std::isfinite(b))
    return false;
  return a > b + TIE_EPS;
}

// compares candidates by nearest, then second-nearest, then preference
[[nodiscard]] inline bool better_candidate(double m1, double m2, double pref, double best_m1, double best_m2,
                                           double best_pref) noexcept {
  if (better_dist(m1, best_m1))
    return true;
  if (better_dist(best_m1, m1))
    return false;
  if (better_dist(m2, best_m2))
    return true;
  if (better_dist(best_m2, m2))
    return false;
  return pref > best_pref + TIE_EPS;
}

// maintains the two smallest squared distances m1 <= m2 for lexicographic maximin comparison
inline void push_smallest_two(double d_sq, double &m1, double &m2) noexcept {
  if (d_sq < m1) {
    m2 = m1;
    m1 = d_sq;
  } else if (d_sq < m2) {
    m2 = d_sq;
  }
}

} // namespace detail

//////////////////////////////////////////////////////////// maximin selection

namespace detail {

// matches callables scoring a sample with a double-convertible tie-break preference
template <typename Fn>
concept sample_score_fn =
    std::invocable<Fn &, const sample &> && std::convertible_to<std::invoke_result_t<Fn &, const sample &>, double>;

// greedy farthest-point index order in Oklab starting from init_min_sq or highest score_of(s)
template <sample_score_fn ScoreFn>
[[nodiscard]] inline std::vector<std::size_t> select_farthest(std::span<const sample> pool, std::size_t target,
                                                              ScoreFn &&score_of,
                                                              std::span<const double> init_min_sq = {}) {
  const std::size_t m = pool.size();
  const std::size_t count = std::min(target, m);
  std::vector<std::size_t> chosen;
  chosen.reserve(count);
  if (count == 0)
    return chosen;

  std::vector<std::uint8_t> used(m, 0);
  std::vector<double> min_sq(m, std::numeric_limits<double>::infinity());
  if (!init_min_sq.empty()) {
    std::copy_n(init_min_sq.begin(), std::min(m, init_min_sq.size()), min_sq.begin());
  } else {
    std::size_t best0 = 0;
    double best_score = score_of(pool[0]);
    for (std::size_t i = 1; i < m; ++i) {
      const double sc = score_of(pool[i]);
      if (sc > best_score + TIE_EPS) {
        best_score = sc;
        best0 = i;
      }
    }
    chosen.push_back(best0);
    used[best0] = 1;

    for (std::size_t i = 0; i < m; ++i) {
      if (!used[i])
        min_sq[i] = delta_e_sq_d(pool[i].oklab, pool[best0].oklab);
    }
  }

  while (chosen.size() < count) {
    std::size_t next_idx = 0;
    double best_sq = -1.0;
    double best_pref = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < m; ++i) {
      if (used[i])
        continue;
      const double sc = score_of(pool[i]);
      if (better_dist(min_sq[i], best_sq) || (!better_dist(best_sq, min_sq[i]) && sc > best_pref + TIE_EPS)) {
        best_sq = min_sq[i];
        best_pref = sc;
        next_idx = i;
      }
    }
    chosen.push_back(next_idx);
    used[next_idx] = 1;
    for (std::size_t i = 0; i < m; ++i) {
      if (!used[i])
        min_sq[i] = std::min(min_sq[i], delta_e_sq_d(pool[i].oklab, pool[next_idx].oklab));
    }
  }
  return chosen;
}

// 1-swap pass over selected indices seeded by fixed base_m1/base_m2 (+inf if empty); true if any index changed
template <sample_score_fn ScoreFn>
[[nodiscard]] inline bool swap_pass(std::span<const sample> pool, std::vector<std::size_t> &selected,
                                    std::vector<std::uint8_t> &selected_mask, std::span<const double> base_m1,
                                    std::span<const double> base_m2, ScoreFn &&score_of) {
  const std::size_t m = pool.size();
  const std::size_t sel_sz = selected.size();
  bool changed = false;
  for (std::size_t i = 0; i < sel_sz; ++i) {
    const std::size_t cur_idx = selected[i];
    std::size_t best_idx = cur_idx;
    double best_m1 = base_m1.empty() ? std::numeric_limits<double>::infinity() : base_m1[cur_idx];
    double best_m2 = base_m2.empty() ? std::numeric_limits<double>::infinity() : base_m2[cur_idx];
    const oklab lab_cur = pool[cur_idx].oklab;
    for (std::size_t j = 0; j < sel_sz; ++j) {
      if (j != i)
        push_smallest_two(delta_e_sq_d(lab_cur, pool[selected[j]].oklab), best_m1, best_m2);
    }
    double best_pref = score_of(pool[cur_idx]);

    for (std::size_t c = 0; c < m; ++c) {
      if (selected_mask[c])
        continue;
      double m1 = base_m1.empty() ? std::numeric_limits<double>::infinity() : base_m1[c];
      if (better_dist(best_m1, m1))
        continue;
      double m2 = base_m2.empty() ? std::numeric_limits<double>::infinity() : base_m2[c];
      const oklab lab_c = pool[c].oklab;
      bool pruned = false;
      for (std::size_t j = 0; j < sel_sz; ++j) {
        if (j == i)
          continue;
        push_smallest_two(delta_e_sq_d(lab_c, pool[selected[j]].oklab), m1, m2);
        if (better_dist(best_m1, m1)) {
          pruned = true;
          break;
        }
      }
      if (pruned)
        continue;
      const double pref = score_of(pool[c]);
      if (better_candidate(m1, m2, pref, best_m1, best_m2, best_pref)) {
        best_idx = c;
        best_m1 = m1;
        best_m2 = m2;
        best_pref = pref;
      }
    }

    if (best_idx != cur_idx) {
      selected_mask[cur_idx] = 0;
      selected_mask[best_idx] = 1;
      selected[i] = best_idx;
      changed = true;
    }
  }
  return changed;
}

// orders selected samples by policy or farthest-point order (seeded from fixed when non-empty)
template <sample_score_fn ScoreFn>
inline void order_players(std::vector<sample> &items, player_order order, ScoreFn &&score_of,
                          std::span<const oklab> fixed = {}) {
  if (order != player_order::farthest) {
    const bool by_chroma = order == player_order::chroma_asc || order == player_order::chroma_desc;
    const bool desc = order == player_order::lightness_desc || order == player_order::chroma_desc;
    std::ranges::sort(items, [by_chroma, desc](const sample &a, const sample &b) {
      const float p1 = by_chroma ? a.oklch.c : a.oklch.l;
      const float p2 = by_chroma ? b.oklch.c : b.oklch.l;
      if (p1 != p2)
        return desc ? (p1 > p2) : (p1 < p2);
      const float s1 = by_chroma ? a.oklch.l : a.oklch.c;
      const float s2 = by_chroma ? b.oklch.l : b.oklch.c;
      if (s1 != s2)
        return desc ? (s1 > s2) : (s1 < s2);
      return a.oklch.h < b.oklch.h;
    });
    return;
  }
  if (items.size() <= 1)
    return;

  std::vector<double> init_min_sq;
  if (!fixed.empty()) {
    init_min_sq.assign(items.size(), std::numeric_limits<double>::infinity());
    for (std::size_t i = 0; i < items.size(); ++i) {
      for (const auto &f : fixed)
        init_min_sq[i] = std::min(init_min_sq[i], delta_e_sq_d(items[i].oklab, f));
    }
  }
  const auto order_idx = select_farthest(items, items.size(), score_of, init_min_sq);
  std::vector<sample> ordered;
  ordered.reserve(order_idx.size());
  for (std::size_t idx : order_idx)
    ordered.push_back(items[idx]);
  items = std::move(ordered);
}

} // namespace detail

} // namespace coloror

#endif // COLOROR_SELECTION_
