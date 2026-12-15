// SPDX-License-Identifier: AGPL-3.0-only
module;
#include "tests.h"
export module pradio.test.theme;

import std;
import pradio.core;
import pradio.theme.palette;
import pradio.theme;

using namespace pradio;
using namespace pradio::theme;

PRADIO_TEST(theme, seed_presets_and_clamping) {
  EXPECT_EQ(kSeedPresets.size(), 8u);
  EXPECT_EQ(clamp_preset_index(-5), 0u);
  EXPECT_EQ(clamp_preset_index(999), kSeedPresets.size() - 1u);
  for (std::size_t i = 0; i < kSeedPresets.size(); ++i) {
    EXPECT_FALSE(kSeedPresets[i].name.empty());
    EXPECT_EQ((kSeedPresets[i].argb >> 24) & 0xFFu, 0xFFu);
  }
}

PRADIO_TEST(theme, dark_and_light_surface_contrast) {
  const auto dark = build_scheme(kSeedPresets[0].argb, ThemeMode::dark, PaletteStyle::tonal_spot);
  const auto light = build_scheme(kSeedPresets[0].argb, ThemeMode::light, PaletteStyle::tonal_spot);

  EXPECT_LT(srgb_to_linear(dark.surface), srgb_to_linear(dark.on_surface));
  EXPECT_GT(srgb_to_linear(light.surface), srgb_to_linear(light.on_surface));
  EXPECT_LT(srgb_to_linear(dark.surface), srgb_to_linear(light.surface));
  EXPECT_NE(dark.primary, dark.surface);
  EXPECT_NE(light.primary, light.surface);
}

PRADIO_TEST(theme, all_palette_styles_and_paints) {
  AppearanceConfig cfg;
  cfg.seed_preset = 1;
  cfg.theme_mode = ThemeMode::dark;

  cfg.palette_style = PaletteStyle::tonal_spot;
  const Paints p_tonal = make_paints(cfg);
  cfg.palette_style = PaletteStyle::vibrant;
  const Paints p_vibrant = make_paints(cfg);
  cfg.palette_style = PaletteStyle::expressive;
  const Paints p_expr = make_paints(cfg);
  cfg.palette_style = PaletteStyle::neutral;
  const Paints p_neut = make_paints(cfg);

  EXPECT_NE(p_tonal.accent, p_neut.accent);
  EXPECT_NE(p_vibrant.accent, p_expr.accent);
  EXPECT_NE(p_tonal.unique_badge, p_tonal.repeat_badge);
  EXPECT_NE(p_tonal.unique_badge, p_tonal.ad_badge);
  EXPECT_NE(p_tonal.repeat_badge, p_tonal.ad_badge);
  EXPECT_NE(p_tonal.probing_badge, p_tonal.ad_badge);
}

int main() { return pradio::tests::run(); }
