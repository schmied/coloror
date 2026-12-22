// SPDX-FileCopyrightText: 2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#include <cmath>
#include <cstdint>
#include <limits>

#include "coloror/color.h"
#include "s/test.h"

namespace {

// tests color struct equality operators across all value types
void test_struct_equality() {
  CHECK((coloror::srgb8{1, 2, 3} == coloror::srgb8{1, 2, 3}));
  CHECK((coloror::srgb8{1, 2, 3} != coloror::srgb8{1, 2, 4}));
  CHECK((coloror::srgb{0.1f, 0.2f, 0.3f} == coloror::srgb{0.1f, 0.2f, 0.3f}));
  CHECK((coloror::srgb{0.1f, 0.2f, 0.3f} != coloror::srgb{0.1f, 0.2f, 0.4f}));
  CHECK((coloror::srgb_linear{0.2f, 0.4f, 0.6f} == coloror::srgb_linear{0.2f, 0.4f, 0.6f}));
  CHECK((coloror::srgb_linear{0.2f, 0.4f, 0.6f} != coloror::srgb_linear{0.3f, 0.4f, 0.6f}));
  CHECK((coloror::oklab{0.5f, -0.1f, 0.2f} == coloror::oklab{0.5f, -0.1f, 0.2f}));
  CHECK((coloror::oklab{0.5f, -0.1f, 0.2f} != coloror::oklab{0.5f, -0.1f, 0.3f}));
  CHECK((coloror::oklch{0.5f, 0.1f, 0.25f} == coloror::oklch{0.5f, 0.1f, 0.25f}));
  CHECK((coloror::oklch{0.5f, 0.1f, 0.25f} != coloror::oklch{0.5f, 0.2f, 0.25f}));
}

// tests hue wrapping, degree conversion, shortest difference, and circular arc membership
void test_hue_helpers() {
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();

  CHECK(coloror::wrap_hue(0.0f) == 0.0f);
  CHECK(coloror::wrap_hue(1.0f) == 0.0f);
  CHECK_NEAR(coloror::wrap_hue(1.25f), 0.25f, 1e-6f);
  CHECK_NEAR(coloror::wrap_hue(-0.25f), 0.75f, 1e-6f);
  CHECK(coloror::wrap_hue(-1.0f) == 0.0f);
  CHECK_NEAR(coloror::wrap_hue(100.5f), 0.5f, 1e-5f);
  CHECK_NEAR(coloror::wrap_hue(-100.25f), 0.75f, 1e-5f);
  CHECK(coloror::wrap_hue(-1e-9f) == 0.0f);
  CHECK(coloror::wrap_hue(qnan) == 0.0f);
  CHECK(coloror::wrap_hue(inf) == 0.0f);
  CHECK(coloror::wrap_hue(-inf) == 0.0f);

  CHECK_NEAR(coloror::hue_degrees(0.0f), 0.0f, 1e-6f);
  CHECK_NEAR(coloror::hue_degrees(0.25f), 90.0f, 1e-5f);
  CHECK_NEAR(coloror::hue_degrees(0.5f), 180.0f, 1e-5f);
  CHECK_NEAR(coloror::hue_degrees(1.0f), 360.0f, 1e-4f);
  CHECK_NEAR(coloror::hue_degrees(-0.5f), -180.0f, 1e-5f);

  CHECK_NEAR(coloror::delta_h(0.01f, 0.99f), 0.02f, 1e-6f);
  CHECK_NEAR(coloror::delta_h(0.99f, 0.01f), 0.02f, 1e-6f);
  CHECK_NEAR(coloror::delta_h(0.0f, 0.5f), 0.5f, 1e-6f);
  CHECK_NEAR(coloror::delta_h(0.35f, 0.35f), 0.0f, 1e-6f);
  CHECK_NEAR(coloror::delta_h(-0.05f, 1.05f), 0.10f, 1e-6f);
  CHECK(coloror::delta_h(qnan, 0.25f) == 0.25f);
  CHECK(coloror::delta_h(inf, 0.25f) == 0.25f);
  CHECK(coloror::delta_h(qnan, -inf) == 0.0f);

  CHECK(coloror::hue_in_arc(0.95f, 0.90f, 0.20f));
  CHECK(coloror::hue_in_arc(0.05f, 0.90f, 0.20f));
  CHECK(!coloror::hue_in_arc(0.10f, 0.90f, 0.20f));
  CHECK(!coloror::hue_in_arc(0.50f, 0.90f, 0.20f));
  CHECK(!coloror::hue_in_arc(0.30f, 0.30f, 0.0f));
  CHECK(!coloror::hue_in_arc(0.31f, 0.30f, 0.0f));
  CHECK(coloror::hue_in_arc(0.70f, 0.30f, 1.0f));
  CHECK(coloror::hue_in_arc(0.70f, 0.30f, 2.0f));
  CHECK(!coloror::hue_in_arc(0.30f, 0.30f, -0.1f));
  CHECK(coloror::hue_in_arc(0.25f, 0.25f, 0.5f));
  CHECK(coloror::hue_in_arc(0.749f, 0.25f, 0.5f));
  CHECK(!coloror::hue_in_arc(0.75f, 0.25f, 0.5f));
  CHECK(!coloror::hue_in_arc(0.76f, 0.25f, 0.5f));
  CHECK(coloror::hue_in_arc(0.95f, -0.1f, 0.2f));
  CHECK(coloror::hue_in_arc(0.05f, -0.1f, 0.2f));
  CHECK(!coloror::hue_in_arc(0.15f, -0.1f, 0.2f));
  CHECK(coloror::hue_in_arc(1.05f, 0.90f, 0.20f));
  CHECK(!coloror::hue_in_arc(qnan, 0.0f, 1.0f));
  CHECK(!coloror::hue_in_arc(inf, 0.0f, 1.0f));
  CHECK(!coloror::hue_in_arc(0.5f, qnan, 1.0f));
  CHECK(!coloror::hue_in_arc(0.5f, 0.0f, qnan));
  CHECK(!coloror::hue_in_arc(0.5f, 0.0f, inf));
  CHECK(!coloror::hue_in_arc(0.0f, 1e-17f, 0.25f));
  CHECK(!coloror::hue_in_arc(1e-20f, 2e-20f, 0.1f));
  CHECK(!coloror::hue_in_arc(0.0f, 1e-17f, 1.0f - 1e-6f));
}

// tests sRGB EOTF/OETF endpoints, threshold continuity, round-trips, wrappers, and sign preservation
void test_srgb_transfer_functions() {
  CHECK_NEAR(coloror::srgb_eotf(0.0f), 0.0f, 1e-7f);
  CHECK_NEAR(coloror::srgb_eotf(1.0f), 1.0f, 1e-6f);
  CHECK_NEAR(coloror::srgb_oetf(0.0f), 0.0f, 1e-7f);
  CHECK_NEAR(coloror::srgb_oetf(1.0f), 1.0f, 1e-6f);

  // threshold continuity at 0.04045 / 0.0031308
  CHECK_NEAR(coloror::srgb_eotf(0.04045f), 0.04045f / 12.92f, 1e-6f);
  CHECK_NEAR(coloror::srgb_oetf(0.0031308f), 12.92f * 0.0031308f, 1e-5f);

  // dense round-trip across [0, 1]
  for (int i = 0; i <= 255; ++i) {
    const float v = static_cast<float>(i) / 255.0f;
    const float roundtrip = coloror::srgb_oetf(coloror::srgb_eotf(v));
    CHECK_NEAR(roundtrip, v, 1e-6f);
  }

  // struct wrappers match per-channel transfer functions
  const coloror::srgb sample_rgb{0.02f, 0.5f, 0.9f};
  const auto lin = coloror::srgb_linear_from_srgb(sample_rgb);
  CHECK_NEAR(lin.r, coloror::srgb_eotf(sample_rgb.r), 1e-7f);
  CHECK_NEAR(lin.g, coloror::srgb_eotf(sample_rgb.g), 1e-7f);
  CHECK_NEAR(lin.b, coloror::srgb_eotf(sample_rgb.b), 1e-7f);
  const auto back = coloror::srgb_from_srgb_linear(lin);
  CHECK_NEAR(back.r, sample_rgb.r, 1e-6f);
  CHECK_NEAR(back.g, sample_rgb.g, 1e-6f);
  CHECK_NEAR(back.b, sample_rgb.b, 1e-6f);

  // sign-preserving behavior for out-of-gamut negative stimuli (must not produce NaN)
  const float neg = coloror::srgb_oetf(-0.25f);
  CHECK(std::isfinite(neg));
  CHECK(neg < 0.0f);
  CHECK_NEAR(coloror::srgb_eotf(neg), -0.25f, 1e-6f);
}

// tests 8-bit sRGB quantization round-trips and clamping
void test_srgb8_quantization() {
  for (int i = 0; i <= 255; ++i) {
    const auto v = static_cast<std::uint8_t>(i);
    const coloror::srgb8 c{v, v, v};
    CHECK(coloror::srgb8_from_srgb(coloror::srgb_from_srgb8(c)) == c);
  }

  // srgb8 -> Oklab -> srgb8 must reproduce every in-gamut 8-bit color
  for (int r = 0; r <= 255; r += 17) {
    for (int g = 0; g <= 255; g += 17) {
      for (int b = 0; b <= 255; b += 17) {
        const coloror::srgb8 c{static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g),
                               static_cast<std::uint8_t>(b)};
        CHECK(coloror::srgb8_from_oklab(coloror::oklab_from_srgb8(c)) == c);
      }
    }
  }

  CHECK(coloror::srgb8_from_srgb({-0.5f, 1.5f, 0.5f}) == coloror::srgb8{0, 255, 128});
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  CHECK(coloror::srgb8_from_srgb({qnan, inf, -inf}) == coloror::srgb8{0, 255, 0});
}

// tests Oklab forward/inverse conversions, OkLCh transforms, quadrants, and clamping
void test_oklab_references_and_roundtrips() {
  struct ref_case {
    coloror::srgb rgb;       // reference sRGB input
    coloror::oklab expected; // expected Oklab output
  };
  const ref_case cases[] = {
      {{0.0f, 0.0f, 0.0f}, {0.000000f, 0.000000f, 0.000000f}},
      {{1.0f, 1.0f, 1.0f}, {1.000000f, 0.000000f, 0.000000f}},
      {{1.0f, 0.0f, 0.0f}, {0.627955f, +0.224863f, +0.125846f}},
      {{0.0f, 1.0f, 0.0f}, {0.866440f, -0.233888f, +0.179498f}},
      {{0.0f, 0.0f, 1.0f}, {0.452014f, -0.032457f, -0.311528f}},
      {{0.5f, 0.5f, 0.5f}, {0.598181f, 0.000000f, 0.000000f}},
  };

  for (const auto &c : cases) {
    const auto got = coloror::oklab_from_srgb(c.rgb);
    CHECK_NEAR(got.l, c.expected.l, 1e-5f);
    CHECK_NEAR(got.a, c.expected.a, 1e-5f);
    CHECK_NEAR(got.b, c.expected.b, 1e-5f);
  }

  // round-trip srgb_linear -> Oklab -> srgb_linear
  for (int r = 0; r <= 4; ++r) {
    for (int g = 0; g <= 4; ++g) {
      for (int b = 0; b <= 4; ++b) {
        const coloror::srgb_linear lin{static_cast<float>(r) * 0.25f, static_cast<float>(g) * 0.25f,
                                       static_cast<float>(b) * 0.25f};
        const auto rt = coloror::srgb_linear_from_oklab(coloror::oklab_from_srgb_linear(lin));
        CHECK_NEAR(rt.r, lin.r, 1e-5f);
        CHECK_NEAR(rt.g, lin.g, 1e-5f);
        CHECK_NEAR(rt.b, lin.b, 1e-5f);
      }
    }
  }

  // Oklab <-> OkLCh round-trips, achromatic threshold, and all four (a, b) quadrants
  const auto gray_lch = coloror::oklch_from_oklab({0.6f, 0.0f, 0.0f});
  CHECK_NEAR(gray_lch.c, 0.0f, 1e-6f);
  CHECK_NEAR(gray_lch.h, 0.0f, 1e-6f);
  const auto below_eps = coloror::oklch_from_oklab({0.6f, 0.5f * coloror::ACHROMATIC_EPSILON, 0.0f});
  CHECK(below_eps.h == 0.0f);
  const auto above_eps = coloror::oklch_from_oklab({0.6f, 0.0f, 2.0f * coloror::ACHROMATIC_EPSILON});
  CHECK_NEAR(above_eps.h, 0.25f, 1e-5f);
  const auto neg_zero_wrap = coloror::oklch_from_oklab({0.5f, 0.1f, -1e-12f});
  CHECK(neg_zero_wrap.h >= 0.0f && neg_zero_wrap.h < 1.0f);
  CHECK(neg_zero_wrap.h == 0.0f);

  const coloror::oklab quads[] = {
      {0.7f, +0.10f, +0.10f},
      {0.7f, -0.10f, +0.10f},
      {0.7f, -0.10f, -0.10f},
      {0.7f, +0.10f, -0.10f},
  };
  const float expected_h[] = {0.125f, 0.375f, 0.625f, 0.875f};
  for (int i = 0; i < 4; ++i) {
    const auto qlch = coloror::oklch_from_oklab(quads[i]);
    CHECK_NEAR(qlch.h, expected_h[i], 1e-5f);
    const auto qrt = coloror::oklab_from_oklch(qlch);
    CHECK_NEAR(qrt.l, quads[i].l, 1e-6f);
    CHECK_NEAR(qrt.a, quads[i].a, 1e-6f);
    CHECK_NEAR(qrt.b, quads[i].b, 1e-6f);
  }

  const coloror::oklab chromatic{0.7f, -0.11f, 0.14f};
  const auto lch = coloror::oklch_from_oklab(chromatic);
  CHECK(lch.h >= 0.0f && lch.h < 1.0f);
  const auto lab_rt = coloror::oklab_from_oklch(lch);
  CHECK_NEAR(lab_rt.l, chromatic.l, 1e-6f);
  CHECK_NEAR(lab_rt.a, chromatic.a, 1e-6f);
  CHECK_NEAR(lab_rt.b, chromatic.b, 1e-6f);

  // srgb_from_oklab clamps out-of-gamut colors into [0, 1]^3
  const auto clamped = coloror::srgb_from_oklab({0.5f, 0.4f, 0.4f});
  CHECK(clamped.r >= 0.0f && clamped.r <= 1.0f);
  CHECK(clamped.g >= 0.0f && clamped.g <= 1.0f);
  CHECK(clamped.b >= 0.0f && clamped.b <= 1.0f);

  // oklab_from_oklch clamps negative/NaN chroma and wraps non-finite hue
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  const auto neg_c = coloror::oklab_from_oklch({0.5f, -0.2f, 0.25f});
  CHECK(neg_c == coloror::oklab{0.5f, 0.0f, 0.0f});
  const auto nan_c = coloror::oklab_from_oklch({0.5f, qnan, 0.25f});
  CHECK(nan_c == coloror::oklab{0.5f, 0.0f, 0.0f});
  const auto inf_h = coloror::oklab_from_oklch({0.5f, 0.1f, inf});
  CHECK_NEAR(inf_h.a, 0.1f, 1e-6f);
  CHECK_NEAR(inf_h.b, 0.0f, 1e-6f);
  const auto nan_h = coloror::oklab_from_oklch({0.5f, 0.1f, qnan});
  CHECK_NEAR(nan_h.a, 0.1f, 1e-6f);
  CHECK_NEAR(nan_h.b, 0.0f, 1e-6f);
}

// tests sRGB gamut membership, cube Oklab bounding constants, and non-finite clamping
void test_gamut_detection() {
  for (int r = 0; r <= 1; ++r) {
    for (int g = 0; g <= 1; ++g) {
      for (int b = 0; b <= 1; ++b) {
        const auto lab =
            coloror::oklab_from_srgb({static_cast<float>(r), static_cast<float>(g), static_cast<float>(b)});
        CHECK(lab.a >= coloror::SRGB_OKLAB_A_MIN && lab.a <= coloror::SRGB_OKLAB_A_MAX);
        CHECK(lab.b >= coloror::SRGB_OKLAB_B_MIN && lab.b <= coloror::SRGB_OKLAB_B_MAX);
        const auto lin = coloror::srgb_linear_from_oklab(lab);
        CHECK(coloror::in_srgb_gamut(lin));
      }
    }
  }

  CHECK(!coloror::in_srgb_gamut(coloror::srgb_linear_from_oklab({0.5f, 0.4f, 0.4f})));
  CHECK(!coloror::in_srgb_gamut(coloror::srgb_linear_from_oklab({0.05f, 0.2f, 0.0f})));

  // pure sRGB magenta has the highest chroma in the sRGB gamut (~0.322491)
  const auto magenta_lch = coloror::oklch_from_oklab(coloror::oklab_from_srgb({1.0f, 0.0f, 1.0f}));
  CHECK(magenta_lch.c > 0.32f && magenta_lch.c <= coloror::SRGB_OKLAB_CHROMA_MAX);

  // non-finite clamping and eps validation
  const float qnan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();
  CHECK(coloror::clamp_srgb_linear({qnan, inf, -inf}) == coloror::srgb_linear{0.0f, 1.0f, 0.0f});
  CHECK(!coloror::in_srgb_gamut({0.5f, 0.5f, 0.5f}, -0.01f));
  CHECK(!coloror::in_srgb_gamut({0.5f, 0.5f, 0.5f}, qnan));
  CHECK(!coloror::in_srgb_gamut({0.5f, 0.5f, 0.5f}, inf));
}

// tests Oklab delta_e and delta_e_sq identity, symmetry, and exact Euclidean values
void test_color_difference() {
  const coloror::oklab p{0.0f, 0.0f, 0.0f};
  const coloror::oklab q{0.3f, 0.4f, 0.0f};
  CHECK(coloror::delta_e_sq(q, q) == 0.0f);
  CHECK(coloror::delta_e(q, q) == 0.0f);
  CHECK_NEAR(coloror::delta_e_sq(p, q), 0.25f, 1e-6f);
  CHECK_NEAR(coloror::delta_e_sq(q, p), 0.25f, 1e-6f);
  CHECK_NEAR(coloror::delta_e(p, q), 0.5f, 1e-6f);
  CHECK_NEAR(coloror::delta_e(q, p), 0.5f, 1e-6f);
  const coloror::oklab x{0.62f, -0.14f, 0.09f};
  const coloror::oklab y{0.41f, 0.12f, -0.17f};
  const float de = coloror::delta_e(x, y);
  CHECK_NEAR(coloror::delta_e_sq(x, y), de * de, 1e-6f);
}

} // namespace

int main() {
  test_struct_equality();
  test_hue_helpers();
  test_srgb_transfer_functions();
  test_srgb8_quantization();
  test_oklab_references_and_roundtrips();
  test_gamut_detection();
  test_color_difference();
  return s::test::finish();
}
