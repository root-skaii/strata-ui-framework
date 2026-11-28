#include "showcase/app.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>
#include <numbers>
#include <vector>

namespace strata::showcase {

namespace {

constexpr std::array<std::string_view, 6> k_scene_names = {
    "home", "layouts", "docking", "surfaces", "controls", "themes",
};

[[nodiscard]] bool is_light_theme(const style& s) noexcept
{
    return themes::to_oklch(color{s.window_bg.r, s.window_bg.g, s.window_bg.b, 255}).l > 0.55f;
}

[[nodiscard]] bool is_glass_theme(const style& s) noexcept
{
    return s.glass_refract || s.popup_acrylic > 0.1f || s.window_bg.a < 230;
}

[[nodiscard]] color tint_alpha(color c, u8 a) noexcept { return {c.r, c.g, c.b, a}; }

[[nodiscard]] color on_accent_text(color accent) noexcept
{
    const color white{255, 255, 255, 255};
    const color ink{18, 22, 30, 255};
    return std::abs(themes::apca_contrast(white, accent)) >= std::abs(themes::apca_contrast(ink, accent)) ? white : ink;
}

// C++23 tokenizer for input_code() syntax highlighting
void highlight_cpp(std::string_view src, const style& st, std::vector<text_span>& out)
{
    out.clear();
    const bool  light   = is_light_theme(st);
    const color c_comm  = light ? color::from_hex(0x64748bff) : color::from_hex(0x6e7b91ff);
    const color c_prep  = light ? color::from_hex(0xbe185dff) : color::from_hex(0xf472b6ff);
    const color c_kw    = light ? color::from_hex(0x7c3aedff) : color::from_hex(0xc084fcff);
    const color c_type  = light ? color::from_hex(0x0369a1ff) : color::from_hex(0x38bdf8ff);
    const color c_enum  = light ? color::from_hex(0x0f766eff) : color::from_hex(0x2dd4bfff);
    const color c_fn    = light ? color::from_hex(0x1d4ed8ff) : color::from_hex(0x60a5faff);
    const color c_field = light ? color::from_hex(0x9a3412ff) : color::from_hex(0xfda4afff);
    const color c_str   = light ? color::from_hex(0x15803dff) : color::from_hex(0x4ade80ff);
    const color c_num   = light ? color::from_hex(0xb45309ff) : color::from_hex(0xfbbf24ff);

    static constexpr std::array<std::string_view, 54> k_keywords = {
        "alignas", "alignof", "auto", "bool", "break", "case", "catch", "char", "class",
        "co_await", "co_return", "co_yield", "concept", "const", "consteval", "constexpr",
        "constinit", "continue", "decltype", "default", "delete", "do", "double", "else",
        "enum", "explicit", "false", "final", "float", "for", "if", "inline", "int", "long",
        "namespace", "new", "noexcept", "nullptr", "operator", "override", "private",
        "protected", "public", "requires", "return", "short", "sizeof", "static", "struct",
        "switch", "template", "this", "throw", "true",
    };
    static constexpr std::array<std::string_view, 12> k_keywords_tail = {
        "try", "typedef", "typename", "union", "unsigned", "using", "virtual", "void",
        "volatile", "while", "signed", "mutable",
    };
    static constexpr std::array<std::string_view, 22> k_types = {
        "u8", "u16", "u32", "u64", "i8", "i16", "i32", "i64", "f32", "f64", "size_t",
        "vec2", "rect", "color", "style", "context", "draw_list", "layout_solver",
        "shape_style", "string", "string_view", "vector",
    };

    const auto in_list = [](std::string_view w, const auto& arr) {
        return std::find(arr.begin(), arr.end(), w) != arr.end();
    };
    const auto push = [&](std::size_t s, std::size_t e, color c, text_flags fl = text_flags::none) {
        out.push_back(text_span{
            .start = static_cast<u32>(s),
            .end   = static_cast<u32>(e),
            .font  = text_span::inherit_font,
            .col   = c,
            .style = fl,
        });
    };

    const std::size_t n = src.size();
    std::size_t       i = 0;
    while (i < n) {
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '/') {
            const std::size_t start = i;
            while (i < n && src[i] != '\n') { ++i; }
            push(start, i, c_comm, text_flags::italic);
            continue;
        }
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '*') {
            const std::size_t start = i;
            i += 2;
            while (i + 1 < n && !(src[i] == '*' && src[i + 1] == '/')) { ++i; }
            i = (i + 1 < n) ? i + 2 : n;
            push(start, i, c_comm, text_flags::italic);
            continue;
        }
        if (src[i] == '#') {
            const std::size_t start = i++;
            while (i < n && (src[i] == ' ' || src[i] == '\t')) { ++i; }
            while (i < n && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '_')) { ++i; }
            push(start, i, c_prep);
            continue;
        }
        if (src[i] == '"' || src[i] == '\'') {
            const char        q     = src[i];
            const std::size_t start = i++;
            while (i < n && src[i] != q && src[i] != '\n') {
                if (src[i] == '\\' && i + 1 < n) { ++i; }
                ++i;
            }
            if (i < n && src[i] == q) { ++i; }
            push(start, i, c_str);
            continue;
        }
        const unsigned char ch = static_cast<unsigned char>(src[i]);
        if (std::isdigit(ch)) {
            const std::size_t start = i++;
            while (i < n) {
                const char c = src[i];
                if (std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '\'') { ++i; }
                else { break; }
            }
            push(start, i, c_num);
            continue;
        }
        if (std::isalpha(ch) || ch == '_') {
            const std::size_t start = i++;
            while (i < n && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '_')) { ++i; }
            const std::string_view w = src.substr(start, i - start);

            // look behind (ignoring spaces) for '.' / '->' / '::'
            std::size_t prev = start;
            while (prev > 0 && (src[prev - 1] == ' ' || src[prev - 1] == '\t')) { --prev; }
            const bool after_scope = prev >= 2 && src[prev - 2] == ':' && src[prev - 1] == ':';
            const bool after_dot   = (prev >= 1 && src[prev - 1] == '.') ||
                                     (prev >= 2 && src[prev - 2] == '-' && src[prev - 1] == '>');

            // look ahead (ignoring spaces) for '(' or '::'
            std::size_t next = i;
            while (next < n && (src[next] == ' ' || src[next] == '\t')) { ++next; }
            const bool before_call  = next < n && src[next] == '(';
            const bool before_scope = next + 1 < n && src[next] == ':' && src[next + 1] == ':';

            if (in_list(w, k_keywords) || in_list(w, k_keywords_tail)) {
                push(start, i, c_kw);
            } else if (before_scope || in_list(w, k_types)) {
                push(start, i, c_type);
            } else if (before_call) {
                push(start, i, c_fn);
            } else if (after_scope) {
                push(start, i, c_enum);
            } else if (after_dot) {
                push(start, i, c_field);
            }
            continue;
        }
        ++i;
    }
}

} // namespace

std::span<const std::string_view> showcase_app::workspace_names() noexcept { return k_scene_names; }

void showcase_app::init(context& ui, const showcase_config& cfg)
{
    cfg_ = cfg;
    if (cfg.initial_theme < 0) {
        apply_theme_by_name(ui, "obsidian");
    } else {
        apply_theme(ui, cfg.initial_theme);
    }
    set_scene(ui, cfg.initial_scene.empty() ? "home" : cfg.initial_scene);
}

void showcase_app::apply_theme(context& ui, int index)
{
    const auto all = themes::names();
    if (all.empty()) { return; }
    theme_idx_ = std::clamp(index, 0, static_cast<int>(all.size()) - 1);
    (void)themes::by_name(all[static_cast<std::size_t>(theme_idx_)], ui.theme());
    ui.theme().anim_speed = 24.0f;
}

void showcase_app::apply_theme_by_name(context& ui, std::string_view name)
{
    const auto all = themes::names();
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (all[i] == name) {
            apply_theme(ui, static_cast<int>(i));
            return;
        }
    }
    apply_theme(ui, 0);
}

void showcase_app::set_scene(context& ui, std::string_view name)
{
    (void)ui;
    if (name.empty() || name == "default" || name == "home" || name == "tour" || name == "overview") {
        page_ = page_id::home;
    } else if (name == "layouts") {
        page_        = page_id::layouts;
        layout_mode_ = 0;
    } else if (name == "docking" || name == "studio") {
        page_        = page_id::layouts;
        layout_mode_ = 2;
        dock_init_   = false;
    } else if (name == "surfaces" || name == "visuals" || name == "glass") {
        page_ = page_id::surfaces;
    } else if (name == "controls" || name == "widgets" || name == "data") {
        page_ = page_id::controls;
    } else if (name == "themes" || name == "colors") {
        page_ = page_id::themes;
    } else {
        page_ = page_id::home;
    }
}

color showcase_app::clear_color(const context& ui) const noexcept
{
    const style& st = ui.theme();
    if (is_glass_theme(st)) { return color{10, 14, 22, 255}; }
    const bool light = is_light_theme(st);
    const auto shift = [&](u8 v) -> u8 {
        const int d = light ? -8 : -6;
        return static_cast<u8>(std::clamp(static_cast<int>(v) + d, 0, 255));
    };
    return {shift(st.window_bg.r), shift(st.window_bg.g), shift(st.window_bg.b), 255};
}

f32 showcase_app::take_requested_scale() noexcept
{
    const f32 s      = requested_scale_;
    requested_scale_ = 0.0f;
    return s;
}

window_scope showcase_app::panel(context& ui, std::string_view title, const rect& r, bool show_title)
{
    window_flags flags = window_flags::no_move | window_flags::placed;
    if (!show_title)                { flags = flags | window_flags::no_title_bar; }
    if (is_glass_theme(ui.theme())) { flags = flags | window_flags::acrylic; }
    return ui.window(title, r.min, r.size(), flags);
}

void showcase_app::draw_backdrop(context& ui)
{
    const style& st    = ui.theme();
    const vec2   ds    = ui.display_size();
    const bool   light = is_light_theme(st);
    const bool   glass = is_glass_theme(st);
    draw_list&   dl    = ui.draw();

    const color bg_a = clear_color(ui);
    const color bg_b = light ? color{232, 238, 248, 255}
                             : themes::lerp_oklab(bg_a, color{st.accent.r, st.accent.g, st.accent.b, 255}, 0.08f);
    dl.rect_gradient_angle({{0.0f, 0.0f}, ds}, bg_a, bg_b, 135.0f);

    if (glass) {
        const f32 drift = cfg_.deterministic ? 0.0f : std::sin(time_ * 0.4f) * 24.0f;
        dl.rect_gradient_radial({{ds.x * 0.05f + drift, ds.y * 0.08f}, {ds.x * 0.52f + drift, ds.y * 0.72f}},
                                tint_alpha(st.accent, 92), tint_alpha(st.accent, 0), 0.0f);
        dl.rect_gradient_radial({{ds.x * 0.48f - drift, ds.y * 0.04f}, {ds.x * 0.96f - drift, ds.y * 0.66f}},
                                color{232, 86, 152, 74}, color{232, 86, 152, 0}, 0.0f);
        dl.rect_gradient_radial({{ds.x * 0.28f, ds.y * 0.44f}, {ds.x * 0.82f, ds.y * 1.04f}},
                                color{40, 196, 160, 68}, color{40, 196, 160, 0}, 0.0f);
    }

    const color dot_c = light ? color{0, 0, 0, 16} : color{255, 255, 255, 14};
    for (f32 y = 28.0f; y < ds.y; y += 36.0f) {
        for (f32 x = 28.0f; x < ds.x; x += 36.0f) {
            dl.circle_filled({x, y}, 1.0f, dot_c);
        }
    }
}

void showcase_app::draw_topbar(context& ui, const rect& r, f32 fps, f32 ui_ms)
{
    const style& st = ui.theme();
    const auto   ov = ui.style_overrides({
        override_var(style_var::padding, 10.0f),
        override_var(style_var::rounding, 0.0f),
        override_var(style_var::shadow_blur, 0.0f),
    });

    window_flags wf = window_flags::no_title_bar | window_flags::no_move | window_flags::placed;
    if (is_glass_theme(st)) { wf = wf | window_flags::acrylic; }

    if (auto w = ui.window("##topbar", r.min, r.size(), wf)) {
        if (cfg_.font_heading != 0) {
            auto hf = ui.with_font(cfg_.font_heading);
            ui.text_colored(st.accent, "strata");
        } else {
            ui.text_colored(st.accent, "strata");
        }
        ui.same_line();
        ui.spacing();
        ui.same_line();

        static constexpr std::array<std::string_view, 5> k_tabs = {"Home", "Layouts", "Surfaces", "Controls", "Themes"};
        for (int i = 0; i < static_cast<int>(k_tabs.size()); ++i) {
            if (i > 0) { ui.same_line(); }
            const bool active = static_cast<int>(page_) == i;
            if (active) {
                const auto act = ui.style_overrides({
                    override_color(style_color::widget_bg, st.accent),
                    override_color(style_color::widget_hover, st.accent_hover),
                    override_color(style_color::widget_border, st.accent),
                    override_color(style_color::text, on_accent_text(st.accent)),
                });
                if (ui.button(k_tabs[static_cast<std::size_t>(i)])) { page_ = static_cast<page_id>(i); }
            } else {
                if (ui.button(k_tabs[static_cast<std::size_t>(i)])) { page_ = static_cast<page_id>(i); }
            }
        }

        const std::string stats_lbl = cfg_.deterministic
                                          ? std::format("{}  |  60 fps  |  0 allocs", cfg_.backend_name)
                                          : std::format("{}  |  {:.0f} fps  |  {:.2f} ms", cfg_.backend_name, fps, ui_ms);
        const f32 stats_w = ui.font().measure(0, stats_lbl).x + 12.0f;
        const f32 combo_w = 136.0f;
        ui.same_line_right(stats_w + combo_w + 18.0f);
        ui.set_next_item_width(combo_w);
        const auto all_themes = themes::names();
        int        picked     = theme_idx_;
        if (ui.combo("##top_theme", picked, all_themes)) { apply_theme(ui, picked); }
        ui.same_line();
        ui.text_dim(stats_lbl);
    }
}

void showcase_app::draw_home(context& ui, const rect& r, f32 fps, f32 ui_ms)
{
    const style& st = ui.theme();

    layout_.begin(r, {.axis = layout_axis::column, .pad = 20.0f, .gap = 16.0f});
    const auto hero_n   = layout_.add(0, {.height = track::fixed(148.0f)});
    const auto cards_n  = layout_.add(0, {.axis = layout_axis::grid, .height = track::fixed(196.0f), .gap = 16.0f, .grid_min_col = 280.0f});
    const auto card0_n  = layout_.add(cards_n);
    const auto card1_n  = layout_.add(cards_n);
    const auto card2_n  = layout_.add(cards_n);
    const auto bottom_n = layout_.add(0, {.axis = layout_axis::row, .height = track::grow(1.0f), .gap = 16.0f});
    const auto left_n   = layout_.add(bottom_n, {.width = track::grow(1.05f)});
    const auto right_n  = layout_.add(bottom_n, {.width = track::grow(1.05f)});
    layout_.solve();

    if (auto p = panel(ui, "##home_hero", layout_.bounds(hero_n), false)) {
        if (cfg_.font_heading != 0) {
            auto hf = ui.with_font(cfg_.font_heading);
            ui.text("Welcome to strata");
        } else {
            ui.text("Welcome to strata");
        }
        ui.text_wrapped_colored(
            st.text_dim,
            "Zero-heap immediate-mode C++23 UI with analytic per-corner SDF shapes, adaptive themes, "
            "two-pass Flexbox/Grid layout, analytical springs, and a built-in semantic UX tree.");
        ui.spacing();
        {
            const auto primary = ui.style_overrides({
                override_color(style_color::widget_bg, st.accent),
                override_color(style_color::widget_hover, st.accent_hover),
                override_color(style_color::widget_border, st.accent),
                override_color(style_color::text, on_accent_text(st.accent)),
            });
            if (ui.button("Explore Layouts ->")) { page_ = page_id::layouts; }
        }
        ui.same_line();
        if (ui.button("Surface Studio"))  { page_ = page_id::surfaces; }
        ui.same_line();
        if (ui.button("Try Controls"))    { page_ = page_id::controls; }
        ui.same_line();
        if (ui.button("Theme Lab"))       { page_ = page_id::themes; }
    }

    if (auto p = panel(ui, "Zero-Heap Core", layout_.bounds(card0_n))) {
        const auto s = ui.stats();
        ui.text_wrapped_colored(st.text_dim, "Steady frames allocate 0 bytes and sleep cleanly via can_idle().");
        ui.spacing();
        if (auto row = ui.row({col_weight(1.0f), col_weight(1.0f)}, 8.0f)) {
            ui.badge("0 heap allocs", toast_kind::success);
            ui.row_next();
            ui.badge(cfg_.deterministic ? "12 draws" : std::format("{} draws", s.draw_calls), st.accent);
        }
        ui.spacing();
        ui.textf("CPU UI: {:.2f} ms   |   {:.0f} fps", cfg_.deterministic ? 0.32f : ui_ms, cfg_.deterministic ? 60.0f : fps);
    }

    if (auto p = panel(ui, "Universal Corner Geometry", layout_.bounds(card1_n))) {
        ui.text_wrapped_colored(st.text_dim, "Round, 45 deg chamfer, G2 squircle, scoop, or sharp per corner.");
        const auto box = ui.custom_item("##home_corners", {0.0f, 64.0f});
        draw_list& dl  = ui.draw();
        const f32  g   = 10.0f;
        const f32  cw  = (box.bounds.width() - g * 3.0f) * 0.25f;
        const std::array<std::pair<corner_kind, color>, 4> items = {{
            {corner_kind::round,    st.accent},
            {corner_kind::chamfer,  st.warning},
            {corner_kind::squircle, st.success},
            {corner_kind::scoop,    st.error},
        }};
        for (std::size_t i = 0; i < items.size(); ++i) {
            const f32   x0 = box.bounds.min.x + static_cast<f32>(i) * (cw + g);
            shape_style s;
            s.radius       = radii(12.0f, i == 1 ? (corners::tl | corners::br | corners::bl) : corners::all);
            s.corner_style = corners_all(items[i].first);
            s.fill_top     = items[i].second;
            s.fill_bottom  = themes::lerp_oklab(items[i].second, st.window_bg, 0.22f);
            s.border       = color{255, 255, 255, 90};
            s.border_width = 1.0f;
            dl.shape({{x0, box.bounds.min.y + 4.0f}, {x0 + cw, box.bounds.max.y - 4.0f}}, s);
        }
    }

    if (auto p = panel(ui, "One-Click Themes", layout_.bounds(card2_n))) {
        ui.text_wrapped_colored(st.text_dim, "Switch geometry, shadows, glass, and palette live:");
        ui.spacing();
        static constexpr std::array<std::pair<std::string_view, std::string_view>, 4> k_quick = {{
            {"Obsidian", "obsidian"},
            {"Light",    "light"},
            {"Tactical", "tactical"},
            {"Prism",    "prism"},
        }};
        if (auto row = ui.row({col_weight(1.0f), col_weight(1.0f)}, 8.0f)) {
            if (ui.button(k_quick[0].first)) { apply_theme_by_name(ui, k_quick[0].second); }
            ui.row_next();
            if (ui.button(k_quick[1].first)) { apply_theme_by_name(ui, k_quick[1].second); }
        }
        if (auto row = ui.row({col_weight(1.0f), col_weight(1.0f)}, 8.0f)) {
            {
                auto g = ui.with_corners(corner_kind::chamfer, corners::tl | corners::br | corners::bl, 8.0f);
                if (ui.button(k_quick[2].first)) { apply_theme_by_name(ui, k_quick[2].second); }
            }
            ui.row_next();
            {
                auto g = ui.with_corners(corner_kind::squircle, corners::all, 10.0f);
                if (ui.button(k_quick[3].first)) { apply_theme_by_name(ui, k_quick[3].second); }
            }
        }
    }

    if (auto p = panel(ui, "Live Frame Budget", layout_.bounds(left_n))) {
        std::array<f32, 128> wave{};
        for (std::size_t i = 0; i < wave.size(); ++i) {
            const f32 x  = static_cast<f32>(i) * (10.5f / 127.0f);
            const f32 ph = x - (cfg_.deterministic ? 0.0f : time_ * 2.2f);
            wave[i]      = 0.36f + 0.13f * std::sin(ph) + 0.05f * std::cos(ph * 2.3f);
        }
        ui.text_dim("Real-time CPU frame time (ms) against 1 ms UI budget");
        ui.plot_lines("##home_plot", wave, {0.0f, std::max(layout_.height(left_n) - 108.0f, 80.0f)},
                      "0.36 ms avg", 0.0f, 1.0f);
    }

    if (auto p = panel(ui, "Live C++23 Code Editor", layout_.bounds(right_n))) {
        const font_id mono = cfg_.font_mono != 0 ? cfg_.font_mono : 0;
        auto          mf   = ui.with_font(mono);
        std::vector<text_span> spans;
        highlight_cpp(home_code_, st, spans);
        ui.input_spans(spans);
        ui.input_code("##home_code", home_code_, {0.0f, std::max(layout_.height(right_n) - 66.0f, 140.0f)});
    }
}

void showcase_app::draw_layouts(context& ui, const rect& r)
{
    const style& st = ui.theme();

    layout_.begin(r, {.axis = layout_axis::column, .pad = 16.0f, .gap = 12.0f});
    const auto bar_n   = layout_.add(0, {.height = track::fixed(70.0f)});
    const auto stage_n = layout_.add(0, {.height = track::grow(1.0f)});
    layout_.solve();

    const rect stage = layout_.bounds(stage_n);

    if (auto p = panel(ui, "##layout_bar", layout_.bounds(bar_n), false)) {
        if (auto row = ui.row({col_fixed(490.0f), col_weight(1.0f)}, 20.0f)) {
            if (ui.segmented("##layout_mode", {"Responsive Grid", "Sidebar Split", "Docking Studio", "Centered Sheet"}, layout_mode_)) {
                if (layout_mode_ == 2) { dock_init_ = false; }
            }
            ui.row_next();
            if (layout_mode_ == 0) {
                ui.slider("Simulated Width", sim_width_, 360.0f, std::max(stage.width(), 400.0f));
            } else {
                ui.text_dim("Resize window or switch modes to compare layout engines");
            }
        }
    }

    if (layout_mode_ == 0) {
        const f32  w = std::min(sim_width_, stage.width());
        const f32  x = stage.min.x + (stage.width() - w) * 0.5f;
        const rect box{{x, stage.min.y}, {x + w, stage.max.y}};

        layout_solver grid;
        grid.begin(box, {.axis = layout_axis::grid, .pad = 4.0f, .gap = 14.0f, .grid_min_col = 250.0f});
        std::array<layout_solver::node, 6> cells{};
        for (auto& c : cells) { c = grid.add(0); }
        grid.solve();

        const u32  cols    = grid.resolved_cols(0);
        const bool compact = grid.is_compact(0, 620.0f);
        static constexpr std::array<std::string_view, 6> k_titles = {
            "Telemetry", "Assets", "Lighting", "Audio Bus", "Physics", "Build Queue",
        };
        for (std::size_t i = 0; i < cells.size(); ++i) {
            if (auto p = panel(ui, k_titles[i], grid.bounds(cells[i]))) {
                ui.textf("Auto-fit: {} col{}", cols, cols == 1 ? "" : "s");
                ui.text_dim(compact ? "Compact container mode (< 620 px)" : "Expanded container mode");
                ui.spacing();
                ui.progress_bar(0.25f + 0.12f * static_cast<f32>(i));
            }
        }
    } else if (layout_mode_ == 1) {
        layout_solver ide;
        ide.begin(stage, {.axis = layout_axis::column, .gap = 12.0f});
        const auto mid_n  = ide.add(0, {.axis = layout_axis::row, .height = track::grow(1.0f), .gap = 12.0f});
        const auto rail_n = ide.add(mid_n, {.width = track::fixed(220.0f)});
        const auto main_n = ide.add(mid_n, {.width = track::grow(1.0f)});
        const auto insp_n = ide.add(mid_n, {.width = track::fixed(260.0f)});
        const auto foot_n = ide.add(0, {.height = track::fixed(44.0f)});
        ide.solve();

        if (auto p = panel(ui, "Navigation", ide.bounds(rail_n))) {
            static constexpr std::array<std::string_view, 5> k_nav = {"Overview", "Scenes", "Materials", "Shaders", "Export"};
            for (int i = 0; i < static_cast<int>(k_nav.size()); ++i) {
                if (ui.selectable(k_nav[static_cast<std::size_t>(i)], ctrl_selected_ == i)) { ctrl_selected_ = i; }
            }
        }
        if (auto p = panel(ui, "Main Workspace", ide.bounds(main_n))) {
            ui.text("Two-pass Flexbox split solved in 6 lines of C++.");
            ui.text_dim("Left rail (220 px), flexible center (grow 1.0), right inspector (260 px), and 44 px status bar.");
            const auto preview = ui.custom_item("##split_canvas", {0.0f, std::max(ide.height(main_n) - 110.0f, 120.0f)});
            shape_style s;
            s.radius          = st.corner_radii(12.0f);
            s.corner_style    = st.corner_styles();
            s.fill_top        = themes::lerp_oklab(st.window_bg, st.accent, 0.14f);
            s.fill_bottom     = st.window_bg;
            s.border          = st.border;
            s.border_width    = 1.0f;
            s.shadow          = color{0, 0, 0, 140};
            s.shadow_blur     = 14.0f;
            s.shadow_offset   = {0.0f, 3.0f};
            s.gaussian_shadow = true;
            s.inset_shadow    = true;
            ui.draw().shape(preview.bounds, s);
            ui.draw().text_centered(preview.bounds, st.text_dim, "Flexible Center Canvas");
        }
        if (auto p = panel(ui, "Properties", ide.bounds(insp_n))) {
            ui.slider("Exposure", ctrl_slider_, 0.0f, 2.0f);
            ui.toggle("Auto Save", sheet_autosave_);
            ui.checkbox("Notifications", sheet_notify_);
        }
        if (auto p = panel(ui, "##split_footer", ide.bounds(foot_n), false)) {
            ui.text_dim("Ready  |  Two-pass layout_solver  |  Zero overlap");
        }
    } else if (layout_mode_ == 2) {
        rect area = stage;
        area = ui.dock_edge("dock_left",  dock_side::left,  240.0f, area);
        area = ui.dock_edge("dock_right", dock_side::right, 280.0f, area);
        ui.dock_area(area);

        constexpr auto df = window_flags::dockable | window_flags::resizable;
        if (auto w = ui.window("Scene Hierarchy", {stage.min.x, stage.min.y}, {240.0f, 360.0f}, df)) {
            if (auto root = ui.tree("World", tree_flags::default_open)) {
                if (ui.tree_leaf("Camera", ctrl_selected_ == 0))      { ctrl_selected_ = 0; }
                if (ui.tree_leaf("Sun Light", ctrl_selected_ == 1))   { ctrl_selected_ = 1; }
                if (ui.tree_leaf("Hero Mesh", ctrl_selected_ == 2))   { ctrl_selected_ = 2; }
            }
        }
        if (auto w = ui.window("Dockable Viewport", {stage.min.x + 250.0f, stage.min.y}, {500.0f, 400.0f}, df)) {
            ui.text_dim("Drag any title bar to split, tab, or float windows.");
            const auto vp = ui.custom_item("##dock_vp", {0.0f, std::max(stage.height() - 100.0f, 160.0f)});
            shape_style s;
            s.radius        = st.corner_radii(10.0f);
            s.corner_style  = st.corner_styles();
            s.fill_top      = themes::lerp_oklab(st.window_bg, st.accent, 0.22f);
            s.fill_bottom   = st.window_bg;
            s.radial        = true;
            s.border        = st.border;
            s.border_width  = 1.0f;
            ui.draw().shape(vp.bounds, s);
            ui.draw().text_centered(vp.bounds, st.text, "Docked Center Pane");
        }
        if (auto w = ui.window("Dock Inspector", {stage.max.x - 280.0f, stage.min.y}, {280.0f, 360.0f}, df)) {
            ui.slider("Roughness", ctrl_slider_, 0.0f, 1.0f);
            ui.color_edit("Albedo", ctrl_color_);
            ui.toggle("Shadows", ctrl_toggle_);
        }
        if (!dock_init_) {
            dock_init_ = true;
            ui.dock_window("Scene Hierarchy",   dock_zone::center, {}, 0.5f, "dock_left");
            ui.dock_window("Dockable Viewport", dock_zone::center, {}, 0.5f, {});
            ui.dock_window("Dock Inspector",    dock_zone::center, {}, 0.5f, "dock_right");
        }
    } else {
        layout_solver sheet;
        sheet.begin(stage, {.axis = layout_axis::column, .align = layout_align::center, .justify = layout_justify::center});
        const auto card_n = sheet.add(0, {.width = track::fixed(520.0f), .height = track::fixed(310.0f)});
        sheet.solve();

        if (auto p = panel(ui, "Centered Settings Sheet", sheet.bounds(card_n))) {
            ui.text_dim("Centered automatically in any viewport using layout_align::center + layout_justify::center.");
            ui.spacing();
            ui.toggle("Enable desktop notifications", sheet_notify_);
            ui.toggle("Auto-save workspace layout", sheet_autosave_);
            ui.spacing();
            ui.text_dim("Interface Density");
            ui.segmented("##density", {"Compact", "Comfortable", "Spacious"}, sheet_density_);
            ui.spacing();
            if (ui.button("Save Preferences")) { ui.toast("Saved", "Preferences updated.", toast_kind::success); }
        }
    }
}

void showcase_app::draw_surfaces(context& ui, const rect& r)
{
    const style& st         = ui.theme();
    const auto   shape_kind = static_cast<corner_kind>(std::clamp(surf_shape_, 0, 3));
    const auto   mask_bits  = (surf_corners_[0] ? corners::tl : corners::none) |
                              (surf_corners_[1] ? corners::tr : corners::none) |
                              (surf_corners_[2] ? corners::br : corners::none) |
                              (surf_corners_[3] ? corners::bl : corners::none);

    layout_.begin(r, {.axis = layout_axis::row, .pad = 20.0f, .gap = 16.0f});
    const auto left_n  = layout_.add(0, {.width = track::grow(1.25f)});
    const auto right_n = layout_.add(0, {.width = track::grow(0.85f)});
    layout_.solve();

    if (auto p = panel(ui, "Per-Corner Geometry & Surface FX", layout_.bounds(left_n))) {
        ui.segmented("##surf_kind", {"Round", "Chamfer", "Squircle", "Scoop"}, surf_shape_);
        ui.slider("Corner Radius", surf_radius_, 0.0f, 34.0f);
        if (auto row = ui.row({col_weight(1.0f), col_weight(1.0f), col_weight(1.0f), col_weight(1.0f)}, 8.0f)) {
            ui.checkbox("Top-Left", surf_corners_[0]);     ui.row_next();
            ui.checkbox("Top-Right", surf_corners_[1]);    ui.row_next();
            ui.checkbox("Bottom-Right", surf_corners_[2]); ui.row_next();
            ui.checkbox("Bottom-Left", surf_corners_[3]);
        }
        if (auto row = ui.row({col_weight(1.0f), col_weight(1.0f)}, 10.0f)) {
            ui.checkbox("Gaussian Shadow (erf)", surf_erf_);
            ui.row_next();
            ui.checkbox("Glass Refraction", surf_refract_);
        }
        if (ui.button("Apply Corner Style to Live Theme")) {
            ui.theme().corner_shape    = shape_kind;
            ui.theme().corner_mask     = mask_bits;
            ui.theme().rounding        = std::clamp(surf_radius_ * 0.6f, 0.0f, 18.0f);
            ui.theme().gaussian_shadow = surf_erf_;
            ui.theme().glass_refract   = surf_refract_;
        }

        ui.spacing();
        const auto tiles_item = ui.custom_item("##corner_tiles", {0.0f, 108.0f});
        {
            draw_list& dl = ui.draw();
            const f32  g  = 12.0f;
            const f32  cw = (tiles_item.bounds.width() - g * 4.0f) / 5.0f;
            const f32  y0 = tiles_item.bounds.min.y + 4.0f;
            const f32  y1 = tiles_item.bounds.max.y - 22.0f;
            struct tile {
                std::string_view   name;
                std::array<f32, 4> rad;
                corner_kinds       ck;
                color              a, b;
            };
            const std::array<tile, 5> list = {{
                {"Round",    radii(surf_radius_),                  corners_all(corner_kind::round),    color::from_hex(0x3b82f6ff), color::from_hex(0x2563ebff)},
                {"Chamfer",  radii(surf_radius_),                  corners_all(corner_kind::chamfer),  color::from_hex(0xf59e0bff), color::from_hex(0xd97706ff)},
                {"Squircle", radii(surf_radius_),                  corners_all(corner_kind::squircle), color::from_hex(0x10b981ff), color::from_hex(0x059669ff)},
                {"Scoop",    radii(surf_radius_),                  corners_all(corner_kind::scoop),    color::from_hex(0xec4899ff), color::from_hex(0xbe185dff)},
                {"Mixed",    radii(surf_radius_, 0.0f, surf_radius_, surf_radius_),
                             {corner_kind::chamfer, corner_kind::round, corner_kind::scoop, corner_kind::squircle},
                             color::from_hex(0x8b5cf6ff), color::from_hex(0x06b6d4ff)},
            }};
            for (std::size_t i = 0; i < list.size(); ++i) {
                const f32   x0 = tiles_item.bounds.min.x + static_cast<f32>(i) * (cw + g);
                shape_style s;
                s.radius          = list[i].rad;
                s.corner_style    = list[i].ck;
                s.fill_top        = list[i].a;
                s.fill_bottom     = list[i].b;
                s.border          = color{255, 255, 255, 110};
                s.border_width    = 1.5f;
                s.shadow          = color{0, 0, 0, 145};
                s.shadow_blur     = 14.0f;
                s.shadow_offset   = {0.0f, 5.0f};
                s.gaussian_shadow = surf_erf_;
                dl.shape({{x0, y0}, {x0 + cw, y1}}, s);
                dl.text_centered({{x0, y1 + 3.0f}, {x0 + cw, tiles_item.bounds.max.y}}, st.text_dim, list[i].name);
            }
        }

        const auto fx_item = ui.custom_item("##fx_tiles", {0.0f, 76.0f});
        {
            draw_list& dl = ui.draw();
            const f32  g  = 12.0f;
            const f32  cw = (fx_item.bounds.width() - g * 3.0f) * 0.25f;
            const f32  y0 = fx_item.bounds.min.y + 4.0f;
            const f32  y1 = fx_item.bounds.max.y - 4.0f;

            {
                const rect  b{{fx_item.bounds.min.x, y0}, {fx_item.bounds.min.x + cw, y1}};
                shape_style s;
                s.radius       = radii(8.0f);
                s.corner_style = corners_all(corner_kind::squircle);
                s.fill_top     = st.widget_bg;
                s.fill_bottom  = st.widget_bg;
                s.border       = st.accent;
                s.border_width = 4.0f;
                s.border_edges = border_sides::left;
                dl.shape(b, s);
                dl.text_centered(b, st.text, "Left Accent");
            }
            {
                const f32   x0 = fx_item.bounds.min.x + (cw + g);
                const rect  b{{x0, y0}, {x0 + cw, y1}};
                shape_style s;
                s.radius       = radii(12.0f);
                s.corner_style = corners_all(corner_kind::scoop);
                s.fill_top     = st.widget_bg.scaled_alpha(0.45f);
                s.fill_bottom  = s.fill_top;
                s.border       = st.accent_hover;
                s.border_width = 2.0f;
                s.border_dash  = 10.0f;
                dl.shape(b, s);
                dl.text_centered(b, st.text, "Dashed Scoop");
            }
            {
                const f32   x0 = fx_item.bounds.min.x + (cw + g) * 2.0f;
                const rect  b{{x0, y0}, {x0 + cw, y1}};
                shape_style s;
                s.radius          = radii(12.0f);
                s.corner_style    = corners_all(corner_kind::squircle);
                s.fill_top        = color{14, 18, 26, 240};
                s.fill_bottom     = color{20, 26, 36, 240};
                s.border          = st.border;
                s.border_width    = 1.0f;
                s.shadow          = color{0, 0, 0, 210};
                s.shadow_blur     = 14.0f;
                s.shadow_offset   = {0.0f, 4.0f};
                s.gaussian_shadow = true;
                s.inset_shadow    = true;
                dl.shape(b, s);
                dl.text_centered(b, color{232, 238, 248, 255}, "Recessed Well");
            }
            {
                const f32   x0 = fx_item.bounds.min.x + (cw + g) * 3.0f;
                const rect  b{{x0, y0}, {x0 + cw, y1}};
                shape_style s;
                s.radius          = radii(14.0f, 0.0f, 14.0f, 0.0f);
                s.corner_style    = corners_all(corner_kind::chamfer);
                s.fill_top        = color{12, 20, 30, 235};
                s.fill_bottom     = color{10, 15, 24, 235};
                s.border          = st.accent;
                s.border_width    = 1.5f;
                s.shadow          = st.accent.scaled_alpha(0.65f);
                s.shadow_blur     = 18.0f;
                s.gaussian_shadow = true;
                s.inset_shadow    = true;
                dl.shape(b, s);
                dl.text_centered(b, color{238, 244, 252, 255}, "Neon Glow");
            }
        }

        const auto live_item = ui.custom_item("##live_glass", {0.0f, 84.0f});
        {
            draw_list& dl   = ui.draw();
            const rect b    = live_item.bounds.expanded(-4.0f);
            const auto rads = radii(surf_radius_, mask_bits);
            const auto cks  = corners_all(shape_kind);
            shape_style sh;
            sh.radius          = rads;
            sh.corner_style    = cks;
            sh.shadow          = color{0, 0, 0, 155};
            sh.shadow_blur     = 20.0f;
            sh.shadow_offset   = {0.0f, 7.0f};
            sh.gaussian_shadow = surf_erf_;
            dl.shape(b, sh);
            dl.backdrop(b, st.blur_radius, st.window_bg.scaled_alpha(0.58f), rads, st.acrylic_noise, 1.45f, 1.08f, cks, surf_refract_);
            shape_style fg;
            fg.radius       = rads;
            fg.corner_style = cks;
            fg.border       = st.accent.scaled_alpha(0.85f);
            fg.border_width = 1.5f;
            dl.shape(b, fg);
            dl.text_centered(b, st.text, surf_corners_[1] ? "Live Glass Surface (All Selected Corners)" : "Top-Right Sharp (r = 0)  |  Custom Mask");
        }
    }

    if (auto p = panel(ui, "Springs, FLIP & Scoped Styles", layout_.bounds(right_n))) {
        ui.text_dim("Closed-form analytical springs with velocity continuity and zero drift.");
        ui.spacing();
        {
            auto sc = ui.with_corners(corner_kind::chamfer, corners::tl | corners::br, 9.0f);
            if (ui.button(surf_spring_on_ ? "Trigger Spring & FLIP  <-" : "Trigger Spring & FLIP  ->")) {
                surf_spring_on_ = !surf_spring_on_;
            }
        }
        const f32 tgt    = surf_spring_on_ ? 1.0f : 0.0f;
        const f32 p_snap = ui.animate_spring("s_snap", tgt, spring_params::snappy());
        const f32 p_bnce = ui.animate_spring("s_bnce", tgt, spring_params::bouncy());
        const f32 p_gent = ui.animate_spring("s_gent", tgt, spring_params::gentle());

        const auto sp_box = ui.custom_item("##sp_box", {0.0f, 134.0f});
        {
            draw_list& dl = ui.draw();
            const std::array<std::pair<std::string_view, f32>, 3> tracks = {{{"Snappy", p_snap}, {"Bouncy", p_bnce}, {"Gentle", p_gent}}};
            for (std::size_t i = 0; i < tracks.size(); ++i) {
                const f32 y   = sp_box.bounds.min.y + static_cast<f32>(i) * 28.0f;
                const f32 x0  = sp_box.bounds.min.x + 62.0f;
                const f32 x1  = sp_box.bounds.max.x - 10.0f;
                const f32 len = std::max(x1 - x0 - 26.0f, 20.0f);
                const f32 px  = x0 + std::clamp(tracks[i].second, -0.08f, 1.12f) * len;
                dl.text({sp_box.bounds.min.x, y + 3.0f}, st.text_dim, tracks[i].first);
                dl.rect_filled({{x0, y + 8.0f}, {x1, y + 14.0f}}, st.widget_bg, 3.0f);
                dl.rect_filled({{px, y + 2.0f}, {px + 26.0f, y + 20.0f}}, st.accent, radii(6.0f, mask_bits), corners_all(shape_kind));
            }
            const f32  fy  = sp_box.bounds.min.y + 92.0f;
            const f32  fx0 = sp_box.bounds.min.x;
            const f32  fw  = sp_box.bounds.width();
            const rect sa{{fx0, fy}, {fx0 + fw * 0.46f, fy + 34.0f}};
            const rect sb{{fx0 + fw * 0.54f, fy}, {fx0 + fw, fy + 34.0f}};
            dl.rect_outline(sa, st.border, 8.0f, 1.0f);
            dl.rect_outline(sb, st.border, 8.0f, 1.0f);
            const rect pill = ui.animate_rect("flip_demo", surf_spring_on_ ? sb : sa, spring_params::bouncy());
            shape_style ps;
            ps.radius       = radii(8.0f, mask_bits);
            ps.corner_style = corners_all(shape_kind);
            ps.fill_top     = st.accent;
            ps.fill_bottom  = st.accent_hover;
            dl.shape(pill, ps);
            dl.text_centered(pill, on_accent_text(st.accent), "FLIP Magic Move");
        }

        ui.spacing();
        ui.separator("Scoped Corner Overrides");
        ui.text_dim("Mix different corner styles in the same window with ui.with_corners():");
        ui.spacing();
        {
            auto s1 = ui.with_corners(corner_kind::round, corners::all, 14.0f);
            ui.button("Pill Round");
        }
        ui.same_line();
        {
            auto s2 = ui.with_corners(corner_kind::chamfer, corners::tl | corners::br, 9.0f);
            ui.button("Tactical Cut");
        }
        ui.same_line();
        {
            auto s3 = ui.with_corners(corner_kind::scoop, corners::all, 8.0f);
            ui.button("Ticket Scoop");
        }
    }
}

void showcase_app::draw_controls(context& ui, const rect& r)
{
    layout_.begin(r, {.axis = layout_axis::grid, .pad = 20.0f, .gap = 16.0f, .grid_min_col = 320.0f});
    const auto c0 = layout_.add(0);
    const auto c1 = layout_.add(0);
    const auto c2 = layout_.add(0);
    layout_.solve();

    if (auto p = panel(ui, "Inputs & Choices", layout_.bounds(c0))) {
        if (ui.button("Primary Action")) { ui.toast("Action", "Button triggered.", toast_kind::info); }
        ui.same_line();
        {
            auto g = ui.with_corners(corner_kind::chamfer, corners::tl | corners::br, 8.0f);
            ui.button("Chamfered");
        }
        ui.spacing();
        ui.toggle("Hardware Acceleration", ctrl_toggle_);
        ui.checkbox("Enable Diagnostics", ctrl_check_);
        ui.spacing();
        if (ui.radio_button("Low Latency", ctrl_radio_ == 0))  { ctrl_radio_ = 0; }
        if (ui.radio_button("Balanced", ctrl_radio_ == 1))     { ctrl_radio_ = 1; }
        if (ui.radio_button("High Quality", ctrl_radio_ == 2)) { ctrl_radio_ = 2; }
        ui.spacing();
        ui.input_text("Project Name", ctrl_text_, "Type a name...");
        ui.combo("Render Backend", ctrl_combo_, {"Direct3D 12", "Vulkan", "WebGPU", "Metal", "Software"});
        ui.spacing();
        ui.text_dim("Progress");
        ui.progress_bar(ctrl_slider_);
    }

    if (auto p = panel(ui, "Numbers, Color & Tags", layout_.bounds(c1))) {
        ui.slider("Intensity", ctrl_slider_, 0.0f, 1.0f);
        ui.range_slider("LOD Range", ctrl_lo_, ctrl_hi_, 0.0f, 100.0f);
        ui.drag_float3("Position", ctrl_vec3_, 0.05f);
        ui.spacing();
        if (auto row = ui.row({col_fixed(80.0f), col_fixed(80.0f)}, 16.0f)) {
            ui.knob("Gain", ctrl_knob_a_, 0.0f, 1.0f, 0.5f);
            ui.row_next();
            ui.knob("Mix", ctrl_knob_b_, 0.0f, 1.0f, 0.5f);
        }
        ui.spacing();
        ui.color_edit("Accent Swatch", ctrl_color_);
        ui.spacing();
        ui.begin_flex({.gap_x = 6.0f, .gap_y = 6.0f});
        ui.badge("Ready", toast_kind::success);
        ui.badge("Beta", toast_kind::warning);
        ui.chip("SDF", {.selected = &ctrl_chips_[0]});
        ui.chip("OKLCH", {.selected = &ctrl_chips_[1]});
        ui.chip("Springs", {.selected = &ctrl_chips_[2]});
        ui.end_flex();
    }

    if (auto p = panel(ui, "Trees & Virtualized Table", layout_.bounds(c2))) {
        if (auto t = ui.tree("Project Assets", tree_flags::default_open)) {
            if (ui.tree_leaf("shaders/ui.hlsl", ctrl_selected_ == 0))  { ctrl_selected_ = 0; }
            if (ui.tree_leaf("src/layout.cpp", ctrl_selected_ == 1))   { ctrl_selected_ = 1; }
            if (ui.tree_leaf("themes/prism.ini", ctrl_selected_ == 2)) { ctrl_selected_ = 2; }
        }
        ui.spacing();
        if (ui.begin_table("metrics_tbl", 3, table_default, std::max(layout_.height(c2) - 210.0f, 150.0f))) {
            ui.table_setup_column("Pass", 0.0f, 1.4f);
            ui.table_setup_column("Draws", 56.0f);
            ui.table_setup_column("Time", 64.0f);
            (void)ui.table_headers_row(ctrl_sort_col_, ctrl_sort_asc_);
            struct row_info { std::string_view name; int draws; std::string_view ms; };
            static constexpr std::array<row_info, 6> k_rows = {{
                {"Shadow SDF",   2, "0.08 ms"},
                {"Glass Blur",   4, "0.14 ms"},
                {"Panel Fill",   3, "0.06 ms"},
                {"Text Glyphs",  2, "0.05 ms"},
                {"Vector Icons", 1, "0.02 ms"},
                {"Composite",    1, "0.03 ms"},
            }};
            for (int i = 0; i < static_cast<int>(k_rows.size()); ++i) {
                if (!ui.table_next_row()) { continue; }
                ui.table_next_column();
                if (ui.selectable(k_rows[static_cast<std::size_t>(i)].name, ctrl_selected_ == i + 10)) { ctrl_selected_ = i + 10; }
                ui.table_next_column(); ui.textf("{}", k_rows[static_cast<std::size_t>(i)].draws);
                ui.table_next_column(); ui.text_dim(k_rows[static_cast<std::size_t>(i)].ms);
            }
            ui.end_table();
        }
    }
}

void showcase_app::draw_themes(context& ui, const rect& r)
{
    const style& st = ui.theme();

    layout_.begin(r, {.axis = layout_axis::row, .pad = 20.0f, .gap = 16.0f});
    const auto left_n  = layout_.add(0, {.width = track::grow(1.15f)});
    const auto right_n = layout_.add(0, {.width = track::grow(0.95f)});
    layout_.solve();

    if (auto p = panel(ui, "Built-In Themes (Click Any Card)", layout_.bounds(left_n))) {
        static constexpr std::array<std::pair<std::string_view, std::string_view>, 12> k_gallery = {{
            {"Obsidian",      "obsidian"},
            {"Light",         "light"},
            {"Prism Glass",   "prism"},
            {"Tactical HUD",  "tactical"},
            {"Midnight",      "midnight"},
            {"Nord",          "nord"},
            {"Dracula",       "dracula"},
            {"Rose",          "rose"},
            {"Ocean",         "ocean"},
            {"Forest",        "forest"},
            {"Amber",         "amber"},
            {"High Contrast", "high_contrast"},
        }};

        const auto area = ui.custom_item("##theme_cards", {0.0f, std::max(layout_.height(left_n) - 66.0f, 360.0f)});
        layout_solver grid;
        grid.begin(area.bounds, {.axis = layout_axis::grid, .gap = 12.0f, .grid_cols = 3});
        std::array<layout_solver::node, 12> cells{};
        for (auto& c : cells) { c = grid.add(0); }
        grid.solve();

        draw_list& dl = ui.draw();
        for (std::size_t i = 0; i < k_gallery.size(); ++i) {
            style preview{};
            (void)themes::by_name(k_gallery[i].second, preview);
            const rect b      = grid.bounds(cells[i]);
            const bool active = themes::names()[static_cast<std::size_t>(theme_idx_)] == k_gallery[i].second;
            const bool hover  = b.contains(ui.mouse_pos());

            shape_style card;
            card.radius       = preview.corner_radii(std::clamp(preview.rounding, 4.0f, 12.0f));
            card.corner_style = preview.corner_styles();
            card.fill_top     = color{preview.window_bg.r, preview.window_bg.g, preview.window_bg.b, 255};
            card.fill_bottom  = preview.title_bg;
            card.border       = active ? st.accent : (hover ? st.accent_hover : preview.border);
            card.border_width = active ? 2.0f : 1.0f;
            dl.shape(b, card);

            const rect bar{{b.min.x + 12.0f, b.max.y - 18.0f}, {b.max.x - 12.0f, b.max.y - 10.0f}};
            dl.rect_filled(bar, preview.accent, preview.corner_radii(4.0f), preview.corner_styles());
            dl.text({b.min.x + 12.0f, b.min.y + 12.0f}, preview.text, k_gallery[i].first);
            dl.text({b.min.x + 12.0f, b.min.y + 32.0f}, preview.text_dim,
                    preview.corner_shape == corner_kind::chamfer ? "chamfer" :
                    preview.corner_shape == corner_kind::squircle ? "squircle" : "round");

            if (hover && ui.mouse_clicked(mouse_button::left)) {
                apply_theme_by_name(ui, k_gallery[i].second);
            }
        }
    }

    // Practical Theme Customizer: pick one brand color + corner feel, preview live, apply or copy .theme
    if (auto p = panel(ui, "Custom Theme Builder", layout_.bounds(right_n))) {
        ui.text_dim("Pick a brand color and corner style to build a complete readable theme.");
        ui.spacing();
        ui.color_edit("Brand Accent", custom_accent_, color_flags::no_alpha);

        // Quick accent swatches
        static constexpr std::array<color, 6> k_swatches = {
            color::from_hex(0x448affff), color::from_hex(0x10b981ff), color::from_hex(0xf59e0bff),
            color::from_hex(0xec4899ff), color::from_hex(0x8b5cf6ff), color::from_hex(0x06b6d4ff),
        };
        const auto sw_row = ui.custom_item("##brand_swatches", {0.0f, 30.0f});
        {
            draw_list& dl = ui.draw();
            const f32  g  = 8.0f;
            const f32  cw = (sw_row.bounds.width() - g * 5.0f) / 6.0f;
            for (std::size_t i = 0; i < k_swatches.size(); ++i) {
                const f32  x0 = sw_row.bounds.min.x + static_cast<f32>(i) * (cw + g);
                const rect b{{x0, sw_row.bounds.min.y + 2.0f}, {x0 + cw, sw_row.bounds.max.y - 2.0f}};
                const bool sel = k_swatches[i] == custom_accent_;
                dl.rect_filled(b, k_swatches[i], 6.0f);
                if (sel) { dl.rect_outline(b, color{255, 255, 255, 230}, 6.0f, 2.0f); }
                if (b.contains(ui.mouse_pos()) && ui.mouse_clicked(mouse_button::left)) { custom_accent_ = k_swatches[i]; }
            }
        }

        ui.spacing();
        if (auto row = ui.row({col_weight(1.0f), col_weight(1.0f)}, 10.0f)) {
            ui.toggle("Dark Mode", custom_dark_);
            ui.row_next();
            ui.toggle("Frosted Glass", custom_glass_);
        }
        ui.segmented("##custom_shape", {"Round", "Chamfer", "Squircle", "Scoop"}, custom_shape_);
        ui.slider("Corner Radius", custom_rounding_, 0.0f, 18.0f);

        const themes::oklch acc_ok = themes::to_oklch(custom_accent_);
        const style custom = themes::generate({
            .dark            = custom_dark_,
            .accent_hue      = acc_ok.h,
            .accent_chroma   = std::clamp(acc_ok.c, 0.04f, 0.22f),
            .rounding        = custom_rounding_,
            .corner_shape    = static_cast<corner_kind>(std::clamp(custom_shape_, 0, 3)),
            .corner_mask     = custom_shape_ == 1 ? (corners::tl | corners::br | corners::bl) : corners::all,
            .glass           = custom_glass_,
            .gaussian_shadow = true,
        });

        // Live mini UI preview card rendered directly in the custom theme
        ui.spacing();
        ui.text_dim("Live Preview");
        const auto pv = ui.custom_item("##theme_preview", {0.0f, 146.0f});
        {
            draw_list& dl   = ui.draw();
            const rect card = pv.bounds;
            const auto rad  = custom.corner_radii(custom.rounding);
            const auto cks  = custom.corner_styles();

            shape_style body;
            body.radius          = rad;
            body.corner_style    = cks;
            body.fill_top        = color{custom.window_bg.r, custom.window_bg.g, custom.window_bg.b, 255};
            body.fill_bottom     = body.fill_top;
            body.border          = custom.border;
            body.border_width    = 1.0f;
            body.shadow          = custom.shadow;
            body.shadow_blur     = 14.0f;
            body.shadow_offset   = {0.0f, 5.0f};
            body.gaussian_shadow = true;
            dl.shape(card, body);

            const rect hdr{{card.min.x, card.min.y}, {card.max.x, card.min.y + 32.0f}};
            shape_style hs;
            hs.radius       = custom.corner_radii(custom.rounding, corners::top);
            hs.corner_style = cks;
            hs.fill_top     = custom.title_bg;
            hs.fill_bottom  = custom.title_bg;
            dl.shape(hdr, hs);
            dl.text({hdr.min.x + 14.0f, hdr.min.y + 8.0f}, custom.text, "Preview Window");
            dl.rect_filled({{hdr.min.x, hdr.max.y - 1.0f}, hdr.max}, custom.border);

            dl.text({card.min.x + 14.0f, hdr.max.y + 12.0f}, custom.text, "Primary body text stays crisp and readable.");
            dl.text({card.min.x + 14.0f, hdr.max.y + 34.0f}, custom.text_dim, "Secondary muted metadata label");

            // Sample primary + secondary buttons inside the preview
            const rect b1{{card.min.x + 14.0f, card.max.y - 42.0f}, {card.min.x + 124.0f, card.max.y - 14.0f}};
            const rect b2{{b1.max.x + 10.0f, b1.min.y}, {b1.max.x + 114.0f, b1.max.y}};
            dl.rect_filled(b1, custom.accent, custom.corner_radii(custom.rounding * 0.8f), cks);
            dl.text_centered(b1, on_accent_text(custom.accent), "Confirm");
            shape_style s2;
            s2.radius       = custom.corner_radii(custom.rounding * 0.8f);
            s2.corner_style = cks;
            s2.fill_top     = custom.widget_bg;
            s2.fill_bottom  = custom.widget_bg;
            s2.border       = custom.widget_border;
            s2.border_width = 1.0f;
            dl.shape(b2, s2);
            dl.text_centered(b2, custom.text, "Cancel");

            // Status dots on the right
            const f32 dy = b1.center().y;
            dl.circle_filled({card.max.x - 54.0f, dy}, 6.0f, custom.success);
            dl.circle_filled({card.max.x - 36.0f, dy}, 6.0f, custom.warning);
            dl.circle_filled({card.max.x - 18.0f, dy}, 6.0f, custom.error);
        }

        ui.spacing();
        {
            const auto primary = ui.style_overrides({
                override_color(style_color::widget_bg, custom.accent),
                override_color(style_color::widget_hover, custom.accent_hover),
                override_color(style_color::widget_border, custom.accent),
                override_color(style_color::text, on_accent_text(custom.accent)),
            });
            if (ui.button("Apply Custom Theme")) { ui.theme() = custom; }
        }
        ui.same_line();
        if (ui.button("Copy .theme Config")) {
            (void)ui.copy_text(themes::to_string(custom, "custom"));
            ui.toast("Copied", ".theme text copied to clipboard.", toast_kind::success);
        }
    }
}

void showcase_app::tick(context& ui, f32 dt, f32 fps, f32 ui_ms)
{
    if (!cfg_.deterministic) { time_ += dt; }

    if (ui.key_pressed(key::f9))  { show_metrics_   = !show_metrics_; }
    if (ui.key_pressed(key::f10)) { show_inspector_ = !show_inspector_; }

    draw_backdrop(ui);

    layout_solver shell;
    shell.begin({{0.0f, 0.0f}, ui.display_size()}, {.axis = layout_axis::column});
    const auto top_n  = shell.add(0, {.height = track::fixed(56.0f)});
    const auto body_n = shell.add(0, {.height = track::grow(1.0f)});
    shell.solve();

    draw_topbar(ui, shell.bounds(top_n), fps, ui_ms);

    const rect body = shell.bounds(body_n);
    switch (page_) {
    case page_id::home:     draw_home(ui, body, fps, ui_ms); break;
    case page_id::layouts:  draw_layouts(ui, body);          break;
    case page_id::surfaces: draw_surfaces(ui, body);         break;
    case page_id::controls: draw_controls(ui, body);         break;
    case page_id::themes:   draw_themes(ui, body);           break;
    }

    ui.debug_metrics_window(show_metrics_);
    ui.debug_inspector_window(show_inspector_);
}

} // namespace strata::showcase
