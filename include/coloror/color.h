// SPDX-FileCopyrightText: 2024-2026 Michael Schmiedgen
// SPDX-License-Identifier: 0BSD

#ifndef COLOROR_COLOR_
#define COLOROR_COLOR_

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace coloror {

//////////////////////////////////////////////////////////// constants and types

inline constexpr float SRGB_OKLAB_A_MIN = -0.234f;     // min Oklab a of sRGB cube
inline constexpr float SRGB_OKLAB_A_MAX = 0.277f;      // max Oklab a of sRGB cube
inline constexpr float SRGB_OKLAB_B_MIN = -0.312f;     // min Oklab b of sRGB cube
inline constexpr float SRGB_OKLAB_B_MAX = 0.199f;      // max Oklab b of sRGB cube
inline constexpr float SRGB_OKLAB_CHROMA_MAX = 0.323f; // max OkLCh chroma of sRGB cube

inline constexpr float GAMUT_EPSILON = 1e-6f;      // linear-light sRGB gamut and chroma slack
inline constexpr float ACHROMATIC_EPSILON = 1e-6f; // chroma floor below which hue is undefined

// 8-bit integer companded sRGB color
struct srgb8 {
  std::uint8_t r{}; // red channel in [0, 255]
  std::uint8_t g{}; // green channel in [0, 255]
  std::uint8_t b{}; // blue channel in [0, 255]

  bool operator==(const srgb8 &) const = default;
};

// normalized companded sRGB color in [0, 1]
struct srgb {
  float r{}; // red channel in [0, 1]
  float g{}; // green channel in [0, 1]
  float b{}; // blue channel in [0, 1]

  bool operator==(const srgb &) const = default;
};

// linear-light sRGB color (unclamped when representing out-of-gamut stimuli)
struct srgb_linear {
  float r{}; // linear-light red channel
  float g{}; // linear-light green channel
  float b{}; // linear-light blue channel

  bool operator==(const srgb_linear &) const = default;
};

// perceptual Oklab color
struct oklab {
  float l{}; // perceptual lightness in [0, 1]
  float a{}; // green-red opponent axis
  float b{}; // blue-yellow opponent axis

  bool operator==(const oklab &) const = default;
};

// cylindrical OkLCh color
struct oklch {
  float l{}; // perceptual lightness in [0, 1]
  float c{}; // radial chroma magnitude
  float h{}; // hue angle in turns [0, 1)

  bool operator==(const oklch &) const = default;
};

//////////////////////////////////////////////////////////// hue

namespace detail {

// wraps turns into double [0, 1), returning 0 on non-finite input and guarding negative rounding to 1.0
[[nodiscard]] inline double wrap_unit(double h) noexcept {
  if (!std::isfinite(h))
    return 0.0;
  double w = h - std::floor(h);
  if (w >= 1.0)
    w = 0.0;
  return w;
}

// wraps turns into float [0, 1), clamping float rounding at 1.0f back to 0.0f
[[nodiscard]] inline float wrap_unit_f(double h) noexcept {
  float w = static_cast<float>(wrap_unit(h));
  if (w >= 1.0f)
    w = 0.0f;
  return w;
}

// returns true if every floating-point argument is finite
template <typename... Ts> [[nodiscard]] inline bool all_finite(Ts... values) noexcept {
  return (std::isfinite(values) && ...);
}

} // namespace detail

// wraps hue in turns into [0, 1)
[[nodiscard]] inline float wrap_hue(float h) noexcept { return detail::wrap_unit_f(h); }

// converts hue angle or arc span from turns to degrees
[[nodiscard]] inline float hue_degrees(float h) noexcept { return h * 360.0f; }

// shortest hue-angle difference in turns within [0, 0.5]
[[nodiscard]] inline float delta_h(float h1, float h2) noexcept {
  const double d = std::abs(detail::wrap_unit(h1) - detail::wrap_unit(h2));
  return static_cast<float>(std::min(d, 1.0 - d));
}

// returns true if hue h lies inside half-open circular arc [begin, begin + width) in turns (all hues when width >= 1)
[[nodiscard]] inline bool hue_in_arc(float h, float begin, float width) noexcept {
  if (!detail::all_finite(h, begin, width) || width <= 0.0f)
    return false;
  if (width >= 1.0f)
    return true;
  // wrap h and begin separately so tiny negative differences cannot round to 1.0 and wrap to 0.0
  const double wh = detail::wrap_unit(h);
  const double wb = detail::wrap_unit(begin);
  const double d = wh >= wb ? (wh - wb) : ((1.0 - wb) + wh);
  return d < static_cast<double>(width);
}

//////////////////////////////////////////////////////////// sRGB transfer and gamut

// sign-preserving IEC 61966-2-1 sRGB EOTF (srgb -> srgb_linear)
[[nodiscard]] inline float srgb_eotf(float v) noexcept {
  // mirror transfer function across zero so out-of-gamut values stay monotonic
  const double av = std::abs(static_cast<double>(v));
  const double lin = av <= 0.04045 ? av / 12.92 : std::pow((av + 0.055) / 1.055, 2.4);
  return static_cast<float>(std::copysign(lin, static_cast<double>(v)));
}

// sign-preserving IEC 61966-2-1 sRGB OETF (srgb_linear -> srgb)
[[nodiscard]] inline float srgb_oetf(float v) noexcept {
  // mirror transfer function across zero so out-of-gamut values round-trip cleanly
  const double av = std::abs(static_cast<double>(v));
  const double enc = av <= 0.0031308 ? 12.92 * av : 1.055 * std::pow(av, 1.0 / 2.4) - 0.055;
  return static_cast<float>(std::copysign(enc, static_cast<double>(v)));
}

// converts companded sRGB to linear-light sRGB
[[nodiscard]] inline srgb_linear srgb_linear_from_srgb(srgb c) noexcept {
  return {srgb_eotf(c.r), srgb_eotf(c.g), srgb_eotf(c.b)};
}

// converts linear-light sRGB to companded sRGB
[[nodiscard]] inline srgb srgb_from_srgb_linear(srgb_linear c) noexcept {
  return {srgb_oetf(c.r), srgb_oetf(c.g), srgb_oetf(c.b)};
}

// returns true if all linear-light sRGB channels lie within [-eps, 1 + eps]
[[nodiscard]] inline bool in_srgb_gamut(srgb_linear c, float eps = GAMUT_EPSILON) noexcept {
  if (!std::isfinite(eps) || eps < 0.0f)
    return false;
  const float hi = 1.0f + eps;
  return c.r >= -eps && c.r <= hi && c.g >= -eps && c.g <= hi && c.b >= -eps && c.b <= hi;
}

// clamps each linear-light sRGB channel to [0, 1], mapping NaN to 0
[[nodiscard]] inline srgb_linear clamp_srgb_linear(srgb_linear c) noexcept {
  const auto clamp_ch = [](float v) noexcept { return std::isnan(v) ? 0.0f : std::clamp(v, 0.0f, 1.0f); };
  return {clamp_ch(c.r), clamp_ch(c.g), clamp_ch(c.b)};
}

// converts 8-bit quantized sRGB to normalized companded sRGB
[[nodiscard]] inline srgb srgb_from_srgb8(srgb8 c) noexcept {
  return {static_cast<float>(c.r) / 255.0f, static_cast<float>(c.g) / 255.0f, static_cast<float>(c.b) / 255.0f};
}

// quantizes normalized companded sRGB (clamped to [0, 1], NaN mapped to 0) to 8-bit sRGB
[[nodiscard]] inline srgb8 srgb8_from_srgb(srgb c) noexcept {
  const auto quantize = [](float v) noexcept -> std::uint8_t {
    if (std::isnan(v))
      return 0;
    const double clamped = std::clamp(static_cast<double>(v), 0.0, 1.0);
    return static_cast<std::uint8_t>(std::lround(clamped * 255.0));
  };
  return {quantize(c.r), quantize(c.g), quantize(c.b)};
}

//////////////////////////////////////////////////////////// Oklab and OkLCh conversions

// converts linear-light sRGB to Oklab using Ottosson's forward matrices
[[nodiscard]] inline oklab oklab_from_srgb_linear(srgb_linear c) noexcept {
  const double r = c.r;
  const double g = c.g;
  const double b = c.b;
  const double l = 0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * b;
  const double m = 0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * b;
  const double s = 0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * b;
  const double l_ = std::cbrt(l);
  const double m_ = std::cbrt(m);
  const double s_ = std::cbrt(s);
  return {
      static_cast<float>(0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_),
      static_cast<float>(1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_),
      static_cast<float>(0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_),
  };
}

// converts Oklab to unclamped linear-light sRGB using Ottosson's inverse matrices
[[nodiscard]] inline srgb_linear srgb_linear_from_oklab(oklab c) noexcept {
  const double l_ = static_cast<double>(c.l) + 0.3963377774 * c.a + 0.2158037573 * c.b;
  const double m_ = static_cast<double>(c.l) - 0.1055613458 * c.a - 0.0638541728 * c.b;
  const double s_ = static_cast<double>(c.l) - 0.0894841775 * c.a - 1.2914855480 * c.b;
  const double l = l_ * l_ * l_;
  const double m = m_ * m_ * m_;
  const double s = s_ * s_ * s_;
  return {
      static_cast<float>(+4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s),
      static_cast<float>(-1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s),
      static_cast<float>(-0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s),
  };
}

// converts Oklab to cylindrical OkLCh with hue normalized to [0, 1)
[[nodiscard]] inline oklch oklch_from_oklab(oklab c) noexcept {
  const double a = c.a;
  const double b = c.b;
  const double chroma = std::hypot(a, b);
  // keep hue at 0 for near-achromatic samples where atan2 becomes noise
  float hue = 0.0f;
  if (chroma >= static_cast<double>(ACHROMATIC_EPSILON))
    hue = detail::wrap_unit_f(std::atan2(b, a) / (2.0 * std::numbers::pi));
  return {c.l, static_cast<float>(chroma), hue};
}

// converts cylindrical OkLCh (hue in turns, chroma clamped to >= 0) to Oklab
[[nodiscard]] inline oklab oklab_from_oklch(oklch c) noexcept {
  const double chroma = std::isnan(c.c) ? 0.0 : std::max(0.0, static_cast<double>(c.c));
  const double rad = 2.0 * std::numbers::pi * detail::wrap_unit(c.h);
  return {
      c.l,
      static_cast<float>(chroma * std::cos(rad)),
      static_cast<float>(chroma * std::sin(rad)),
  };
}

// converts companded sRGB to Oklab
[[nodiscard]] inline oklab oklab_from_srgb(srgb c) noexcept { return oklab_from_srgb_linear(srgb_linear_from_srgb(c)); }

// converts 8-bit quantized sRGB to Oklab
[[nodiscard]] inline oklab oklab_from_srgb8(srgb8 c) noexcept { return oklab_from_srgb(srgb_from_srgb8(c)); }

// converts Oklab to clamped companded sRGB
[[nodiscard]] inline srgb srgb_from_oklab(oklab c) noexcept {
  return srgb_from_srgb_linear(clamp_srgb_linear(srgb_linear_from_oklab(c)));
}

// converts Oklab to clamped 8-bit sRGB
[[nodiscard]] inline srgb8 srgb8_from_oklab(oklab c) noexcept { return srgb8_from_srgb(srgb_from_oklab(c)); }

//////////////////////////////////////////////////////////// color difference

namespace detail {

// squared euclidean Oklab color difference computed in double precision
[[nodiscard]] inline double delta_e_sq_d(oklab x, oklab y) noexcept {
  const double dl = static_cast<double>(x.l) - y.l;
  const double da = static_cast<double>(x.a) - y.a;
  const double db = static_cast<double>(x.b) - y.b;
  return dl * dl + da * da + db * db;
}

} // namespace detail

// squared euclidean perceptual color difference in Oklab
[[nodiscard]] inline float delta_e_sq(oklab x, oklab y) noexcept {
  return static_cast<float>(detail::delta_e_sq_d(x, y));
}

// euclidean perceptual color difference (Oklab delta_e) between two colors
[[nodiscard]] inline float delta_e(oklab x, oklab y) noexcept {
  return static_cast<float>(std::sqrt(detail::delta_e_sq_d(x, y)));
}

} // namespace coloror

#endif // COLOROR_COLOR_
