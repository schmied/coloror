// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include "coloror/coloror.h"
#include "s/test.h"

namespace {

// smoke-tests the umbrella header across grid, sectors, mode_team, mode_ffa, and color conversion
void test_umbrella_pipeline() {
  const coloror::grid palette_grid;
  CHECK(palette_grid.valid_count() > 0);

  const coloror::sectors secs(palette_grid, {{4, 0.05f}, 4, 4, 4});
  CHECK(secs.size() == 4);
  CHECK(secs.find(0) != nullptr && secs.find(0)->pinned);

  const coloror::oklab fixed_team = coloror::oklab_from_oklch({0.68f, 0.14f, 0.05f});
  const coloror::mode_team teams(secs, {{0, fixed_team}});
  CHECK(teams.complete() && teams.player_count() == 16);
  CHECK(teams.min_delta_e() > 0.0f);
  CHECK(coloror::srgb8_from_oklab(teams[0].players[0].oklab) == teams[0].players[0].srgb8);

  const coloror::oklab fixed_ffa{0.65f, 0.10f, -0.10f};
  const coloror::mode_ffa ffa(palette_grid, 8, {fixed_ffa});
  CHECK(ffa.complete() && ffa.size() == 8);
  CHECK(ffa.min_delta_e() > 0.0f);
  CHECK(coloror::delta_e(ffa[0].oklab, fixed_ffa) >= ffa.min_delta_e() - 1e-6f);
}

} // namespace

int main() {
  test_umbrella_pipeline();
  return s::test::finish();
}
