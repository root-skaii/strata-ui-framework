#pragma once

#include <strata/strata.hpp>

#include <array>
#include <span>
#include <string>
#include <string_view>

namespace strata::showcase {

struct showcase_config {
    font_id          font_mono{0};
    font_id          font_heading{0};
    font_id          font_icons{0};
    std::string_view backend_name{"Software"};
    bool             is_web{false};
    bool             deterministic{false};
    std::string_view initial_scene{"home"};
    int              initial_theme{-1}; // < 0 selects Obsidian
};

class showcase_app {
public:
    showcase_app() = default;
    ~showcase_app() = default;

    void init(context& ui, const showcase_config& cfg);

    // Switches page: "home" (default / "tour"), "layouts", "docking", "surfaces", "controls", "themes"
    void set_scene(context& ui, std::string_view name);

    // Advances state and emits one complete UI frame
    void tick(context& ui, f32 dt, f32 fps, f32 ui_ms);

    // Recommended clear color behind the UI for the active theme
    [[nodiscard]] color clear_color(const context& ui) const noexcept;

    // Non-zero when the UI requests a scale change
    [[nodiscard]] f32 take_requested_scale() noexcept;

    [[nodiscard]] static std::span<const std::string_view> workspace_names() noexcept;

private:
    enum class page_id : int {
        home     = 0,
        layouts  = 1,
        surfaces = 2,
        controls = 3,
        themes   = 4,
    };

    void apply_theme(context& ui, int index);
    void apply_theme_by_name(context& ui, std::string_view name);

    void draw_backdrop(context& ui);
    void draw_topbar(context& ui, const rect& r, f32 fps, f32 ui_ms);
    void draw_home(context& ui, const rect& r, f32 fps, f32 ui_ms);
    void draw_layouts(context& ui, const rect& r);
    void draw_surfaces(context& ui, const rect& r);
    void draw_controls(context& ui, const rect& r);
    void draw_themes(context& ui, const rect& r);

    // Shared placed panel helper (RAII window_scope guarantees end_window() even when collapsed)
    [[nodiscard]] window_scope panel(context& ui, std::string_view title, const rect& r, bool show_title = true);

    showcase_config cfg_{};
    layout_solver   layout_;
    page_id         page_{page_id::home};
    int             theme_idx_{0};
    f32             time_{0.0f};
    f32             requested_scale_{0.0f};
    bool            show_metrics_{false};
    bool            show_inspector_{false};

    std::string     home_code_{
        "// Two-pass responsive grid + scoped chamfered corners\n"
        "layout.begin(area, {.axis = layout_axis::grid,\n"
        "                    .gap = 16, .grid_min_col = 280});\n"
        "layout.solve();\n\n"
        "auto g = ui.with_corners(corner_kind::chamfer,\n"
        "                         corners::tl | corners::br);\n"
        "if (ui.button(\"Apply\")) {\n"
        "    apply_changes();\n"
        "}\n"
    };

    // Layouts page state
    int             layout_mode_{0}; // 0 Responsive Grid, 1 Sidebar Split, 2 Docking Studio, 3 Centered Sheet
    f32             sim_width_{1160.0f};
    bool            dock_init_{false};
    bool            sheet_notify_{true};
    bool            sheet_autosave_{true};
    int             sheet_density_{1};

    // Surfaces page state
    int                 surf_shape_{1}; // 0 round, 1 chamfer, 2 squircle, 3 scoop
    f32                 surf_radius_{18.0f};
    std::array<bool, 4> surf_corners_{true, false, true, true}; // tr sharp by default
    bool                surf_erf_{true};
    bool                surf_refract_{true};
    bool                surf_spring_on_{false};

    // Controls page state
    bool        ctrl_toggle_{true};
    bool        ctrl_check_{true};
    int         ctrl_radio_{1};
    int         ctrl_combo_{0};
    f32         ctrl_slider_{0.64f};
    f32         ctrl_lo_{20.0f};
    f32         ctrl_hi_{76.0f};
    f32         ctrl_vec3_[3]{1.25f, 0.50f, -2.40f};
    f32         ctrl_knob_a_{0.72f};
    f32         ctrl_knob_b_{0.38f};
    color       ctrl_color_{94, 139, 255, 255};
    std::string ctrl_text_{"Strata UI"};
    bool        ctrl_chips_[3]{true, true, false};
    int         ctrl_sort_col_{0};
    bool        ctrl_sort_asc_{true};
    int         ctrl_selected_{0};

    // Themes page state (practical theme customizer)
    color custom_accent_{68, 138, 255, 255};
    f32   custom_rounding_{10.0f};
    bool  custom_dark_{true};
    bool  custom_glass_{false};
    int   custom_shape_{0};
};

} // namespace strata::showcase
