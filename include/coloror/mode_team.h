// SPDX-FileCopyrightText: 2024-2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#ifndef COLOROR_MODE_TEAM_
#define COLOROR_MODE_TEAM_

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <span>
#include <stdexcept>
#include <vector>

#include "sectors.h"
#include "selection.h"

namespace coloror {

//////////////////////////////////////////////////////////// types and configuration

// configuration for team player color selection across sectors
struct mode_team_config {
  float inter_team_ratio{1.25f}; // target ratio of inter-team delta_e to intra-team delta_e
  int max_iterations{16};        // max 1-swap passes
  coloror::player_order player_order{coloror::player_order::chroma_desc}; // output ordering of team::players

  bool operator==(const mode_team_config &) const = default;
};

// existing fixed player color assigned to a team slot index
struct fixed_player {
  int index{};   // original team slot index matching sector::index
  oklab color{}; // fixed Oklab color kept unchanged during selection

  bool operator==(const fixed_player &) const = default;
};

// single team hue arc and its selected maximin player colors
struct team : hue_arc {
  float min_intra_delta_e{0.0f}; // min Oklab delta_e among team players
  oklab centroid{};              // mean Oklab color of team players
  std::vector<sample> players;   // selected player color samples (valid false if achromatic and chroma_min > 0)

  // returns true if this team received all requested player colors
  [[nodiscard]] bool complete() const noexcept {
    return count <= 0 || players.size() >= static_cast<std::size_t>(count);
  }

  bool operator==(const team &) const = default;
};

//////////////////////////////////////////////////////////// mode_team

// selects a lexicographic maximin Oklab delta_e palette for each sector
class mode_team {

  //////////////////////////////////////////////////////////// state and helpers

private:
  mode_team_config _config{};
  std::vector<team> _teams;
  float _min_intra_delta_e{0.0f};
  float _min_inter_delta_e{0.0f};
  float _min_hue_neighbor_delta_e{0.0f};
  float _min_delta_e{0.0f};
  std::size_t _player_count{0};
  bool _complete{true};

  // throws std::invalid_argument if cfg or fixed player list is invalid
  static void validate_config(const mode_team_config &cfg, std::span<const fixed_player> fixed) {
    if (!std::isfinite(cfg.inter_team_ratio) || cfg.inter_team_ratio <= 0.0f)
      throw std::invalid_argument("mode_team_config inter_team_ratio must be positive");
    if (cfg.max_iterations < 0)
      throw std::invalid_argument("mode_team_config max_iterations must be non-negative");
    if (!detail::valid_player_order(cfg.player_order))
      throw std::invalid_argument("mode_team_config player_order is invalid");
    for (const auto &fp : fixed) {
      if (fp.index < 0)
        throw std::invalid_argument("mode_team fixed_player index must be non-negative");
      if (!detail::valid_oklab(fp.color))
        throw std::invalid_argument("mode_team fixed_player color contains non-finite value");
    }
  }

  // prefers higher chroma and center-aligned hue when distances tie
  [[nodiscard]] static double score(const sample &s, float hue_center) noexcept {
    constexpr double HUE_PENALTY = 0.1; // chroma traded per turn of hue offset from center
    return static_cast<double>(s.oklch.c) - HUE_PENALTY * static_cast<double>(delta_h(s.oklch.h, hue_center));
  }

  // preference for either the achromatic axis or a chromatic hue sector
  [[nodiscard]] static double score_for(const sample &s, const sector &sec) noexcept {
    return sec.achromatic ? static_cast<double>(s.oklch.l) : score(s, sec.hue_center());
  }

  //////////////////////////////////////////////////////////// construction

public:
  // selects distinct player colors per active sector respecting inter_team_ratio
  explicit mode_team(const sectors &secs, const mode_team_config &cfg = {})
      : mode_team(secs, std::span<const fixed_player>{}, cfg) {}

  // selects distinct new player colors per active sector repelled from existing fixed players
  explicit mode_team(const sectors &secs, std::span<const fixed_player> fixed, const mode_team_config &cfg = {})
      : _config(cfg) {
    validate_config(_config, fixed);
    if (secs.empty())
      return;

    const std::size_t n = secs.size();
    std::vector<std::vector<oklab>> fixed_for_team(n);
    std::vector<oklab> fixed_other;
    for (const auto &fp : fixed) {
      bool matched = false;
      for (std::size_t k = 0; k < n; ++k) {
        if (secs[k].index == fp.index) {
          fixed_for_team[k].push_back(fp.color);
          matched = true;
          break;
        }
      }
      if (!matched)
        fixed_other.push_back(fp.color);
    }

    // divide squared inter-team distance by inter_team_ratio^2 so a higher ratio raises the spacing target
    const double inv_w = 1.0 / static_cast<double>(_config.inter_team_ratio);
    const double inv_w_sq = inv_w * inv_w;
    const double inf = std::numeric_limits<double>::infinity();

    std::vector<std::vector<std::size_t>> selected(n);
    std::vector<std::vector<std::uint8_t>> selected_mask(n);

    // step 1: greedy maximin construction within each sector
    for (std::size_t k = 0; k < n; ++k) {
      const auto &sec = secs[k];
      const std::size_t m = sec.samples.size();
      const std::size_t target = std::min(static_cast<std::size_t>(sec.count), m);
      selected_mask[k].assign(m, 0);
      if (target == 0)
        continue;

      if (target == m) {
        selected[k].reserve(m);
        for (std::size_t c = 0; c < m; ++c) {
          selected[k].push_back(c);
          selected_mask[k][c] = 1;
        }
        continue;
      }

      std::vector<double> init_min_sq;
      if (!fixed.empty()) {
        init_min_sq.assign(m, inf);
        for (const auto &f : fixed_for_team[k]) {
          for (std::size_t c = 0; c < m; ++c)
            init_min_sq[c] = std::min(init_min_sq[c], detail::delta_e_sq_d(sec.samples[c].oklab, f));
        }
        for (std::size_t other_k = 0; other_k < n; ++other_k) {
          if (other_k == k)
            continue;
          for (const auto &f : fixed_for_team[other_k]) {
            for (std::size_t c = 0; c < m; ++c)
              init_min_sq[c] = std::min(init_min_sq[c], detail::delta_e_sq_d(sec.samples[c].oklab, f) * inv_w_sq);
          }
        }
        for (const auto &f : fixed_other) {
          for (std::size_t c = 0; c < m; ++c)
            init_min_sq[c] = std::min(init_min_sq[c], detail::delta_e_sq_d(sec.samples[c].oklab, f) * inv_w_sq);
        }
      }

      selected[k] = detail::select_farthest(
          sec.samples, target, [&sec](const sample &s) { return score_for(s, sec); }, init_min_sq);
      for (std::size_t idx : selected[k])
        selected_mask[k][idx] = 1;
    }

    // step 2: joint 1-swap improvement on scaled pairwise delta_e
    for (int iter = 0; iter < _config.max_iterations; ++iter) {
      bool changed = false;
      for (std::size_t k = 0; k < n; ++k) {
        const auto &sec = secs[k];
        const auto &samples_k = sec.samples;
        const std::size_t m = samples_k.size();
        const std::size_t sel_sz = selected[k].size();
        if (sel_sz == 0 || sel_sz == m)
          continue;

        // precompute smallest two fixed and inter-team distances per candidate while other teams stay fixed
        std::vector<double> inter_m1(m, inf);
        std::vector<double> inter_m2(m, inf);
        for (const auto &f : fixed_for_team[k]) {
          for (std::size_t c = 0; c < m; ++c)
            detail::push_smallest_two(detail::delta_e_sq_d(samples_k[c].oklab, f), inter_m1[c], inter_m2[c]);
        }
        for (const auto &f : fixed_other) {
          for (std::size_t c = 0; c < m; ++c)
            detail::push_smallest_two(detail::delta_e_sq_d(samples_k[c].oklab, f) * inv_w_sq, inter_m1[c], inter_m2[c]);
        }
        for (std::size_t other_k = 0; other_k < n; ++other_k) {
          if (other_k == k)
            continue;
          for (const auto &f : fixed_for_team[other_k]) {
            for (std::size_t c = 0; c < m; ++c) {
              const double d_sq = detail::delta_e_sq_d(samples_k[c].oklab, f) * inv_w_sq;
              detail::push_smallest_two(d_sq, inter_m1[c], inter_m2[c]);
            }
          }
          const auto &samples_other = secs[other_k].samples;
          for (std::size_t idx_o : selected[other_k]) {
            const oklab lab_o = samples_other[idx_o].oklab;
            for (std::size_t c = 0; c < m; ++c) {
              const double d_sq = detail::delta_e_sq_d(samples_k[c].oklab, lab_o) * inv_w_sq;
              detail::push_smallest_two(d_sq, inter_m1[c], inter_m2[c]);
            }
          }
        }

        if (detail::swap_pass(samples_k, selected[k], selected_mask[k], inter_m1, inter_m2,
                              [&sec](const sample &s) { return score_for(s, sec); }))
          changed = true;
      }
      if (!changed)
        break;
    }

    // step 3: build team records, order players, and compute centroids and intra-team metrics
    _teams.resize(n);
    for (std::size_t k = 0; k < n; ++k) {
      const auto &sec = secs[k];
      auto &t = _teams[k];
      static_cast<hue_arc &>(t) = sec;
      t.players.reserve(selected[k].size());
      for (std::size_t idx : selected[k])
        t.players.push_back(sec.samples[idx]);
      detail::order_players(
          t.players, _config.player_order, [&sec](const sample &s) { return score_for(s, sec); }, fixed_for_team[k]);

      const std::size_t total_members = t.players.size() + fixed_for_team[k].size();
      if (total_members > 0) {
        double sum_l = 0.0;
        double sum_a = 0.0;
        double sum_b = 0.0;
        for (const auto &p : t.players) {
          sum_l += static_cast<double>(p.oklab.l);
          sum_a += static_cast<double>(p.oklab.a);
          sum_b += static_cast<double>(p.oklab.b);
        }
        for (const auto &f : fixed_for_team[k]) {
          sum_l += static_cast<double>(f.l);
          sum_a += static_cast<double>(f.a);
          sum_b += static_cast<double>(f.b);
        }
        const double inv_n = 1.0 / static_cast<double>(total_members);
        t.centroid = {static_cast<float>(sum_l * inv_n), static_cast<float>(sum_a * inv_n),
                      static_cast<float>(sum_b * inv_n)};
      }

      double intra_sq = detail::min_delta_e_sq_between(t.players, fixed_for_team[k]);
      for (std::size_t i = 0; i < t.players.size(); ++i) {
        for (std::size_t j = i + 1; j < t.players.size(); ++j)
          intra_sq = std::min(intra_sq, detail::delta_e_sq_d(t.players[i].oklab, t.players[j].oklab));
      }
      t.min_intra_delta_e = std::isfinite(intra_sq) ? static_cast<float>(std::sqrt(intra_sq)) : 0.0f;
      _player_count += t.players.size();
      if (!t.complete())
        _complete = false;
    }

    // step 4: compute global intra, inter, hue-neighbor, and overall delta_e over new-new and new-fixed pairs
    const float inf_f = std::numeric_limits<float>::infinity();
    float min_intra = inf_f;
    for (std::size_t k = 0; k < n; ++k) {
      if (_teams[k].players.size() >= 2 || (!_teams[k].players.empty() && !fixed_for_team[k].empty()))
        min_intra = std::min(min_intra, _teams[k].min_intra_delta_e);
    }

    double min_inter_sq = inf;
    for (std::size_t i = 0; i < n; ++i) {
      min_inter_sq = std::min(min_inter_sq, detail::min_delta_e_sq_between(_teams[i].players, fixed_other));
      for (std::size_t j = 0; j < n; ++j) {
        if (i == j)
          continue;
        min_inter_sq = std::min(min_inter_sq, detail::min_delta_e_sq_between(_teams[i].players, fixed_for_team[j]));
        if (j > i) {
          for (const auto &p : _teams[i].players) {
            for (const auto &q : _teams[j].players)
              min_inter_sq = std::min(min_inter_sq, detail::delta_e_sq_d(p.oklab, q.oklab));
          }
        }
      }
    }
    const float min_inter = std::isfinite(min_inter_sq) ? static_cast<float>(std::sqrt(min_inter_sq)) : inf_f;

    // compute hue-neighbor delta_e across the chromatic prefix of _teams, excluding the trailing achromatic team
    std::size_t chrom_n = n;
    while (chrom_n > 0 && _teams[chrom_n - 1].achromatic)
      --chrom_n;
    double min_neighbor_sq = inf;
    if (chrom_n >= 2) {
      const std::size_t pair_count = (chrom_n == 2) ? 1 : chrom_n;
      for (std::size_t i = 0; i < pair_count; ++i) {
        const std::size_t j = (i + 1) % chrom_n;
        for (const auto &p : _teams[i].players) {
          for (const auto &q : _teams[j].players)
            min_neighbor_sq = std::min(min_neighbor_sq, detail::delta_e_sq_d(p.oklab, q.oklab));
        }
        min_neighbor_sq =
            std::min(min_neighbor_sq, detail::min_delta_e_sq_between(_teams[i].players, fixed_for_team[j]));
        min_neighbor_sq =
            std::min(min_neighbor_sq, detail::min_delta_e_sq_between(_teams[j].players, fixed_for_team[i]));
      }
    }
    _min_hue_neighbor_delta_e = std::isfinite(min_neighbor_sq) ? static_cast<float>(std::sqrt(min_neighbor_sq)) : 0.0f;
    _min_intra_delta_e = std::isfinite(min_intra) ? min_intra : 0.0f;
    _min_inter_delta_e = std::isfinite(min_inter) ? min_inter : 0.0f;
    const float overall = std::min(min_intra, min_inter);
    _min_delta_e = std::isfinite(overall) ? overall : 0.0f;
  }

  // selects distinct new player colors per active sector repelled from a braced list of fixed players
  explicit mode_team(const sectors &secs, std::initializer_list<fixed_player> fixed, const mode_team_config &cfg = {})
      : mode_team(secs, std::span<const fixed_player>{fixed.begin(), fixed.size()}, cfg) {}

  //////////////////////////////////////////////////////////// accessors

  // returns configuration used to select player colors
  [[nodiscard]] const mode_team_config &config() const noexcept { return _config; }
  // iterator to first active team ordered around the hue wheel
  [[nodiscard]] auto begin() const noexcept { return _teams.begin(); }
  // iterator past last active team
  [[nodiscard]] auto end() const noexcept { return _teams.end(); }
  // unchecked team lookup by wheel position idx
  [[nodiscard]] const team &operator[](std::size_t idx) const noexcept { return _teams[idx]; }

  // bounds-checked team lookup by wheel position idx
  [[nodiscard]] const team &at(std::size_t idx) const {
    if (idx >= _teams.size())
      throw std::out_of_range("mode_team::at index out of range");
    return _teams[idx];
  }

  // contiguous view over all active teams ordered around the hue wheel
  [[nodiscard]] std::span<const team> teams() const noexcept { return _teams; }
  // number of active teams
  [[nodiscard]] std::size_t size() const noexcept { return _teams.size(); }
  // returns true if there are no active teams
  [[nodiscard]] bool empty() const noexcept { return _teams.empty(); }
  // minimum Oklab delta_e between players of the same team across all teams
  [[nodiscard]] float min_intra_delta_e() const noexcept { return _min_intra_delta_e; }
  // minimum Oklab delta_e between players of any two different teams
  [[nodiscard]] float min_inter_delta_e() const noexcept { return _min_inter_delta_e; }
  // minimum Oklab delta_e between players of hue-neighboring teams
  [[nodiscard]] float min_hue_neighbor_delta_e() const noexcept { return _min_hue_neighbor_delta_e; }
  // minimum Oklab delta_e across all selected players (min of intra and inter)
  [[nodiscard]] float min_delta_e() const noexcept { return _min_delta_e; }
  // total number of selected players across all teams
  [[nodiscard]] std::size_t player_count() const noexcept { return _player_count; }
  // returns true if every team received all requested player colors
  [[nodiscard]] bool complete() const noexcept { return _complete; }

  // returns the team assigned to index, or nullptr if inactive
  [[nodiscard]] const team *find(int index) const noexcept {
    for (const auto &t : _teams) {
      if (t.index == index)
        return &t;
    }
    return nullptr;
  }
};

} // namespace coloror

#endif // COLOROR_MODE_TEAM_
