// SPDX-FileCopyrightText: 2024-2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#ifndef COLOROR_SECTORS_
#define COLOROR_SECTORS_

#include <algorithm>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include "grid.h"

namespace coloror {

//////////////////////////////////////////////////////////// types and configuration

// configuration for circular hue sector partitioning
struct sectors_config {
  float max_fill_ratio{0.70f};       // max fraction of wheel occupied by sectors
  float oversample_ratio{3.0f};      // target sample multiplier before arc tightening
  float achromatic_threshold{0.04f}; // min_hue_neighbor_delta_e that enables one achromatic-axis sector (0 disables)

  bool operator==(const sectors_config &) const = default;
};

// per-slot input specifying requested sample count and optional pinned center hue
struct sector_spec {
  int count{};                // requested sample count
  std::optional<float> hue{}; // optional pinned center hue in turns [0, 1)

  constexpr sector_spec() = default;
  constexpr sector_spec(int c) noexcept : count(c) {}
  constexpr sector_spec(int c, float h) noexcept : count(c), hue(h) {}
  constexpr sector_spec(int c, std::optional<float> h) noexcept : count(c), hue(h) {}

  bool operator==(const sector_spec &) const = default;
};

// hue arc geometry shared by sector and team
struct hue_arc {
  int index{};            // original slot index from counts
  int count{};            // requested number of samples or players
  float hue_begin{};      // arc start angle in turns [0, 1)
  float hue_width{};      // arc width in turns [0, 1] (0 if achromatic)
  float hue_gap_next{};   // angular gap to next arc in turns
  bool achromatic{false}; // true if this arc uses the achromatic axis
  bool pinned{false};     // true if this arc used a pinned center hue

  // center hue of this arc in turns [0, 1)
  [[nodiscard]] float hue_center() const noexcept { return wrap_hue(hue_begin + 0.5f * hue_width); }

  // end hue of this arc in turns [0, 1)
  [[nodiscard]] float hue_end() const noexcept { return wrap_hue(hue_begin + hue_width); }

  bool operator==(const hue_arc &) const = default;
};

// single hue arc and its candidate samples from grid
struct sector : hue_arc {
  std::vector<sample> samples; // valid chromatic samples in arc, or in-gamut grays (valid false if chroma_min > 0)

  bool operator==(const sector &) const = default;
};

namespace detail {

// minimum Oklab delta_e between hue-adjacent circular entries (checks a 2-entry pair once)
template <std::ranges::random_access_range Range, typename SamplesFn>
  requires std::ranges::sized_range<Range> && std::invocable<SamplesFn &, const std::ranges::range_value_t<Range> &>
[[nodiscard]] inline float min_hue_neighbor_delta_e(const Range &items, SamplesFn &&samples_of) noexcept {
  const std::size_t n = items.size();
  if (n < 2)
    return 0.0f;
  const std::size_t pair_count = (n == 2) ? 1 : n;
  float min_de = std::numeric_limits<float>::infinity();
  for (std::size_t i = 0; i < pair_count; ++i) {
    const std::size_t j = (i + 1) % n;
    const auto a = std::span<const sample>{samples_of(items[i])};
    const auto b = std::span<const sample>{samples_of(items[j])};
    if (a.empty() || b.empty())
      continue;
    min_de = std::min(min_de, min_delta_e(a, b));
  }
  return std::isfinite(min_de) ? min_de : 0.0f;
}

} // namespace detail

//////////////////////////////////////////////////////////// sectors

// partitions the hue wheel into non-overlapping sectors with maximum neighbor separation
class sectors {

  //////////////////////////////////////////////////////////// state and helpers

private:
  static constexpr int ROTATION_STEPS = 36;   // wheel rotations tested when no sector is pinned
  static constexpr int BISECT_ITERS = 18;     // binary search steps for arc tightening
  static constexpr double DUP_HUE_EPS = 1e-6; // minimum angular separation between distinct pinned hues in turns

  // active slot index, requested count, and optional pinned hue
  struct sector_entry {
    int index{};        // original slot index from specs
    int count{};        // requested sample count
    double hue{0.0};    // wrapped pinned center hue in turns [0, 1) when pinned
    bool pinned{false}; // true if this entry has a pinned center hue
  };

  // candidate wheel layout for one rotation with its ranking metrics
  struct placement {
    double min_ratio{-1.0};               // worst candidate supply ratio capped at oversample_ratio (-1 if unset)
    double min_col_ratio{-1.0};           // worst distinct (a, b) column supply ratio capped at 1 (-1 if unset)
    double min_gap{-1.0};                 // smallest gap between adjacent arcs in turns (-1 if unset)
    std::size_t total_count{0};           // total candidate samples across all arcs
    std::vector<sector_entry> slot_entry; // entry assigned to each wheel slot
    std::vector<double> begin;            // unwrapped arc start per slot in turns
    std::vector<double> width;            // arc width per slot in turns
    std::vector<double> gap;              // gap to next slot per slot in turns
  };

  sectors_config _config{};
  std::vector<sector> _sectors;
  float _min_hue_gap{1.0f};
  float _min_hue_neighbor_delta_e{0.0f};
  std::size_t _sample_count{0};

  // sorts samples by OkLCh lightness, then chroma, then hue
  static void sort_samples_oklch(std::vector<sample> &samples) {
    std::ranges::sort(samples, [](const sample &a, const sample &b) {
      if (a.oklch.l != b.oklch.l)
        return a.oklch.l < b.oklch.l;
      if (a.oklch.c != b.oklch.c)
        return a.oklch.c < b.oklch.c;
      return a.oklch.h < b.oklch.h;
    });
  }

  // counts sorted hues matching hue_in_arc(h, begin, width) in O(log N)
  [[nodiscard]] static std::size_t count_arc(const std::vector<float> &sorted_hues, float begin, float width) noexcept {
    if (sorted_hues.empty() || width < 0.0f)
      return 0;
    if (width >= 1.0f)
      return sorted_hues.size();
    const float b = wrap_hue(begin);
    const double end = static_cast<double>(b) + static_cast<double>(width);
    const auto upper_d = [](auto first, auto last, double value) noexcept {
      return std::upper_bound(first, last, value,
                              [](double v, float h) noexcept { return v < static_cast<double>(h); });
    };
    const auto lo = std::lower_bound(sorted_hues.begin(), sorted_hues.end(), b);
    if (end < 1.0) {
      const auto hi = upper_d(lo, sorted_hues.end(), end);
      return static_cast<std::size_t>(hi - lo);
    }
    // split arcs wrapping past 1.0 into [b, 1.0) and [0.0, end - 1.0]
    const auto hi = upper_d(sorted_hues.begin(), lo, end - 1.0);
    return static_cast<std::size_t>((sorted_hues.end() - lo) + (hi - sorted_hues.begin()));
  }

  // tightens arc [begin, begin + width] symmetrically around its center while meeting sample and column targets
  static void tighten_arc(const std::vector<float> &sorted_hues, const std::vector<float> &sorted_col_hues, int count,
                          double oversample, double &begin, double &width) noexcept {
    const double raw_target = std::ceil(static_cast<double>(count) * oversample);
    const std::size_t target = raw_target >= static_cast<double>(sorted_hues.size()) + 1.0
                                   ? sorted_hues.size() + 1
                                   : static_cast<std::size_t>(std::max(1.0, raw_target));
    const double center = begin + 0.5 * width;
    const float full_b = detail::wrap_unit_f(begin);
    const float full_w = static_cast<float>(width);
    const std::size_t full_samples = count_arc(sorted_hues, full_b, full_w);
    if (full_samples >= target) {
      const std::size_t full_cols = count_arc(sorted_col_hues, full_b, full_w);
      const std::size_t col_target = std::min(static_cast<std::size_t>(count), full_cols);
      double lo = 0.0;
      double hi = width;
      for (int iter = 0; iter < BISECT_ITERS; ++iter) {
        const double mid = 0.5 * (lo + hi);
        const float b = detail::wrap_unit_f(center - 0.5 * mid);
        const float w = static_cast<float>(mid);
        if (count_arc(sorted_hues, b, w) >= target && count_arc(sorted_col_hues, b, w) >= col_target)
          hi = mid;
        else
          lo = mid;
      }
      width = hi;
      begin = center - 0.5 * hi;
    }
  }

  // lays out active entries around the wheel starting at rot and tightens arcs to sample and column targets
  [[nodiscard]] static placement evaluate_rotation(const std::vector<float> &sorted_hues,
                                                   const std::vector<float> &sorted_col_hues,
                                                   const std::vector<sector_entry> &active,
                                                   const std::vector<std::size_t> &entry_order, double total_requested,
                                                   double rot, double max_fill, double oversample) {
    const std::size_t n_sectors = active.size();
    const double sec_w = 1.0 / static_cast<double>(n_sectors);

    // rank uniform wheel slots by sample density so larger sectors get denser hue regions
    std::vector<std::size_t> caps(n_sectors);
    for (std::size_t s = 0; s < n_sectors; ++s) {
      caps[s] = count_arc(sorted_hues, detail::wrap_unit_f(rot + (static_cast<double>(s) - 0.5) * sec_w),
                          static_cast<float>(sec_w));
    }

    placement cur;
    cur.slot_entry.resize(n_sectors);
    cur.begin.resize(n_sectors);
    cur.width.resize(n_sectors);
    cur.gap.resize(n_sectors);

    std::vector<std::size_t> slots(n_sectors);
    for (std::size_t s = 0; s < n_sectors; ++s)
      slots[s] = s;
    std::ranges::sort(slots, [&](std::size_t lhs, std::size_t rhs) {
      if (caps[lhs] != caps[rhs])
        return caps[lhs] > caps[rhs];
      return lhs < rhs;
    });

    for (std::size_t k = 0; k < slots.size(); ++k)
      cur.slot_entry[slots[k]] = active[entry_order[k]];

    // distribute max_fill proportionally by requested count with equal initial gaps gap0, centering slot 0 at rot
    const double gap0 = (1.0 - max_fill) / static_cast<double>(n_sectors);
    const double w_prop0 = max_fill * (static_cast<double>(cur.slot_entry[0].count) / total_requested);
    double cursor = rot - 0.5 * w_prop0;
    for (std::size_t s = 0; s < n_sectors; ++s) {
      const double w_prop = max_fill * (static_cast<double>(cur.slot_entry[s].count) / total_requested);
      cur.begin[s] = cursor;
      cur.width[s] = w_prop;
      cursor += w_prop + gap0;
    }

    // tighten each oversized hue arc symmetrically around its center to widen neighbor gaps
    for (std::size_t s = 0; s < n_sectors; ++s)
      tighten_arc(sorted_hues, sorted_col_hues, cur.slot_entry[s].count, oversample, cur.begin[s], cur.width[s]);

    double min_ratio = oversample;
    double min_col_ratio = 1.0;
    double min_gap = 1.0;
    std::size_t total_count = 0;
    for (std::size_t s = 0; s < n_sectors; ++s) {
      const double next_begin = (s + 1 < n_sectors) ? cur.begin[s + 1] : (cur.begin[0] + 1.0);
      cur.gap[s] = std::max(0.0, next_begin - (cur.begin[s] + cur.width[s]));
      min_gap = std::min(min_gap, cur.gap[s]);
      const float b = detail::wrap_unit_f(cur.begin[s]);
      const float w = static_cast<float>(cur.width[s]);
      const std::size_t cnt = count_arc(sorted_hues, b, w);
      const std::size_t col_cnt = count_arc(sorted_col_hues, b, w);
      total_count += cnt;
      const double req = static_cast<double>(cur.slot_entry[s].count);
      min_ratio = std::min(min_ratio, std::min(oversample, static_cast<double>(cnt) / req));
      min_col_ratio = std::min(min_col_ratio, std::min(1.0, static_cast<double>(col_cnt) / req));
    }

    cur.min_ratio = min_ratio;
    cur.min_col_ratio = min_col_ratio;
    cur.min_gap = min_gap;
    cur.total_count = total_count;
    return cur;
  }

  // places pinned entries at fixed hues, splits gaps for unpinned entries, and tightens arcs symmetrically
  [[nodiscard]] static placement evaluate_pinned(const std::vector<float> &sorted_hues,
                                                 const std::vector<float> &sorted_col_hues,
                                                 const std::vector<sector_entry> &active, double total_requested,
                                                 double max_fill, double oversample) {
    std::vector<sector_entry> pinned_entries;
    std::vector<sector_entry> unpinned_entries;
    for (const auto &entry : active) {
      if (entry.pinned)
        pinned_entries.push_back(entry);
      else
        unpinned_entries.push_back(entry);
    }
    std::ranges::sort(pinned_entries, [](const sector_entry &lhs, const sector_entry &rhs) {
      if (lhs.hue != rhs.hue)
        return lhs.hue < rhs.hue;
      return lhs.index < rhs.index;
    });
    std::ranges::sort(unpinned_entries, [](const sector_entry &lhs, const sector_entry &rhs) {
      if (lhs.count != rhs.count)
        return lhs.count > rhs.count;
      return lhs.index < rhs.index;
    });

    const std::size_t n_pinned = pinned_entries.size();
    std::vector<double> gap_span(n_pinned);
    for (std::size_t g = 0; g < n_pinned; ++g) {
      gap_span[g] = (g + 1 < n_pinned) ? (pinned_entries[g + 1].hue - pinned_entries[g].hue)
                                       : (pinned_entries[0].hue + 1.0 - pinned_entries[n_pinned - 1].hue);
    }

    // greedily assign each unpinned slot to the gap yielding the widest center spacing
    std::vector<std::size_t> alloc(n_pinned, 0);
    for (std::size_t u = 0; u < unpinned_entries.size(); ++u) {
      std::size_t best_g = 0;
      double best_space = gap_span[0] / static_cast<double>(alloc[0] + 1);
      for (std::size_t g = 1; g < n_pinned; ++g) {
        const double space = gap_span[g] / static_cast<double>(alloc[g] + 1);
        if (space > best_space) {
          best_space = space;
          best_g = g;
        }
      }
      ++alloc[best_g];
    }

    const std::size_t n_sectors = active.size();
    placement cur;
    cur.slot_entry.resize(n_sectors);
    cur.begin.resize(n_sectors);
    cur.width.resize(n_sectors);
    cur.gap.resize(n_sectors);

    std::vector<double> centers;
    centers.reserve(n_sectors);
    std::vector<std::size_t> unpinned_slots;
    unpinned_slots.reserve(unpinned_entries.size());

    for (std::size_t g = 0; g < n_pinned; ++g) {
      const std::size_t p_slot = centers.size();
      centers.push_back(pinned_entries[g].hue);
      cur.slot_entry[p_slot] = pinned_entries[g];
      for (std::size_t m = 1; m <= alloc[g]; ++m) {
        unpinned_slots.push_back(centers.size());
        centers.push_back(pinned_entries[g].hue +
                          gap_span[g] * (static_cast<double>(m) / static_cast<double>(alloc[g] + 1)));
      }
    }

    std::vector<double> dist_prev(n_sectors, 1.0);
    std::vector<double> dist_next(n_sectors, 1.0);
    if (n_sectors > 1) {
      for (std::size_t s = 0; s < n_sectors; ++s) {
        dist_prev[s] = (s > 0) ? (centers[s] - centers[s - 1]) : (centers[0] + 1.0 - centers[n_sectors - 1]);
        dist_next[s] =
            (s + 1 < n_sectors) ? (centers[s + 1] - centers[s]) : (centers[0] + 1.0 - centers[n_sectors - 1]);
      }
    }

    // assign larger unpinned entries to open slots with higher Voronoi sample density
    std::vector<std::size_t> caps(n_sectors, 0);
    for (std::size_t s : unpinned_slots) {
      caps[s] = count_arc(sorted_hues, detail::wrap_unit_f(centers[s] - 0.5 * dist_prev[s]),
                          static_cast<float>(0.5 * (dist_prev[s] + dist_next[s])));
    }
    std::ranges::sort(unpinned_slots, [&](std::size_t lhs, std::size_t rhs) {
      if (caps[lhs] != caps[rhs])
        return caps[lhs] > caps[rhs];
      return lhs < rhs;
    });
    for (std::size_t k = 0; k < unpinned_slots.size(); ++k)
      cur.slot_entry[unpinned_slots[k]] = unpinned_entries[k];

    for (std::size_t s = 0; s < n_sectors; ++s) {
      const double w_prop = max_fill * (static_cast<double>(cur.slot_entry[s].count) / total_requested);
      const double w_max = max_fill * std::min(dist_prev[s], dist_next[s]);
      cur.width[s] = std::min(w_prop, w_max);
      cur.begin[s] = centers[s] - 0.5 * cur.width[s];
      tighten_arc(sorted_hues, sorted_col_hues, cur.slot_entry[s].count, oversample, cur.begin[s], cur.width[s]);
    }

    double min_ratio = oversample;
    double min_col_ratio = 1.0;
    double min_gap = 1.0;
    std::size_t total_count = 0;
    for (std::size_t s = 0; s < n_sectors; ++s) {
      const double next_begin = (s + 1 < n_sectors) ? cur.begin[s + 1] : (cur.begin[0] + 1.0);
      cur.gap[s] = std::max(0.0, next_begin - (cur.begin[s] + cur.width[s]));
      min_gap = std::min(min_gap, cur.gap[s]);
      const float b = detail::wrap_unit_f(cur.begin[s]);
      const float w = static_cast<float>(cur.width[s]);
      const std::size_t cnt = count_arc(sorted_hues, b, w);
      const std::size_t col_cnt = count_arc(sorted_col_hues, b, w);
      total_count += cnt;
      const double req = static_cast<double>(cur.slot_entry[s].count);
      min_ratio = std::min(min_ratio, std::min(oversample, static_cast<double>(cnt) / req));
      min_col_ratio = std::min(min_col_ratio, std::min(1.0, static_cast<double>(col_cnt) / req));
    }

    cur.min_ratio = min_ratio;
    cur.min_col_ratio = min_col_ratio;
    cur.min_gap = min_gap;
    cur.total_count = total_count;
    return cur;
  }

  // throws std::invalid_argument if cfg is invalid or specs contains negatives, non-finite hues, or duplicate pins
  static void validate_config(const sectors_config &cfg, std::span<const sector_spec> specs) {
    if (!std::isfinite(cfg.max_fill_ratio) || !std::isfinite(cfg.oversample_ratio) ||
        !std::isfinite(cfg.achromatic_threshold))
      throw std::invalid_argument("sectors_config contains non-finite value");
    if (cfg.max_fill_ratio <= 0.0f || cfg.max_fill_ratio > 1.0f)
      throw std::invalid_argument("sectors_config max_fill_ratio must be in (0, 1]");
    if (cfg.oversample_ratio < 1.0f)
      throw std::invalid_argument("sectors_config oversample_ratio must be >= 1");
    if (cfg.achromatic_threshold < 0.0f)
      throw std::invalid_argument("sectors_config achromatic_threshold must be non-negative");
    if (specs.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
      throw std::invalid_argument("sectors specs exceeds index limit");
    std::vector<double> pinned_hues;
    for (const auto &spec : specs) {
      if (spec.count < 0)
        throw std::invalid_argument("sectors counts cannot contain negative values");
      if (spec.hue.has_value()) {
        if (!std::isfinite(*spec.hue))
          throw std::invalid_argument("sectors pinned hue must be finite");
        if (spec.count > 0)
          pinned_hues.push_back(detail::wrap_unit(*spec.hue));
      }
    }
    if (pinned_hues.size() >= 2) {
      std::ranges::sort(pinned_hues);
      for (std::size_t i = 0; i < pinned_hues.size(); ++i) {
        const double gap = (i + 1 < pinned_hues.size()) ? (pinned_hues[i + 1] - pinned_hues[i])
                                                        : (pinned_hues.front() + 1.0 - pinned_hues.back());
        if (gap <= DUP_HUE_EPS)
          throw std::invalid_argument("sectors pinned hues must be distinct");
      }
    }
  }

  // rebuilds _sectors from the best-ranked rotation and assigns each chromatic sample to at most one arc
  void partition_chromatic(const std::vector<sample> &chromatic, const std::vector<float> &sorted_hues,
                           const std::vector<float> &sorted_col_hues, const std::vector<sector_entry> &entries) {
    _sectors.clear();
    _min_hue_gap = 1.0f;
    _min_hue_neighbor_delta_e = 0.0f;
    _sample_count = 0;
    if (entries.empty())
      return;

    const bool any_pinned = std::ranges::any_of(entries, [](const sector_entry &e) { return e.pinned; });
    if (entries.size() == 1 && !any_pinned) {
      std::vector<sample> full = chromatic;
      sort_samples_oklch(full);
      _min_hue_gap = 0.0f;
      _sample_count = full.size();
      _sectors.push_back({{entries[0].index, entries[0].count, 0.0f, 1.0f, 0.0f, false, false}, std::move(full)});
      return;
    }

    const std::size_t n_sectors = entries.size();
    double total_requested = 0.0;
    for (const auto &entry : entries)
      total_requested += static_cast<double>(entry.count);

    placement best;
    const double max_fill = static_cast<double>(_config.max_fill_ratio);
    const double oversample = static_cast<double>(_config.oversample_ratio);

    if (any_pinned) {
      best = evaluate_pinned(sorted_hues, sorted_col_hues, entries, total_requested, max_fill, oversample);
    } else {
      std::vector<std::size_t> entry_order(n_sectors);
      for (std::size_t i = 0; i < n_sectors; ++i)
        entry_order[i] = i;
      std::ranges::sort(entry_order, [&](std::size_t lhs, std::size_t rhs) {
        if (entries[lhs].count != entries[rhs].count)
          return entries[lhs].count > entries[rhs].count;
        return entries[lhs].index < entries[rhs].index;
      });

      constexpr double TIE_EPS = 1e-9; // supply ratio and hue gap tie margin

      for (int r = 0; r < ROTATION_STEPS; ++r) {
        const double rot = static_cast<double>(r) / static_cast<double>(ROTATION_STEPS);
        placement cur = evaluate_rotation(sorted_hues, sorted_col_hues, entries, entry_order, total_requested, rot,
                                          max_fill, oversample);
        // rank rotations lexicographically by sample supply, distinct (a, b) column supply, smallest gap, total
        // samples
        const bool better =
            best.min_ratio < 0.0 || cur.min_ratio > best.min_ratio + TIE_EPS ||
            (std::abs(cur.min_ratio - best.min_ratio) <= TIE_EPS &&
             (cur.min_col_ratio > best.min_col_ratio + TIE_EPS ||
              (std::abs(cur.min_col_ratio - best.min_col_ratio) <= TIE_EPS &&
               (cur.min_gap > best.min_gap + TIE_EPS ||
                (std::abs(cur.min_gap - best.min_gap) <= TIE_EPS && cur.total_count > best.total_count)))));
        if (better)
          best = std::move(cur);
      }
    }

    _sectors.resize(n_sectors);
    // track assigned samples so boundary hues cannot belong to two sectors when max_fill_ratio == 1
    std::vector<std::uint8_t> assigned(chromatic.size(), 0);
    float min_gap_f = 1.0f;

    for (std::size_t s = 0; s < n_sectors; ++s) {
      auto &sec = _sectors[s];
      sec.index = best.slot_entry[s].index;
      sec.count = best.slot_entry[s].count;
      sec.hue_begin = detail::wrap_unit_f(best.begin[s]);
      sec.hue_width = static_cast<float>(best.width[s]);
      sec.hue_gap_next = static_cast<float>(best.gap[s]);
      sec.achromatic = false;
      sec.pinned = best.slot_entry[s].pinned;
      min_gap_f = std::min(min_gap_f, sec.hue_gap_next);

      for (std::size_t i = 0; i < chromatic.size(); ++i) {
        if (!assigned[i] && hue_in_arc(chromatic[i].oklch.h, sec.hue_begin, sec.hue_width)) {
          assigned[i] = 1;
          sec.samples.push_back(chromatic[i]);
        }
      }
      sort_samples_oklch(sec.samples);
      _sample_count += sec.samples.size();
    }
    _min_hue_gap = min_gap_f;
    _min_hue_neighbor_delta_e = detail::min_hue_neighbor_delta_e(
        _sectors, [](const sector &sec) noexcept -> const auto & { return sec.samples; });
  }

  // validates specs and populates _sectors from grid samples
  void build(const grid &g, std::span<const sector_spec> specs) {
    validate_config(_config, specs);

    std::vector<sector_entry> active;
    for (std::size_t i = 0; i < specs.size(); ++i) {
      if (specs[i].count > 0) {
        const bool is_pinned = specs[i].hue.has_value();
        const double hue = is_pinned ? detail::wrap_unit(*specs[i].hue) : 0.0;
        active.push_back({static_cast<int>(i), specs[i].count, hue, is_pinned});
      }
    }
    if (active.empty())
      return;

    const std::size_t a_sz = static_cast<std::size_t>(g.a_size());
    const std::size_t b_sz = static_cast<std::size_t>(g.b_size());
    std::vector<std::uint8_t> seen_col(a_sz * b_sz, 0);
    std::vector<sample> chromatic;
    std::vector<float> sorted_col_hues;
    for (const auto &s : g.samples()) {
      if (s.valid && s.oklch.c >= ACHROMATIC_EPSILON) {
        chromatic.push_back(s);
        const std::size_t col_idx = static_cast<std::size_t>(s.coord.b) * a_sz + static_cast<std::size_t>(s.coord.a);
        if (!seen_col[col_idx]) {
          seen_col[col_idx] = 1;
          sorted_col_hues.push_back(s.oklch.h);
        }
      }
    }
    std::ranges::sort(chromatic, [](const sample &a, const sample &b) { return a.oklch.h < b.oklch.h; });
    std::ranges::sort(sorted_col_hues);

    std::vector<float> sorted_hues;
    sorted_hues.reserve(chromatic.size());
    for (const auto &s : chromatic)
      sorted_hues.push_back(s.oklch.h);

    partition_chromatic(chromatic, sorted_hues, sorted_col_hues, active);

    if (_config.achromatic_threshold > 0.0f && active.size() >= 2 &&
        _min_hue_neighbor_delta_e < _config.achromatic_threshold) {
      const float quant_limit = g.config().quant_delta_e_limit();
      const bool quant_disabled = g.config().max_quant_ratio <= 0.0f;
      std::vector<sample> gray_samples;
      for (const auto &s : g.samples()) {
        if (s.in_srgb_gamut && s.oklch.c < ACHROMATIC_EPSILON && (quant_disabled || s.quant_delta_e <= quant_limit))
          gray_samples.push_back(s);
      }
      // keep slot 0 and pinned sectors chromatic; among the rest pick smallest count, tie-breaking by highest index
      std::size_t gray_pos = active.size();
      for (std::size_t i = 1; i < active.size(); ++i) {
        if (active[i].pinned)
          continue;
        if (gray_pos == active.size() || active[i].count < active[gray_pos].count ||
            (active[i].count == active[gray_pos].count && active[i].index > active[gray_pos].index))
          gray_pos = i;
      }
      if (gray_pos < active.size() && static_cast<std::size_t>(active[gray_pos].count) <= gray_samples.size()) {
        const sector_entry gray_entry = active[gray_pos];
        std::vector<sector_entry> chrom_entries;
        chrom_entries.reserve(active.size() - 1);
        for (std::size_t i = 0; i < active.size(); ++i) {
          if (i != gray_pos)
            chrom_entries.push_back(active[i]);
        }
        partition_chromatic(chromatic, sorted_hues, sorted_col_hues, chrom_entries);
        sort_samples_oklch(gray_samples);
        _sample_count += gray_samples.size();
        _sectors.push_back(
            {{gray_entry.index, gray_entry.count, 0.0f, 0.0f, 0.0f, true, false}, std::move(gray_samples)});
      }
    }
  }

  //////////////////////////////////////////////////////////// construction

public:
  // partitions valid chromatic samples of grid across active sector specs ordered around the hue wheel
  explicit sectors(const grid &g, std::span<const sector_spec> specs, const sectors_config &cfg = {}) : _config(cfg) {
    build(g, specs);
  }

  // partitions valid chromatic samples across a braced sector spec or count list
  explicit sectors(const grid &g, std::initializer_list<sector_spec> specs, const sectors_config &cfg = {})
      : sectors(g, std::span<const sector_spec>{specs.begin(), specs.size()}, cfg) {}

  // partitions valid chromatic samples of grid across active counts ordered around the hue wheel
  explicit sectors(const grid &g, std::span<const int> counts, const sectors_config &cfg = {}) : _config(cfg) {
    std::vector<sector_spec> specs;
    specs.reserve(counts.size());
    for (int count : counts)
      specs.emplace_back(count);
    build(g, specs);
  }

  //////////////////////////////////////////////////////////// accessors

  // returns configuration used to partition this wheel
  [[nodiscard]] const sectors_config &config() const noexcept { return _config; }
  // iterator to first active sector ordered around the hue wheel
  [[nodiscard]] auto begin() const noexcept { return _sectors.begin(); }
  // iterator past last active sector
  [[nodiscard]] auto end() const noexcept { return _sectors.end(); }
  // unchecked sector lookup by wheel position idx
  [[nodiscard]] const sector &operator[](std::size_t idx) const noexcept { return _sectors[idx]; }

  // bounds-checked sector lookup by wheel position idx
  [[nodiscard]] const sector &at(std::size_t idx) const {
    if (idx >= _sectors.size())
      throw std::out_of_range("sectors::at index out of range");
    return _sectors[idx];
  }
  // number of active sectors on the wheel
  [[nodiscard]] std::size_t size() const noexcept { return _sectors.size(); }
  // returns true if there are no active sectors
  [[nodiscard]] bool empty() const noexcept { return _sectors.empty(); }
  // smallest angular gap in turns between adjacent sectors
  [[nodiscard]] float min_hue_gap() const noexcept { return _min_hue_gap; }
  // minimum Oklab delta_e between candidate pools of hue-neighboring sectors
  [[nodiscard]] float min_hue_neighbor_delta_e() const noexcept { return _min_hue_neighbor_delta_e; }
  // total number of candidate samples assigned across all sectors
  [[nodiscard]] std::size_t sample_count() const noexcept { return _sample_count; }

  // returns the sector assigned to index, or nullptr if inactive
  [[nodiscard]] const sector *find(int index) const noexcept {
    for (const auto &sec : _sectors) {
      if (sec.index == index)
        return &sec;
    }
    return nullptr;
  }
};

} // namespace coloror

#endif // COLOROR_SECTORS_
