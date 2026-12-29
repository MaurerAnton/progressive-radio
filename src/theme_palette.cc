// SPDX-License-Identifier: AGPL-3.0-only
// pradio.theme.palette: clean-room Material Design 3 OKLab/OKLCH palette math.
export module pradio.theme.palette;

import std;
import pradio.core;

export namespace pradio::theme {

using argb_t = std::uint32_t;

struct SeedPreset {
  std::string_view name;
  std::uint32_t argb;
};

inline constexpr std::array<SeedPreset, 8> kSeedPresets{{
    {"Indigo Wave", 0xFF4F5FD6u},
    {"Teal Signal", 0xFF009688u},
    {"Amber FM", 0xFFFFA000u},
    {"Crimson Vinyl", 0xFFD32F2Fu},
    {"Forest Lo-Fi", 0xFF2E7D32u},
    {"Ocean Broadcast", 0xFF0288D1u},
    {"Violet Synth", 0xFF8E24AAu},
    {"Monochrome Studio", 0xFF76767Au},
}};

[[nodiscard]] inline std::size_t clamp_preset_index(std::int32_t index) noexcept {
  if (index < 0) return 0;
  const auto idx = static_cast<std::size_t>(index);
  return idx < kSeedPresets.size() ? idx : (kSeedPresets.size() - 1u);
}

[[nodiscard]] inline const SeedPreset& seed_preset_at(std::int32_t index) noexcept {
  return kSeedPresets[clamp_preset_index(index)];
}

struct ColorScheme {
  argb_t primary = 0;
  argb_t on_primary = 0;
  argb_t primary_container = 0;
  argb_t on_primary_container = 0;
  argb_t secondary = 0;
  argb_t on_secondary = 0;
  argb_t secondary_container = 0;
  argb_t on_secondary_container = 0;
  argb_t tertiary = 0;
  argb_t on_tertiary = 0;
  argb_t tertiary_container = 0;
  argb_t on_tertiary_container = 0;
  argb_t error = 0;
  argb_t on_error = 0;
  argb_t error_container = 0;
  argb_t on_error_container = 0;
  argb_t surface = 0;
  argb_t surface_dim = 0;
  argb_t surface_bright = 0;
  argb_t surface_container_lowest = 0;
  argb_t surface_container_low = 0;
  argb_t surface_container = 0;
  argb_t surface_container_high = 0;
  argb_t surface_container_highest = 0;
  argb_t on_surface = 0;
  argb_t on_surface_variant = 0;
  argb_t outline = 0;
  argb_t outline_variant = 0;
  argb_t inverse_surface = 0;
  argb_t inverse_on_surface = 0;
  argb_t inverse_primary = 0;
  argb_t scrim = 0;

  friend bool operator==(const ColorScheme&, const ColorScheme&) = default;
};

namespace detail {

struct Rgb {
  double r = 0.0;
  double g = 0.0;
  double b = 0.0;
};

struct Oklab {
  double l = 0.0;
  double a = 0.0;
  double b = 0.0;
};

struct Oklch {
  double l = 0.0;
  double c = 0.0;
  double h = 0.0;  // degrees in [0, 360)
};

[[nodiscard]] inline double clamp01(double v) noexcept {
  if (v < 0.0) return 0.0;
  if (v > 1.0) return 1.0;
  return v;
}

[[nodiscard]] inline double srgb_to_linear_channel(double c) noexcept {
  if (c <= 0.04045) return c / 12.92;
  return std::pow((c + 0.055) / 1.055, 2.4);
}

[[nodiscard]] inline double linear_to_srgb_channel(double c) noexcept {
  if (c <= 0.0031308) return 12.92 * c;
  return 1.055 * std::pow(c, 1.0 / 2.4) - 0.055;
}

[[nodiscard]] inline Oklab linear_rgb_to_oklab(const Rgb& rgb) noexcept {
  const double l_ = 0.4122214708 * rgb.r + 0.5363325363 * rgb.g + 0.0514459929 * rgb.b;
  const double m_ = 0.2119034982 * rgb.r + 0.6806995451 * rgb.g + 0.1073969566 * rgb.b;
  const double s_ = 0.0883024619 * rgb.r + 0.2817188376 * rgb.g + 0.6299787005 * rgb.b;

  const double l = std::cbrt(l_);
  const double m = std::cbrt(m_);
  const double s = std::cbrt(s_);

  return Oklab{
      .l = 0.2104542553 * l + 0.7936177850 * m - 0.0040720468 * s,
      .a = 1.9779984951 * l - 2.4285922050 * m + 0.4505937099 * s,
      .b = 0.0259040371 * l + 0.7827717662 * m - 0.8086757660 * s,
  };
}

[[nodiscard]] inline Rgb oklab_to_linear_rgb(const Oklab& lab) noexcept {
  const double l_ = lab.l + 0.3963377774 * lab.a + 0.2158037573 * lab.b;
  const double m_ = lab.l - 0.1055613458 * lab.a - 0.0638541728 * lab.b;
  const double s_ = lab.l - 0.0894841775 * lab.a - 1.2914855480 * lab.b;

  const double l = l_ * l_ * l_;
  const double m = m_ * m_ * m_;
  const double s = s_ * s_ * s_;

  return Rgb{
      .r = +4.0767416621 * l - 3.3077115913 * m + 0.2309699292 * s,
      .g = -1.2684380046 * l + 2.6097574011 * m - 0.3413193965 * s,
      .b = -0.0041960863 * l - 0.7034186147 * m + 1.7076147010 * s,
  };
}

[[nodiscard]] inline bool in_srgb_gamut(const Rgb& rgb, double eps = 1e-4) noexcept {
  return rgb.r >= -eps && rgb.r <= 1.0 + eps &&
         rgb.g >= -eps && rgb.g <= 1.0 + eps &&
         rgb.b >= -eps && rgb.b <= 1.0 + eps;
}

[[nodiscard]] inline Oklch lab_to_lch(const Oklab& lab) noexcept {
  double chroma = std::hypot(lab.a, lab.b);
  double hue_deg = 0.0;
  if (chroma > 1e-9) {
    hue_deg = std::atan2(lab.b, lab.a) * (180.0 / std::numbers::pi);
    if (hue_deg < 0.0) hue_deg += 360.0;
  }
  return Oklch{.l = lab.l, .c = chroma, .h = hue_deg};
}

[[nodiscard]] inline Oklab lch_to_lab(const Oklch& lch) noexcept {
  const double rad = lch.h * (std::numbers::pi / 180.0);
  return Oklab{
      .l = lch.l,
      .a = lch.c * std::cos(rad),
      .b = lch.c * std::sin(rad),
  };
}

[[nodiscard]] inline argb_t rgb_to_argb(const Rgb& rgb_in, std::uint32_t alpha = 0xFFu) noexcept {
  const auto to_byte = [](double v) -> std::uint32_t {
    const double clamped = clamp01(v);
    return static_cast<std::uint32_t>(std::lround(clamped * 255.0));
  };
  const std::uint32_t r = to_byte(rgb_in.r);
  const std::uint32_t g = to_byte(rgb_in.g);
  const std::uint32_t b = to_byte(rgb_in.b);
  return ((alpha & 0xFFu) << 24) | (r << 16) | (g << 8) | b;
}

[[nodiscard]] inline argb_t oklch_to_argb(Oklch lch) noexcept {
  lch.l = clamp01(lch.l);
  lch.c = std::max(0.0, lch.c);

  Oklab lab = lch_to_lab(lch);
  Rgb linear = oklab_to_linear_rgb(lab);

  if (!in_srgb_gamut(linear)) {
    double lo = 0.0;
    double hi = lch.c;
    for (int i = 0; i < 20; ++i) {
      const double mid = 0.5 * (lo + hi);
      Oklch probe = lch;
      probe.c = mid;
      const Rgb probe_linear = oklab_to_linear_rgb(lch_to_lab(probe));
      if (in_srgb_gamut(probe_linear)) {
        lo = mid;
      } else {
        hi = mid;
      }
    }
    lch.c = lo;
    linear = oklab_to_linear_rgb(lch_to_lab(lch));
  }

  const Rgb srgb{
      .r = clamp01(linear_to_srgb_channel(linear.r)),
      .g = clamp01(linear_to_srgb_channel(linear.g)),
      .b = clamp01(linear_to_srgb_channel(linear.b)),
  };
  return rgb_to_argb(srgb);
}

[[nodiscard]] inline Oklch argb_to_oklch(argb_t argb) noexcept {
  const double r = static_cast<double>((argb >> 16) & 0xFFu) / 255.0;
  const double g = static_cast<double>((argb >> 8) & 0xFFu) / 255.0;
  const double b = static_cast<double>(argb & 0xFFu) / 255.0;
  const Rgb linear{
      .r = srgb_to_linear_channel(r),
      .g = srgb_to_linear_channel(g),
      .b = srgb_to_linear_channel(b),
  };
  return lab_to_lch(linear_rgb_to_oklab(linear));
}

[[nodiscard]] inline double wrap_hue(double hue_deg) noexcept {
  double h = std::fmod(hue_deg, 360.0);
  if (h < 0.0) h += 360.0;
  return h;
}

// Convert M3 tone [0..100] to OKLab lightness [0..1].
[[nodiscard]] inline argb_t tone_from(double hue_deg, double chroma_scale, double tone) noexcept {
  const double t = std::clamp(tone, 0.0, 100.0);
  if (t <= 0.0) return 0xFF000000u;
  if (t >= 100.0) return 0xFFFFFFFFu;
  const Oklch lch{
      .l = t / 100.0,
      .c = std::max(0.0, chroma_scale),
      .h = wrap_hue(hue_deg),
  };
  return oklch_to_argb(lch);
}

struct StyleParams {
  double primary_chroma = 0.12;
  double secondary_chroma = 0.05;
  double tertiary_chroma = 0.11;
  double tertiary_hue_shift = 60.0;
  double neutral_chroma = 0.015;
  double neutral_variant_chroma = 0.025;
  double primary_hue_shift = 0.0;
};

[[nodiscard]] inline StyleParams style_params(PaletteStyle style) noexcept {
  switch (style) {
    case PaletteStyle::tonal_spot:
      return StyleParams{0.12, 0.05, 0.11, 60.0, 0.015, 0.025, 0.0};
    case PaletteStyle::vibrant:
      return StyleParams{0.18, 0.09, 0.16, 90.0, 0.025, 0.040, 0.0};
    case PaletteStyle::expressive:
      return StyleParams{0.17, 0.11, 0.17, 120.0, 0.020, 0.035, 18.0};
    case PaletteStyle::neutral:
      return StyleParams{0.045, 0.025, 0.050, 45.0, 0.008, 0.015, 0.0};
  }
  return StyleParams{};
}

}  // namespace detail

[[nodiscard]] inline argb_t make_tone_argb(double hue_deg, double chroma, double tone) noexcept {
  return detail::tone_from(hue_deg, chroma, tone);
}

[[nodiscard]] inline argb_t argb_with_alpha(argb_t argb, std::uint8_t alpha) noexcept {
  return (argb & 0x00FFFFFFu) | (static_cast<argb_t>(alpha) << 24);
}

[[nodiscard]] inline argb_t srgb_to_linear(argb_t argb) noexcept {
  const double r = detail::srgb_to_linear_channel(static_cast<double>((argb >> 16) & 0xFFu) / 255.0);
  const double g = detail::srgb_to_linear_channel(static_cast<double>((argb >> 8) & 0xFFu) / 255.0);
  const double b = detail::srgb_to_linear_channel(static_cast<double>(argb & 0xFFu) / 255.0);
  return detail::rgb_to_argb(detail::Rgb{r, g, b}, (argb >> 24) & 0xFFu);
}

ColorScheme build_scheme(std::uint32_t seed_argb, ThemeMode mode, PaletteStyle style) {
  const detail::Oklch seed = detail::argb_to_oklch(seed_argb);
  const detail::StyleParams p = detail::style_params(style);

  // Preserve achromatic/monochrome seeds as truly monochrome.
  const double chroma_factor = (seed.c < 0.01) ? 0.0 : std::clamp(seed.c / 0.12, 0.45, 1.0);
  const double primary_c = p.primary_chroma * chroma_factor;
  const double secondary_c = p.secondary_chroma * chroma_factor;
  const double tertiary_c = p.tertiary_chroma * chroma_factor;
  const double neutral_c = p.neutral_chroma * chroma_factor;
  const double neutral_variant_c = p.neutral_variant_chroma * chroma_factor;

  const double h_primary = detail::wrap_hue(seed.h + p.primary_hue_shift);
  const double h_secondary = detail::wrap_hue(seed.h + 10.0);
  const double h_tertiary = detail::wrap_hue(seed.h + p.tertiary_hue_shift);

  // Error palette uses standard crimson hue (~27 deg in OKLCH) when chromatic,
  // or slightly muted when monochrome.
  const double h_error = (chroma_factor == 0.0) ? seed.h : 27.0;
  const double error_c = 0.18 * (chroma_factor == 0.0 ? 0.0 : 1.0);

  const auto p_tone = [&](double tone) { return detail::tone_from(h_primary, primary_c, tone); };
  const auto s_tone = [&](double tone) { return detail::tone_from(h_secondary, secondary_c, tone); };
  const auto t_tone = [&](double tone) { return detail::tone_from(h_tertiary, tertiary_c, tone); };
  const auto e_tone = [&](double tone) { return detail::tone_from(h_error, error_c, tone); };
  const auto n_tone = [&](double tone) { return detail::tone_from(h_primary, neutral_c, tone); };
  const auto nv_tone = [&](double tone) { return detail::tone_from(h_primary, neutral_variant_c, tone); };

  ColorScheme scheme;
  scheme.scrim = 0xFF000000u;

  if (mode == ThemeMode::dark) {
    scheme.primary = p_tone(80.0);
    scheme.on_primary = p_tone(20.0);
    scheme.primary_container = p_tone(30.0);
    scheme.on_primary_container = p_tone(90.0);

    scheme.secondary = s_tone(80.0);
    scheme.on_secondary = s_tone(20.0);
    scheme.secondary_container = s_tone(30.0);
    scheme.on_secondary_container = s_tone(90.0);

    scheme.tertiary = t_tone(80.0);
    scheme.on_tertiary = t_tone(20.0);
    scheme.tertiary_container = t_tone(30.0);
    scheme.on_tertiary_container = t_tone(90.0);

    scheme.error = e_tone(80.0);
    scheme.on_error = e_tone(20.0);
    scheme.error_container = e_tone(30.0);
    scheme.on_error_container = e_tone(90.0);

    scheme.surface = n_tone(10.0);
    scheme.surface_dim = n_tone(6.0);
    scheme.surface_bright = n_tone(24.0);
    scheme.surface_container_lowest = n_tone(4.0);
    scheme.surface_container_low = n_tone(12.0);
    scheme.surface_container = n_tone(16.0);
    scheme.surface_container_high = n_tone(22.0);
    scheme.surface_container_highest = n_tone(28.0);

    scheme.on_surface = n_tone(90.0);
    scheme.on_surface_variant = nv_tone(80.0);
    scheme.outline = nv_tone(60.0);
    scheme.outline_variant = nv_tone(30.0);

    scheme.inverse_surface = n_tone(90.0);
    scheme.inverse_on_surface = n_tone(20.0);
    scheme.inverse_primary = p_tone(40.0);
  } else {
    scheme.primary = p_tone(40.0);
    scheme.on_primary = p_tone(100.0);
    scheme.primary_container = p_tone(90.0);
    scheme.on_primary_container = p_tone(10.0);

    scheme.secondary = s_tone(40.0);
    scheme.on_secondary = s_tone(100.0);
    scheme.secondary_container = s_tone(90.0);
    scheme.on_secondary_container = s_tone(10.0);

    scheme.tertiary = t_tone(40.0);
    scheme.on_tertiary = t_tone(100.0);
    scheme.tertiary_container = t_tone(90.0);
    scheme.on_tertiary_container = t_tone(10.0);

    scheme.error = e_tone(40.0);
    scheme.on_error = e_tone(99.0);
    scheme.error_container = e_tone(90.0);
    scheme.on_error_container = e_tone(10.0);

    scheme.surface = n_tone(98.0);
    scheme.surface_dim = n_tone(88.0);
    scheme.surface_bright = n_tone(98.0);
    scheme.surface_container_lowest = n_tone(100.0);
    scheme.surface_container_low = n_tone(96.0);
    scheme.surface_container = n_tone(94.0);
    scheme.surface_container_high = n_tone(92.0);
    scheme.surface_container_highest = n_tone(90.0);

    scheme.on_surface = n_tone(10.0);
    scheme.on_surface_variant = nv_tone(30.0);
    scheme.outline = nv_tone(50.0);
    scheme.outline_variant = nv_tone(80.0);

    scheme.inverse_surface = n_tone(20.0);
    scheme.inverse_on_surface = n_tone(95.0);
    scheme.inverse_primary = p_tone(80.0);
  }

  return scheme;
}

}  // namespace pradio::theme
