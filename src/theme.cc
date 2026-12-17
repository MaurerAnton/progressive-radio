// SPDX-License-Identifier: AGPL-3.0-only
// pradio.theme: concrete semantic ARGB paint roles derived from ColorScheme.
export module pradio.theme;

import std;
import pradio.core;
import pradio.theme.palette;

export namespace pradio::theme {

[[nodiscard]] inline argb_t with_alpha(argb_t argb, std::uint8_t alpha) noexcept {
  return (argb & 0x00FFFFFFu) | (static_cast<argb_t>(alpha) << 24);
}

[[nodiscard]] inline argb_t blend_argb(argb_t base, argb_t target, double amount) noexcept {
  const double t = std::clamp(amount, 0.0, 1.0);
  const auto mix = [t](std::uint32_t a, std::uint32_t b) -> std::uint32_t {
    return static_cast<std::uint32_t>(
        std::lround(static_cast<double>(a) * (1.0 - t) + static_cast<double>(b) * t));
  };
  const std::uint32_t alpha = (base >> 24) & 0xFFu;
  const std::uint32_t r = mix((base >> 16) & 0xFFu, (target >> 16) & 0xFFu);
  const std::uint32_t g = mix((base >> 8) & 0xFFu, (target >> 8) & 0xFFu);
  const std::uint32_t b = mix(base & 0xFFu, target & 0xFFu);
  return (alpha << 24) | (r << 16) | (g << 8) | b;
}

struct Paints {
  argb_t window_bg = 0;
  argb_t nav_bg = 0;
  argb_t card_bg = 0;
  argb_t card_elevated = 0;
  argb_t mini_player_bg = 0;
  argb_t text_primary = 0;
  argb_t text_secondary = 0;
  argb_t text_muted = 0;
  argb_t accent = 0;
  argb_t accent_hover = 0;
  argb_t accent_soft = 0;
  argb_t on_accent = 0;
  argb_t on_accent_soft = 0;
  argb_t unique_badge = 0;
  argb_t repeat_badge = 0;
  argb_t ad_badge = 0;
  argb_t probing_badge = 0;
  argb_t visualizer_bar = 0;
  argb_t visualizer_peak = 0;
  argb_t divider = 0;
  argb_t button_bg = 0;
  argb_t button_hover = 0;
  argb_t danger = 0;

  friend bool operator==(const Paints&, const Paints&) = default;
};

[[nodiscard]] inline ColorScheme scheme_from_appearance(const AppearanceConfig& appearance) {
  const SeedPreset& preset = seed_preset_at(appearance.seed_preset);
  return build_scheme(preset.argb, appearance.theme_mode, appearance.palette_style);
}

[[nodiscard]] inline Paints make_paints_from_scheme(const ColorScheme& scheme, ThemeMode mode) {
  Paints paints;
  const bool dark = (mode == ThemeMode::dark);

  paints.window_bg = scheme.surface;
  paints.nav_bg = scheme.surface_container_low;
  paints.card_bg = scheme.surface_container;
  paints.card_elevated = scheme.surface_container_high;
  paints.mini_player_bg = scheme.surface_container_high;

  paints.text_primary = scheme.on_surface;
  paints.text_secondary = scheme.on_surface_variant;
  paints.text_muted = with_alpha(scheme.on_surface_variant, dark ? 0x99u : 0xB3u);

  paints.accent = scheme.primary;
  paints.accent_hover = blend_argb(
      scheme.primary, dark ? 0xFFFFFFFFu : 0xFF000000u, dark ? 0.18 : 0.16);
  paints.accent_soft = scheme.primary_container;
  paints.on_accent = scheme.on_primary;
  paints.on_accent_soft = scheme.on_primary_container;

  // Distinct semantic status colors derived from tonal OKLCH hues:
  // - unique: emerald/teal (hue ~158)
  // - repeat: amber (hue ~76)
  // - ad: coral/error (hue ~27)
  // - probing: indigo/violet (hue ~276)
  const double badge_tone = dark ? 36.0 : 88.0;
  paints.unique_badge = make_tone_argb(158.0, 0.13, badge_tone);
  paints.repeat_badge = make_tone_argb(76.0, 0.14, dark ? 38.0 : 88.0);
  paints.ad_badge = make_tone_argb(27.0, 0.17, badge_tone);
  paints.probing_badge = make_tone_argb(276.0, 0.14, badge_tone);

  paints.visualizer_bar = scheme.primary;
  paints.visualizer_peak = make_tone_argb(276.0, 0.15, dark ? 82.0 : 42.0);
  paints.divider = scheme.outline_variant;
  paints.button_bg = scheme.surface_container_high;
  paints.button_hover = scheme.surface_container_highest;
  paints.danger = scheme.error;

  return paints;
}

[[nodiscard]] inline Paints make_paints(const AppearanceConfig& appearance) {
  const ColorScheme scheme = scheme_from_appearance(appearance);
  return make_paints_from_scheme(scheme, appearance.theme_mode);
}

}  // namespace pradio::theme
