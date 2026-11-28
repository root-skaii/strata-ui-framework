#include "strata/themes.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace strata::themes {

namespace {

[[nodiscard]] bool iequals(std::string_view a, std::string_view b) noexcept
{
    if (a.size() != b.size()) { return false; }
    for (std::size_t i = 0; i < a.size(); ++i) {
        char x = a[i];
        char y = b[i];
        if (x >= 'A' && x <= 'Z') { x = static_cast<char>(x - 'A' + 'a'); }
        if (y >= 'A' && y <= 'Z') { y = static_cast<char>(y - 'A' + 'a'); }
        if (x != y) { return false; }
    }
    return true;
}

} // namespace

std::span<const std::string_view> names() noexcept
{
    static constexpr std::array<std::string_view, 15> registry_names = {
        "midnight", "light", "ocean", "rose", "dracula", "nord", "solarized_dark", "solarized_light",
        "high_contrast", "forest", "amber", "glass", "obsidian", "tactical", "prism"};
    return registry_names;
}

bool by_name(std::string_view name, style& out) noexcept
{
    struct named_theme {
        std::string_view name;
        style (*make)() noexcept;
    };
    static constexpr std::array<named_theme, 15> registry = {{
        {"midnight", &midnight},
        {"light", &light},
        {"ocean", &ocean},
        {"rose", &rose},
        {"dracula", &dracula},
        {"nord", &nord},
        {"solarized_dark", &solarized_dark},
        {"solarized_light", &solarized_light},
        {"high_contrast", &high_contrast},
        {"forest", &forest},
        {"amber", &amber},
        {"glass", &glass},
        {"obsidian", &obsidian},
        {"tactical", &tactical},
        {"prism", &prism},
    }};
    for (const named_theme& t : registry) {
        if (iequals(t.name, name)) {
            out = t.make();
            return true;
        }
    }
    return false;
}

style generate(const theme_seed& seed) noexcept
{
    style s;
    const f32 h  = std::fmod(std::fmod(seed.accent_hue, 360.0f) + 360.0f, 360.0f);
    const f32 ac = std::clamp(seed.accent_chroma, 0.0f, 0.28f);
    const f32 st = std::clamp(seed.surface_tint, 0.0f, 0.08f);

    s.rounding        = std::clamp(seed.rounding, 0.0f, 24.0f);
    s.corner_shape    = seed.corner_shape;
    s.corner_mask     = seed.corner_mask;
    s.gaussian_shadow = seed.gaussian_shadow;
    s.glass_refract   = seed.glass;

    if (seed.dark) {
        s.window_bg     = from_oklch({0.18f, st, h, seed.glass ? 0.84f : 0.96f});
        s.title_bg      = from_oklch({0.22f, st * 1.1f, h, seed.glass ? 0.65f : 1.0f});
        s.border        = from_oklch({0.34f, st * 1.3f, h, seed.glass ? 0.28f : 1.0f});
        s.widget_bg     = from_oklch({0.25f, st * 1.15f, h, seed.glass ? 0.22f : 1.0f});
        s.widget_hover  = from_oklch({0.31f, st * 1.25f, h, seed.glass ? 0.30f : 1.0f});
        s.widget_active = from_oklch({0.37f, st * 1.35f, h, seed.glass ? 0.38f : 1.0f});
        s.widget_border = from_oklch({0.37f, st * 1.35f, h, seed.glass ? 0.30f : 1.0f});
        s.shadow        = color{0, 0, 0, seed.glass ? u8{130} : u8{185}};
        s.modal_dim     = color{4, 6, 10, 175};
        s.gradient      = seed.glass ? 0.04f : 0.07f;
    } else {
        s.window_bg     = from_oklch({0.97f, st * 0.45f, h, seed.glass ? 0.86f : 0.97f});
        s.title_bg      = from_oklch({0.93f, st * 0.6f, h, seed.glass ? 0.72f : 1.0f});
        s.border        = from_oklch({0.83f, st * 0.9f, h, 1.0f});
        s.widget_bg     = from_oklch({0.91f, st * 0.65f, h, 1.0f});
        s.widget_hover  = from_oklch({0.87f, st * 0.8f, h, 1.0f});
        s.widget_active = from_oklch({0.82f, st * 0.95f, h, 1.0f});
        s.widget_border = from_oklch({0.80f, st * 0.9f, h, 1.0f});
        s.shadow        = color{20, 28, 48, 72};
        s.modal_dim     = color{20, 28, 48, 110};
        s.gradient      = 0.05f;
    }

    const color base{s.window_bg.r, s.window_bg.g, s.window_bg.b, 255};
    const color wbg{s.widget_bg.r, s.widget_bg.g, s.widget_bg.b, 255};

    s.text         = ensure_apca_contrast(from_oklch({seed.dark ? 0.94f : 0.22f, st * 0.4f, h, 1.0f}), base, 85.0f);
    s.text_dim     = ensure_apca_contrast(from_oklch({seed.dark ? 0.68f : 0.46f, st * 0.7f, h, 1.0f}), wbg, 52.0f);
    s.accent       = ensure_apca_contrast(from_oklch({seed.dark ? 0.70f : 0.54f, ac, h, 1.0f}), base, 52.0f);
    const oklch ao = to_oklch(s.accent);
    s.accent_hover = from_oklch({std::clamp(ao.l + (seed.dark ? 0.07f : -0.06f), 0.1f, 0.95f), ao.c, ao.h, 1.0f});

    // semantic status hues anchored in OKLCH and contrast-verified against the panel background
    s.success = ensure_apca_contrast(from_oklch({seed.dark ? 0.74f : 0.54f, 0.16f, 150.0f, 1.0f}), base, 50.0f);
    s.warning = ensure_apca_contrast(from_oklch({seed.dark ? 0.78f : 0.58f, 0.15f, 75.0f, 1.0f}), base, 50.0f);
    s.error   = ensure_apca_contrast(from_oklch({seed.dark ? 0.68f : 0.53f, 0.19f, 22.0f, 1.0f}), base, 50.0f);

    // 5 evenly spaced secondary series hues around the wheel (slot 0 follows accent)
    s.series[0] = color{0, 0, 0, 0};
    for (std::size_t i = 1; i < s.series.size(); ++i) {
        const f32 sh = std::fmod(h + static_cast<f32>(i) * 60.0f, 360.0f);
        s.series[i]  = ensure_apca_contrast(from_oklch({seed.dark ? 0.72f : 0.55f, std::max(ac, 0.14f), sh, 1.0f}), base, 48.0f);
    }

    if (seed.glass) {
        s.blur_radius        = 22.0f;
        s.acrylic_alpha      = 0.72f;
        s.acrylic_saturation = 1.40f;
        s.acrylic_brightness = seed.dark ? 1.06f : 1.02f;
        s.popup_acrylic      = 1.0f;
    }
    return s;
}

} // namespace strata::themes
