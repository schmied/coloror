// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

#include "demo.h"

namespace demo {
namespace {

//////////////////////////////////////////////////////////// types and state

constexpr int GAME_BG_RES = 96;            // background texture resolution for strategy map
constexpr float UNIT_MARGIN = 0.03f;       // normalized map border margin for unit positions
constexpr float UNIT_SIZE_MIN = 4.0f;      // minimum configurable unit circle diameter in pixels
constexpr float UNIT_SIZE_MAX = 40.0f;     // maximum configurable unit circle diameter in pixels
constexpr float FEEDBACK_DURATION = 0.75f; // total visibility duration of hit/miss map overlay in seconds
constexpr float FEEDBACK_HOLD = 0.30f;     // full-opacity hold duration before fade-out in seconds

// active palette mode displayed in the game tab
enum class game_mode { team, ffa };

// procedural map background style in the game tab
enum class game_background { dark, light, terrain, checker, noise };

// spatial probability distribution of simulated units in the game tab
enum class game_distribution { bases, frontline, hotspots, territories, lanes, scattered };

// circle border mode for units in the game tab
enum class game_outline { none, dark, light };

// configuration for the strategy game map simulation
struct game_config {
  game_background background{game_background::terrain};     // procedural map background pattern
  game_distribution distribution{game_distribution::bases}; // spatial unit probability distribution
  game_outline outline{game_outline::none};                 // optional 1 px ring around units
  int units_per_player{6};                                  // number of spawned circles per player
  float size_min{12.0f};                                    // minimum unit circle diameter in pixels
  float size_max{24.0f};                                    // maximum unit circle diameter in pixels
  float spread{0.11f};                                      // local cluster or corridor spread in map units
  float reach{0.35f};                                       // fraction of units reaching out beyond home
  float team_spread{0.10f};                                 // player base spread around team hub in team mode
  int seed{1};                                              // deterministic layout and terrain seed

  bool operator==(const game_config &) const = default;
};

// snapshot of all configuration affecting the game tab for automatic stats reset
struct game_config_snapshot {
  game_mode mode{game_mode::team}; // active game mode
  game_config cfg{};               // active strategy map simulation settings
  std::uint64_t grid_rev{0};       // upstream grid revision
  std::uint64_t palette_rev{0};    // active mode palette revision
  bool animate{true};              // global animation toggle
  float animation_period{6.0f};    // global animation cycle duration in seconds
  float bg_lightness{0.0f};        // global UI theme background lightness

  bool operator==(const game_config_snapshot &) const = default;
};

// session recognition statistics reset automatically whenever any configuration changes
struct game_stats {
  int hits{0};                 // total correct picks
  int misses{0};               // total wrong picks
  int hit_streak{0};           // current consecutive correct picks
  int longest_hit_streak{0};   // longest consecutive correct picks
  int miss_streak{0};          // current consecutive wrong picks
  int longest_miss_streak{0};  // longest consecutive wrong picks
  float last_pick_time{0.0f};  // elapsed seconds for the most recent pick
  float total_pick_time{0.0f}; // accumulated seconds across all picks
  float best_hit_time{0.0f};   // fastest correct pick time in seconds

  // total picks recorded in the current session
  [[nodiscard]] int picks() const noexcept { return hits + misses; }

  // fraction of correct picks in [0, 1]
  [[nodiscard]] float hit_ratio() const noexcept {
    const int n = picks();
    return n > 0 ? static_cast<float>(hits) / static_cast<float>(n) : 0.0f;
  }

  // fraction of wrong picks in [0, 1]
  [[nodiscard]] float miss_ratio() const noexcept {
    const int n = picks();
    return n > 0 ? static_cast<float>(misses) / static_cast<float>(n) : 0.0f;
  }

  // average elapsed seconds per pick
  [[nodiscard]] float avg_pick_time() const noexcept {
    const int n = picks();
    return n > 0 ? total_pick_time / static_cast<float>(n) : 0.0f;
  }
};

// 2D normalized map position
struct map_point {
  float x{0.5f}; // normalized horizontal coordinate in [0, 1]
  float y{0.5f}; // normalized vertical coordinate in [0, 1]
};

// precomputed spatial anchors and palette metadata for one spawned player
struct game_player {
  int team_index{-1};                      // source team index or -1 in ffa mode
  int player_index{0};                     // source player index
  map_point base{};                        // normalized player base position
  map_point team_hub{};                    // normalized team hub position (equals base in ffa)
  map_point nearest_rival{};               // closest non-teammate base for border raids
  bool has_rival{false};                   // true if at least one rival exists
  std::array<map_point, 3> lane_targets{}; // lane destinations connecting base to rivals and center
  int lane_count{0};                       // number of active lane targets in [1, 3]
  bool achromatic{false};                  // true if sample came from an achromatic team
  coloror::sample sample{};                // backing grid sample for tooltip and copy menu
};

// single animated unit circle rendered on the game map
struct game_unit {
  float x{};             // normalized horizontal map position in [0, 1]
  float y{};             // normalized vertical map position in [0, 1]
  float tx{};            // normalized waypoint target x coordinate
  float ty{};            // normalized waypoint target y coordinate
  float speed{0.25f};    // travel speed in normalized map units per animation period
  float pause{0.0f};     // remaining dwell time at waypoint in animation periods
  float diameter{16.0f}; // rendered circle diameter in pixels
  int owner{0};          // index into game_tab_state::players
  int lane{0};           // assigned lane index for lanes distribution
};

// persistent local state and caches owned by the game tab
struct game_tab_state {
  game_mode mode{game_mode::team};                          // active game mode (team or ffa)
  game_config cfg{};                                        // active strategy map simulation settings
  std::uint64_t cached_mode_team_rev{0};                    // mode_team revision matching spawned units
  std::uint64_t cached_mode_ffa_rev{0};                     // mode_ffa revision matching spawned units
  bool bg_dirty{true};                                      // rebuilds background map texture when true
  bool units_dirty{true};                                   // respawns game units when true
  std::array<ImU32, GAME_BG_RES * GAME_BG_RES> bg_pixels{}; // cached game background pixels
  std::vector<game_player> players;                         // active players and precomputed map anchors
  std::vector<map_point> hotspots;                          // shared capture points for hotspots distribution
  std::vector<game_unit> units;                             // active unit circles rendered on the map
  bool multi_team{false};                                   // true when team mode has more than one active team
  int target_unit{-1};                                      // index into units of marked target circle, or -1
  int last_pick{-1};                                        // last picked team or player index, or -1
  int last_actual{-1};                                      // actual team or player index of last pick, or -1
  std::uint32_t target_rng{1u};                             // PRNG state for selecting random target units
  std::uint32_t move_rng{1u};                               // PRNG state for resampling wandering waypoints
  game_config_snapshot snapshot{};                          // last observed configuration for stats reset
  bool has_snapshot{false};                                 // true once initial configuration snapshot is recorded
  game_stats stats{};                                       // active session recognition statistics
  float pick_elapsed{0.0f};                                 // elapsed seconds on the current target unit
  bool feedback_hit{false};                                 // true if last center map overlay was a hit
  float feedback_timer{0.0f};                               // remaining visibility time for center map overlay

  // returns true when target_unit indexes an active unit
  [[nodiscard]] bool has_target() const noexcept {
    return target_unit >= 0 && target_unit < static_cast<int>(units.size());
  }
};

// builds a snapshot of all configuration that affects the game tab
[[nodiscard]] game_config_snapshot make_config_snapshot(const demo_state &state, const game_tab_state &st) noexcept {
  return {
      st.mode,
      st.cfg,
      state.grid_rev,
      (st.mode == game_mode::team) ? state.mode_team_rev : state.mode_ffa_rev,
      state.app_cfg.animate,
      state.app_cfg.animation_period,
      s::gui::current_theme().bg_l,
  };
}

// clears session recognition statistics, pick timer, and feedback overlay
void reset_game_stats(game_tab_state &st) noexcept {
  st.stats = game_stats{};
  st.last_pick = -1;
  st.last_actual = -1;
  st.pick_elapsed = 0.0f;
  st.feedback_timer = 0.0f;
}

// resets session statistics whenever any game, palette, animation, or theme setting changes
void sync_game_stats(const demo_state &state, game_tab_state &st) noexcept {
  const game_config_snapshot snap = make_config_snapshot(state, st);
  if (!st.has_snapshot || snap != st.snapshot) {
    st.snapshot = snap;
    st.has_snapshot = true;
    reset_game_stats(st);
  }
}

//////////////////////////////////////////////////////////// random and geometry

// advances the 32-bit xorshift PRNG state and returns the new value
[[nodiscard]] std::uint32_t xorshift32(std::uint32_t &rng) noexcept {
  rng ^= rng << 13;
  rng ^= rng >> 17;
  rng ^= rng << 5;
  return rng;
}

// returns a uniform random float in [0, 1) from 24 PRNG bits
[[nodiscard]] float rand_unit(std::uint32_t &rng) noexcept {
  return static_cast<float>(xorshift32(rng) & 0xFFFFFFu) / static_cast<float>(0x1000000u);
}

// samples a standard 2D normal pair using the Box-Muller transform
[[nodiscard]] map_point rand_gauss2(std::uint32_t &rng) noexcept {
  const float u1 = std::max(1e-6f, rand_unit(rng));
  const float u2 = rand_unit(rng);
  const float r = std::sqrt(-2.0f * std::log(u1));
  const float a = TWO_PI * u2;
  return {r * std::cos(a), r * std::sin(a)};
}

// returns squared euclidean distance between two map points
[[nodiscard]] float dist_sq(map_point a, map_point b) noexcept {
  const float dx = a.x - b.x;
  const float dy = a.y - b.y;
  return dx * dx + dy * dy;
}

// reflects a normalized coordinate once across the map margin to avoid border piling
[[nodiscard]] float fold_coord(float v) noexcept {
  constexpr float lo = UNIT_MARGIN;        // lower normalized map bound
  constexpr float hi = 1.0f - UNIT_MARGIN; // upper normalized map bound
  if (v < lo)
    v = lo + (lo - v);
  if (v > hi)
    v = hi - (v - hi);
  return std::clamp(v, lo, hi);
}

// folds both coordinates of a map point into the playable map margin
[[nodiscard]] map_point fold_point(float x, float y) noexcept { return {fold_coord(x), fold_coord(y)}; }

// adds isotropic Gaussian jitter with standard deviation sigma and folds back inside map margins
[[nodiscard]] map_point jitter_point(map_point center, float sigma, std::uint32_t &rng) noexcept {
  const auto g = rand_gauss2(rng);
  return fold_point(center.x + g.x * sigma, center.y + g.y * sigma);
}

// places count well-separated map hubs using a jittered ring or Mitchell's best-candidate sampling
[[nodiscard]] std::vector<map_point> place_hubs(int count, bool outer_ring, std::uint32_t &rng) {
  std::vector<map_point> pts;
  if (count <= 0)
    return pts;
  pts.reserve(static_cast<std::size_t>(count));
  if (count == 1) {
    pts.push_back({0.5f, 0.5f});
    return pts;
  }

  if (outer_ring || count <= 6) {
    const float base_ang = TWO_PI * rand_unit(rng);
    const int ring_n = (outer_ring && count > 12) ? (count + 1) / 2 : count;
    const float ang_step = TWO_PI / static_cast<float>(ring_n);
    for (int i = 0; i < count; ++i) {
      const bool inner = outer_ring && count > 12 && (i >= ring_n);
      const int idx = inner ? (i - ring_n) : i;
      const int seg_n = inner ? (count - ring_n) : ring_n;
      const float step = TWO_PI / static_cast<float>(std::max(1, seg_n));
      const float phase = inner ? (0.5f * ang_step) : 0.0f;
      const float ang = base_ang + phase + step * static_cast<float>(idx) + 0.12f * step * (rand_unit(rng) - 0.5f);
      const float base_r = outer_ring ? (inner ? 0.28f : 0.38f) : 0.30f;
      const float rad = base_r + 0.05f * (rand_unit(rng) - 0.5f);
      pts.push_back(
          {std::clamp(0.5f + rad * std::cos(ang), 0.10f, 0.90f), std::clamp(0.5f + rad * std::sin(ang), 0.10f, 0.90f)});
    }
    // Fisher-Yates shuffle so reseeding varies spatial adjacency between hubs
    for (int i = count - 1; i > 0; --i) {
      const int j = static_cast<int>(xorshift32(rng) % static_cast<std::uint32_t>(i + 1));
      std::swap(pts[static_cast<std::size_t>(i)], pts[static_cast<std::size_t>(j)]);
    }
    return pts;
  }

  constexpr int candidates = 24; // Mitchell best-candidate trials per placed hub
  for (int i = 0; i < count; ++i) {
    map_point best{0.12f + 0.76f * rand_unit(rng), 0.12f + 0.76f * rand_unit(rng)};
    float best_d2 = -1.0f;
    for (int c = 0; c < candidates; ++c) {
      const map_point cand{0.12f + 0.76f * rand_unit(rng), 0.12f + 0.76f * rand_unit(rng)};
      float min_d2 = 2.0f;
      for (const auto &ex : pts)
        min_d2 = std::min(min_d2, dist_sq(cand, ex));
      if (min_d2 > best_d2) {
        best_d2 = min_d2;
        best = cand;
      }
    }
    pts.push_back(best);
  }
  return pts;
}

// hashes integer lattice point (x, y) with seed to a value in [0, 1]
[[nodiscard]] float hash2i(int x, int y, std::uint32_t seed) noexcept {
  std::uint32_t h = seed ^ (static_cast<std::uint32_t>(x) * 374761393u) ^ (static_cast<std::uint32_t>(y) * 668265263u);
  h = (h ^ (h >> 13)) * 1274126177u;
  return static_cast<float>((h ^ (h >> 16)) & 0xFFFFu) / 65535.0f;
}

// value noise with a smoothstep fade over continuous coordinates
[[nodiscard]] float value_noise_2d(float x, float y, std::uint32_t seed) noexcept {
  const float fx = std::floor(x);
  const float fy = std::floor(y);
  const int ix = static_cast<int>(fx);
  const int iy = static_cast<int>(fy);
  const float tx = x - fx;
  const float ty = y - fy;
  const float sx = tx * tx * (3.0f - 2.0f * tx);
  const float sy = ty * ty * (3.0f - 2.0f * ty);
  const float n00 = hash2i(ix, iy, seed);
  const float n10 = hash2i(ix + 1, iy, seed);
  const float n01 = hash2i(ix, iy + 1, seed);
  const float n11 = hash2i(ix + 1, iy + 1, seed);
  const float nx0 = n00 + sx * (n10 - n00);
  const float nx1 = n01 + sx * (n11 - n01);
  return nx0 + sy * (nx1 - nx0);
}

//////////////////////////////////////////////////////////// simulation

// returns true if two player entries are rivals under the active game mode
[[nodiscard]] bool rivals(const game_player &a, const game_player &b, bool team_mode, bool multi_team) noexcept {
  if (team_mode && multi_team)
    return a.team_index != b.team_index;
  return (a.team_index != b.team_index) || (a.player_index != b.player_index);
}

// samples a normalized map position for owner from the active spatial probability distribution
[[nodiscard]] map_point sample_unit_pos(const game_tab_state &st, int owner, int lane_slot,
                                        std::uint32_t &rng) noexcept {
  if (owner < 0 || owner >= static_cast<int>(st.players.size()))
    return {0.5f, 0.5f};

  const auto &p = st.players[static_cast<std::size_t>(owner)];
  const float spread = std::clamp(st.cfg.spread, 0.02f, 0.30f);
  const float reach = std::clamp(st.cfg.reach, 0.0f, 1.0f);
  const bool team_mode = (st.mode == game_mode::team);

  switch (st.cfg.distribution) {
  case game_distribution::scattered:
    return {UNIT_MARGIN + (1.0f - 2.0f * UNIT_MARGIN) * rand_unit(rng),
            UNIT_MARGIN + (1.0f - 2.0f * UNIT_MARGIN) * rand_unit(rng)};

  case game_distribution::bases: {
    if (rand_unit(rng) >= reach)
      return jitter_point(p.base, spread, rng);
    // reaching out pushes partway toward a rival base or the map interior
    map_point dest{0.5f, 0.5f};
    bool toward_rival = false;
    if (p.has_rival && rand_unit(rng) < 0.65f) {
      const int n = static_cast<int>(st.players.size());
      for (int attempt = 0; attempt < 8; ++attempt) {
        const int idx = static_cast<int>(xorshift32(rng) % static_cast<std::uint32_t>(n));
        if (idx == owner)
          continue;
        const auto &other = st.players[static_cast<std::size_t>(idx)];
        if (!rivals(p, other, team_mode, st.multi_team))
          continue;
        dest = other.base;
        toward_rival = true;
        break;
      }
      if (!toward_rival) {
        dest = p.nearest_rival;
        toward_rival = true;
      }
    }
    const float t = toward_rival ? (0.25f + 0.65f * rand_unit(rng)) : (0.30f + 0.60f * rand_unit(rng));
    const float ax = p.base.x + t * (dest.x - p.base.x);
    const float ay = p.base.y + t * (dest.y - p.base.y);
    const float reach_sigma = toward_rival ? std::max(0.06f, spread) : std::max(0.08f, 1.5f * spread);
    return jitter_point({ax, ay}, reach_sigma, rng);
  }

  case game_distribution::frontline: {
    if (rand_unit(rng) >= reach)
      return jitter_point(p.base, 0.85f * spread, rng);
    // blend team hub and player base so teammates advance together while keeping slight flank offsets
    const float sx = 0.65f * p.team_hub.x + 0.35f * p.base.x;
    const float sy = 0.65f * p.team_hub.y + 0.35f * p.base.y;
    const float dx = 0.5f - sx;
    const float dy = 0.5f - sy;
    const float len = std::hypot(dx, dy);
    float fx = 1.0f;
    float fy = 0.0f;
    if (len >= 1e-4f) {
      fx = dx / len;
      fy = dy / len;
    } else {
      const float ang = TWO_PI * rand_unit(rng);
      fx = std::cos(ang);
      fy = std::sin(ang);
    }
    const float px = -fy;
    const float py = fx;
    const float t = 0.65f + 0.35f * rand_unit(rng);
    const float lat = (rand_unit(rng) - 0.5f) * 0.32f;
    const float ax = sx + t * dx + lat * px;
    const float ay = sy + t * dy + lat * py;
    return jitter_point({ax, ay}, 0.70f * spread, rng);
  }

  case game_distribution::hotspots: {
    if (st.hotspots.empty() || rand_unit(rng) >= reach)
      return jitter_point(p.base, 0.85f * spread, rng);
    // weight objectives by inverse distance so players primarily contest nearby hotspots
    float total_w = 0.0f;
    std::array<float, 8> weights{};
    const std::size_t hs_n = std::min(st.hotspots.size(), weights.size());
    for (std::size_t i = 0; i < hs_n; ++i) {
      const float d = std::sqrt(dist_sq(p.base, st.hotspots[i]));
      weights[i] = 1.0f / (d + 0.15f);
      total_w += weights[i];
    }
    float pick = rand_unit(rng) * total_w;
    std::size_t chosen = 0;
    for (std::size_t i = 0; i < hs_n; ++i) {
      pick -= weights[i];
      if (pick <= 0.0f) {
        chosen = i;
        break;
      }
    }
    return jitter_point(st.hotspots[chosen], 0.75f * spread, rng);
  }

  case game_distribution::territories: {
    if (p.has_rival && rand_unit(rng) < reach) {
      // border excursion stepping across the frontier midpoint toward the nearest rival
      const float t = 0.42f + 0.36f * rand_unit(rng);
      const float mx = p.base.x + t * (p.nearest_rival.x - p.base.x);
      const float my = p.base.y + t * (p.nearest_rival.y - p.base.y);
      return jitter_point({mx, my}, 0.80f * spread, rng);
    }
    // bounded local Voronoi rejection sampling around base
    const float n_f = static_cast<float>(std::max<std::size_t>(1, st.players.size()));
    const float disk_r = std::min(0.75f, 1.4f / std::sqrt(n_f));
    map_point pt = p.base;
    bool found = false;
    for (int attempt = 0; attempt < 16; ++attempt) {
      const float r = disk_r * std::sqrt(rand_unit(rng));
      const float ang = TWO_PI * rand_unit(rng);
      const map_point cand{p.base.x + r * std::cos(ang), p.base.y + r * std::sin(ang)};
      if (cand.x < UNIT_MARGIN || cand.x > 1.0f - UNIT_MARGIN || cand.y < UNIT_MARGIN || cand.y > 1.0f - UNIT_MARGIN)
        continue;
      const float d_own = dist_sq(cand, p.base);
      bool nearest = true;
      for (const auto &other : st.players) {
        if (dist_sq(cand, other.base) + 1e-6f < d_own) {
          nearest = false;
          break;
        }
      }
      if (nearest) {
        pt = cand;
        found = true;
        break;
      }
    }
    const float jitter = found ? (0.55f * spread) : (0.35f * spread);
    return jitter_point(pt, jitter, rng);
  }

  case game_distribution::lanes: {
    const int n_lanes = std::max(1, p.lane_count);
    const int li = std::abs(lane_slot) % n_lanes;
    const map_point dest = p.lane_targets[static_cast<std::size_t>(li)];
    const float dx = dest.x - p.base.x;
    const float dy = dest.y - p.base.y;
    const float len = std::hypot(dx, dy);
    float px = 0.0f;
    float py = 0.0f;
    if (len >= 1e-4f) {
      px = -dy / len;
      py = dx / len;
    }
    float t = 0.0f;
    if (rand_unit(rng) < reach) {
      t = 0.25f + 0.70f * rand_unit(rng);
    } else {
      const float u = rand_unit(rng);
      t = 0.45f * u * u;
    }
    // gently bow outer lanes to separate parallel corridors
    const float bow_sign = (li == 0) ? 1.0f : (li == 1 ? -1.0f : 0.0f);
    const float bow = bow_sign * 0.05f * std::sin(std::numbers::pi_v<float> * t);
    const float ax = p.base.x + t * dx + bow * px;
    const float ay = p.base.y + t * dy + bow * py;
    return jitter_point({ax, ay}, 0.45f * spread, rng);
  }
  }
  return p.base;
}

// picks a random target unit uniformly across active teams or players without immediate repeats
void pick_target_unit(game_tab_state &st) {
  const bool team_mode = (st.mode == game_mode::team);
  std::vector<int> ids;
  ids.reserve(st.players.size());
  for (const auto &u : st.units) {
    const auto &p = st.players[static_cast<std::size_t>(u.owner)];
    const int id = team_mode ? p.team_index : p.player_index;
    if (std::ranges::find(ids, id) == ids.end())
      ids.push_back(id);
  }
  if (ids.size() < 2) {
    st.target_unit = -1;
    return;
  }

  std::vector<int> group;
  group.reserve(st.units.size());
  const int prev = st.target_unit;
  int picked = -1;
  for (int attempt = 0; attempt < 8; ++attempt) {
    const int pick_id =
        ids[static_cast<std::size_t>(xorshift32(st.target_rng) % static_cast<std::uint32_t>(ids.size()))];
    group.clear();
    for (int i = 0; i < static_cast<int>(st.units.size()); ++i) {
      const auto &p = st.players[static_cast<std::size_t>(st.units[static_cast<std::size_t>(i)].owner)];
      const int id = team_mode ? p.team_index : p.player_index;
      if (id == pick_id)
        group.push_back(i);
    }
    if (!group.empty()) {
      picked = group[static_cast<std::size_t>(xorshift32(st.target_rng) % static_cast<std::uint32_t>(group.size()))];
      if (picked != prev || st.units.size() <= 1)
        break;
    }
  }
  st.target_unit = picked;
}

// renders the selected procedural background into bg_pixels when dirty
void ensure_game_bg(game_tab_state &st) {
  if (!st.bg_dirty)
    return;
  st.bg_dirty = false;
  const std::uint32_t seed = static_cast<std::uint32_t>(std::max(1, st.cfg.seed));
  for (int r = 0; r < GAME_BG_RES; ++r) {
    const float v = static_cast<float>(r) / static_cast<float>(GAME_BG_RES - 1);
    for (int c = 0; c < GAME_BG_RES; ++c) {
      const float u = static_cast<float>(c) / static_cast<float>(GAME_BG_RES - 1);
      coloror::oklab lab{0.20f, 0.0f, 0.0f};
      switch (st.cfg.background) {
      case game_background::dark: {
        const bool line = (r % 8 == 0) || (c % 8 == 0);
        lab = {line ? 0.22f : 0.17f, 0.0f, 0.0f};
        break;
      }
      case game_background::light: {
        const bool line = (r % 8 == 0) || (c % 8 == 0);
        lab = {line ? 0.82f : 0.88f, 0.0f, 0.0f};
        break;
      }
      case game_background::checker: {
        const bool alt = ((r / 8) + (c / 8)) % 2 == 0;
        lab = {alt ? 0.28f : 0.76f, 0.0f, 0.0f};
        break;
      }
      case game_background::noise: {
        const float n = 0.55f * value_noise_2d(u * 10.0f, v * 10.0f, seed) +
                        0.30f * value_noise_2d(u * 22.0f, v * 22.0f, seed + 17u) +
                        0.15f * value_noise_2d(u * 45.0f, v * 45.0f, seed + 53u);
        lab = {0.32f + 0.38f * n, 0.0f, 0.0f};
        break;
      }
      case game_background::terrain: {
        const float h = 0.58f * value_noise_2d(u * 3.5f, v * 3.5f, seed) +
                        0.28f * value_noise_2d(u * 7.5f, v * 7.5f, seed + 31u) +
                        0.14f * value_noise_2d(u * 16.0f, v * 16.0f, seed + 97u);
        if (h < 0.34f)
          lab = {0.36f, -0.02f, -0.08f}; // deep water
        else if (h < 0.42f)
          lab = {0.50f, -0.03f, -0.07f}; // shallow water
        else if (h < 0.48f)
          lab = {0.72f, 0.01f, 0.07f}; // coast sand
        else if (h < 0.66f)
          lab = {0.56f, -0.07f, 0.08f}; // plains grass
        else if (h < 0.80f)
          lab = {0.42f, -0.05f, 0.05f}; // forest
        else
          lab = {0.58f, 0.01f, 0.01f}; // highland rock
        break;
      }
      }
      st.bg_pixels[static_cast<std::size_t>(r) * GAME_BG_RES + static_cast<std::size_t>(c)] =
          to_u32(coloror::srgb8_from_oklab(lab));
    }
  }
}

// populates game players and returns the number of active teams or FFA groups
[[nodiscard]] int spawn_players(const demo_state &state, game_tab_state &st, std::uint32_t &rng) {
  const bool team_mode = (st.mode == game_mode::team);
  const float team_spread = std::clamp(st.cfg.team_spread, 0.0f, 0.25f);
  constexpr float golden_angle = 2.39996323f; // golden angle in radians for Vogel disk
  const bool outer_ring = (st.cfg.distribution == game_distribution::frontline);

  if (team_mode) {
    const auto order = chromatic_order(state.mode_team);
    const int n_teams = static_cast<int>(order.size());
    const auto hubs = place_hubs(n_teams, outer_ring, rng);
    for (int slot = 0; slot < n_teams; ++slot) {
      const auto &t = state.mode_team[order[static_cast<std::size_t>(slot)]];
      const map_point hub = hubs[static_cast<std::size_t>(slot)];
      const int m = static_cast<int>(t.players.size());
      const float base_phase = TWO_PI * rand_unit(rng);
      for (int pi = 0; pi < m; ++pi) {
        map_point base = hub;
        if (m > 1 && team_spread > 0.0f) {
          const float ang = base_phase + static_cast<float>(pi) * golden_angle + 0.25f * (rand_unit(rng) - 0.5f);
          const float rad = team_spread * std::sqrt((static_cast<float>(pi) + 0.5f) / static_cast<float>(m));
          base = {std::clamp(hub.x + rad * std::cos(ang), 0.08f, 0.92f),
                  std::clamp(hub.y + rad * std::sin(ang), 0.08f, 0.92f)};
        }
        game_player info{};
        info.team_index = t.index;
        info.player_index = pi;
        info.base = base;
        info.team_hub = hub;
        info.achromatic = t.achromatic;
        info.sample = t.players[static_cast<std::size_t>(pi)];
        st.players.push_back(info);
      }
    }
    return n_teams;
  }

  const int n_players = static_cast<int>(state.mode_ffa.size());
  const auto hubs = place_hubs(n_players, outer_ring, rng);
  st.players.reserve(static_cast<std::size_t>(n_players));
  for (int pi = 0; pi < n_players; ++pi) {
    game_player info{};
    info.team_index = -1;
    info.player_index = pi;
    info.base = hubs[static_cast<std::size_t>(pi)];
    info.team_hub = info.base;
    info.achromatic = false;
    info.sample = state.mode_ffa[static_cast<std::size_t>(pi)];
    st.players.push_back(info);
  }
  return n_players;
}

// precomputes nearest rival base and up to 3 lane targets per player
void assign_rivals_and_lanes(game_tab_state &st, int n_groups) {
  const bool team_mode = (st.mode == game_mode::team);
  st.multi_team = team_mode && n_groups > 1;
  // candidate opposing hub sorted by distance for lane assignment
  struct rival_hub {
    int group_id{};  // team index in multi-team mode or player index otherwise
    float d2{};      // squared distance from player base
    map_point pos{}; // opposing hub position
  };
  std::vector<rival_hub> hub_list;
  for (std::size_t i = 0; i < st.players.size(); ++i) {
    auto &p = st.players[i];
    float best_d2 = std::numeric_limits<float>::max();
    hub_list.clear();
    for (std::size_t j = 0; j < st.players.size(); ++j) {
      if (i == j)
        continue;
      const auto &q = st.players[j];
      if (!rivals(p, q, team_mode, st.multi_team))
        continue;
      const float d2 = dist_sq(p.base, q.base);
      if (d2 < best_d2) {
        best_d2 = d2;
        p.nearest_rival = q.base;
        p.has_rival = true;
      }
      const int gid = st.multi_team ? q.team_index : static_cast<int>(j);
      const map_point hpos = st.multi_team ? q.team_hub : q.base;
      if (std::ranges::none_of(hub_list, [gid](const rival_hub &rh) { return rh.group_id == gid; }))
        hub_list.push_back({gid, dist_sq(p.base, hpos), hpos});
    }
    std::ranges::sort(hub_list, [](const rival_hub &a, const rival_hub &b) { return a.d2 < b.d2; });
    int lc = 0;
    for (std::size_t k = 0; k < hub_list.size() && lc < 2; ++k)
      p.lane_targets[static_cast<std::size_t>(lc++)] = hub_list[k].pos;
    p.lane_targets[static_cast<std::size_t>(lc++)] = {0.5f, 0.5f};
    p.lane_count = lc;
  }
}

// places shared capture hotspots across the map interior
void place_hotspots(game_tab_state &st, int n_groups, std::uint32_t &rng) {
  if (n_groups <= 0)
    return;
  const int n_hotspots = std::clamp(n_groups, 3, 5);
  const float hs_phase = TWO_PI * rand_unit(rng);
  int ring_n = n_hotspots;
  float base_rad = 0.23f;
  if (n_hotspots >= 4) {
    st.hotspots.push_back({0.5f + 0.10f * (rand_unit(rng) - 0.5f), 0.5f + 0.10f * (rand_unit(rng) - 0.5f)});
    ring_n = n_hotspots - 1;
    base_rad = 0.25f;
  }
  const float step = TWO_PI / static_cast<float>(ring_n);
  for (int i = 0; i < ring_n; ++i) {
    const float ang = hs_phase + step * static_cast<float>(i) + 0.18f * step * (rand_unit(rng) - 0.5f);
    const float rad = base_rad + 0.05f * (rand_unit(rng) - 0.5f);
    st.hotspots.push_back({0.5f + rad * std::cos(ang), 0.5f + rad * std::sin(ang)});
  }
}

// spawns units with initial position and first distribution-sampled waypoint
void spawn_units(game_tab_state &st, std::uint32_t &rng) {
  const int units_n = std::clamp(st.cfg.units_per_player, 1, 20);
  const float d_lo = std::clamp(st.cfg.size_min, UNIT_SIZE_MIN, UNIT_SIZE_MAX);
  const float d_hi = std::clamp(std::max(d_lo, st.cfg.size_max), UNIT_SIZE_MIN, UNIT_SIZE_MAX);
  st.units.reserve(st.players.size() * static_cast<std::size_t>(units_n));
  for (int owner = 0; owner < static_cast<int>(st.players.size()); ++owner) {
    for (int u = 0; u < units_n; ++u) {
      const map_point pos = sample_unit_pos(st, owner, u, rng);
      const map_point dst = sample_unit_pos(st, owner, u, rng);
      const float spd = 0.18f + 0.22f * rand_unit(rng);
      const float diam = d_lo + (d_hi - d_lo) * rand_unit(rng);
      st.units.push_back({pos.x, pos.y, dst.x, dst.y, spd, 0.0f, diam, owner, u});
    }
  }
}

// respawns player anchors, hotspots, and units when dirty or when the active palette revision changes
void ensure_game_units(const demo_state &state, game_tab_state &st) {
  const bool team_mode = (st.mode == game_mode::team);
  const bool rev_match =
      team_mode ? (st.cached_mode_team_rev == state.mode_team_rev) : (st.cached_mode_ffa_rev == state.mode_ffa_rev);
  if (!st.units_dirty && rev_match)
    return;

  st.units_dirty = false;
  st.cached_mode_team_rev = state.mode_team_rev;
  st.cached_mode_ffa_rev = state.mode_ffa_rev;
  st.players.clear();
  st.hotspots.clear();
  st.units.clear();

  std::uint32_t rng = static_cast<std::uint32_t>(std::max(1, st.cfg.seed)) * 747796405u + 2891336453u;
  if (rng == 0u)
    rng = 1u;

  const int n_groups = spawn_players(state, st, rng);
  assign_rivals_and_lanes(st, n_groups);
  place_hotspots(st, n_groups, rng);
  spawn_units(st, rng);

  st.move_rng = rng == 0u ? 1u : rng;
  st.last_pick = -1;
  st.last_actual = -1;
  st.target_unit = -1;
  pick_target_unit(st);
}

// records a scored pick, updates streaks and timing, triggers center overlay, and picks the next target
void record_pick(game_tab_state &st, int picked_id, int actual_id) {
  const bool hit = (picked_id == actual_id);
  const float elapsed = std::max(0.0f, st.pick_elapsed);
  st.last_pick = picked_id;
  st.last_actual = actual_id;
  st.stats.last_pick_time = elapsed;
  st.stats.total_pick_time += elapsed;
  if (hit) {
    ++st.stats.hits;
    ++st.stats.hit_streak;
    st.stats.longest_hit_streak = std::max(st.stats.longest_hit_streak, st.stats.hit_streak);
    st.stats.miss_streak = 0;
    if (st.stats.hits == 1 || elapsed < st.stats.best_hit_time)
      st.stats.best_hit_time = elapsed;
  } else {
    ++st.stats.misses;
    ++st.stats.miss_streak;
    st.stats.longest_miss_streak = std::max(st.stats.longest_miss_streak, st.stats.miss_streak);
    st.stats.hit_streak = 0;
  }
  st.pick_elapsed = 0.0f;
  st.feedback_hit = hit;
  st.feedback_timer = FEEDBACK_DURATION;
  pick_target_unit(st);
}

//////////////////////////////////////////////////////////// map view

// draws a 1 px alternating light/dark dashed crosshair ray outward from start to end
void draw_dashed_crosshair_ray(ImDrawList *draw, float fixed_coord, float start, float end, bool horizontal) {
  constexpr float dash = 6.0f;                          // alternating light/dark dash length in pixels
  constexpr ImU32 light = IM_COL32(255, 255, 255, 200); // bright dash contrast against dark backgrounds
  constexpr ImU32 dark = IM_COL32(0, 0, 0, 200);        // dark dash contrast against light backgrounds
  const float dir = end >= start ? 1.0f : -1.0f;
  const float total = std::abs(end - start);
  if (total < 1.0f)
    return;
  int step_idx = 0;
  for (float d = 0.0f; d < total; d += dash, ++step_idx) {
    const float d1 = std::min(d + dash, total);
    const float p0 = start + dir * d;
    const float p1 = start + dir * d1;
    const float lo = std::min(p0, p1);
    const float hi = std::max(p0, p1);
    const ImU32 color = (step_idx % 2 == 0) ? light : dark;
    if (horizontal)
      draw->AddRectFilled(ImVec2{lo, fixed_coord}, ImVec2{hi, fixed_coord + 1.0f}, color);
    else
      draw->AddRectFilled(ImVec2{fixed_coord, lo}, ImVec2{fixed_coord + 1.0f, hi}, color);
  }
}

// draws large centered green "hit" or red "miss" feedback over the map canvas
void draw_pick_feedback(const s::gui::canvas &cv, bool hit, float remaining) {
  if (remaining <= 0.0f)
    return;
  constexpr float fade_dur = FEEDBACK_DURATION - FEEDBACK_HOLD; // fade-out duration after full-opacity hold
  const float t = fade_dur > 0.0f ? std::clamp(remaining / fade_dur, 0.0f, 1.0f) : 1.0f;
  const float fade = t * t;
  const auto alpha = static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(240.0f * fade)), 0, 255));
  const auto shadow_alpha = static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::lround(190.0f * fade)), 0, 255));
  if (alpha == 0)
    return;

  ImFont *font = ImGui::GetFont();
  const float base_sz = std::max(1.0f, ImGui::GetFontSize());
  const float scale = std::clamp(std::floor(std::min(cv.size.x, cv.size.y) * 0.16f / base_sz), 3.0f, 8.0f);
  const float font_sz = base_sz * scale;
  const char *label = hit ? "hit" : "miss";
  const ImVec2 tsz = font->CalcTextSizeA(font_sz, std::numeric_limits<float>::max(), 0.0f, label);
  const float tx = std::floor(cv.origin.x + 0.5f * (cv.size.x - tsz.x));
  const float ty = std::floor(cv.origin.y + 0.5f * (cv.size.y - tsz.y));
  const float off = std::max(2.0f, std::floor(scale * 0.35f));

  const auto &theme = s::gui::current_theme();
  ImVec4 accent = hit ? theme.ok : theme.error;
  accent.w = static_cast<float>(alpha) / 255.0f;
  const ImU32 shadow_color = IM_COL32(0, 0, 0, shadow_alpha);
  const ImU32 text_color = ImGui::ColorConvertFloat4ToU32(accent);
  cv.draw->AddText(font, font_sz, ImVec2{tx - off, ty}, shadow_color, label);
  cv.draw->AddText(font, font_sz, ImVec2{tx + off, ty}, shadow_color, label);
  cv.draw->AddText(font, font_sz, ImVec2{tx, ty - off}, shadow_color, label);
  cv.draw->AddText(font, font_sz, ImVec2{tx, ty + off}, shadow_color, label);
  cv.draw->AddText(font, font_sz, ImVec2{tx, ty}, text_color, label);
}

// draws a single unit circle with optional 1 px border outline
void draw_unit_circle(const s::gui::canvas &cv, const game_unit &u, const game_player &p, game_outline outline) {
  const ImVec2 pos{cv.origin.x + u.x * cv.size.x, cv.origin.y + u.y * cv.size.y};
  const float rad = 0.5f * u.diameter;
  cv.draw->AddCircleFilled(pos, rad, to_u32(p.sample.srgb8));
  if (outline == game_outline::dark)
    cv.draw->AddCircle(pos, rad, IM_COL32(0, 0, 0, 220), 0, 1.0f);
  else if (outline == game_outline::light)
    cv.draw->AddCircle(pos, rad, IM_COL32(255, 255, 255, 220), 0, 1.0f);
}

// draws the background, animates and draws units, and marks the target unit with an interrupted crosshair
void draw_game_map_tile(demo_state &state, game_tab_state &st) {
  const auto &theme = s::gui::current_theme();
  s::gui::tile("map", [&] {
    const auto cv = s::gui::make_canvas("##game_map");
    ensure_game_bg(st);
    ensure_game_units(state, st);
    s::gui::draw_pixel_grid(cv.draw, cv.origin, cv.size, GAME_BG_RES, st.bg_pixels);

    const bool targeted = st.has_target();
    int hovered_idx = -1;
    if (!targeted && !state.app_cfg.animate && cv.hovered) {
      const ImVec2 mouse = ImGui::GetIO().MousePos;
      for (int i = static_cast<int>(st.units.size()) - 1; i >= 0; --i) {
        const auto &u = st.units[static_cast<std::size_t>(i)];
        const float px = cv.origin.x + u.x * cv.size.x;
        const float py = cv.origin.y + u.y * cv.size.y;
        const float hit = std::max(0.5f * u.diameter, 5.0f);
        if (std::hypot(mouse.x - px, mouse.y - py) <= hit) {
          hovered_idx = i;
          break;
        }
      }
    }

    if (animating(state)) {
      const float step = s::gui::cycle_delta(s::gui::frame_dt(), state.app_cfg.animation_period);
      for (auto &u : st.units) {
        if (u.pause > 0.0f) {
          u.pause = std::max(0.0f, u.pause - step);
          continue;
        }
        const float dx = u.tx - u.x;
        const float dy = u.ty - u.y;
        const float dist = std::hypot(dx, dy);
        const float move = u.speed * step;
        if (dist <= move || dist < 1e-4f) {
          u.x = u.tx;
          u.y = u.ty;
          const map_point next = sample_unit_pos(st, u.owner, u.lane, st.move_rng);
          u.tx = next.x;
          u.ty = next.y;
          u.pause = 0.05f + 0.15f * rand_unit(st.move_rng);
        } else {
          u.x += (dx / dist) * move;
          u.y += (dy / dist) * move;
        }
      }
    }

    const ImVec2 cv_max{cv.origin.x + cv.size.x, cv.origin.y + cv.size.y};
    cv.draw->PushClipRect(cv.origin, cv_max, true);

    for (int i = 0; i < static_cast<int>(st.units.size()); ++i) {
      if (targeted && i == st.target_unit)
        continue;
      const auto &u = st.units[static_cast<std::size_t>(i)];
      draw_unit_circle(cv, u, st.players[static_cast<std::size_t>(u.owner)], st.cfg.outline);
    }

    if (targeted) {
      const auto &tu = st.units[static_cast<std::size_t>(st.target_unit)];
      draw_unit_circle(cv, tu, st.players[static_cast<std::size_t>(tu.owner)], st.cfg.outline);

      const float cx = std::floor(cv.origin.x + tu.x * cv.size.x);
      const float cy = std::floor(cv.origin.y + tu.y * cv.size.y);
      const float gap = std::ceil(0.5f * tu.diameter + std::max(14.0f, 0.8f * tu.diameter));
      if (cx - gap > cv.origin.x)
        draw_dashed_crosshair_ray(cv.draw, cy, cx - gap, cv.origin.x, true);
      if (cx + 1.0f + gap < cv_max.x)
        draw_dashed_crosshair_ray(cv.draw, cy, cx + 1.0f + gap, cv_max.x, true);
      if (cy - gap > cv.origin.y)
        draw_dashed_crosshair_ray(cv.draw, cx, cy - gap, cv.origin.y, false);
      if (cy + 1.0f + gap < cv_max.y)
        draw_dashed_crosshair_ray(cv.draw, cx, cy + 1.0f + gap, cv_max.y, false);
    }

    if (hovered_idx >= 0) {
      const auto &u = st.units[static_cast<std::size_t>(hovered_idx)];
      const ImVec2 pos{cv.origin.x + u.x * cv.size.x, cv.origin.y + u.y * cv.size.y};
      cv.draw->AddCircle(pos, 0.5f * u.diameter + 1.5f, theme.high_u32, 0, 1.5f);
    }

    draw_pick_feedback(cv, st.feedback_hit, st.feedback_timer);

    cv.draw->PopClipRect();

    if (hovered_idx >= 0) {
      const auto &u = st.units[static_cast<std::size_t>(hovered_idx)];
      const auto &p = st.players[static_cast<std::size_t>(u.owner)];
      draw_sample_tooltip(p.sample, p.team_index, p.player_index, p.achromatic);
      if (cv.clicked)
        request_sample_menu(state, p.sample);
    }
  });
}

//////////////////////////////////////////////////////////// user tiles

// computes uniform grid dimensions (cols, rows) fitting n cells in a square with maximal area and aspect <= 2
[[nodiscard]] std::pair<int, int> pick_grid_dims(int n) noexcept {
  if (n <= 1)
    return {1, 1};
  int best_cols = 1;
  int best_rows = n;
  int best_slots = n * n + 1;
  for (int cols = 1; cols <= n; ++cols) {
    const int rows = (n + cols - 1) / cols;
    if (rows < cols || rows > 2 * cols)
      continue;
    const int slots = cols * rows;
    if (slots < best_slots || (slots == best_slots && (rows - cols) < (best_rows - best_cols))) {
      best_cols = cols;
      best_rows = rows;
      best_slots = slots;
    }
  }
  return {best_cols, best_rows};
}

// draws team or player choice swatches in a full-width square picker and returns its side length in pixels
[[nodiscard]] float draw_game_choices_tile(const demo_state &state, game_tab_state &st) {
  const bool team_mode = (st.mode == game_mode::team);
  const auto &theme = s::gui::current_theme();

  // selectable team or player swatch
  struct choice_entry {
    int id{};             // team index or player index
    float l{};            // Oklab lightness for tag contrast
    coloror::srgb8 rgb{}; // swatch fill color
    std::string label;    // centered swatch tag
  };
  std::vector<choice_entry> choices;
  if (team_mode) {
    for (std::size_t idx : chromatic_order(state.mode_team)) {
      const auto &t = state.mode_team[idx];
      if (t.players.empty())
        continue;
      const coloror::srgb8 rgb = coloror::srgb8_from_oklab(t.centroid);
      choices.push_back({t.index, display_lightness(t.centroid, rgb), rgb, std::format("t{}", t.index)});
    }
  } else {
    choices.reserve(state.mode_ffa.size());
    for (std::size_t i = 0; i < state.mode_ffa.size(); ++i) {
      const auto &p = state.mode_ffa[i];
      choices.push_back({static_cast<int>(i), p.oklab.l, p.srgb8, std::format("p{}", i)});
    }
  }

  float picker_side = 0.0f;
  s::gui::tile(team_mode ? "team_colors" : "player_colors", [&] {
    if (choices.empty()) {
      ImGui::TextUnformatted(team_mode ? "no active teams" : "no active players");
      return;
    }

    const float side = std::max(1.0f, std::floor(ImGui::GetContentRegionAvail().x));
    picker_side = side;

    const int n = static_cast<int>(choices.size());
    const auto [cols, rows] = pick_grid_dims(n);
    const auto cv = s::gui::make_canvas("##choices", ImVec2{side, side});

    const float cols_f = static_cast<float>(cols);
    const float rows_f = static_cast<float>(rows);
    const auto cell_rect = [&](int col, int row) -> std::pair<ImVec2, ImVec2> {
      const float x0 = std::floor(cv.origin.x + static_cast<float>(col) * side / cols_f);
      const float x1 = std::floor(cv.origin.x + static_cast<float>(col + 1) * side / cols_f);
      const float y0 = std::floor(cv.origin.y + static_cast<float>(row) * side / rows_f);
      const float y1 = std::floor(cv.origin.y + static_cast<float>(row + 1) * side / rows_f);
      return {ImVec2{x0, y0}, ImVec2{x1, y1}};
    };
    for (int i = 0; i < n; ++i) {
      const auto &ch = choices[static_cast<std::size_t>(i)];
      const auto [p0, p1] = cell_rect(i % cols, i / cols);
      cv.draw->AddRectFilled(p0, p1, to_u32(ch.rgb));
      const ImVec2 tsz = ImGui::CalcTextSize(ch.label.c_str());
      if (tsz.x + 2.0f <= p1.x - p0.x && tsz.y + 2.0f <= p1.y - p0.y) {
        s::gui::draw_text_centered(cv.draw, ImVec2{0.5f * (p0.x + p1.x), 0.5f * (p0.y + p1.y)},
                                   theme.contrast_u32(ch.l), ch.label);
      }
    }

    if (cv.hovered) {
      const ImVec2 rel = cv.mouse_rel();
      const int hcol = std::clamp(static_cast<int>(rel.x * cols_f / side), 0, cols - 1);
      const int hrow = std::clamp(static_cast<int>(rel.y * rows_f / side), 0, rows - 1);
      const int hidx = hrow * cols + hcol;
      if (hidx >= 0 && hidx < n) {
        const auto [hp0, hp1] = cell_rect(hcol, hrow);
        cv.draw->AddRect(hp0, hp1, theme.high_u32, 0.0f, 0, 1.5f);
        if (cv.clicked && st.has_target()) {
          const auto &tu = st.units[static_cast<std::size_t>(st.target_unit)];
          const auto &tp = st.players[static_cast<std::size_t>(tu.owner)];
          const int actual_id = team_mode ? tp.team_index : tp.player_index;
          const int picked_id = choices[static_cast<std::size_t>(hidx)].id;
          record_pick(st, picked_id, actual_id);
        }
      }
    }
  });
  return picker_side;
}

// draws session hit, miss, ratio, streak, and pick-time statistics for the current configuration
void draw_game_stats_tile(game_tab_state &st) {
  const bool team_mode = (st.mode == game_mode::team);
  const auto &theme = s::gui::current_theme();
  const char prefix = team_mode ? 't' : 'p';

  s::gui::tile("stats", [&] {
    if (s::gui::button("reset", "clear"))
      reset_game_stats(st);

    if (st.last_pick < 0) {
      s::gui::text("last_pick", "-");
    } else if (st.last_pick == st.last_actual) {
      s::gui::text("last_pick", std::format("hit ({}{})", prefix, st.last_actual), &theme.ok);
    } else {
      s::gui::text("last_pick", std::format("miss ({}{} != {}{})", prefix, st.last_pick, prefix, st.last_actual),
                   &theme.error);
    }

    const int picks = st.stats.picks();
    s::gui::number("picks", s::gui::fmt_int(picks, 4));
    if (picks > 0) {
      s::gui::number(
          "hits", s::gui::fmt_int(st.stats.hits, 4), st.stats.hits > 0 ? &theme.ok : nullptr,
          std::format("  ({}%)", s::gui::fmt_float(100.0 * static_cast<double>(st.stats.hit_ratio()), 3, 1)));
      s::gui::number(
          "misses", s::gui::fmt_int(st.stats.misses, 4), st.stats.misses > 0 ? &theme.error : nullptr,
          std::format("  ({}%)", s::gui::fmt_float(100.0 * static_cast<double>(st.stats.miss_ratio()), 3, 1)));
    } else {
      s::gui::number("hits", s::gui::fmt_int(0, 4));
      s::gui::number("misses", s::gui::fmt_int(0, 4));
    }

    if (picks == 0) {
      s::gui::number("hit_miss_ratio", "-");
    } else if (st.stats.misses == 0) {
      s::gui::number("hit_miss_ratio", "inf");
    } else {
      const double ratio = static_cast<double>(st.stats.hits) / static_cast<double>(st.stats.misses);
      s::gui::number("hit_miss_ratio", s::gui::fmt_float(ratio, 2, 2));
    }

    s::gui::number("hit_streak", s::gui::fmt_int(st.stats.hit_streak, 4), st.stats.hit_streak > 0 ? &theme.ok : nullptr,
                   std::format("  (longest {})", st.stats.longest_hit_streak));
    s::gui::number("miss_streak", s::gui::fmt_int(st.stats.miss_streak, 4),
                   st.stats.miss_streak > 0 ? &theme.error : nullptr,
                   std::format("  (longest {})", st.stats.longest_miss_streak));

    if (picks > 0) {
      s::gui::number("pick_time", std::format("{}s", s::gui::fmt_float(st.stats.last_pick_time, 2, 2)), nullptr,
                     std::format("  (avg {}s)", s::gui::fmt_float(st.stats.avg_pick_time(), 1, 2)));
    } else {
      s::gui::number("pick_time", "-");
    }

    if (st.stats.hits > 0)
      s::gui::number("best_hit_time", std::format("{}s", s::gui::fmt_float(st.stats.best_hit_time, 2, 2)));
    else
      s::gui::number("best_hit_time", "-");
  });
}

} // namespace

//////////////////////////////////////////////////////////// tab

void draw_game_tab(demo_state &state) {
  static game_tab_state st{};

  s::gui::tab(
      "game",
      [&] {
        ensure_game_units(state, st);
        sync_game_stats(state, st);

        const float dt = s::gui::frame_dt();
        if (st.has_target() && !s::gui::popup_open())
          st.pick_elapsed += dt;
        if (st.feedback_timer > 0.0f)
          st.feedback_timer = std::max(0.0f, st.feedback_timer - dt);

        const auto &sp = s::gui::current_spacing();
        const float no_sb_w = std::floor(ImGui::GetWindowWidth() - sp.edge - sp.user_right());
        const float win_h = ImGui::GetWindowHeight();

        bool team_mode = (st.mode == game_mode::team);
        s::gui::tile("game", [&] {
          if (s::gui::radio("mode", st.mode, {"team", "ffa"})) {
            team_mode = (st.mode == game_mode::team);
            st.units_dirty = true;
            ensure_game_units(state, st);
            sync_game_stats(state, st);
          }
          if (team_mode)
            s::gui::number("teams", s::gui::fmt_int(state.mode_team.size(), 2));
          s::gui::number(
              "player_count",
              s::gui::fmt_int(team_mode ? state.mode_team.player_count() : state.mode_ffa.player_count(), 3));
          s::gui::number("units", s::gui::fmt_int(st.units.size(), 4));
          s::gui::number(
              "min_delta_e",
              s::gui::fmt_float(team_mode ? state.mode_team.min_delta_e() : state.mode_ffa.min_delta_e(), 1, 4));
        });

        const float picker_side = draw_game_choices_tile(state, st);
        draw_game_stats_tile(st);

        s::gui::tile("game_config", [&] {
          if (s::gui::button("reset", "default")) {
            st.cfg = game_config{};
            st.units_dirty = true;
            st.bg_dirty = true;
            reset_game_stats(st);
          }
          st.bg_dirty |=
              s::gui::combo("background", st.cfg.background, {"dark", "light", "terrain", "checker", "noise"});
          st.units_dirty |= s::gui::combo("distribution", st.cfg.distribution,
                                          {"bases", "frontline", "hotspots", "territories", "lanes", "scattered"});
          s::gui::combo("outline", st.cfg.outline, {"none", "dark", "light"});
          s::gui::gap();
          st.units_dirty |= s::gui::slider("units_per_player", st.cfg.units_per_player, 1, 20);
          st.units_dirty |= s::gui::slider_range("size_min", "size_max", st.cfg.size_min, st.cfg.size_max,
                                                 UNIT_SIZE_MIN, UNIT_SIZE_MAX, "%.0fpx");
          s::gui::gap();
          const bool scattered = (st.cfg.distribution == game_distribution::scattered);
          ImGui::BeginDisabled(scattered);
          st.units_dirty |= s::gui::slider("spread", st.cfg.spread, 0.02f, 0.30f, "%.2f");
          st.units_dirty |= s::gui::slider("reach", st.cfg.reach, 0.00f, 1.00f, "%.2f");
          ImGui::EndDisabled();
          ImGui::BeginDisabled(scattered || !team_mode);
          st.units_dirty |= s::gui::slider("team_spread", st.cfg.team_spread, 0.00f, 0.25f, "%.2f");
          ImGui::EndDisabled();
          s::gui::gap();
          if (s::gui::button("seed", std::format("reseed ({})", st.cfg.seed).c_str())) {
            ++st.cfg.seed;
            st.units_dirty = true;
            st.bg_dirty = true;
          }
        });
        sync_game_stats(state, st);

        // keep scrollbar latched when removing it would enlarge the square picker past window height
        const float content_h = ImGui::GetCursorPosY() - sp.tight + sp.edge;
        if (picker_side > 0.0f && picker_side < no_sb_w - 0.5f && content_h + (no_sb_w - picker_side) > win_h) {
          ImGui::SetCursorPosY(ImGui::GetCursorPosY() - sp.tight);
          ImGui::Dummy(ImVec2{0.0f, no_sb_w - picker_side});
        }
      },
      [&] { draw_game_map_tile(state, st); });
}

} // namespace demo
