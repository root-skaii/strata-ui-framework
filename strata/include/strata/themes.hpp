#pragma once

#include "strata/config.hpp"
#include "strata/context.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

// ready-made themes and a text theme format. `ui.theme() = strata::themes::light();` between frames, or tweak members.
namespace strata::themes {

[[nodiscard]] constexpr style midnight() noexcept
{
    return {}; // the defaults
}

[[nodiscard]] constexpr style light() noexcept
{
    style s;
    s.window_bg     = color::from_hex(0xf6f7fbf6);
    s.title_bg      = color::from_hex(0xe9ecf4ff);
    s.border        = color::from_hex(0xcdd3e2ff);
    s.widget_bg     = color::from_hex(0xe4e8f2ff);
    s.widget_hover  = color::from_hex(0xd8deecff);
    s.widget_active = color::from_hex(0xc8d1e6ff);
    s.widget_border = color::from_hex(0xc3cadcff);
    s.accent        = color::from_hex(0x3b73f0ff);
    s.accent_hover  = color::from_hex(0x5a8bf5ff);
    s.text          = color::from_hex(0x1d2233ff);
    s.text_dim      = color::from_hex(0x6a7390ff);
    s.shadow        = color::from_hex(0x1a25404a);
    s.modal_dim     = color::from_hex(0x1a254070);
    s.gradient      = 0.06f;
    s.success       = color::from_hex(0x1f9d55ff); // (darker: they are read on white)
    s.warning       = color::from_hex(0xc2610cff);
    s.error         = color::from_hex(0xd92d3aff);
    s.series        = {color{0, 0, 0, 0}, color::from_hex(0x0f9488ff), color::from_hex(0xd97706ff),
                       color::from_hex(0xdb2777ff), color::from_hex(0x7c3aedff), color::from_hex(0x4d7c0fff)};
    return s;
}

[[nodiscard]] constexpr style ocean() noexcept
{
    style s;
    s.window_bg     = color::from_hex(0x0b1a24f2);
    s.title_bg      = color::from_hex(0x10283aff);
    s.border        = color::from_hex(0x1f4258ff);
    s.widget_bg     = color::from_hex(0x15303fff);
    s.widget_hover  = color::from_hex(0x1d4256ff);
    s.widget_active = color::from_hex(0x27556eff);
    s.widget_border = color::from_hex(0x235068ff);
    s.accent        = color::from_hex(0x19c2b4ff);
    s.accent_hover  = color::from_hex(0x3fdccfff);
    s.text          = color::from_hex(0xe3f4f6ff);
    s.text_dim      = color::from_hex(0x7fa5b0ff);
    s.rounding      = 10.0f;
    return s;
}

[[nodiscard]] constexpr style rose() noexcept
{
    style s;
    s.window_bg     = color::from_hex(0x1a1219f2);
    s.title_bg      = color::from_hex(0x261a25ff);
    s.border        = color::from_hex(0x4a2c46ff);
    s.widget_bg     = color::from_hex(0x2f2030ff);
    s.widget_hover  = color::from_hex(0x3d2a3eff);
    s.widget_active = color::from_hex(0x52374fff);
    s.widget_border = color::from_hex(0x573a53ff);
    s.accent        = color::from_hex(0xf0568fff);
    s.accent_hover  = color::from_hex(0xff7aa9ff);
    s.text          = color::from_hex(0xf6e8f0ff);
    s.text_dim      = color::from_hex(0xb08aa4ff);
    s.rounding      = 14.0f;
    s.shadow_blur   = 22.0f;
    return s;
}

[[nodiscard]] constexpr style dracula() noexcept
{
    style s;
    s.window_bg     = color::from_hex(0x282a36f2);
    s.title_bg      = color::from_hex(0x21222cff);
    s.border        = color::from_hex(0x44475aff);
    s.widget_bg     = color::from_hex(0x343746ff);
    s.widget_hover  = color::from_hex(0x3e4154ff);
    s.widget_active = color::from_hex(0x4d5170ff);
    s.widget_border = color::from_hex(0x44475aff);
    s.accent        = color::from_hex(0xbd93f9ff);
    s.accent_hover  = color::from_hex(0xd0b0ffff);
    s.text          = color::from_hex(0xf8f8f2ff);
    s.text_dim      = color::from_hex(0x8b96c4ff);
    return s;
}

[[nodiscard]] constexpr style nord() noexcept
{
    style s;
    s.window_bg     = color::from_hex(0x2e3440f2);
    s.title_bg      = color::from_hex(0x272c36ff);
    s.border        = color::from_hex(0x434c5eff);
    s.widget_bg     = color::from_hex(0x3b4252ff);
    s.widget_hover  = color::from_hex(0x434c5eff);
    s.widget_active = color::from_hex(0x4c566aff);
    s.widget_border = color::from_hex(0x4c566aff);
    s.accent        = color::from_hex(0x88c0d0ff);
    s.accent_hover  = color::from_hex(0xa3d4e2ff);
    s.text          = color::from_hex(0xeceff4ff);
    s.text_dim      = color::from_hex(0x9aa5bbff);
    s.rounding      = 6.0f;
    return s;
}

[[nodiscard]] constexpr style solarized_dark() noexcept
{
    style s;
    s.window_bg     = color::from_hex(0x002b36f2);
    s.title_bg      = color::from_hex(0x073642ff);
    s.border        = color::from_hex(0x1c4b58ff);
    s.widget_bg     = color::from_hex(0x0a3d4bff);
    s.widget_hover  = color::from_hex(0x104a5aff);
    s.widget_active = color::from_hex(0x175a6cff);
    s.widget_border = color::from_hex(0x1f5566ff);
    s.accent        = color::from_hex(0x268bd2ff);
    s.accent_hover  = color::from_hex(0x4aa3e6ff);
    s.text          = color::from_hex(0xeee8d5ff);
    s.text_dim      = color::from_hex(0x839496ff);
    return s;
}

[[nodiscard]] constexpr style solarized_light() noexcept
{
    style s;
    s.window_bg     = color::from_hex(0xfdf6e3f6);
    s.title_bg      = color::from_hex(0xeee8d5ff);
    s.border        = color::from_hex(0xd9d2bcff);
    s.widget_bg     = color::from_hex(0xf0e9d2ff);
    s.widget_hover  = color::from_hex(0xe7dfc6ff);
    s.widget_active = color::from_hex(0xdcd3b6ff);
    s.widget_border = color::from_hex(0xd3cbb2ff);
    s.accent        = color::from_hex(0x268bd2ff);
    s.accent_hover  = color::from_hex(0x4aa3e6ff);
    s.text          = color::from_hex(0x586e75ff);
    s.text_dim      = color::from_hex(0x93a1a1ff);
    s.shadow        = color::from_hex(0x50402040);
    s.modal_dim     = color::from_hex(0x50402060);
    s.gradient      = 0.05f;
    s.success       = color::from_hex(0x859900ff); // solarized green / orange / red
    s.warning       = color::from_hex(0xcb4b16ff);
    s.error         = color::from_hex(0xdc322fff);
    return s;
}

[[nodiscard]] constexpr style high_contrast() noexcept
{
    style s;
    s.window_bg     = color::from_hex(0x000000ff);
    s.title_bg      = color::from_hex(0x000000ff);
    s.border        = color::from_hex(0xffffffff);
    s.widget_bg     = color::from_hex(0x101010ff);
    s.widget_hover  = color::from_hex(0x303030ff);
    s.widget_active = color::from_hex(0x505050ff);
    s.widget_border = color::from_hex(0xffffffff);
    s.accent        = color::from_hex(0xffdd00ff);
    s.accent_hover  = color::from_hex(0xffee66ff);
    s.text          = color::from_hex(0xffffffff);
    s.text_dim      = color::from_hex(0xc8c8c8ff);
    s.shadow        = color::from_hex(0x00000000);
    s.border_width  = 2.0f;
    s.gradient      = 0.0f;
    s.shadow_blur   = 0.0f;
    s.success       = color::from_hex(0x3ff23fff); // pure bright hues: meaning must not rely on subtle shades
    s.warning       = color::from_hex(0xffdd00ff);
    s.error         = color::from_hex(0xff4040ff);
    return s;
}

[[nodiscard]] constexpr style forest() noexcept
{
    style s;
    s.window_bg     = color::from_hex(0x101a14f2);
    s.title_bg      = color::from_hex(0x16261cff);
    s.border        = color::from_hex(0x2b4a36ff);
    s.widget_bg     = color::from_hex(0x1c3324ff);
    s.widget_hover  = color::from_hex(0x25422fff);
    s.widget_active = color::from_hex(0x30553dff);
    s.widget_border = color::from_hex(0x2f5240ff);
    s.accent        = color::from_hex(0x7bc74dff);
    s.accent_hover  = color::from_hex(0x9be070ff);
    s.text          = color::from_hex(0xe6f2e4ff);
    s.text_dim      = color::from_hex(0x8fae94ff);
    s.rounding      = 9.0f;
    return s;
}

// phosphor terminal: amber on brown-black, flat
[[nodiscard]] constexpr style amber() noexcept
{
    style s;
    s.window_bg     = color::from_hex(0x140d02f2);
    s.title_bg      = color::from_hex(0x1e1404ff);
    s.border        = color::from_hex(0x4d3408ff);
    s.widget_bg     = color::from_hex(0x2a1c06ff);
    s.widget_hover  = color::from_hex(0x38260aff);
    s.widget_active = color::from_hex(0x4a3210ff);
    s.widget_border = color::from_hex(0x5a3d0cff);
    s.accent        = color::from_hex(0xffb000ff);
    s.accent_hover  = color::from_hex(0xffc940ff);
    s.text          = color::from_hex(0xffd27fff);
    s.text_dim      = color::from_hex(0xa87b2aff);
    s.rounding      = 3.0f;
    s.gradient      = 0.0f;
    return s;
}

// translucent panels for `window_flags::acrylic`; flat tints without blur
[[nodiscard]] constexpr style glass() noexcept
{
    style s;
    s.window_bg     = color::from_hex(0x1b2233d8);
    s.title_bg      = color::from_hex(0x232c4290);
    s.border        = color::from_hex(0xffffff30);
    s.widget_bg     = color::from_hex(0xffffff1c);
    s.widget_hover  = color::from_hex(0xffffff2c);
    s.widget_active = color::from_hex(0xffffff3c);
    s.widget_border = color::from_hex(0xffffff28);
    s.accent        = color::from_hex(0x6ea8ffff);
    s.accent_hover  = color::from_hex(0x93bfffff);
    s.text          = color::from_hex(0xf4f7ffff);
    s.text_dim      = color::from_hex(0xb4bfd6ff);
    s.shadow        = color::from_hex(0x00000070);
    s.rounding      = 12.0f;
    s.gradient      = 0.04f;
    s.blur_radius   = 22.0f;
    s.acrylic_alpha = 0.75f;
    s.acrylic_saturation = 1.35f;
    s.acrylic_brightness = 1.05f;
    s.popup_acrylic = 1.0f;
    return s;
}

// neutral charcoal surfaces with hairline borders and generous spacing
[[nodiscard]] constexpr style obsidian() noexcept
{
    style s;
    s.padding       = 15.0f;
    s.item_spacing  = 9.0f;
    s.rounding      = 7.0f;
    s.border_width  = 1.0f;
    s.shadow_blur   = 20.0f;
    s.gradient      = 0.025f;
    s.frame_padding = {11.0f, 6.0f};
    s.window_bg     = color::from_hex(0x111216f8);
    s.title_bg      = color::from_hex(0x16181eff);
    s.border        = color::from_hex(0x23262fff);
    s.widget_bg     = color::from_hex(0x1a1c23ff);
    s.widget_hover  = color::from_hex(0x232630ff);
    s.widget_active = color::from_hex(0x2c303dff);
    s.widget_border = color::from_hex(0x2a2e39ff);
    s.accent        = color::from_hex(0x5e8bffff);
    s.accent_hover  = color::from_hex(0x7ca1ffff);
    s.text          = color::from_hex(0xf0f2f6ff);
    s.text_dim      = color::from_hex(0x8d94a5ff);
    s.shadow        = color::from_hex(0x000000c8);
    s.modal_dim     = color::from_hex(0x050608b8);
    s.success       = color::from_hex(0x3ecf8eff);
    s.warning       = color::from_hex(0xf0a848ff);
    s.error         = color::from_hex(0xf05d6cff);
    s.series        = {color{0, 0, 0, 0}, color::from_hex(0x3ecf8eff), color::from_hex(0xf0a848ff),
                       color::from_hex(0xe86ca8ff), color::from_hex(0xa78bfaff), color::from_hex(0x38bdf8ff)};
    return s;
}

// chamfered tactical HUD: 45-degree bevelled corners with a sharp top-right accent edge
[[nodiscard]] constexpr style tactical() noexcept
{
    style s;
    s.padding         = 12.0f;
    s.item_spacing    = 7.0f;
    s.rounding        = 9.0f;
    s.corner_shape    = corner_kind::chamfer;
    s.corner_mask     = corners::tl | corners::br | corners::bl;
    s.border_width    = 1.0f;
    s.shadow_blur     = 18.0f;
    s.gaussian_shadow = true;
    s.gradient        = 0.05f;
    s.window_bg       = color::from_hex(0x0c1118f4);
    s.title_bg        = color::from_hex(0x131c26ff);
    s.border          = color::from_hex(0x283a4eff);
    s.widget_bg       = color::from_hex(0x15202cff);
    s.widget_hover    = color::from_hex(0x1d2d3eff);
    s.widget_active   = color::from_hex(0x273c52ff);
    s.widget_border   = color::from_hex(0x314a62ff);
    s.accent          = color::from_hex(0xf59e0bff);
    s.accent_hover    = color::from_hex(0xfbbf24ff);
    s.text            = color::from_hex(0xe6f0f8ff);
    s.text_dim        = color::from_hex(0x88a2baff);
    s.shadow          = color::from_hex(0x000000cc);
    s.success         = color::from_hex(0x34d399ff);
    s.warning         = color::from_hex(0xfbbf24ff);
    s.error           = color::from_hex(0xf87171ff);
    s.series          = {color{0, 0, 0, 0}, color::from_hex(0x38bdf8ff), color::from_hex(0x34d399ff),
                         color::from_hex(0xf472b6ff), color::from_hex(0xa78bfaff), color::from_hex(0xfb7185ff)};
    return s;
}

// squircle liquid glass: continuous-curvature corners, optical erf shadow, and bevel refraction
[[nodiscard]] constexpr style prism() noexcept
{
    style s              = glass();
    s.rounding           = 14.0f;
    s.corner_shape       = corner_kind::squircle;
    s.corner_mask        = corners::all;
    s.shadow_blur        = 24.0f;
    s.gaussian_shadow    = true;
    s.glass_refract      = true;
    s.blur_radius        = 24.0f;
    s.acrylic_alpha      = 0.68f;
    s.acrylic_saturation = 1.45f;
    s.acrylic_brightness = 1.08f;
    s.widget_bg          = color::from_hex(0x232d4490);
    s.widget_hover       = color::from_hex(0x2e3b58aa);
    s.widget_active      = color::from_hex(0x3a4a6ec0);
    s.widget_border      = color::from_hex(0x6b7ea068);
    s.accent             = color::from_hex(0x74b2ffff);
    s.accent_hover       = color::from_hex(0x9bc8ffff);
    return s;
}

// built-in themes by name: midnight, light, ocean, rose, dracula, nord, solarized_dark, solarized_light,
// high_contrast, forest, amber, glass, obsidian, tactical, prism
[[nodiscard]] std::span<const std::string_view> names() noexcept;
// case-insensitive; false (`out` untouched) if unknown
[[nodiscard]] bool by_name(std::string_view name, style& out) noexcept;

// the theme matching system settings (win32_platform::appearance()): high contrast if on, else midnight / light,
// with the system accent if known (alpha 0 = theme's). re-apply on win32_platform::appearance_changed().
// inline so callers that follow the system theme do not pull in the named-theme registry or theme parser
[[nodiscard]] inline style for_appearance(bool dark, bool high_contrast, color accent = color{0, 0, 0, 0},
                                          bool reduced_motion = false) noexcept
{
    if (high_contrast) {
        style hc = themes::high_contrast(); // (its own accent: the system one may not have the contrast this needs)
        hc.reduce_motion = reduced_motion;
        return hc;
    }
    style s = dark ? midnight() : light();
    s.reduce_motion = reduced_motion;
    if (accent.a != 0) {
        accent.a       = 255;
        s.accent       = accent;
        s.accent_hover = lerp(accent, dark ? color{255, 255, 255, 255} : color{0, 0, 0, 255}, 0.2f);
    }
    return s;
}

// perceptual OKLCH colour (Bjorn Ottosson's Oklab in polar form): L in [0, 1], C >= 0, H in degrees [0, 360)
struct oklch {
    f32 l{};
    f32 c{};
    f32 h{};
    f32 a{1.0f};
};

[[nodiscard]] oklch to_oklch(color c) noexcept;
// converts OKLCH to sRGB, reducing chroma if out of gamut to preserve perceptual lightness and hue
[[nodiscard]] color from_oklch(oklch c) noexcept;
// perceptually uniform interpolation in Oklab (avoids desaturated midtones of sRGB lerp)
[[nodiscard]] color lerp_oklab(color a, color b, f32 t) noexcept;

// WCAG 2 contrast ratio of two colours, 1 (same) to 21 (black on white); alpha is ignored
[[nodiscard]] f32 contrast_ratio(color a, color b) noexcept;

// APCA-W3 perceptual contrast (Lc): positive for dark text on light bg (~0..+106), negative for light on dark (~0..-108)
[[nodiscard]] f32 apca_contrast(color fg, color bg) noexcept;

// nudges `fg` lightness in OKLCH until |apca_contrast(out, bg)| >= min_abs_lc (or returns `fg` if already compliant)
[[nodiscard]] color ensure_apca_contrast(color fg, color bg, f32 min_abs_lc = 60.0f) noexcept;

// seed parameters for algorithmic OKLCH theme generation
struct theme_seed {
    bool        dark            = true;
    f32         accent_hue      = 255.0f; // OKLCH hue in degrees [0, 360)
    f32         accent_chroma   = 0.16f;  // 0 = neutral monochrome, ~0.14..0.22 = vivid
    f32         surface_tint    = 0.018f; // neutral panel chroma tinted toward accent_hue
    f32         rounding        = 8.0f;
    corner_kind corner_shape    = corner_kind::round;
    corners     corner_mask     = corners::all;
    bool        glass           = false;
    bool        gaussian_shadow = true;
};

// synthesizes a complete, APCA-checked style from a seed
[[nodiscard]] style generate(const theme_seed& seed) noexcept;

// a colour pair of a theme that reads poorly
struct contrast_issue {
    std::string_view pair;     // "text on window", "dim text on widget", ...
    f32              ratio{};
    f32              required{}; // 4.5 for text, 3 for the accent and status colours
};
// the pairs of `s` below their minimum; empty = fine. the inspector window lists them for the live theme
[[nodiscard]] std::vector<contrast_issue> check_contrast(const style& s);

// theme files: `key = value` per line; blank lines and `#`, `;`, `//` lines are comments.
//     # my theme
//     base          = nord                (optional built-in base, must come first)
//     rounding      = 10
//     accent        = #ff8800             (#rgb, #rgba, #rrggbb or #rrggbbaa)
//     window_bg     = #14161df4
// keys are style members (frame_padding is frame_padding_x / _y).
struct theme_result {
    std::size_t applied{};  // keys that were read
    std::size_t unknown{};  // keys that are not style members
    std::size_t invalid{};  // values that could not be read
    std::size_t first_problem_line{}; // 1-based line of the first bad entry, 0 if none
    [[nodiscard]] bool ok() const noexcept { return unknown == 0 && invalid == 0; }
};

// writes every member; `name` becomes a first-line comment
[[nodiscard]] std::string to_string(const style& s, std::string_view name = {});
// changes only what the text sets (partial themes on top of `s`)
theme_result from_string(std::string_view text, style& s);
// utf-8 path; false if the file cannot be written / read
[[nodiscard]] bool save_file(std::string_view path, const style& s, std::string_view name = {});
[[nodiscard]] bool load_file(std::string_view path, style& s, theme_result* result = nullptr);

// a theme as a config section (config.hpp), same keys as a theme file
void          to_config(config& cfg, const style& s, std::string_view section = "theme");
theme_result  from_config(const config& cfg, style& s, std::string_view section = "theme");

// lightweight polling hot-reloader for .theme files (no background threads or OS watchers)
class theme_watcher {
public:
    explicit theme_watcher(std::string path, f32 poll_interval_s = 0.25f) noexcept;

    // call once per frame with `dt`; returns true when the file was loaded or reloaded into `s`
    [[nodiscard]] bool poll(style& s, f32 dt, theme_result* result = nullptr);
    void               reset() noexcept;
    [[nodiscard]] std::string_view path() const noexcept { return path_; }

private:
    std::string path_;
    f32         interval_{0.25f};
    f32         accum_{0.0f};
    i64         last_stamp_{0};
    bool        loaded_{false};
};

} // namespace strata::themes
