// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#ifndef COLOROR_MODE_FFA_
#define COLOROR_MODE_FFA_

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>

#include "selection.h"

namespace coloror {

//////////////////////////////////////////////////////////// configuration

// configuration for free-for-all maximin color selection
struct mode_ffa_config {
  int max_iterations{16};                                                 // max 1-swap passes
  coloror::player_order player_order{coloror::player_order::chroma_desc}; // output ordering of selected players

  bool operator==(const mode_ffa_config &) const = default;
};

//////////////////////////////////////////////////////////// mode_ffa

// selects a lexicographic maximin Oklab delta_e palette from the grid without team partitioning
class mode_ffa {

  //////////////////////////////////////////////////////////// state and helpers

private:
  mode_ffa_config _config{};
  int _count{0};
  std::vector<sample> _players;
  float _min_delta_e{0.0f};

  // prefers higher chroma when pairwise distances tie
  [[nodiscard]] static double score(const sample &s) noexcept { return static_cast<double>(s.oklch.c); }

  // throws std::invalid_argument if count, fixed colors, or cfg is invalid
  static void validate_config(int count, std::span<const oklab> fixed, const mode_ffa_config &cfg) {
    if (count < 0)
      throw std::invalid_argument("mode_ffa count must be non-negative");
    if (cfg.max_iterations < 0)
      throw std::invalid_argument("mode_ffa_config max_iterations must be non-negative");
    if (!detail::valid_player_order(cfg.player_order))
      throw std::invalid_argument("mode_ffa_config player_order is invalid");
    for (const auto &c : fixed) {
      if (!detail::valid_oklab(c))
        throw std::invalid_argument("mode_ffa fixed color contains non-finite value");
    }
  }

  //////////////////////////////////////////////////////////// construction

public:
  // selects up to count valid samples by lexicographic maximin Oklab delta_e
  explicit mode_ffa(const grid &g, int count, const mode_ffa_config &cfg = {})
      : mode_ffa(g, count, std::span<const oklab>{}, cfg) {}

  // selects up to count new valid samples repelled from existing fixed Oklab colors
  explicit mode_ffa(const grid &g, int count, std::span<const oklab> fixed, const mode_ffa_config &cfg = {})
      : _config(cfg), _count(count) {
    validate_config(_count, fixed, _config);
    if (_count == 0)
      return;

    std::vector<sample> pool;
    pool.reserve(g.valid_count());
    for (const auto &s : g.samples()) {
      if (s.valid)
        pool.push_back(s);
    }

    const std::size_t m = pool.size();
    const std::size_t target = std::min(static_cast<std::size_t>(_count), m);
    if (target == 0)
      return;

    std::vector<double> base_m1;
    std::vector<double> base_m2;
    if (!fixed.empty()) {
      const double inf = std::numeric_limits<double>::infinity();
      base_m1.assign(m, inf);
      base_m2.assign(m, inf);
      for (std::size_t c = 0; c < m; ++c) {
        for (const auto &f : fixed)
          detail::push_smallest_two(detail::delta_e_sq_d(pool[c].oklab, f), base_m1[c], base_m2[c]);
      }
    }

    std::vector<std::size_t> selected;
    std::vector<std::uint8_t> selected_mask(m, 0);

    // step 1: greedy maximin construction across valid grid samples
    if (target == m) {
      selected.reserve(m);
      for (std::size_t c = 0; c < m; ++c) {
        selected.push_back(c);
        selected_mask[c] = 1;
      }
    } else {
      selected = detail::select_farthest(pool, target, score, base_m1);
      for (std::size_t idx : selected)
        selected_mask[idx] = 1;
    }

    // step 2: 1-swap improvement of pairwise Oklab separation
    if (target < m && (target >= 2 || (target == 1 && !fixed.empty()))) {
      for (int iter = 0; iter < _config.max_iterations; ++iter) {
        if (!detail::swap_pass(pool, selected, selected_mask, base_m1, base_m2, score))
          break;
      }
    }

    // step 3: materialize, order, and measure new-new and new-fixed separation
    _players.reserve(target);
    for (std::size_t idx : selected)
      _players.push_back(pool[idx]);
    detail::order_players(_players, _config.player_order, score, fixed);

    double min_sq = detail::min_delta_e_sq_between(_players, fixed);
    for (std::size_t i = 0; i < _players.size(); ++i) {
      for (std::size_t j = i + 1; j < _players.size(); ++j)
        min_sq = std::min(min_sq, detail::delta_e_sq_d(_players[i].oklab, _players[j].oklab));
    }
    _min_delta_e = std::isfinite(min_sq) ? static_cast<float>(std::sqrt(min_sq)) : 0.0f;
  }

  // selects up to count new valid samples repelled from a braced list of fixed Oklab colors
  explicit mode_ffa(const grid &g, int count, std::initializer_list<oklab> fixed, const mode_ffa_config &cfg = {})
      : mode_ffa(g, count, std::span<const oklab>{fixed.begin(), fixed.size()}, cfg) {}

  //////////////////////////////////////////////////////////// accessors

  // returns configuration used to select player colors
  [[nodiscard]] const mode_ffa_config &config() const noexcept { return _config; }
  // iterator to first selected player sample
  [[nodiscard]] auto begin() const noexcept { return _players.begin(); }
  // iterator past last selected player sample
  [[nodiscard]] auto end() const noexcept { return _players.end(); }
  // unchecked lookup by ordered player index idx
  [[nodiscard]] const sample &operator[](std::size_t idx) const noexcept { return _players[idx]; }

  // bounds-checked lookup by ordered player index idx
  [[nodiscard]] const sample &at(std::size_t idx) const {
    if (idx >= _players.size())
      throw std::out_of_range("mode_ffa::at index out of range");
    return _players[idx];
  }
  // number of selected player colors
  [[nodiscard]] std::size_t size() const noexcept { return _players.size(); }
  // returns true if no player colors were selected
  [[nodiscard]] bool empty() const noexcept { return _players.empty(); }
  // requested player color count
  [[nodiscard]] int count() const noexcept { return _count; }
  // total number of selected players
  [[nodiscard]] std::size_t player_count() const noexcept { return _players.size(); }
  // minimum Oklab delta_e across all selected players
  [[nodiscard]] float min_delta_e() const noexcept { return _min_delta_e; }
  // returns true if all requested player colors were selected
  [[nodiscard]] bool complete() const noexcept {
    return _count <= 0 || _players.size() >= static_cast<std::size_t>(_count);
  }
  // contiguous view over ordered selected players
  [[nodiscard]] std::span<const sample> players() const noexcept { return _players; }
};

} // namespace coloror

#endif // COLOROR_MODE_FFA_
