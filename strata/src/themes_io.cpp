#include "strata/themes.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <system_error>

namespace strata::themes {

namespace {

struct number_key {
    std::string_view name;
    f32 style::*     member;
};
struct color_key {
    std::string_view name;
    color style::*   member;
};

constexpr std::array<number_key, 16> number_keys = {{
    {"padding", &style::padding},
    {"item_spacing", &style::item_spacing},
    {"rounding", &style::rounding},
    {"border_width", &style::border_width},
    {"shadow_blur", &style::shadow_blur},
    {"gradient", &style::gradient},
    {"anim_speed", &style::anim_speed},
    {"blur_radius", &style::blur_radius},
    {"acrylic_alpha", &style::acrylic_alpha},
    {"acrylic_noise", &style::acrylic_noise},
    {"acrylic_saturation", &style::acrylic_saturation},
    {"acrylic_brightness", &style::acrylic_brightness},
    {"popup_acrylic", &style::popup_acrylic},
    {"tooltip_delay_s", &style::tooltip_delay_s},
    {"text_contrast", &style::text_contrast},
    {"scroll_speed", &style::scroll_speed},
}};

constexpr std::array<color_key, 16> color_keys = {{
    {"window_bg", &style::window_bg},
    {"title_bg", &style::title_bg},
    {"border", &style::border},
    {"widget_bg", &style::widget_bg},
    {"widget_hover", &style::widget_hover},
    {"widget_active", &style::widget_active},
    {"widget_border", &style::widget_border},
    {"accent", &style::accent},
    {"accent_hover", &style::accent_hover},
    {"text", &style::text},
    {"text_dim", &style::text_dim},
    {"shadow", &style::shadow},
    {"modal_dim", &style::modal_dim},
    {"success", &style::success},
    {"warning", &style::warning},
    {"error", &style::error},
}};

// "series_1" .. "series_6": the chart palette (series_1 = 00000000 follows the accent)
[[nodiscard]] int series_index(std::string_view key) noexcept
{
    if (key.size() != 8 || !(key.starts_with("series_") || key.starts_with("SERIES_") || key.starts_with("Series_"))) { return -1; }
    const char d = key[7];
    return d >= '1' && d <= '6' ? d - '1' : -1;
}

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

[[nodiscard]] std::string_view trim(std::string_view s) noexcept
{
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) { s.remove_prefix(1); }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) { s.remove_suffix(1); }
    return s;
}

[[nodiscard]] bool parse_color(std::string_view s, color& out) noexcept
{
    if (!s.empty() && s.front() == '#') { s.remove_prefix(1); }
    if (s.size() != 3 && s.size() != 4 && s.size() != 6 && s.size() != 8) { return false; }
    std::array<u8, 8> nib{};
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char ch = s[i];
        if (ch >= '0' && ch <= '9')      { nib[i] = static_cast<u8>(ch - '0'); }
        else if (ch >= 'a' && ch <= 'f') { nib[i] = static_cast<u8>(ch - 'a' + 10); }
        else if (ch >= 'A' && ch <= 'F') { nib[i] = static_cast<u8>(ch - 'A' + 10); }
        else { return false; }
    }
    if (s.size() <= 4) {
        const auto dbl = [&](std::size_t i) { return static_cast<u8>(nib[i] * 17); };
        out = color{dbl(0), dbl(1), dbl(2), s.size() == 4 ? dbl(3) : u8{255}};
    } else {
        const auto byte = [&](std::size_t i) { return static_cast<u8>(nib[i] * 16 + nib[i + 1]); };
        out = color{byte(0), byte(2), byte(4), s.size() == 8 ? byte(6) : u8{255}};
    }
    return true;
}

[[nodiscard]] std::string_view corner_shape_name(corner_kind k) noexcept
{
    switch (k) {
    case corner_kind::chamfer:  return "chamfer";
    case corner_kind::squircle: return "squircle";
    case corner_kind::scoop:    return "scoop";
    default:                    return "round";
    }
}

[[nodiscard]] bool parse_corner_shape(std::string_view s, corner_kind& out) noexcept
{
    if (iequals(s, "round"))    { out = corner_kind::round;    return true; }
    if (iequals(s, "chamfer"))  { out = corner_kind::chamfer;  return true; }
    if (iequals(s, "bevel"))    { out = corner_kind::chamfer;  return true; }
    if (iequals(s, "squircle")) { out = corner_kind::squircle; return true; }
    if (iequals(s, "scoop"))    { out = corner_kind::scoop;    return true; }
    return false;
}

[[nodiscard]] bool parse_bool(std::string_view s, bool& out) noexcept
{
    if (iequals(s, "true") || s == "1" || iequals(s, "yes") || iequals(s, "on"))   { out = true;  return true; }
    if (iequals(s, "false") || s == "0" || iequals(s, "no") || iequals(s, "off"))  { out = false; return true; }
    return false;
}

void append_corner_mask(std::string& out, corners m)
{
    if (m == corners::all)    { out += "all"; return; }
    if (m == corners::none)   { out += "none"; return; }
    if (m == corners::top)    { out += "top"; return; }
    if (m == corners::bottom) { out += "bottom"; return; }
    bool any = false;
    const auto add = [&](corners c, std::string_view name) {
        if (has_corner(m, c)) {
            if (any) { out.push_back(','); }
            out += name;
            any = true;
        }
    };
    add(corners::tl, "tl");
    add(corners::tr, "tr");
    add(corners::br, "br");
    add(corners::bl, "bl");
}

[[nodiscard]] bool parse_corner_mask(std::string_view s, corners& out) noexcept
{
    if (iequals(s, "all"))    { out = corners::all;    return true; }
    if (iequals(s, "none"))   { out = corners::none;   return true; }
    if (iequals(s, "top"))    { out = corners::top;    return true; }
    if (iequals(s, "bottom")) { out = corners::bottom; return true; }
    corners mask = corners::none;
    bool    any  = false;
    while (!s.empty()) {
        const std::size_t sep = s.find_first_of(",| ");
        const std::string_view tok = trim(s.substr(0, sep));
        s = sep == std::string_view::npos ? std::string_view{} : trim(s.substr(sep + 1));
        if (tok.empty()) { continue; }
        if (iequals(tok, "tl"))      { mask = mask | corners::tl; any = true; }
        else if (iequals(tok, "tr")) { mask = mask | corners::tr; any = true; }
        else if (iequals(tok, "br")) { mask = mask | corners::br; any = true; }
        else if (iequals(tok, "bl")) { mask = mask | corners::bl; any = true; }
        else { return false; }
    }
    if (!any) { return false; }
    out = mask;
    return true;
}

[[nodiscard]] bool parse_number(std::string_view s, f32& out) noexcept
{
    if (s.empty()) { return false; }
    f32 v{};
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    if (r.ec != std::errc{} || r.ptr != s.data() + s.size()) { return false; }
    out = v;
    return true;
}

void append_color(std::string& out, color c)
{
    constexpr char digits[] = "0123456789abcdef";
    out.push_back('#');
    for (const u8 v : {c.r, c.g, c.b, c.a}) {
        out.push_back(digits[v >> 4]);
        out.push_back(digits[v & 15]);
    }
}

void append_number(std::string& out, f32 v)
{
    std::array<char, 32> buf;
    const auto r = std::to_chars(buf.data(), buf.data() + buf.size(), v);
    out.append(buf.data(), r.ptr);
}

#ifdef _WIN32
[[nodiscard]] std::wstring widen(std::string_view s)
{
    std::wstring out(s.size(), L'\0');
    if (!s.empty()) {
        const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), static_cast<int>(out.size()));
        out.resize(static_cast<std::size_t>(n > 0 ? n : 0));
    }
    return out;
}
#endif

[[nodiscard]] FILE* open_utf8(std::string_view path, bool write)
{
    FILE* f = nullptr;
#ifdef _WIN32
    if (_wfopen_s(&f, widen(path).c_str(), write ? L"wb" : L"rb") != 0) { return nullptr; }
#else
    const std::string owned{path};
    f = std::fopen(owned.c_str(), write ? "wb" : "rb");
#endif
    return f;
}

} // namespace

std::string to_string(const style& s, std::string_view name)
{
    std::string out = "# strata theme";
    if (!name.empty()) {
        out += ": ";
        out += name;
    }
    out += "\n";
    for (const number_key& k : number_keys) {
        out += k.name;
        out += " = ";
        append_number(out, s.*k.member);
        out += "\n";
    }
    out += "frame_padding_x = ";
    append_number(out, s.frame_padding.x);
    out += "\nframe_padding_y = ";
    append_number(out, s.frame_padding.y);
    out += "\ncorner_shape = ";
    out += corner_shape_name(s.corner_shape);
    out += "\ncorner_mask = ";
    append_corner_mask(out, s.corner_mask);
    out += "\ngaussian_shadow = ";
    out += s.gaussian_shadow ? "true" : "false";
    out += "\nglass_refract = ";
    out += s.glass_refract ? "true" : "false";
    out += "\n";
    for (const color_key& k : color_keys) {
        out += k.name;
        out += " = ";
        append_color(out, s.*k.member);
        out += "\n";
    }
    for (std::size_t i = 0; i < s.series.size(); ++i) {
        out += "series_";
        out += static_cast<char>('1' + i);
        out += " = ";
        append_color(out, s.series[i]);
        out += "\n";
    }
    return out;
}

theme_result from_string(std::string_view text, style& s)
{
    theme_result result;
    std::size_t line_no = 0;
    const auto problem = [&](std::size_t& counter) {
        ++counter;
        if (result.first_problem_line == 0) { result.first_problem_line = line_no; }
    };

    while (!text.empty()) {
        ++line_no;
        const std::size_t nl = text.find('\n');
        std::string_view line = trim(text.substr(0, nl));
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);

        if (line.empty() || line.front() == '#' || line.front() == ';' || line.starts_with("//")) { continue; }
        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            problem(result.invalid);
            continue;
        }
        const std::string_view key   = trim(line.substr(0, eq));
        const std::string_view value = trim(line.substr(eq + 1));

        if (iequals(key, "base")) {
            style base;
            if (by_name(value, base)) { s = base; ++result.applied; } else { problem(result.invalid); }
            continue;
        }
        if (iequals(key, "frame_padding_x") || iequals(key, "frame_padding_y")) {
            f32 v{};
            if (!parse_number(value, v)) { problem(result.invalid); continue; }
            (iequals(key, "frame_padding_x") ? s.frame_padding.x : s.frame_padding.y) = v;
            ++result.applied;
            continue;
        }
        if (iequals(key, "corner_shape")) {
            corner_kind ck{};
            if (parse_corner_shape(value, ck)) { s.corner_shape = ck; ++result.applied; } else { problem(result.invalid); }
            continue;
        }
        if (iequals(key, "corner_mask")) {
            corners cm{};
            if (parse_corner_mask(value, cm)) { s.corner_mask = cm; ++result.applied; } else { problem(result.invalid); }
            continue;
        }
        if (iequals(key, "gaussian_shadow")) {
            bool b{};
            if (parse_bool(value, b)) { s.gaussian_shadow = b; ++result.applied; } else { problem(result.invalid); }
            continue;
        }
        if (iequals(key, "glass_refract")) {
            bool b{};
            if (parse_bool(value, b)) { s.glass_refract = b; ++result.applied; } else { problem(result.invalid); }
            continue;
        }
        bool found = false;
        for (const number_key& k : number_keys) {
            if (iequals(key, k.name)) {
                f32 v{};
                if (parse_number(value, v)) { s.*k.member = v; ++result.applied; } else { problem(result.invalid); }
                found = true;
                break;
            }
        }
        if (found) { continue; }
        for (const color_key& k : color_keys) {
            if (iequals(key, k.name)) {
                color c;
                if (parse_color(value, c)) { s.*k.member = c; ++result.applied; } else { problem(result.invalid); }
                found = true;
                break;
            }
        }
        if (found) { continue; }
        if (const int si = series_index(key); si >= 0) {
            color c;
            if (parse_color(value, c)) { s.series[static_cast<std::size_t>(si)] = c; ++result.applied; } else { problem(result.invalid); }
            continue;
        }
        problem(result.unknown);
    }
    return result;
}

void to_config(config& cfg, const style& s, std::string_view section)
{
    const std::string owned = to_string(s);
    std::string_view  text  = owned;
    while (!text.empty()) {
        const std::size_t nl = text.find('\n');
        const std::string_view line = trim(text.substr(0, nl));
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        const std::size_t eq = line.find('=');
        if (line.empty() || line.front() == '#' || eq == std::string_view::npos) { continue; }
        cfg.set(section, trim(line.substr(0, eq)), trim(line.substr(eq + 1)));
    }
}

theme_result from_config(const config& cfg, style& s, std::string_view section)
{
    std::string text;
    for (const config::entry& e : cfg.entries(section)) {
        text += e.key;
        text += " = ";
        text += e.value;
        text += '\n';
    }
    return from_string(text, s);
}

bool save_file(std::string_view path, const style& s, std::string_view name)
{
    FILE* f = open_utf8(path, true);
    if (f == nullptr) {
        return false;
    }
    const std::string text = to_string(s, name);
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    return std::fclose(f) == 0 && ok;
}

bool load_file(std::string_view path, style& s, theme_result* result)
{
    FILE* f = open_utf8(path, false);
    if (f == nullptr) {
        return false;
    }
    std::string text;
    std::array<char, 4096> buf;
    for (;;) {
        const std::size_t n = std::fread(buf.data(), 1, buf.size(), f);
        if (n == 0) { break; }
        text.append(buf.data(), n);
        if (text.size() > (1u << 20)) { break; } // a theme is a few hundred bytes
    }
    std::fclose(f);
    // a byte order mark from a text editor
    if (text.size() >= 3 && static_cast<u8>(text[0]) == 0xef && static_cast<u8>(text[1]) == 0xbb && static_cast<u8>(text[2]) == 0xbf) {
        text.erase(0, 3);
    }
    const theme_result r = from_string(text, s);
    if (result != nullptr) { *result = r; }
    return true;
}

theme_watcher::theme_watcher(std::string path, f32 poll_interval_s) noexcept
    : path_{std::move(path)}
    , interval_{std::max(poll_interval_s, 0.0f)}
{}

void theme_watcher::reset() noexcept
{
    loaded_     = false;
    last_stamp_ = 0;
    accum_      = 0.0f;
}

bool theme_watcher::poll(style& s, f32 dt, theme_result* result)
{
    if (path_.empty()) { return false; }
    accum_ += std::max(dt, 0.0f);
    if (loaded_ && accum_ < interval_) { return false; }
    accum_ = 0.0f;

    std::error_code ec;
    const std::filesystem::path p{reinterpret_cast<const char8_t*>(path_.data()),
                                  reinterpret_cast<const char8_t*>(path_.data() + path_.size())};
    const auto wt = std::filesystem::last_write_time(p, ec);
    if (ec) { return false; }
    const i64 stamp = static_cast<i64>(wt.time_since_epoch().count());
    if (loaded_ && stamp == last_stamp_) { return false; }
    if (!load_file(path_, s, result)) { return false; }
    last_stamp_ = stamp;
    loaded_     = true;
    return true;
}

} // namespace strata::themes
