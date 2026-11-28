#include "strata/themes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace strata::themes {

namespace {

[[nodiscard]] f32 srgb_to_linear(f32 x) noexcept
{
    return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
}

[[nodiscard]] f32 linear_to_srgb(f32 x) noexcept
{
    x = std::clamp(x, 0.0f, 1.0f);
    return x <= 0.0031308f ? 12.92f * x : 1.055f * std::pow(x, 1.0f / 2.4f) - 0.055f;
}

struct oklab {
    f32 l{}, a{}, b{}, alpha{1.0f};
};

[[nodiscard]] oklab color_to_oklab(color c) noexcept
{
    const f32 r = srgb_to_linear(static_cast<f32>(c.r) / 255.0f);
    const f32 g = srgb_to_linear(static_cast<f32>(c.g) / 255.0f);
    const f32 b = srgb_to_linear(static_cast<f32>(c.b) / 255.0f);

    const f32 l_ = std::cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
    const f32 m_ = std::cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
    const f32 s_ = std::cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);

    return {
        0.2104542553f * l_ + 0.7936177850f * m_ - 0.0040720468f * s_,
        1.9779984951f * l_ - 2.4285922050f * m_ + 0.4505937099f * s_,
        0.0259040371f * l_ + 0.7827717662f * m_ - 0.8086757660f * s_,
        static_cast<f32>(c.a) / 255.0f,
    };
}

struct lin_rgb {
    f32 r{}, g{}, b{};
};

[[nodiscard]] lin_rgb oklab_to_linear(f32 L, f32 a, f32 b) noexcept
{
    const f32 l_ = L + 0.3963377774f * a + 0.2158037573f * b;
    const f32 m_ = L - 0.1055613458f * a - 0.0638541728f * b;
    const f32 s_ = L - 0.0894841775f * a - 1.2914855480f * b;

    const f32 l = l_ * l_ * l_;
    const f32 m = m_ * m_ * m_;
    const f32 s = s_ * s_ * s_;

    return {
        +4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s,
        -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s,
        -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s,
    };
}

[[nodiscard]] bool in_srgb_gamut(const lin_rgb& c) noexcept
{
    return c.r >= -1.0e-4f && c.r <= 1.0001f && c.g >= -1.0e-4f && c.g <= 1.0001f && c.b >= -1.0e-4f && c.b <= 1.0001f;
}

[[nodiscard]] color oklab_to_color(oklab o) noexcept
{
    o.l = std::clamp(o.l, 0.0f, 1.0f);
    lin_rgb rgb = oklab_to_linear(o.l, o.a, o.b);
    if (!in_srgb_gamut(rgb)) {
        // binary-search chroma down toward the neutral axis to keep perceptual lightness and hue intact
        f32 lo = 0.0f, hi = 1.0f;
        for (int i = 0; i < 12; ++i) {
            const f32 mid = 0.5f * (lo + hi);
            if (in_srgb_gamut(oklab_to_linear(o.l, o.a * mid, o.b * mid))) { lo = mid; } else { hi = mid; }
        }
        rgb = oklab_to_linear(o.l, o.a * lo, o.b * lo);
    }
    const auto to_u8 = [](f32 v) { return static_cast<u8>(std::clamp(v * 255.0f + 0.5f, 0.0f, 255.0f)); };
    return {to_u8(linear_to_srgb(rgb.r)), to_u8(linear_to_srgb(rgb.g)), to_u8(linear_to_srgb(rgb.b)),
            to_u8(std::clamp(o.alpha, 0.0f, 1.0f))};
}

// relative luminance of an srgb colour (WCAG 2)
[[nodiscard]] f32 luminance(color c) noexcept
{
    return 0.2126f * srgb_to_linear(static_cast<f32>(c.r) / 255.0f) +
           0.7152f * srgb_to_linear(static_cast<f32>(c.g) / 255.0f) +
           0.0722f * srgb_to_linear(static_cast<f32>(c.b) / 255.0f);
}

// APCA-W3 (0.0.98G-4g) luminance with soft dark clamp
[[nodiscard]] f32 apca_y(color c) noexcept
{
    const auto lin = [](u8 v) { return std::pow(static_cast<f32>(v) / 255.0f, 2.4f); };
    f32 y = 0.2126729f * lin(c.r) + 0.7151522f * lin(c.g) + 0.0721750f * lin(c.b);
    if (y < 0.022f) { y += std::pow(0.022f - y, 1.414f); }
    return y;
}

} // namespace

oklch to_oklch(color c) noexcept
{
    const oklab o = color_to_oklab(c);
    const f32   C = std::hypot(o.a, o.b);
    f32         h = C > 1.0e-5f ? std::atan2(o.b, o.a) * (180.0f / std::numbers::pi_v<f32>) : 0.0f;
    if (h < 0.0f) { h += 360.0f; }
    return {o.l, C, h, o.alpha};
}

color from_oklch(oklch c) noexcept
{
    const f32 rad = c.h * (std::numbers::pi_v<f32> / 180.0f);
    const f32 ch  = std::max(c.c, 0.0f);
    return oklab_to_color({c.l, ch * std::cos(rad), ch * std::sin(rad), c.a});
}

color lerp_oklab(color a, color b, f32 t) noexcept
{
    t = std::clamp(t, 0.0f, 1.0f);
    const oklab oa = color_to_oklab(a);
    const oklab ob = color_to_oklab(b);
    return oklab_to_color({
        oa.l + (ob.l - oa.l) * t,
        oa.a + (ob.a - oa.a) * t,
        oa.b + (ob.b - oa.b) * t,
        oa.alpha + (ob.alpha - oa.alpha) * t,
    });
}

f32 contrast_ratio(color a, color b) noexcept
{
    const f32 la = luminance(a);
    const f32 lb = luminance(b);
    return (std::max(la, lb) + 0.05f) / (std::min(la, lb) + 0.05f);
}

f32 apca_contrast(color fg, color bg) noexcept
{
    const f32 yt = apca_y(fg);
    const f32 yb = apca_y(bg);
    if (std::abs(yb - yt) < 0.0005f) { return 0.0f; }
    if (yb > yt) {
        const f32 sapc = (std::pow(yb, 0.56f) - std::pow(yt, 0.57f)) * 1.14f;
        return sapc < 0.1f ? 0.0f : (sapc - 0.027f) * 100.0f;
    }
    const f32 sapc = (std::pow(yb, 0.65f) - std::pow(yt, 0.62f)) * 1.14f;
    return sapc > -0.1f ? 0.0f : (sapc + 0.027f) * 100.0f;
}

color ensure_apca_contrast(color fg, color bg, f32 min_abs_lc) noexcept
{
    min_abs_lc = std::clamp(min_abs_lc, 0.0f, 105.0f);
    if (std::abs(apca_contrast(fg, bg)) >= min_abs_lc) { return fg; }

    const oklch base  = to_oklch(fg);
    const f32   bg_l  = to_oklch(bg).l;
    const bool  go_up = bg_l < 0.55f;

    f32 lo = go_up ? base.l : 0.04f;
    f32 hi = go_up ? 0.99f : base.l;
    color best = from_oklch({go_up ? hi : lo, base.c, base.h, base.a});

    for (int i = 0; i < 14; ++i) {
        const f32   mid = 0.5f * (lo + hi);
        const color cand = from_oklch({mid, base.c, base.h, base.a});
        if (std::abs(apca_contrast(cand, bg)) >= min_abs_lc) {
            best = cand;
            if (go_up) { hi = mid; } else { lo = mid; }
        } else {
            if (go_up) { lo = mid; } else { hi = mid; }
        }
    }
    return best;
}

std::vector<contrast_issue> check_contrast(const style& s)
{
    struct pair {
        std::string_view name;
        color            fg;
        color            bg;
        f32              required;
    };
    const color base{s.window_bg.r, s.window_bg.g, s.window_bg.b, 255};
    const std::array<pair, 10> pairs = {{
        {"text on window", s.text, base, 4.5f},
        {"text on widget", s.text, s.widget_bg, 4.5f},
        {"text on title bar", s.text, s.title_bg, 4.5f},
        {"dim text on window", s.text_dim, base, 4.5f},
        {"dim text on widget", s.text_dim, s.widget_bg, 4.5f},
        {"accent on window", s.accent, base, 3.0f},
        {"success on window", s.success, base, 3.0f},
        {"warning on window", s.warning, base, 3.0f},
        {"error on window", s.error, base, 3.0f},
        {"border on window", s.widget_border, base, 1.3f},
    }};
    std::vector<contrast_issue> out;
    for (const pair& p : pairs) {
        const f32 ratio = contrast_ratio(p.fg, p.bg);
        if (ratio < p.required) { out.push_back({p.name, ratio, p.required}); }
    }
    return out;
}

} // namespace strata::themes
