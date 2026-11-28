#pragma once

#include "strata/datetime.hpp"
#include "strata/draw_list.hpp"
#include "strata/font.hpp"
#include "strata/log.hpp"
#include "strata/types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstring>
#include <expected>
#include <format>
#include <functional>
#include <initializer_list>
#include <limits>
#include <memory>
#include <new>
#include <ranges>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <string_view>
#include <vector>

namespace strata {

// keyboard ------------------------------------------------------------------

// every key, and the mouse buttons past the first three (they bind like keys). numbered like Windows virtual-key
// codes, so win32_platform passes them through; another platform backend translates its own codes to these
enum class key : u8 {
    none = 0,
    mouse_middle = 0x04, mouse_x1 = 0x05, mouse_x2 = 0x06,
    backspace = 0x08, tab = 0x09, enter = 0x0d,
    shift = 0x10, ctrl = 0x11, alt = 0x12, // (held state only: presses carry them as modifiers)
    pause = 0x13, caps_lock = 0x14, escape = 0x1b, space = 0x20,
    page_up = 0x21, page_down = 0x22, end = 0x23, home = 0x24,
    left = 0x25, up = 0x26, right = 0x27, down = 0x28,
    print_screen = 0x2c, insert = 0x2d, del = 0x2e,
    d0 = 0x30, d1, d2, d3, d4, d5, d6, d7, d8, d9, // the digit row
    a = 0x41, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, r, s, t, u, v, w, x, y, z,
    num0 = 0x60, num1, num2, num3, num4, num5, num6, num7, num8, num9,
    num_multiply = 0x6a, num_add = 0x6b, num_subtract = 0x6d, num_decimal = 0x6e, num_divide = 0x6f,
    f1 = 0x70, f2, f3, f4, f5, f6, f7, f8, f9, f10, f11, f12, f13, f14, f15, f16, f17, f18, f19, f20, f21, f22, f23, f24,
    num_lock = 0x90, scroll_lock = 0x91,
    semicolon = 0xba, equals = 0xbb, comma = 0xbc, minus = 0xbd, period = 0xbe, slash = 0xbf, grave = 0xc0,
    left_bracket = 0xdb, backslash = 0xdc, right_bracket = 0xdd, apostrophe = 0xde,
};

// one key press (auto-repeat included) with the modifiers held at the time
struct key_event {
    key  k{};
    bool ctrl{};
    bool shift{};
    bool alt{};   // text fields ignore Alt + key (a shortcut, not caret movement)
};

// next_wake_seconds() result when only input can change anything (finite: /fp:fast may mis-compare infinities)
inline constexpr f64 no_deadline = std::numeric_limits<f64>::max();

inline constexpr u32 max_key_events  = 32;
// a confirmed IME sentence arrives in one frame: 1 KiB ~ 340 CJK characters
inline constexpr u32 max_typed_bytes = 1024;

// mouse_pos and display_size are physical pixels; the context divides by its scale
struct input_state {
    vec2                mouse_pos{};
    std::array<bool, 3> mouse_down{};
    f32                 wheel{};
    // horizontal wheel (tilt / trackpad, WM_MOUSEHWHEEL). positive = right, opposite to `wheel`'s convention
    f32                 wheel_x{};
    // seconds since the previous frame. animations take at most 0.1 s of it per frame; timers (toasts, tooltip delay,
    // caret blink) take all of it, so a host sleeping until next_wake_seconds() wakes at the deadline
    f32                 delta_time = 1.0f / 60.0f;
    vec2                display_size{};
    // system settings (win32_platform fills them): caret on/off time (0 = no blink) and max double-click interval
    f32                 caret_blink_time  = 0.53f;
    f32                 double_click_time = 0.35f;
    // lines per wheel notch (Windows default 3); <= 0 means a screenful per notch
    f32                 wheel_lines       = 3.0f;

    // every key pressed since the last frame (auto-repeat included; not the modifier keys themselves), in order, and
    // the typed utf-8 text. shortcuts take one press per frame, so all of them fire even between two slow frames
    std::array<key_event, max_key_events> keys{};
    u32                                   key_count{};
    std::array<char, max_typed_bytes>     typed{};
    u32                                   typed_len{};
    // IME composition (utf-8) and its caret in bytes. a state, repeated every frame until confirmed into `typed`
    std::array<char, 256>                 ime{};
    u32                                   ime_len{};
    u32                                   ime_cursor{};
    // modifiers held now (drag widgets: shift = fine, alt = coarse)
    bool                                  ctrl{};
    bool                                  shift{};
    bool                                  alt{};
    // every held key, one bit each. zeroed if the host cannot fill it, in which case key_down() is always false;
    // key_pressed() works either way
    std::array<u8, 32>                    keys_held{};

    [[nodiscard]] constexpr bool held(key k) const noexcept
    {
        const auto i = static_cast<u32>(k);
        return (keys_held[i >> 3] & (1u << (i & 7))) != 0;
    }
    constexpr void set_held(key k, bool down) noexcept
    {
        const auto i   = static_cast<u32>(k);
        const u8   bit = static_cast<u8>(1u << (i & 7));
        if (down) { keys_held[i >> 3] |= bit; }
        else      { keys_held[i >> 3] = static_cast<u8>(keys_held[i >> 3] & ~bit); }
    }
    // appends a press (dropped past max_key_events)
    constexpr void press(key k, bool with_ctrl = false, bool with_shift = false, bool with_alt = false) noexcept
    {
        if (k != key::none && key_count < keys.size()) { keys[key_count++] = {k, with_ctrl, with_shift, with_alt}; }
    }
};

// readable name of a key ("A", "F5", "Space", "Mouse 4" ...); "None" for key::none
[[nodiscard]] std::string_view key_name(key k) noexcept;

// a key with the exact modifiers held with it
struct key_chord {
    strata::key key{}; // key::none = unbound
    bool        ctrl{};
    bool        shift{};
    bool        alt{};

    [[nodiscard]] constexpr bool bound() const noexcept { return key != strata::key::none; }
    friend constexpr bool operator==(const key_chord&, const key_chord&) noexcept = default;
};

// "Ctrl+Shift+S": modifiers first, then key_name(). empty for an unbound chord
[[nodiscard]] std::string chord_to_string(const key_chord& chord);
// the inverse, also accepts accelerator() syntax ("ctrl + s"). "" = unbound; false (`out` untouched) on an unknown part
[[nodiscard]] bool chord_from_string(std::string_view text, key_chord& out) noexcept;

// max seconds between the steps of a key_sequence (sequence_pressed, hotkey_sequence)
inline constexpr f64 key_sequence_timeout = 1.5;

// up to max_steps chords pressed in turn ("Ctrl+K" then "Ctrl+S"), each within key_sequence_timeout of the last.
// a key_chord converts to a one-step sequence
struct key_sequence {
    static constexpr u32 max_steps = 3;

    std::array<key_chord, max_steps> steps{};
    u8                                count{};

    constexpr key_sequence() noexcept = default;
    constexpr key_sequence(const key_chord& c) noexcept : steps{c}, count{c.bound() ? u8{1} : u8{0}} {}

    [[nodiscard]] constexpr bool bound() const noexcept { return count > 0 && steps[0].bound(); }
    friend constexpr bool operator==(const key_sequence&, const key_sequence&) noexcept = default;
};

// "Ctrl+K, Ctrl+S"; empty for an unbound sequence
[[nodiscard]] std::string sequence_to_string(const key_sequence& seq);
// the inverse. "" = unbound; false (`out` untouched) if a step does not parse or there are too many
[[nodiscard]] bool sequence_from_string(std::string_view text, key_sequence& out) noexcept;

// text-field copy / paste; win32_platform::clipboard() provides them
struct clipboard_hooks {
    void (*set)(void* user, std::string_view text) noexcept = nullptr;
    bool (*get)(void* user, std::string& out) noexcept      = nullptr;
    void* user                                              = nullptr;
};

// silent failures (the ui drew something other than asked), reported to the app through a hook. each distinct problem is
// reported once per context. without a hook they are marked on screen instead, while they keep happening: a red frame
// around the offending item (message at the pointer over it), the rest in a banner at the top left.
enum class diagnostic_kind : u8 {
    limit,         // a fixed-size table / stack ran out (max_windows, push_id depth ...); the excess was dropped
    id_collision,  // two widgets used one id in a frame (debug builds): use "##suffix" / push_id
    draw_overflow, // draw list out of vertices / indices / commands (raise draw_list_limits), or clip / alpha nesting
    misuse,        // a begin_* / push_* without its end_* / pop_* by end_frame: the frame closed it
};

struct diagnostic {
    diagnostic_kind  kind{};
    std::string_view message; // one line, readable as it is
};

// called on the ui thread inside the offending frame; `message` is valid only during the call
struct diagnostics_hook {
    void (*report)(void* user, const diagnostic& d) noexcept = nullptr;
    void* user                                               = nullptr;
};

// semantic UI tree (accessibility bridges, deterministic tests, and AI-agent inspection / control)
enum class semantic_role : u8 {
    unknown = 0,
    window,
    button,
    checkbox,
    toggle,
    radio,
    slider,
    text_input,
    combo,
    tab,
    selectable,
    tree_item,
    menu_item,
    custom,
};

enum class semantic_flags : u16 {
    none     = 0,
    hovered  = 1u << 0,
    held     = 1u << 1,
    pressed  = 1u << 2,
    focused  = 1u << 3,
    disabled = 1u << 4,
    checked  = 1u << 5,
    selected = 1u << 6,
    expanded = 1u << 7,
    clipped  = 1u << 8,
};

[[nodiscard]] constexpr semantic_flags operator|(semantic_flags a, semantic_flags b) noexcept
{
    return static_cast<semantic_flags>(static_cast<u16>(a) | static_cast<u16>(b));
}

[[nodiscard]] constexpr bool has_semantic_flag(semantic_flags set, semantic_flags f) noexcept
{
    return (static_cast<u16>(set) & static_cast<u16>(f)) != 0;
}

struct semantic_node {
    id                   key{};
    id                   window{};
    semantic_role        role{semantic_role::unknown};
    semantic_flags       flags{semantic_flags::none};
    rect                 bounds{};
    std::array<char, 64> label{};
    u8                   label_len{};
    std::array<char, 64> value{};
    u8                   value_len{};
    f32                  num_value{};
    f32                  num_min{};
    f32                  num_max{};
    bool                 has_range{};

    [[nodiscard]] std::string_view name() const noexcept { return {label.data(), label_len}; }
    [[nodiscard]] std::string_view value_text() const noexcept { return {value.data(), value_len}; }
};

enum class semantic_action_kind : u8 {
    click,
    focus,
};

struct semantic_audit_issue {
    std::string_view kind; // "contrast", "overlap", "degenerate"
    id               a{};
    id               b{};
    std::string      detail;
};

// damped spring parameters (unit mass): damping = 2 * sqrt(stiffness) is critically damped (no overshoot)
struct spring_params {
    f32 stiffness = 320.0f;
    f32 damping   = 28.0f;

    [[nodiscard]] static constexpr spring_params snappy() noexcept { return {420.0f, 38.0f}; }
    [[nodiscard]] static constexpr spring_params gentle() noexcept { return {180.0f, 24.0f}; }
    [[nodiscard]] static constexpr spring_params bouncy() noexcept { return {340.0f, 16.0f}; }
};

// style ---------------------------------------------------------------------

struct style {
    f32  padding      = 12.0f;
    f32  item_spacing = 7.0f;
    f32  rounding     = 8.0f;
    corner_kind corner_shape = corner_kind::round; // geometry of shaped corners (round, chamfer, squircle, scoop)
    corners     corner_mask  = corners::all;       // which corners are shaped (unmasked corners stay sharp)
    f32  border_width = 1.0f;
    f32  shadow_blur  = 16.0f;   // 0 disables window / knob shadows
    bool gaussian_shadow = false; // true = analytical erf Gaussian shadow falloff
    bool glass_refract   = false; // true = optical bevel refraction and specular rim on acrylic backdrops
    f32  gradient     = 0.10f;   // vertical lighten/darken applied to widget fills
    f32  anim_speed   = 12.0f;
    // no easing: hover, toggle, scroll and dock animations jump to their end state (win32_platform::appearance() reports the
    // system setting)
    bool reduce_motion = false;
    f32  tooltip_delay_s = 0.4f; // hover time before a tooltip shows
    // thickens glyph edges in proportion to text lightness (light-on-dark reads thin). 0 = as rasterised, 1 = strong
    f32  text_contrast = 0.0f;
    // wheel scroll multiplier on top of input_state::wheel_lines; 0 disables wheel scrolling
    f32  scroll_speed  = 1.0f;
    vec2 frame_padding{10.0f, 5.0f};
    f32  blur_radius   = 18.0f;   // acrylic blur radius (logical pixels)
    f32  acrylic_alpha = 0.62f;   // acrylic windows multiply window_bg alpha by this
    f32  acrylic_noise = 0.035f;  // fine grain over acrylic panels (0 .. 1)
    f32  acrylic_saturation = 1.0f; // acrylic saturation (0 grey, 1 as is, > 1 boosted)
    f32  acrylic_brightness = 1.0f; // ... and how bright (1 as is)
    f32  popup_acrylic = 0.0f;    // popups / tooltips / toasts: 0 = opaque, 1 = acrylic

    color window_bg     = color::from_hex(0x14161df4);
    color title_bg      = color::from_hex(0x1c1f2aff);
    color border        = color::from_hex(0x2e3446ff);
    color widget_bg     = color::from_hex(0x262b3aff);
    color widget_hover  = color::from_hex(0x30374bff);
    color widget_active = color::from_hex(0x3a4462ff);
    color widget_border = color::from_hex(0x363d54ff);
    color accent        = color::from_hex(0x5b8dffff);
    color accent_hover  = color::from_hex(0x7ba4ffff);
    color text          = color::from_hex(0xe9ebf1ff);
    color text_dim      = color::from_hex(0x8a91a6ff);
    color shadow        = color::from_hex(0x000000a8);
    color modal_dim     = color::from_hex(0x000000a8); // what covers everything below a modal window
    // semantic colours (toasts, badges, log levels, validation); light themes want darker ones
    color success       = color::from_hex(0x4ade80ff);
    color warning       = color::from_hex(0xffb454ff);
    color error         = color::from_hex(0xff5d6cff);
    // default chart series colours in turn; alpha 0 = the accent
    std::array<color, 6> series{color{0, 0, 0, 0}, color::from_hex(0x19c2b4ff), color::from_hex(0xffb454ff),
                                color::from_hex(0xf0568fff), color::from_hex(0xa78bfaff), color::from_hex(0x7bc74dff)};

    [[nodiscard]] constexpr std::array<f32, 4> corner_radii(f32 r, corners which = corners::all) const noexcept
    {
        return radii(r, which & corner_mask);
    }

    [[nodiscard]] constexpr corner_kinds corner_styles() const noexcept
    {
        return corners_all(corner_shape);
    }
};

// style members push_color / push_var can override
enum class style_color : u8 {
    window_bg, title_bg, border, widget_bg, widget_hover, widget_active, widget_border,
    accent, accent_hover, text, text_dim, shadow, modal_dim,
    success, warning, error,
    count_
};

enum class style_var : u8 {
    padding, item_spacing, rounding, border_width, shadow_blur, gradient, anim_speed,
    frame_padding_x, frame_padding_y, blur_radius, acrylic_alpha, acrylic_noise,
    acrylic_saturation, acrylic_brightness, popup_acrylic, tooltip_delay, text_contrast, scroll_speed,
    count_
};

struct style_override {
    bool  is_color{};
    u8    which{};
    color c{};
    f32   v{};
};

[[nodiscard]] constexpr style_override override_color(style_color which, color c) noexcept
{
    return {true, static_cast<u8>(which), c, 0.0f};
}

[[nodiscard]] constexpr style_override override_var(style_var which, f32 v) noexcept
{
    return {false, static_cast<u8>(which), {}, v};
}

// the words widgets show on their own (not the labels passed in), in English by default. empty fields fall back to
// English inside the widget that draws them so unused widgets' literals are not linked in. translate by filling fields
// in context_config::strings or ui.set_strings(). views, not copies: they must outlive the context (literals, or
// strings kept alive). key names stay English: they are also the format of saved key bindings.
struct ui_strings {
    // date / time pickers (weekdays from Monday)
    std::array<std::string_view, 12> months{};   // "January" .. "December"
    std::array<std::string_view, 7>  weekdays{}; // "Mo" .. "Su"
    std::string_view today{};                    // "Today"
    std::string_view now{};                      // "Now"
    std::string_view done{};                     // "Done"
    // combos
    std::string_view filter_hint{};              // "type to filter"
    std::string_view no_match{};                 // "no match"
    std::string_view nothing_selected{};         // "none"
    std::string_view all_selected{};             // "all" (shown as "all (N)")
    std::string_view select_all{};               // "select all"
    std::string_view select_none{};              // "clear"
    // hotkey fields
    std::string_view press_a_key{};              // "press a key..."
    std::string_view unbound{};                  // "None"
    // code editor find bar
    std::string_view find{};                     // "Find"
    std::string_view replace_with{};             // "Replace with"
    std::string_view replace{};                  // "Replace"
    std::string_view replace_all{};              // "All"
    std::string_view match_case{};               // "match case"
    std::string_view show_replace{};             // "replace"
    std::string_view type_to_search{};           // "type to search"
    std::string_view no_matches{};               // "no matches"
    // log view
    std::array<std::string_view, 5> log_levels{}; // "trace", "debug", "info", "warn", "error"
    std::string_view log_filter{};               // "filter..."
    std::string_view follow{};                   // "follow"
    std::string_view time{};                     // "time"
    std::string_view time_tip_clock{};           // "the time of day when the line was added"
    std::string_view time_tip_ui{};              // "seconds of ui time when the line was added"
    std::string_view clock{};                    // "clock"
    std::string_view clock_tip{};                // "time of day instead of ui seconds"
    std::string_view wrap{};                     // "wrap"
    std::string_view wrap_tip{};                 // "long lines take several rows"
    std::string_view copy{};                     // "copy"
    std::string_view clear{};                    // "clear"
    // key binding editor and command palette
    std::string_view action{};                   // "Action"
    std::string_view key{};                      // "Key"
    std::string_view reset{};                    // "reset"
    std::string_view key_shared_with{};          // "the same key is used by "
    std::string_view palette_title{};            // "Command palette"
    std::string_view palette_hint{};             // "Type a command..."
    std::string_view no_commands{};              // "no matching commands"
    std::string_view commands{};                 // "commands" ("80 commands")
    // dialogs, docking, charts, toasts
    std::string_view confirm{};                  // "Confirm"
    std::string_view drop_here{};                // "drop windows here"
    std::string_view series{};                   // "series"
    std::string_view toast_success{};            // "done"
    std::string_view toast_warning{};            // "warning"
    std::string_view toast_error{};              // "error"
};

// how many windows / tables / child regions / cards keep state at once. allocated at create(), never later; past them
// the least recently shown one gives up its slot and diagnostics report the limit
struct capacity_config {
    u32 windows  = 64; // at most 255
    u32 tables   = 64;
    u32 children = 64;
    u32 cards    = 96;
};

struct context_config {
    font_config                  font{};          // font 0: window titles and the default
    std::span<const font_config> extra_fonts{};   // fonts 1, 2, ... (must outlive create())
    u32                          max_atlas_size = 4096;
    // bake unseen glyphs on demand during layout/draw (call sync_font_atlas() before rendering)
    bool                         dynamic_glyphs = false;
    // baked at this scale straight away (0.5 .. 4): saves the second bake a set_scale() right after create() costs
    f32                          scale = 1.0f;
    // an atlas from font_atlas::load() for these exact fonts and this scale, used instead of baking (a host cache). one
    // that does not match the scale is ignored. must outlive create()
    const font_atlas*            prebuilt = nullptr;
    strata::style                theme{};
    draw_list_limits             limits{};
    capacity_config              capacity{};
    ui_strings                   strings{};
    diagnostics_hook             diagnostics{};   // none: marked on screen
    bool                         multi_viewport = false; // emit secondary viewports for off-canvas floating windows
};

// widget parameters ------------------------------------------------------------

// result of context::custom_item
struct item_result {
    rect bounds;
    bool hovered{};
    bool held{};
    bool pressed{};
};

// which mouse button an item_clicked() question is about
enum class mouse_button : u8 { left, right, middle };

// what the frame that just ended cost (context::stats(), filled at end_frame)
struct frame_stats {
    u32 items_submitted{};  // rows / widgets through the cullable item path
    u32 items_culled{};     // ... of those, culled by the clip rectangle
    u32 vertices{};
    u32 indices{};
    u32 draw_calls{};
    u32 text_measures{};    // label_size() calls that had to walk the string
    u32 measure_hits{};     // ... and the ones the measurement cache answered
    u32 anim_slots_used{};  // occupied animation slots (live and stale)
    u32 anim_slots_total{}; // its capacity
    // silent failures: dropped geometry (raise draw_list_limits), clip / alpha stack overflow, id collisions
    u32 draw_overflow{};       // 1 if vertex / index / command / shape arrays ran out
    u32 clip_overflows{};
    u32 alpha_overflows{};
    u32 id_collisions{};    // ids submitted twice this frame (debug builds only)
    u32 limits_hit{};       // fixed-size table / stack overflows this frame
    // nothing the renderer sees changed / animations still moving; see frame_unchanged()
    bool unchanged{};
    bool animating{};
    f64 begin_frame_ms{};
    f64 end_frame_ms{};
};

enum class input_flags : u16 {
    none                = 0,
    password            = 1, // shows bullets, disables copy / cut / undo
    read_only           = 2, // selectable and copyable, not editable
    select_all_on_focus = 4,
    no_wrap             = 8, // input_multiline: scroll sideways instead of wrapping
    no_frame            = 16, // input_multiline: no background, border or padding
    auto_height         = 32, // input_multiline: grow to fit the text, never scroll
    reveal              = 64, // with password: eye button that shows the text while toggled
    clear_button        = 128, // x button that empties a non-empty field
};

[[nodiscard]] constexpr input_flags operator|(input_flags a, input_flags b) noexcept
{
    return static_cast<input_flags>(static_cast<u16>(a) | static_cast<u16>(b));
}

// input_code extras
enum class code_flags : u8 {
    none           = 0,
    line_numbers   = 1,  // a gutter with the line numbers
    highlight_line = 2,  // a faint bar behind the line the caret is on
    bracket_match  = 4,  // box the bracket at the caret and its pair
    auto_indent    = 8,  // Enter keeps indentation (+1 after an opening bracket), a typed } dedents
    find_replace   = 16, // Ctrl+F / Ctrl+H find / replace bar
};

[[nodiscard]] constexpr code_flags operator|(code_flags a, code_flags b) noexcept
{
    return static_cast<code_flags>(static_cast<u8>(a) | static_cast<u8>(b));
}

inline constexpr code_flags code_default =
    code_flags::line_numbers | code_flags::highlight_line | code_flags::bracket_match | code_flags::auto_indent | code_flags::find_replace;

template <class E>
    requires std::is_enum_v<E>
[[nodiscard]] constexpr bool has_flag(E set, E f) noexcept
{
    return (static_cast<u32>(set) & static_cast<u32>(f)) != 0;
}

enum class window_flags : u16 {
    none          = 0,
    resizable     = 1,  // resize by the right / bottom edge or corner
    no_title_bar  = 2,  // no title bar or collapse arrow; move with drag_by_body
    no_collapse   = 4,  // keep the title bar but hide the collapse arrow
    no_move       = 8,  // the window cannot be dragged
    no_background = 16, // no fill, border or shadow
    drag_by_body  = 32, // dragging any empty part of the window moves it
    dockable      = 64, // can dock into dock_area(); needs a title bar
    acrylic       = 128, // blurred backdrop shows through the translucent background
    // a passive window (hud, name plates, readouts): never hovered, focused, raised, moved or docked, so the pointer
    // goes to whatever is below it and it never counts toward want_capture_mouse()
    no_inputs     = 256,
    // wider content scrolls sideways (scrollbar, tilt wheel, Shift + wheel) instead of being clipped; like
    // child_flags::horizontal, full-width widgets still fit the visible width. see scroll_x() / set_scroll_x()
    horizontal    = 512,
    // position and size are taken from the call every frame (a panel the application lays out itself, following the
    // display): never moved or resized by the user, so it implies no_move and ignores resizable
    placed        = 1024,
    // empty areas of the window pass the pointer through to whatever is below (and do not count toward
    // want_capture_mouse()); interactive widgets inside (and the title bar, if any) still take input.
    // ignores drag_by_body and dockable; implies no_move when combined with no_title_bar
    click_through = 2048,
    // when context_config::multi_viewport is enabled, forces this window into its own secondary viewport
    detached      = 4096,
};

// secondary OS viewport emitted for a floating window dragged outside the primary display (or flagged detached)
// when multi_viewport is enabled. bounds are in logical pixels relative to the primary viewport origin.
struct viewport_desc {
    id               window_id{};
    std::string_view title;
    rect             bounds;
    u32              cmd_first{};
    u32              cmd_count{};
    bool             focused{};
};

[[nodiscard]] constexpr window_flags operator|(window_flags a, window_flags b) noexcept
{
    return static_cast<window_flags>(static_cast<u16>(a) | static_cast<u16>(b));
}

// pointer shape for hosts that can set it (win32_platform::set_cursor). `hand` = clickable (links),
// `not_allowed` = disabled item, `resize_nesw` = bottom-left grip
// where custom drawing lands regardless of the window being built (see context::layer)
enum class layer : u8 {
    background, // behind every window
    foreground, // in front of every window and popup
};

enum class cursor_kind : u8 { arrow, text, hand, not_allowed, resize_ew, resize_ns, resize_nwse, resize_nesw };

enum class child_flags : u8 {
    none         = 0,
    frame        = 1, // draw a rounded background and border
    no_padding   = 2,
    no_scrollbar = 4, // clips and wheel-scrolls, no scrollbar
    acrylic      = 8, // frosted background (see window_flags::acrylic)
    // wider content scrolls sideways (scrollbar, tilt wheel, Shift + wheel) instead of being clipped. full-width widgets
    // still fit the visible width; only fixed-width content overflows. see scroll_x() / set_scroll_x()
    horizontal   = 16,
};

[[nodiscard]] constexpr child_flags operator|(child_flags a, child_flags b) noexcept
{
    return static_cast<child_flags>(static_cast<u8>(a) | static_cast<u8>(b));
}

enum class tab_strip_flags : u8 {
    none       = 0,
    icons_only = 1, // icon strip, labels as tooltips
};

enum class color_flags : u8 {
    none     = 0,
    no_alpha = 1, // no alpha bar, alpha kept
};

enum class tree_flags : u8 {
    none         = 0,
    default_open = 1, // open the first time it is seen
    selected     = 2, // highlight the row
    arrow_only   = 4, // only the arrow toggles; read clicks with item_pressed()
};

[[nodiscard]] constexpr tree_flags operator|(tree_flags a, tree_flags b) noexcept
{
    return static_cast<tree_flags>(static_cast<u8>(a) | static_cast<u8>(b));
}

enum class table_flags : u8 {
    none      = 0,
    striped   = 1, // alternate row background
    borders   = 2, // outer border, column separators, row lines
    resizable = 4, // drag the header edges to resize columns
    row_hover = 8, // highlight the row under the pointer
    hideable    = 16, // header right-click menu shows / hides columns
    reorderable = 32, // drag a header sideways to move its column
    // columns keep their widths when they add up to more than the table: the table scrolls sideways (scrollbar, tilt
    // wheel, Shift + wheel) and resizing a column widens the table instead of narrowing its neighbour
    scroll_x    = 64,
};

[[nodiscard]] constexpr table_flags operator|(table_flags a, table_flags b) noexcept
{
    return static_cast<table_flags>(static_cast<u8>(a) | static_cast<u8>(b));
}

inline constexpr table_flags table_default =
    table_flags::striped | table_flags::borders | table_flags::resizable | table_flags::row_hover;

enum class table_column_flags : u8 {
    none           = 0,
    default_hidden = 1, // hidden until shown (needs table_flags::hideable)
    no_hide        = 2, // the menu cannot hide it
    no_reorder     = 4, // cannot be dragged, others do not move past it
};

[[nodiscard]] constexpr table_column_flags operator|(table_column_flags a, table_column_flags b) noexcept
{
    return static_cast<table_column_flags>(static_cast<u8>(a) | static_cast<u8>(b));
}

// modal windows: what closes them besides the code
enum class modal_flags : u8 {
    none            = 0,
    esc_closes      = 1, // Esc closes (unless a text field or popup inside has focus)
    backdrop_closes = 2, // a click on the dimmed area around it closes it
    no_title_bar    = 4,
    resizable       = 8,
};

[[nodiscard]] constexpr modal_flags operator|(modal_flags a, modal_flags b) noexcept
{
    return static_cast<modal_flags>(static_cast<u8>(a) | static_cast<u8>(b));
}

// confirm() extras
struct confirm_options {
    std::string_view title;            // empty: "Confirm"
    // "don't ask again" checkbox. while *remember is true the dialog never opens and confirm() returns `remembered`
    bool*            remember{nullptr};
    std::string_view remember_label{"Don't ask again"};
    int              remembered{1};    // what confirm() returns while *remember is true (1 = first button)
    int              danger{0};        // 1..n: that button is drawn in the warning colour
};

enum class toast_kind : u8 { info, success, warning, error };

// toast / badge colour: success / warning / error, accent for info
[[nodiscard]] color kind_color(toast_kind kind, const style& theme) noexcept;

// handle to a live toast (progress, close, actions); 0 = none
using toast_handle = u64;
inline constexpr f32 toast_no_progress = -1.0f;
inline constexpr f32 toast_busy        = -2.0f; // an endless bar for work of unknown length

struct toast_options {
    std::string_view                  title;      // empty: the kind's name (or nothing for info)
    std::string_view                  text;
    toast_kind                        kind{toast_kind::info};
    f32                               seconds{3.5f}; // <= 0: until closed (progress toasts close 2 s after completing)
    std::span<const std::string_view> actions;    // buttons; pressing one closes the toast (see toast_action)
    f32                               progress{toast_no_progress}; // 0..1 fills a bar; toast_busy = indeterminate
};
enum class screen_corner : u8 { top_right, top_left, bottom_right, bottom_left };

// a pill label with optional close button / selected state (see context::chip)
struct chip_options {
    bool             closable{false};   // x button; reports `closed`, removal is up to the caller
    bool*            selected{nullptr}; // click toggles `selected` (filter / tag chips)
    color            tint{0, 0, 0, 0};  // alpha 0: the theme's accent
    std::string_view icon;              // a glyph drawn with `icon_font` before the label
    font_id          icon_font{0};
};

struct chip_result {
    bool clicked{};
    bool closed{};
};

// drop_target() result: a matching payload is over the widget (`hovering`) or was released on it (`dropped`)
struct drop_result {
    bool                 hovering{};
    bool                 dropped{};
    vec2                 local{};  // pointer in the widget, 0..1 per axis
    std::span<const u8>  data{};   // the payload bytes, valid when dropped

    [[nodiscard]] explicit operator bool() const noexcept { return dropped; }
    template <class T>
        requires std::is_trivially_copyable_v<T>
    [[nodiscard]] T as() const noexcept
    {
        T value{};
        if (data.size() == sizeof(T)) { std::memcpy(&value, data.data(), sizeof(T)); }
        return value;
    }
};

enum class drop_flags : u8 {
    none         = 0,
    no_highlight = 1, // no highlight while a payload hovers (draw your own marker)
};

enum class log_view_flags : u8 {
    none       = 0,
    no_toolbar = 1, // just the lines
};

// automatic plot value range
inline constexpr f32 plot_auto = std::numeric_limits<f32>::quiet_NaN();

enum class plot_kind : u8 { lines, histogram, scatter, stacked_bars };

struct plot_series {
    std::string_view     name;
    std::span<const f32> values;
    color                col{0, 0, 0, 0}; // alpha 0 = theme series colour (`{}` would be opaque black)
    std::span<const f32> x_values{};      // optional explicit x coordinates (for scatter / irregular XY series)
};

// a styled byte range [start, end) of a text field (font, colour, style); see context::input_spans
struct text_span {
    static constexpr font_id inherit_font = ~font_id{0};

    u32        start{};
    u32        end{};
    font_id    font{inherit_font};           // inherit_font: keep the field's own font
    color      col{0, 0, 0, 0};              // alpha 0: the field's own text color
    text_flags style{text_flags::none};
};

// one chart axis (see context::plot with plot_options)
struct plot_axis {
    std::string_view title;             // "time": drawn with the chart
    std::string_view unit;              // "ms": appended to every tick label
    f32              lo{plot_auto};     // a fixed start / end; plot_auto fits the data
    f32              hi{plot_auto};
    bool             log_scale{false};  // base-10 logarithmic scaling (positive values only)
};

// ---- timeline / sequencer, bezier curve editor, property inspector ------------------------------------------------

struct timeline_state {
    f32  time{0.0f};         // current playhead position
    f32  start{0.0f};        // total range start
    f32  end{120.0f};        // total range end
    f32  view_start{0.0f};   // visible window start
    f32  view_end{120.0f};   // visible window end
    f32  snap{1.0f};         // > 0 snaps dragged playhead / clips / keys to multiples of `snap`
    f32  label_width{130.0f};
    bool playing{false};
};

struct timeline_clip {
    f32              start{};
    f32              end{};
    std::string_view label;
    color            col{0, 0, 0, 0}; // alpha 0: theme accent
};

struct timeline_keyframe {
    f32   time{};
    color col{0, 0, 0, 0}; // alpha 0: theme accent
};

struct timeline_track_result {
    int changed_clip{-1};
    int changed_key{-1};
    int selected_clip{-1};
    int selected_key{-1};
};

struct curve_point {
    f32  x{};
    f32  y{};
    vec2 in_tangent{-0.12f, 0.0f};
    vec2 out_tangent{0.12f, 0.0f};
    bool broken{false};
};

// evaluates a sorted list of cubic Bezier curve_points at coordinate `x`
[[nodiscard]] f32 eval_curve(std::span<const curve_point> points, f32 x) noexcept;

struct flex_options {
    f32 gap_x{6.0f};
    f32 gap_y{6.0f};
    f32 max_width{0.0f}; // 0: current content_width()
};

struct property_options {
    bool             modified{false}; // draws an accent indicator dot and clickable reset button
    bool             mixed{false};    // draws a muted mixed-value badge for multi-object selection
    bool             read_only{false};
    std::string_view tooltip{};
};

// optional horizontal or vertical threshold / reference line on a chart
struct plot_ref_line {
    f32              value{};
    bool             vertical{};        // false: horizontal line at y = value; true: vertical at x = value
    color            col{0, 0, 0, 0};   // alpha 0: theme accent
    std::string_view label;             // optional tag drawn beside the line
};

struct plot_options {
    plot_kind                     kind{plot_kind::lines};
    vec2                          size{0.0f, 160.0f};
    plot_axis                     x;
    plot_axis                     y;
    f32                           x_start{0.0f};            // sample i is at x_start + i * x_step on the x axis
    f32                           x_step{1.0f};
    u32                           offset{0};                // ring buffer: index of the oldest sample
    bool                          ticks{true};              // nice ticks, labels and grid lines
    bool                          fill{false};              // line series: fill fading toward the axis
    f32                           fill_alpha{0.28f};
    bool                          zoom_pan{false};          // wheel zooms x (Ctrl: y), drag pans, double-click resets
    bool                          interactive_legend{true}; // clicking a legend entry toggles that series' visibility
    std::span<const plot_ref_line> ref_lines{};             // optional threshold / marker lines
};

// menu row options (see context::menu_item)
struct menu_item_options {
    std::string_view shortcut;            // right-aligned hint, e.g. "Ctrl+O" (accelerator() makes it work)
    std::string_view icon;                // glyph / short text in the icon column, drawn with `icon_font`
    font_id          icon_font{0};        // e.g. the icon font's id
    color            icon_color{0, 0, 0, 0}; // alpha 0: the text color
    texture_id       image{0};            // texture instead of a glyph
    bool             selected{false};     // check mark (with an icon: icon highlighted)
    bool             enabled{true};
    bool             keep_open{false};    // clicking does not close the menus
};

// dock target: `center` joins as a tab, the others split
enum class dock_zone : u8 { center, left, right, top, bottom };

// side of a region for an edge dock
enum class dock_side : u8 { left, right, top, bottom };

// the labels of a combo's entries, without copying them: a braced list, any random-access range of strings, or a range
// of anything plus a `label` projection. non-owning: pass it straight into the call.
//   ui.combo("mode", m, {"fast", "exact"});
//   ui.combo("font", f, font_names);                         // std::vector<std::string>, std::array<std::string_view, N> ...
//   ui.combo("unit", u, units, &unit::name);                 // or [](const unit& x) { return x.name; }
class item_list {
public:
    item_list(std::initializer_list<std::string_view> items) noexcept : data_{items.begin()}, size_{items.size()} {}
    item_list(const std::string_view* items, std::size_t count) noexcept : data_{items}, size_{items != nullptr ? count : 0} {}

    template <std::ranges::random_access_range R, class F = std::identity>
        requires std::ranges::sized_range<const R> && std::is_trivially_copyable_v<F> && (sizeof(F) <= 16) &&
                 std::convertible_to<std::invoke_result_t<const F&, std::ranges::range_reference_t<const R>>, std::string_view> &&
                 // a projection returning a std::string by value would leave the label dangling
                 (!std::same_as<std::invoke_result_t<const F&, std::ranges::range_reference_t<const R>>, std::string>)
    item_list(const R& range, F label = {}) noexcept : size_{static_cast<std::size_t>(std::ranges::size(range))}
    {
        using value = std::ranges::range_value_t<const R>;
        if constexpr (std::ranges::contiguous_range<const R> && std::same_as<value, std::string_view> && std::same_as<F, std::identity>) {
            data_ = std::ranges::data(range);
        } else {
            range_ = &range;
            ::new (static_cast<void*>(fn_)) F(label);
            get_ = [](const item_list& self, std::size_t i) noexcept -> std::string_view {
                const R& r = *static_cast<const R*>(self.range_);
                const F& f = *std::launder(reinterpret_cast<const F*>(self.fn_));
                return std::string_view{std::invoke(f, std::ranges::begin(r)[static_cast<std::ranges::range_difference_t<const R>>(i)])};
            };
        }
    }

    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
    [[nodiscard]] std::string_view operator[](std::size_t i) const noexcept { return data_ != nullptr ? data_[i] : get_(*this, i); }

private:
    const std::string_view* data_{};
    std::size_t             size_{};
    const void*             range_{};
    std::string_view (*get_)(const item_list&, std::size_t) noexcept {};
    alignas(void*) std::byte fn_[16]{};
};

struct tab_desc {
    std::string_view label;
    std::string_view icon; // optional; drawn with tab_bar's icon font
    // stable identity when the caption changes (dirty dot, count ...): keeps selection, place and drag state.
    // empty = the label is the identity
    std::string_view id;
    constexpr tab_desc(const char* l) noexcept : label{l} {}
    constexpr tab_desc(std::string_view l, std::string_view i = {}) noexcept : label{l}, icon{i} {}
    constexpr tab_desc(std::string_view l, std::string_view i, std::string_view key) noexcept : label{l}, icon{i}, id{key} {}
    [[nodiscard]] constexpr std::string_view key() const noexcept { return id.empty() ? label : id; }
};

enum class tab_bar_flags : u8 {
    none        = 0,
    closable    = 1, // an x on every tab
    reorderable = 2, // drag a tab sideways to move it
    add_button  = 4, // a "+" after the last tab
};

[[nodiscard]] constexpr tab_bar_flags operator|(tab_bar_flags a, tab_bar_flags b) noexcept
{
    return static_cast<tab_bar_flags>(static_cast<u8>(a) | static_cast<u8>(b));
}

// what happened in a tab bar this frame; the caller applies it (apply_tab_events). labels must be unique
struct tab_events {
    bool changed{};      // `selected` changed
    int  closed{-1};     // the tab whose x was pressed
    int  moved_from{-1}; // tab dragged past a neighbour, and its new index
    int  moved_to{-1};
    bool add{};          // the "+" was pressed
};

// applies tab_events to a tab list and the selected index
template <class T>
void apply_tab_events(const tab_events& ev, std::vector<T>& items, int& selected)
{
    const int size = static_cast<int>(items.size());
    if (ev.moved_from >= 0 && ev.moved_from < size && ev.moved_to >= 0 && ev.moved_to < size && ev.moved_from != ev.moved_to) {
        const int from = ev.moved_from;
        const int to   = ev.moved_to;
        T moved = std::move(items[static_cast<std::size_t>(from)]);
        items.erase(items.begin() + from);
        items.insert(items.begin() + to, std::move(moved));
        if (selected == from)                         { selected = to; }
        else if (from < selected && selected <= to)   { --selected; }
        else if (to <= selected && selected < from)   { ++selected; }
    }
    if (ev.closed >= 0 && ev.closed < static_cast<int>(items.size())) {
        items.erase(items.begin() + ev.closed);
        if (ev.closed < selected) { --selected; }
        selected = std::clamp(selected, 0, std::max(0, static_cast<int>(items.size()) - 1));
    }
}

// list selection with the usual modifiers: click selects one, Ctrl toggles, Shift selects a range from the anchor.
// indices are sorted; pass it to context::selection_click() with the clicked row.
//   if (ui.selectable(rows[i].name, id, sel.contains(i))) { ui.selection_click(sel, i); }
class selection_state {
public:
    [[nodiscard]] bool contains(int index) const noexcept
    {
        return std::binary_search(items_.begin(), items_.end(), index);
    }
    [[nodiscard]] std::span<const int> items() const noexcept { return items_; }
    [[nodiscard]] std::size_t size() const noexcept { return items_.size(); }
    [[nodiscard]] bool empty() const noexcept { return items_.empty(); }
    // Shift-range anchor, -1 if none
    [[nodiscard]] int anchor() const noexcept { return anchor_; }

    void clear() noexcept { items_.clear(); anchor_ = -1; }
    void set_anchor(int index) noexcept { anchor_ = index; }
    void select_one(int index)
    {
        items_.assign(1, index);
        anchor_ = index;
    }
    void add(int index)
    {
        const auto at = std::lower_bound(items_.begin(), items_.end(), index);
        if (at == items_.end() || *at != index) { items_.insert(at, index); }
    }
    void remove(int index)
    {
        const auto at = std::lower_bound(items_.begin(), items_.end(), index);
        if (at != items_.end() && *at == index) { items_.erase(at); }
    }
    void toggle(int index)
    {
        if (contains(index)) { remove(index); } else { add(index); }
        anchor_ = index;
    }
    // adds [lo, hi]; the anchor stays put
    void add_range(int lo, int hi)
    {
        if (lo > hi) { std::swap(lo, hi); }
        for (int i = lo; i <= hi; ++i) { add(i); }
    }
    // drops indices outside [0, count); call when the list shrinks
    void clamp_to(int count)
    {
        std::erase_if(items_, [count](int i) { return i < 0 || i >= count; });
        if (anchor_ >= count) { anchor_ = items_.empty() ? -1 : items_.back(); }
    }

private:
    std::vector<int> items_;
    int              anchor_{-1};
};

class context;
class list_clipper;
class config;

namespace internal { struct context_access; } // (src/context_impl.hpp)

// false when the window is collapsed; end_window always runs
class window_scope {
public:
    window_scope(context& ctx, bool open) noexcept : ctx_{&ctx}, open_{open} {}
    ~window_scope();

    window_scope(const window_scope&)            = delete;
    window_scope& operator=(const window_scope&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return open_; }

private:
    context* ctx_;
    bool     open_;
};

// ui.draw() goes to a fixed layer while this lives
class layer_scope {
public:
    explicit layer_scope(context& ctx) noexcept : ctx_{&ctx} {}
    ~layer_scope();

    layer_scope(const layer_scope&)            = delete;
    layer_scope& operator=(const layer_scope&) = delete;

private:
    context* ctx_;
};

class font_scope {
public:
    explicit font_scope(context& ctx) noexcept : ctx_{&ctx} {}
    ~font_scope();

    font_scope(const font_scope&)            = delete;
    font_scope& operator=(const font_scope&) = delete;

private:
    context* ctx_;
};

class rich_scope {
public:
    explicit rich_scope(context& ctx) noexcept : ctx_{&ctx} {}
    ~rich_scope();

    rich_scope(const rich_scope&)            = delete;
    rich_scope& operator=(const rich_scope&) = delete;

private:
    context* ctx_;
};

class selectable_text_scope {
public:
    explicit selectable_text_scope(context& ctx) noexcept : ctx_{&ctx} {}
    ~selectable_text_scope();

    selectable_text_scope(const selectable_text_scope&)            = delete;
    selectable_text_scope& operator=(const selectable_text_scope&) = delete;

private:
    context* ctx_;
};

class modal_scope {
public:
    modal_scope(context& ctx, bool open) noexcept : ctx_{&ctx}, open_{open} {}
    ~modal_scope();

    modal_scope(const modal_scope&)            = delete;
    modal_scope& operator=(const modal_scope&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return open_; }

private:
    context* ctx_;
    bool     open_;
};

// calls end_menu() / end_popup_menu() / end_main_menu_bar() on scope exit
class menu_scope {
public:
    enum class kind : u8 { submenu, popup, main_bar };
    menu_scope(context& ctx, bool open, kind k) noexcept : ctx_{&ctx}, open_{open}, kind_{k} {}
    ~menu_scope();

    menu_scope(const menu_scope&)            = delete;
    menu_scope& operator=(const menu_scope&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return open_; }

private:
    context* ctx_;
    bool     open_;
    kind     kind_;
};

class style_scope {
public:
    style_scope(context& ctx, u32 colors, u32 vars) noexcept : ctx_{&ctx}, colors_{colors}, vars_{vars} {}
    ~style_scope();

    style_scope(const style_scope&)            = delete;
    style_scope& operator=(const style_scope&) = delete;

private:
    context* ctx_;
    u32      colors_;
    u32      vars_;
};

class child_scope {
public:
    child_scope(context& ctx, bool open) noexcept : ctx_{&ctx}, open_{open} {}
    ~child_scope();

    child_scope(const child_scope&)            = delete;
    child_scope& operator=(const child_scope&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return open_; }

private:
    context* ctx_;
    bool     open_;
};

// calls end_table() on scope exit when the table began
class table_scope {
public:
    table_scope(context& ctx, bool open) noexcept : ctx_{&ctx}, open_{open} {}
    ~table_scope();

    table_scope(const table_scope&)            = delete;
    table_scope& operator=(const table_scope&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return open_; }

private:
    context* ctx_;
    bool     open_;
};

class card_scope {
public:
    card_scope(context& ctx, bool open) noexcept : ctx_{&ctx}, open_{open} {}
    ~card_scope();

    card_scope(const card_scope&)            = delete;
    card_scope& operator=(const card_scope&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return open_; }

private:
    context* ctx_;
    bool     open_;
};

class transition_scope {
public:
    explicit transition_scope(context& ctx) noexcept : ctx_{&ctx} {}
    ~transition_scope();

    transition_scope(const transition_scope&)            = delete;
    transition_scope& operator=(const transition_scope&) = delete;

private:
    context* ctx_;
};

class tree_scope {
public:
    tree_scope(context& ctx, bool open) noexcept : ctx_{&ctx}, open_{open} {}
    ~tree_scope();

    tree_scope(const tree_scope&)            = delete;
    tree_scope& operator=(const tree_scope&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return open_; }

private:
    context* ctx_;
    bool     open_;
};

// nav_end() on scope exit
class nav_scope {
public:
    explicit nav_scope(context& ctx) noexcept : ctx_{&ctx} {}
    ~nav_scope();

    nav_scope(const nav_scope&)            = delete;
    nav_scope& operator=(const nav_scope&) = delete;

private:
    context* ctx_;
};

// end_disabled() on scope exit
class disabled_scope {
public:
    explicit disabled_scope(context& ctx) noexcept : ctx_{&ctx} {}
    ~disabled_scope();

    disabled_scope(const disabled_scope&)            = delete;
    disabled_scope& operator=(const disabled_scope&) = delete;

private:
    context* ctx_;
};

// horizontal / vertical item alignment and distribution for rows and stacks
enum class halign : u8 { left, center, right, stretch };
enum class valign : u8 { top, center, bottom };
enum class justify : u8 { start, center, end, space_between };

struct hstack_options {
    f32     gap{-1.0f};               // < 0 uses style::item_spacing
    justify mode{justify::start};     // start, center, end, space_between
    valign  align_y{valign::center};  // top, center, bottom
    bool    wrap{false};              // true wraps overflowing items onto the next line
};

// one column of begin_row() / row(): fixed logical pixels, or a proportional share of the remaining width
struct layout_col {
    f32 fixed{};  // > 0: exact width
    f32 weight{}; // > 0: proportional weight (used when fixed <= 0)
};

[[nodiscard]] constexpr layout_col col_fixed(f32 width) noexcept { return {width, 0.0f}; }
[[nodiscard]] constexpr layout_col col_weight(f32 weight = 1.0f) noexcept { return {0.0f, weight}; }

// visual preset for context::button()
enum class button_variant : u8 {
    standard, // default themed surface
    primary,  // solid accent fill with auto-contrasted label
    subtle,   // borderless ghost surface (fills on hover/press)
    outline,  // transparent fill with accent border
    danger,   // destructive error fill with auto-contrasted label
    glass,    // translucent frost with highlight rim
};

class row_scope {
public:
    row_scope(context& ctx, bool open) noexcept : ctx_{&ctx}, open_{open} {}
    ~row_scope();

    row_scope(const row_scope&)            = delete;
    row_scope& operator=(const row_scope&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return open_; }

private:
    context* ctx_;
    bool     open_;
};

class hstack_scope {
public:
    hstack_scope(context& ctx, bool open) noexcept : ctx_{&ctx}, open_{open} {}
    ~hstack_scope();

    hstack_scope(const hstack_scope&)            = delete;
    hstack_scope& operator=(const hstack_scope&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return open_; }

private:
    context* ctx_;
    bool     open_;
};

class grid_scope {
public:
    grid_scope(context& ctx, bool open, u32 cols) noexcept : ctx_{&ctx}, open_{open}, cols_{cols} {}
    ~grid_scope();

    grid_scope(const grid_scope&)            = delete;
    grid_scope& operator=(const grid_scope&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return open_; }
    [[nodiscard]] u32 columns() const noexcept { return cols_; }

private:
    context* ctx_;
    bool     open_;
    u32      cols_;
};

class indent_scope {
public:
    explicit indent_scope(context& ctx) noexcept : ctx_{&ctx} {}
    ~indent_scope();

    indent_scope(const indent_scope&)            = delete;
    indent_scope& operator=(const indent_scope&) = delete;

private:
    context* ctx_;
};

class tooltip_scope {
public:
    tooltip_scope(context& ctx, bool open) noexcept : ctx_{&ctx}, open_{open} {}
    ~tooltip_scope();

    tooltip_scope(const tooltip_scope&)            = delete;
    tooltip_scope& operator=(const tooltip_scope&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return open_; }

private:
    context* ctx_;
    bool     open_;
};

// pop_right_gutter() on scope exit
class gutter_scope {
public:
    explicit gutter_scope(context& ctx) noexcept : ctx_{&ctx} {}
    ~gutter_scope();

    gutter_scope(const gutter_scope&)            = delete;
    gutter_scope& operator=(const gutter_scope&) = delete;

private:
    context* ctx_;
};

// end_popup() on scope exit; false while closed
class popup_scope {
public:
    popup_scope(context& ctx, bool open) noexcept : ctx_{&ctx}, open_{open} {}
    ~popup_scope();

    popup_scope(const popup_scope&)            = delete;
    popup_scope& operator=(const popup_scope&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return open_; }

private:
    context* ctx_;
    bool     open_;
};

// end_drag_source() on scope exit; true while dragging
class drag_source_scope {
public:
    drag_source_scope(context& ctx, bool active) noexcept : ctx_{&ctx}, active_{active} {}
    ~drag_source_scope();

    drag_source_scope(const drag_source_scope&)            = delete;
    drag_source_scope& operator=(const drag_source_scope&) = delete;

    [[nodiscard]] explicit operator bool() const noexcept { return active_; }

private:
    context* ctx_;
    bool     active_;
};

class context {
public:
    [[nodiscard]] static std::expected<context, font_error> create(const context_config& cfg = {});

    context(font_atlas atlas, const strata::style& theme, draw_list_limits limits = {}, const capacity_config& capacity = {});
    ~context();
    context(context&&) noexcept;
    context& operator=(context&&) noexcept;

    // frame lifecycle ------------------------------------------------------
    void begin_frame(const input_state& input);
    // zeroes the temporary's typed-text bytes once read: begin_frame(platform.new_frame())
    void begin_frame(input_state&& input);
    void end_frame();
    [[nodiscard]] draw_data render_data() const noexcept;

    // pointer is over ui or dragging: the host should ignore mouse input
    [[nodiscard]] bool want_capture_mouse() const noexcept;
    // a text field has focus: the host should not fire hotkeys
    [[nodiscard]] bool want_text_input() const noexcept;
    // a popup is open (it handles Esc)
    [[nodiscard]] bool any_popup_open() const noexcept;
    // wanted pointer shape; apply with win32_platform::set_cursor
    [[nodiscard]] cursor_kind cursor() const noexcept;
    // Enter pressed in a text field this frame
    [[nodiscard]] bool input_submitted() const noexcept;

    void set_clipboard(const clipboard_hooks& hooks) noexcept;
    // diagnostics sink; a hook with no `report` restores the on-screen marks
    void set_diagnostics(const diagnostics_hook& hook) noexcept;

    // dpi / ui scale -------------------------------------------------------
    // layout is in logical pixels (`scale` physical each); input and draw output are physical.
    [[nodiscard]] f32 scale() const noexcept;
    // scale 0.5 .. 4. rebuilds the font atlas (slow); then re-upload (renderer.update_atlas(ui.font())) and call
    // release_font_pixels(). font_generation() changes. on error nothing changes. font data given to create() must
    // still be alive; only create()-made contexts can rescale.
    std::expected<void, font_error> set_scale(f32 scale);
    [[nodiscard]] u32 font_generation() const noexcept;
    // as a percentage (100 = 1:1). each change rebuilds the atlas (tens of ms per font): use steps of 5 / 10 or apply
    // a slider on release.
    [[nodiscard]] int scale_percent() const noexcept;
    std::expected<void, font_error> set_scale_percent(int percent) { return set_scale(static_cast<f32>(percent) / 100.0f); }
    // rebuilds the atlas at the current scale after release_font_pixels(), for a renderer recreated after device loss.
    // slow like set_scale; recreate the renderer from font(), then release_font_pixels() again
    std::expected<void, font_error> rebuild_font_atlas();

    // windows --------------------------------------------------------------
    // begin / end: end_window() always runs; any other end_* whose begin_* returns bool only when it returned true. the
    // scope forms (window(), child(), table(), popup(), menu() ...) get this right on their own.
    [[nodiscard]] window_scope window(std::string_view title, vec2 initial_pos, f32 width = 280.0f)
    {
        return {*this, begin_window(title, initial_pos, width)};
    }
    bool begin_window(std::string_view title, vec2 initial_pos, f32 width = 280.0f);
    // size.y == 0: height follows content up to the display bottom, then scrolls. size is remembered when resizable.
    [[nodiscard]] window_scope window(std::string_view title, vec2 initial_pos, vec2 size, window_flags flags = window_flags::none)
    {
        return {*this, begin_window(title, initial_pos, size, flags)};
    }
    bool begin_window(std::string_view title, vec2 initial_pos, vec2 size, window_flags flags = window_flags::none);
    void end_window();

    // docking --------------------------------------------------------------
    // window_flags::dockable windows drag by the title bar into a dock space (centre = tab, edges = split). up to 8
    // spaces; one not called this frame is gone. while dragging: Shift = no docking, Esc cancels. tabs reorder by
    // dragging; double-click floats a tab or resets a splitter / edge dock.
    //   dock_area(rect), dock_area("name", rect)   the main space / a named one
    //   dock_edge(name, side, size, region)        side panel that takes room only while occupied; returns the rest:
    //       rect client = ui.dock_edge("explorer", dock_side::left, 260, {{0, bar_h}, ui.display_size()});
    //       ui.dock_area(ui.dock_edge("console", dock_side::bottom, 200, client));
    //   floating_dock(title, pos, size)            a movable dock space
    void dock_area(const rect& area);
    void dock_area(std::string_view space, const rect& area);
    [[nodiscard]] rect dock_edge(std::string_view space, dock_side side, f32 size, const rect& region);
    bool floating_dock(std::string_view title, vec2 initial_pos, vec2 size, window_flags flags = window_flags::none);
    // docks `title` beside `target` (already docked) or into `space` (empty = main), e.g. for a default layout.
    // `size` = share of the target an edge split gives the new window.
    bool dock_window(std::string_view title, dock_zone zone, std::string_view target = {}, f32 size = 0.5f,
                     std::string_view space = {});
    void undock_window(std::string_view title);
    // the arrangement as text. load may run before windows exist; matched by name, unknown ones skipped, missing ones
    // float. false (no change) for invalid text or > 32 panes.
    [[nodiscard]] std::string dock_save_layout() const;
    bool dock_load_layout(std::string_view text);
    [[nodiscard]] bool window_docked(std::string_view title) const noexcept;

    // all user arrangement in one config section (config.hpp): dock layout, window places / sizes / collapse, table
    // columns, open tree nodes, scroll offsets. load any time; items are matched by id and applied when they appear.
    //   strata::config_file settings{"ui.ini"};
    //   settings.load();  ui.load_state(settings.data());
    //   ...  ui.save_state(settings.data());  settings.save();
    // save_state replaces the section. load_state is false (no change) for a section of another version.
    void save_state(config& cfg, std::string_view section = "ui") const;
    bool load_state(const config& cfg, std::string_view section = "ui");
    // window screen rect as of its last begin / end ({} if unknown)
    [[nodiscard]] rect window_rect(std::string_view title) const noexcept;
    // programmatic control of an existing window (no-op if not seen yet)
    void set_window_pos(std::string_view title, vec2 pos) noexcept;
    void set_window_size(std::string_view title, vec2 size) noexcept;
    void set_window_collapsed(std::string_view title, bool collapsed) noexcept;
    [[nodiscard]] bool window_collapsed(std::string_view title) const noexcept;
    void focus_window(std::string_view title) noexcept;

    // widgets --------------------------------------------------------------
    void text(std::string_view s);
    void text_dim(std::string_view s);
    void text_colored(color c, std::string_view s);
    // text() wrapped to the layout width (or set_next_item_width)
    void text_wrapped(std::string_view s);
    void text_wrapped_colored(color c, std::string_view s);

    // formats on the stack, falling back to a string when longer (never cuts utf-8)
    template <class... args>
    void textf(std::format_string<args...> fmt, args&&... a)
    {
        std::array<char, 512> buf;
        const auto r = std::format_to_n(buf.data(), static_cast<std::ptrdiff_t>(buf.size()), fmt, std::forward<args>(a)...);
        if (static_cast<std::size_t>(r.size) <= buf.size()) {
            text({buf.data(), static_cast<std::size_t>(r.size)});
        } else {
            text(std::format(fmt, std::forward<args>(a)...)); // (formatting never moves from its arguments)
        }
    }

    bool button(std::string_view label);
    // with the identity kept apart from the caption
    bool button(std::string_view label, std::string_view id);
    // themed surface presets (primary, subtle, outline, danger, glass) with automatic foreground contrast
    bool button(std::string_view label, button_variant variant);
    bool button(std::string_view label, std::string_view id, button_variant variant);
    // animated shimmer loading placeholder; honours style::reduce_motion and style::corner_shape
    void skeleton(vec2 size = {0.0f, 18.0f}, f32 rounding = -1.0f);
    // pointer-following radial hover spotlight clipped to `bounds` (tint alpha 0 uses theme accent)
    void surface_spotlight(const rect& bounds, color tint = {}, f32 radius = 150.0f);
    bool checkbox(std::string_view label, bool& value);
    bool toggle(std::string_view label, bool& value);
    // circular radio option; returns true when clicked (overload sets `value = option` and returns true on change)
    bool radio_button(std::string_view label, bool active);
    bool radio_button(std::string_view label, int& value, int option);
    // horizontal bar of mutually exclusive options; returns true when `current` changed
    bool segmented(std::string_view id, const item_list& items, int& current);
    // inline draggable divider between two panes (vertical = left/right bar, horizontal = top/bottom bar); true while dragged.
    // `length` <= 0 fills the available height (vertical, down to bound_bottom or 120 px) or width (horizontal)
    bool splitter(std::string_view id, f32& size, f32 min_size, f32 max_size, bool vertical = true, f32 length = 0.0f);
    // full-width framed collapsible section bar (open state persists per id; no pop needed)
    bool collapsing_header(std::string_view label, tree_flags flags = tree_flags::none);
    bool collapsing_header(std::string_view label, bool& open);
    // single-line filter/search field with an inline clear button; returns true on change
    bool search_input(std::string_view label, std::string& query, std::string_view hint = {});
    void progress_bar(f32 fraction, std::string_view overlay = {});
    void separator();
    // horizontal divider with an inline label
    void separator(std::string_view label);
    void spacing(f32 height = 0.0f);
    void same_line() noexcept;
    // same line, `offset_x` from the content's left edge
    void same_line(f32 offset_x) noexcept;
    // same line, an item `width` wide ending at the content's right edge (after padding and scrollbar). inside a right
    // gutter it reaches the real edge.
    void same_line_right(f32 width) noexcept;
    // reserves `w` at the right until pop_right_gutter(): items lay out narrower, same_line_right() still reaches
    // the real edge.
    //   { auto g = ui.right_gutter(60.0f); ui.custom_item("header", {0, 24}); }   // 60 px for the row's buttons
    //   ui.same_line_right(24.0f); ui.icon_button(icons_font, icons::trash);
    void push_right_gutter(f32 w) noexcept;
    void pop_right_gutter() noexcept;
    [[nodiscard]] gutter_scope right_gutter(f32 w) noexcept { push_right_gutter(w); return gutter_scope{*this}; }
    // indents subsequent items right by `px` (<= 0: 16 px) until pop_indent()
    void push_indent(f32 px = 0.0f) noexcept;
    void pop_indent() noexcept;
    [[nodiscard]] indent_scope indent(f32 px = 0.0f) noexcept { push_indent(px); return indent_scope{*this}; }
    // multi-column flex layout: widgets fill their column width; row_next() advances to the next column, end_row()
    // advances below the tallest one. gap < 0 uses style::item_spacing.
    //   if (auto r = ui.row(3)) { ui.button("Cancel"); ui.row_next(); ui.button("Apply"); ui.row_next(); ui.button("OK"); }
    //   if (auto r = ui.row({col_fixed(100), col_weight(1), col_fixed(64)})) { ... }
    bool begin_row(u32 columns, f32 gap = -1.0f, valign align_y = valign::top) noexcept;
    bool begin_row(std::span<const layout_col> columns, f32 gap = -1.0f, valign align_y = valign::top) noexcept;
    bool begin_row(std::initializer_list<layout_col> columns, f32 gap = -1.0f, valign align_y = valign::top) noexcept
    {
        return begin_row(std::span<const layout_col>{columns.begin(), columns.size()}, gap, align_y);
    }
    bool row_next() noexcept;
    void end_row() noexcept;
    [[nodiscard]] row_scope row(u32 columns, f32 gap = -1.0f, valign align_y = valign::top) noexcept { return {*this, begin_row(columns, gap, align_y)}; }
    [[nodiscard]] row_scope row(std::span<const layout_col> columns, f32 gap = -1.0f, valign align_y = valign::top) noexcept { return {*this, begin_row(columns, gap, align_y)}; }

    // horizontal stack: items keep their natural/explicit widths and distribute via start / center / end / space_between
    bool begin_hstack(std::string_view id, const hstack_options& opt = {}) noexcept;
    void end_hstack() noexcept;
    [[nodiscard]] hstack_scope hstack(std::string_view id, const hstack_options& opt = {}) noexcept { return {*this, begin_hstack(id, opt)}; }

    // column track geometry of the most recently ended row() (for visual layout tools & splitters)
    [[nodiscard]] u32  last_row_column_count() const noexcept;
    [[nodiscard]] rect last_row_column_rect(u32 col) const noexcept;

    // multi-row grid layout inside the current window/card; grid_auto() picks column count from available width
    //   if (auto g = ui.grid_auto(220.0f, 12.0f)) { for (int i = 0; i < n; ++i) { if (i > 0) ui.grid_next(); ... } }
    bool begin_grid(u32 columns, f32 gap_x = -1.0f, f32 gap_y = -1.0f) noexcept;
    bool begin_grid_auto(f32 min_col_width, f32 gap_x = -1.0f, f32 gap_y = -1.0f, u32 max_cols = 12) noexcept;
    void grid_next() noexcept;
    void end_grid() noexcept;
    [[nodiscard]] u32 grid_columns() const noexcept;
    [[nodiscard]] grid_scope grid(u32 columns, f32 gap_x = -1.0f, f32 gap_y = -1.0f) noexcept
    {
        const bool ok = begin_grid(columns, gap_x, gap_y);
        return {*this, ok, ok ? grid_columns() : 0u};
    }
    [[nodiscard]] grid_scope grid_auto(f32 min_col_width, f32 gap_x = -1.0f, f32 gap_y = -1.0f, u32 max_cols = 12) noexcept
    {
        const bool ok = begin_grid_auto(min_col_width, gap_x, gap_y, max_cols);
        return {*this, ok, ok ? grid_columns() : 0u};
    }

    // responsive wrapping horizontal container: child widgets flow left-to-right and wrap onto the next line
    void begin_flex(const flex_options& opt = {}) noexcept;
    void end_flex() noexcept;
    [[nodiscard]] row_scope row(std::initializer_list<layout_col> columns, f32 gap = -1.0f, valign align_y = valign::top) noexcept
    {
        return {*this, begin_row(columns, gap, align_y)};
    }
    // width of the next widget (slider, input, combo, progress, button)
    void set_next_item_width(f32 w) noexcept;
    // horizontal alignment of the next single-line item within the available layout width
    void set_next_item_align(halign align) noexcept;

    // `icon` is drawn with `icon_font` (see icons.hpp), the label with the current font
    bool icon_button(font_id icon_font, std::string_view icon, std::string_view label = {});
    void icon_label(font_id icon_font, std::string_view icon, std::string_view label);

    // label top-left, value top-right, track with a round knob below
    template <class T>
        requires std::integral<T> || std::floating_point<T>
    bool slider(std::string_view label, T& value, T lo, T hi)
    {
        f32 tmp = static_cast<f32>(value);
        if constexpr (std::integral<T>) {
            const bool moved = slider_f32(label, tmp, static_cast<f32>(lo), static_cast<f32>(hi), 0);
            const T next = static_cast<T>(std::lround(tmp));
            const bool changed = moved && next != value;
            if (changed) { value = next; }
            return changed;
        } else {
            const bool changed = slider_f32(label, tmp, static_cast<f32>(lo), static_cast<f32>(hi), 2);
            if (changed) { value = static_cast<T>(tmp); }
            return changed;
        }
    }
    // two-handle range slider keeping lo_val <= hi_val within [min_v, max_v]
    bool range_slider(std::string_view label, f32& lo_val, f32& hi_val, f32 min_v, f32 max_v, int decimals = 2);
    // rotary dial knob (270 deg sweep). vertical drag edits (Shift fine, Alt coarse); double-click resets to default_v
    bool knob(std::string_view label, f32& value, f32 min_v, f32 max_v, f32 default_v = plot_auto, f32 diameter = 44.0f, int decimals = 2);
    // Tab / Shift+Tab keyboard focus cycling across widgets in the focused window (Space/Enter activates)
    void set_keyboard_nav(bool on) noexcept;
    [[nodiscard]] bool keyboard_nav() const noexcept;
    [[nodiscard]] id   keyboard_focus_id() const noexcept;

    // single-line field, true when changed. `hint` shows while empty.
    bool input_text(std::string_view label, std::string& value, std::string_view hint = {},
                    input_flags flags = input_flags::none, std::size_t max_bytes = 4096);
    // same into a secure_string (zeroed whenever freed or reallocated)
    bool input_text(std::string_view label, secure_string& value, std::string_view hint = {},
                    input_flags flags = input_flags::none, std::size_t max_bytes = 4096);
    // fixed buffer: null-terminated, `capacity` includes the terminator
    bool input_text(std::string_view label, char* buffer, std::size_t capacity, std::string_view hint = {},
                    input_flags flags = input_flags::none);

    // Enter = newline, Ctrl+Enter submits. size.x == 0: available width, size.y == 0: ~6 lines. true when changed.
    bool input_multiline(std::string_view label, std::string& value, vec2 size = {},
                         input_flags flags = input_flags::none, std::string_view hint = {},
                         std::size_t max_bytes = std::size_t{1} << 20);
    bool input_multiline(std::string_view label, secure_string& value, vec2 size = {},
                         input_flags flags = input_flags::none, std::string_view hint = {},
                         std::size_t max_bytes = std::size_t{1} << 20);

    // masked field; `value` always holds the formatted text. # digit, A letter, U / L letter to upper / lower,
    // X letter or digit, ? anything, \ escapes, anything else is literal. no undo history. true when changed.
    //   ui.input_masked("phone", phone, "(###) ###-####");     ui.input_masked("plate", plate, "UU-###");
    bool input_masked(std::string_view label, std::string& value, std::string_view mask, std::string_view hint = {},
                      input_flags flags = input_flags::none);

    // code editor: no wrapping, plus (code_flags) line numbers, current line, bracket matching, auto indent, block
    // (un)indent with Tab / Shift+Tab, find / replace (Ctrl+F / Ctrl+H). colours via input_spans().
    // size.y == 0: ~12 lines.
    bool input_code(std::string_view label, std::string& value, vec2 size = {}, code_flags flags = code_default,
                    std::string_view hint = {}, std::size_t max_bytes = std::size_t{1} << 22, int tab_size = 4);
    // scrolls to a line (1-based) and moves the caret there if focused; call in input_code's id scope
    void code_goto_line(std::string_view label, int line);
    // opens the find / replace bar focused on `text` (empty: last search); call in input_code's id scope
    void code_find(std::string_view label, std::string_view text = {}, bool with_replace = false);

    // styles the NEXT input_text / input_multiline. recompute on change (old ranges are clamped meanwhile).
    // ignored for passwords; first span wins on overlap; max 4096.
    void input_spans(std::span<const text_span> spans);

    // IME: composition shows at the caret until confirmed. while ime_wanted() the host enables its IME with the
    // candidate window at ime_position() (physical, caret bottom-left) and caret height ime_line_height()
    // (win32_platform::set_ime()).
    [[nodiscard]] bool             ime_wanted() const noexcept;
    [[nodiscard]] vec2             ime_position() const noexcept;
    [[nodiscard]] f32              ime_line_height() const noexcept;
    [[nodiscard]] bool             ime_composing() const noexcept;
    [[nodiscard]] std::string_view ime_composition() const noexcept;

    // true when `current` changed
    bool combo(std::string_view label, int& current, const item_list& items);

    // dropdown with a filter box (case-insensitive substring). only visible rows are submitted, so thousands are fine.
    // Up / Down / Enter / Esc. true when `current` changed.
    bool combo_filtered(std::string_view label, int& current, const item_list& items, std::string_view hint = {}); // {}: strings().filter_hint

    // multi-select dropdown; `selected` holds one flag per item. stays open while clicking. true when a flag changed.
    bool combo_multi(std::string_view label, bool* selected, const item_list& items, std::string_view placeholder = {}); // {}: strings().nothing_selected

    // true when `selected` changed; the caller draws the content
    bool tab_bar(std::string_view id, const tab_desc* tabs, std::size_t count, int& selected, font_id icon_font = 0);
    bool tab_bar(std::string_view id, std::initializer_list<tab_desc> tabs, int& selected, font_id icon_font = 0)
    {
        return tab_bar(id, tabs.begin(), tabs.size(), selected, icon_font);
    }
    // closable / reorderable tabs and an add button. overflowing tabs scroll (wheel) and get a list menu.
    //   auto ev = ui.tab_bar("docs", tabs.data(), tabs.size(), current, tab_bar_flags::closable | tab_bar_flags::reorderable);
    //   apply_tab_events(ev, tab_list, current);
    tab_events tab_bar(std::string_view id, const tab_desc* tabs, std::size_t count, int& selected, tab_bar_flags flags,
                       font_id icon_font = 0);

    // color -------------------------------------------------------------
    // swatch + hex; click opens the full picker in a popup
    bool color_edit(std::string_view label, color& c, color_flags flags = color_flags::none);
    // inline picker: sv square, hue bar, alpha bar, preview + hex
    bool color_picker(std::string_view label, color& c, color_flags flags = color_flags::none);

    // trees and lists ------------------------------------------------------
    // if (ui.tree_node("Scene")) { ...children...; ui.tree_pop(); }   or   if (auto t = ui.tree("Scene")) {...}
    bool tree_node(std::string_view label, tree_flags flags = tree_flags::none);
    void tree_pop();
    [[nodiscard]] tree_scope tree(std::string_view label, tree_flags flags = tree_flags::none)
    {
        return {*this, tree_node(label, flags)};
    }
    bool tree_leaf(std::string_view label, bool selected = false);         // returns true when clicked
    bool selectable(std::string_view label, bool selected = false);        // full-width row, true when clicked
    [[nodiscard]] bool item_pressed() const noexcept; // last tree row / selectable was clicked
    void text_ellipsis(std::string_view s); // text() cut with "..." to the available width

    // small controls in the right end of the row just submitted: placed right to left, clipped to the row, they take
    // the press from it. reserve room first with set_next_item_gutter() so the row's label is elided before them.
    //   ui.set_next_item_gutter(56.0f);
    //   const bool row = ui.selectable(name, id, selected);
    //   if (ui.row_accessory_button(icon_font, icons::trash)) { destroy(); }
    //   ui.row_accessory_checkbox("on", object.enabled);
    bool row_accessory_button(font_id icon_font, std::string_view icon, std::string_view id = {});
    // `inset`: pixels between the checkbox and the row's right edge (0: hugging it); counts when it is the row's first control
    bool row_accessory_checkbox(std::string_view id, bool& value, f32 inset = 0.0f);
    bool row_accessory_toggle(std::string_view id, bool& value);
    // room for accessories at the right of the next row only
    void set_next_item_gutter(f32 width) noexcept;

    // applies a click on row `index` (plain / Ctrl / Shift). true when the selection changed.
    bool selection_click(selection_state& sel, int index) const;

    // `id` is hashed after the label and never shown: repeated labels without "name##suffix" strings.
    // push_id(const void*) / push_id(u64) do the same for a subtree.
    //   ui.selectable(node.name, {reinterpret_cast<const char*>(&node), sizeof(void*)}, node.id == selected);
    bool tree_node(std::string_view label, std::string_view id, tree_flags flags);
    bool tree_leaf(std::string_view label, std::string_view id, bool selected);
    bool selectable(std::string_view label, std::string_view id, bool selected);
    [[nodiscard]] tree_scope tree(std::string_view label, std::string_view id, tree_flags flags)
    {
        return {*this, tree_node(label, id, flags)};
    }

    // forces the next tree_node / table_tree_node open or closed
    void set_next_item_open(bool open) noexcept;
    // ... recursively. Ctrl / Shift + arrow click does the same.
    void set_next_item_open_recursive(bool open) noexcept;
    // opens / closes every tree node in the current id scope (all nodes at top level); applies when next submitted.
    void open_all_tree_nodes() noexcept;
    void close_all_tree_nodes() noexcept;

    // scrolling ------------------------------------------------------------
    // innermost scrolling region (child, else window); logical pixels from content top, 0 if not scrolling
    [[nodiscard]] f32 scroll_y() const noexcept;
    [[nodiscard]] f32 scroll_max_y() const noexcept;
    void set_scroll_y(f32 y) noexcept;
    // horizontal offset of the innermost child_flags::horizontal region; 0 elsewhere
    [[nodiscard]] f32 scroll_x() const noexcept;
    [[nodiscard]] f32 scroll_max_x() const noexcept;
    void set_scroll_x(f32 x) noexcept;
    void scroll_to_top() noexcept { set_scroll_y(0.0f); }
    void scroll_to_bottom() noexcept { set_scroll_y(scroll_max_y()); }
    // scrolls minimally to bring the last item into view (applies next frame; call every frame to follow a selection)
    void ensure_item_visible() noexcept;
    // ... centred instead
    void scroll_to_item() noexcept;
    // reserves `height` without submitting (for self-culled rows); skip_items does the same for equal rows
    void skip_item(f32 height);
    void skip_items(int count, f32 item_height);

    // keyboard navigation ---------------------------------------------------
    // rows (selectable, tree_node, tree_leaf) between nav_begin() and nav_end() are navigable: Up / Down, Home / End,
    // PageUp / PageDown (10), Left / Right close / open or step out / in, Enter activates like a click. clicks move the
    // cursor. the cursor persists per scope and the view follows it. inactive while a text field has the keyboard.
    //   if (auto nav = ui.navigation("tree")) { ... rows ... }
    void nav_begin(std::string_view id);
    void nav_end();
    [[nodiscard]] nav_scope navigation(std::string_view id) { nav_begin(id); return nav_scope{*this}; }
    // the nav scope had the keyboard this frame
    [[nodiscard]] bool nav_active() const noexcept;
    // the last item has the keyboard (nav cursor or focused text field)
    [[nodiscard]] bool item_focused() const noexcept;

    // tables ---------------------------------------------------------------
    //   if (auto t = ui.table("files", 2)) {                             // or begin_table() ... end_table()
    //       ui.table_setup_column("Name");                              // stretch
    //       ui.table_setup_column("Size", 80);                          // fixed 80 px (3rd arg: stretch weight)
    //       int sort = ui.table_headers_row(sort_column, ascending);    // clicked column or -1
    //       for (auto& r : rows) {
    //           if (ui.table_next_row()) {                              // false when scrolled out: skip cells
    //               ui.table_next_column(); ui.text(r.name);
    //               ui.table_next_column(); ui.textf("{}", r.size);
    //           }
    //       }
    //   }
    // height > 0: scrolling body under a fixed header. with hideable / reorderable columns, still fill cells in declared
    // order; table_next_column() is false for hidden ones and indices are always declared ones.
    bool begin_table(std::string_view id, u32 columns, table_flags flags = table_default, f32 height = 0.0f);
    void table_setup_column(std::string_view label, f32 fixed_width = 0.0f, f32 stretch_weight = 1.0f,
                            table_column_flags flags = table_column_flags::none);
    int  table_headers_row(int sort_column = -1, bool ascending = true);
    bool table_next_row();
    bool table_next_column();
    void end_table();
    [[nodiscard]] table_scope table(std::string_view id, u32 columns, table_flags flags = table_default, f32 height = 0.0f)
    {
        return {*this, begin_table(id, columns, flags, height)};
    }
    // skips `count` rows (row height each, keeps the scrollbar right); for big tables with list_clipper
    void table_skip_rows(int count);
    // the body of a table with a height scrolls on its own, apart from scroll_y(). call between the rows and
    // end_table(): the offset, last frame's maximum, and a new offset (applied from the next frame, clamped)
    [[nodiscard]] f32 table_scroll_y() const noexcept;
    [[nodiscard]] f32 table_scroll_max_y() const noexcept;
    void table_set_scroll_y(f32 y) noexcept;
    // column order / widths / hidden state as text; call in begin_table's id scope, load may precede first show
    [[nodiscard]] std::string table_save_layout(std::string_view id) const;
    void table_load_layout(std::string_view id, std::string_view text);

    // tree tables: use these in a cell instead of text(); following rows are the children.
    //   ui.table_next_row(); ui.table_next_column();
    //   const bool open = ui.table_tree_node("src");    ui.table_next_column(); ui.text("folder");
    //   if (open) {
    //       ui.table_next_row(); ui.table_next_column(); (void)ui.table_tree_leaf("main.cpp"); ui.table_next_column(); ui.text("4 KB");
    //       ui.table_tree_pop();
    //   }
    bool table_tree_node(std::string_view label, tree_flags flags = tree_flags::none);
    bool table_tree_leaf(std::string_view label, bool selected = false);
    void table_tree_pop();

    // rich text ------------------------------------------------------------
    // markup: <f=N>..</f> font id N, <c=rrggbb[aa]>..</c> colour, <a=href>..</a> link (underlined accent, hand cursor).
    // tags nest, "<<" is a literal '<'. strata never opens links; rich_link_clicked() reports the href.
    //   ui.rich_text("see <a=https://example.com>the manual</a> or <a=cmd:reset>reset</a>");
    //   if (auto href = ui.rich_link_clicked(); !href.empty()) { open(href); }
    // links in widget captions (rich_labels()) are not clickable.
    [[nodiscard]] std::string_view rich_link_clicked() const noexcept;
    // href under the pointer now
    [[nodiscard]] std::string_view rich_link_hovered() const noexcept;

    void rich_text(std::string_view markup);
    // wrapped to the layout width (or set_next_item_width)
    void rich_text_wrapped(std::string_view markup);

    // while alive, widget labels are parsed as markup; ids still hash the raw string.
    //   auto rich = ui.rich_labels();  ui.button("<f=1>save</f>");
    void push_rich_labels() noexcept;
    void pop_rich_labels() noexcept;
    [[nodiscard]] rich_scope rich_labels() noexcept { push_rich_labels(); return rich_scope{*this}; }
    [[nodiscard]] bool       rich_labels_active() const noexcept;

    template <class... args>
    void rich_textf(std::format_string<args...> fmt, args&&... a)
    {
        std::array<char, 512> buf; // (see textf)
        const auto r = std::format_to_n(buf.data(), static_cast<std::ptrdiff_t>(buf.size()), fmt, std::forward<args>(a)...);
        if (static_cast<std::size_t>(r.size) <= buf.size()) {
            rich_text({buf.data(), static_cast<std::size_t>(r.size)});
        } else {
            rich_text(std::format(fmt, std::forward<args>(a)...));
        }
    }

    // containers -----------------------------------------------------------
    // clipped scrolling area. size.x == 0: rest of the line, size.y == 0: to the bottom of a fixed-height window.
    // pair with end_child(), or use child().
    bool begin_child(std::string_view id, vec2 size = {}, child_flags flags = child_flags::none);
    void end_child();
    [[nodiscard]] child_scope child(std::string_view id, vec2 size = {}, child_flags flags = child_flags::none)
    {
        return {*this, begin_child(id, size, flags)};
    }

    // titled box around related options, grows with content
    bool begin_card(std::string_view title, std::string_view icon = {}, font_id icon_font = 0);
    void end_card();
    [[nodiscard]] card_scope card(std::string_view title, std::string_view icon = {}, font_id icon_font = 0)
    {
        return {*this, begin_card(title, icon, icon_font)};
    }

    // vertical tab strip, true when changed. height 0 fills a fixed-height window; width 0 fits labels (or icons).
    bool tab_strip(std::string_view id, const tab_desc* tabs, std::size_t count, int& selected, font_id icon_font = 0,
                   f32 width = 0.0f, tab_strip_flags flags = tab_strip_flags::none, f32 height = 0.0f);
    bool tab_strip(std::string_view id, std::initializer_list<tab_desc> tabs, int& selected, font_id icon_font = 0,
                   f32 width = 0.0f, tab_strip_flags flags = tab_strip_flags::none, f32 height = 0.0f)
    {
        return tab_strip(id, tabs.begin(), tabs.size(), selected, icon_font, width, flags, height);
    }

    // images ---------------------------------------------------------------
    // size.x == 0: layout width, size.y == 0: square. [uv0, uv1] is the region shown, `tint` multiplies.
    void image(texture_id tex, vec2 size, vec2 uv0 = {0.0f, 0.0f}, vec2 uv1 = {1.0f, 1.0f},
               color tint = {255, 255, 255, 255}, f32 rounding = 0.0f);
    // true when clicked
    bool image_button(std::string_view label, texture_id tex, vec2 size, vec2 uv0 = {0.0f, 0.0f},
                      vec2 uv1 = {1.0f, 1.0f}, color tint = {255, 255, 255, 255});

    // transitions and tooltips -------------------------------------------------
    // multiplies the alpha of everything until pop_alpha()
    void push_alpha(f32 a) noexcept;
    void pop_alpha() noexcept;
    // fades + slides content when `page` changes; keep the scope alive while drawing the page
    [[nodiscard]] transition_scope page_transition(std::string_view key, int page, f32 slide = 14.0f);

    // after the last widget is hovered for style::tooltip_delay_s
    void tooltip(std::string_view text);
    // rich tooltip for the last hovered item (after style::tooltip_delay_s): place any widgets inside.
    // `width` <= 0 fits content up to 320 px. call end_tooltip() when begin_tooltip() returns true, or use tooltip().
    bool begin_tooltip(f32 width = 0.0f);
    void end_tooltip();
    [[nodiscard]] tooltip_scope tooltip(f32 width = 0.0f) { return {*this, begin_tooltip(width)}; }
    [[nodiscard]] bool item_hovered() const noexcept;

    // the last hit-tested widget. right / middle clicks report on press, left on release over it (like the widget)
    [[nodiscard]] rect item_rect() const noexcept;
    [[nodiscard]] bool item_clicked(mouse_button b = mouse_button::left) const noexcept;
    // second click within the double-click time
    [[nodiscard]] bool item_double_clicked() const noexcept;

    // edit start / end of the value widget just submitted, for undo (its return value fires every frame of a drag).
    //   ui.slider("volume", volume, 0.0f, 1.0f);
    //   if (ui.item_activated()) { before = volume; }
    //   if (ui.item_deactivated_after_edit()) { undo.push(before, volume); }
    // instant edits (combo pick, keyboard toggle) activate and deactivate on the same frame.
    [[nodiscard]] bool item_active() const noexcept;
    [[nodiscard]] bool item_activated() const noexcept;
    [[nodiscard]] bool item_deactivated() const noexcept;
    [[nodiscard]] bool item_edited() const noexcept;
    [[nodiscard]] bool item_deactivated_after_edit() const noexcept;

    // lets later overlapping widgets take the press and hover from the last widget (default: first one wins).
    //   auto row = ui.custom_item("component", {0, 26});
    //   ui.allow_item_overlap();
    //   ui.same_line_right(24.0f);
    //   if (ui.icon_button(icons_font, icons::trash)) { remove(); }
    //   if (row.pressed && !ui.item_claimed()) { select(); }
    void allow_item_overlap() noexcept;
    // a later widget took the press from the allow_item_overlap() one
    [[nodiscard]] bool item_claimed() const noexcept;

    // click, then press a key or side mouse button. Esc cancels, Backspace / Delete clears. key::none = unbound.
    bool hotkey(std::string_view label, key& k);
    // with modifiers (bare Esc cancels, bare Backspace / Delete unbinds)
    bool hotkey_chord(std::string_view label, key_chord& chord);
    // a chord sequence ("Ctrl+K, Ctrl+S"): each key commits at once, and another key within key_sequence_timeout
    // extends it (up to max_steps). bare Esc / Backspace / Delete as the first key cancels / unbinds
    bool hotkey_sequence(std::string_view label, key_sequence& seq);

    // ids: a widget's id is its label hashed with the id scope. "label##key" shows "label" but keys on all of it;
    // widgets that take a separate `id` always take it right after the label.
    // nested id scope until pop_id(). pointer / integer forms identify rows by object without "label##suffix".
    void push_id(std::string_view s) noexcept;
    void push_id(const void* p) noexcept;
    void push_id(u64 value) noexcept;
    void push_id(int value) noexcept { push_id(static_cast<u64>(static_cast<i64>(value))); }
    void pop_id() noexcept;

    // popups ---------------------------------------------------------------
    // a widget panel under the last widget (or at `pos`), closed by Esc or an outside click. open and draw in the same
    // id scope. `width` 0 = opener's width (min 180).
    //   if (ui.button("options")) { ui.toggle_popup("opts"); }
    //   if (auto p = ui.popup("opts")) { ui.checkbox("wrap", wrap); if (ui.button("done")) { ui.close_popup(); } }
    // popups (and dropdowns / pickers, which are popups too) stack: one opened while a popup is being drawn goes on top
    // of it and the parent stays open, up to 4 levels. a click inside one closes the ones above it, a click outside
    // all of them closes them all, Esc closes the top one. opened from outside every popup, it replaces what was open.
    void open_popup(std::string_view id);
    void open_popup(std::string_view id, vec2 pos);
    void toggle_popup(std::string_view id);
    bool begin_popup(std::string_view id, f32 width = 0.0f);
    void end_popup();
    // closes the popup being drawn and those above it; outside every popup, the top one
    void close_popup() noexcept;
    void close_all_popups() noexcept;
    // open at any level (a parent stays open while its child is)
    [[nodiscard]] bool popup_open(std::string_view id) const noexcept;
    [[nodiscard]] popup_scope popup(std::string_view id, f32 width = 0.0f) { return {*this, begin_popup(id, width)}; }

    // drag and drop ----------------------------------------------------------
    // the payload is a small typed copy of your data; targets accept one type name. Esc cancels.
    //   ui.selectable(row.name);
    //   if (auto d = ui.drag_source("row", i)) { ui.text(row.name); }         // preview under the pointer
    //   ...
    //   ui.selectable(other.name);
    //   if (auto drop = ui.drop_target("row")) { move_row(drop.as<int>(), j); }
    // begin_drag_source() / end_drag_source() are unscoped. the release ending a drag is not a click.
    [[nodiscard]] bool begin_drag_source();
    void set_drag_payload(std::string_view type, const void* data, std::size_t size);
    template <class T>
        requires std::is_trivially_copyable_v<T>
    void set_drag_payload(std::string_view type, const T& value) { set_drag_payload(type, &value, sizeof(T)); }
    void end_drag_source();
    template <class T>
        requires std::is_trivially_copyable_v<T>
    [[nodiscard]] drag_source_scope drag_source(std::string_view type, const T& payload)
    {
        const bool active = begin_drag_source();
        if (active) { set_drag_payload(type, payload); }
        return {*this, active};
    }
    [[nodiscard]] drop_result drop_target(std::string_view type, drop_flags flags = drop_flags::none);
    [[nodiscard]] bool dragging() const noexcept;
    [[nodiscard]] std::string_view drag_payload_type() const noexcept;

    // date and time pickers ---------------------------------------------------
    // a field that opens a calendar or an hour / minute (/ second) grid. true when changed. see datetime.hpp
    bool date_picker(std::string_view label, date& value);
    bool time_picker(std::string_view label, time_of_day& value, bool seconds = false);
    bool datetime_picker(std::string_view label, date& d, time_of_day& t, bool seconds = false);

    // small status widgets ----------------------------------------------------
    // indeterminate spinner; `diameter` 0 fits the line
    void spinner(f32 diameter = 0.0f, color c = {0, 0, 0, 0});
    // non-interactive pill ("3", "new"); kind picks the colour
    void badge(std::string_view text, toast_kind kind = toast_kind::info);
    void badge(std::string_view text, color tint);
    // clickable tag with an optional x; flows with same_line()
    chip_result chip(std::string_view label, const chip_options& options = {});

    // drag sliders and number inputs ---------------------------------------
    // drag sideways (Shift fine, Alt coarse) or click to type. `speed` per pixel. lo < hi clamps and shows a ruler
    // (`speed` ignored).
    bool drag_float(std::string_view label, f32& value, f32 speed = 0.05f, f32 lo = 0.0f, f32 hi = 0.0f, int decimals = 2,
                    std::string_view suffix = {});
    bool drag_int(std::string_view label, int& value, f32 speed = 0.2f, int lo = 0, int hi = 0, std::string_view suffix = {});
    // 2 to 4 components under one caption
    bool drag_float_n(std::string_view label, f32* values, int count, f32 speed = 0.05f, f32 lo = 0.0f, f32 hi = 0.0f,
                      int decimals = 2);
    bool drag_float2(std::string_view label, f32* v, f32 speed = 0.05f, f32 lo = 0.0f, f32 hi = 0.0f, int decimals = 2)
    {
        return drag_float_n(label, v, 2, speed, lo, hi, decimals);
    }
    bool drag_float3(std::string_view label, f32* v, f32 speed = 0.05f, f32 lo = 0.0f, f32 hi = 0.0f, int decimals = 2)
    {
        return drag_float_n(label, v, 3, speed, lo, hi, decimals);
    }
    bool drag_float4(std::string_view label, f32* v, f32 speed = 0.05f, f32 lo = 0.0f, f32 hi = 0.0f, int decimals = 2)
    {
        return drag_float_n(label, v, 4, speed, lo, hi, decimals);
    }
    // number text field; unparsable input leaves the value alone. - / + buttons when step > 0
    bool input_float(std::string_view label, f32& value, f32 step = 0.0f, int decimals = 3);
    bool input_int(std::string_view label, int& value, int step = 1);

    // plots ------------------------------------------------------------------
    // `values` may be a ring buffer (`offset` = oldest). lo / hi = plot_auto fits the data.
    void plot_lines(std::string_view label, std::span<const f32> values, vec2 size = {0.0f, 80.0f}, std::string_view overlay = {},
                    f32 lo = plot_auto, f32 hi = plot_auto, u32 offset = 0);
    void plot_histogram(std::string_view label, std::span<const f32> values, vec2 size = {0.0f, 80.0f},
                        std::string_view overlay = {}, f32 lo = plot_auto, f32 hi = plot_auto, u32 offset = 0);
    // tiny inline chart, no axes or caption
    void sparkline(std::span<const f32> values, vec2 size = {80.0f, 20.0f}, color c = {0, 0, 0, 0}, u32 offset = 0);
    // several series with a legend (length = shortest series)
    void plot(std::string_view label, std::span<const plot_series> series, vec2 size = {0.0f, 110.0f},
              plot_kind kind = plot_kind::lines, f32 lo = plot_auto, f32 hi = plot_auto, u32 offset = 0);
    // full chart with axes, optional zoom / pan. x follows the data, y the visible samples, unless fixed or zoomed.
    void plot(std::string_view label, std::span<const plot_series> series, const plot_options& options);
    // 2D matrix heatmap (row-major `rows * cols` values, viridis-like colormap, hover cell readout)
    void plot_heatmap(std::string_view label, std::span<const f32> values, u32 rows, u32 cols,
                      vec2 size = {0.0f, 180.0f}, f32 lo = plot_auto, f32 hi = plot_auto);
    void plot_reset_view(std::string_view label);
    // whether the chart is zoomed / panned, and last frame's x range ({0, 0} before the first)
    [[nodiscard]] bool plot_zoomed(std::string_view label) const;
    [[nodiscard]] vec2 plot_x_range(std::string_view label) const;

    // timeline / sequencer: call timeline_track() between begin_timeline() and end_timeline()
    bool                  begin_timeline(std::string_view label, timeline_state& state, vec2 size = {0.0f, 220.0f});
    timeline_track_result timeline_track(std::string_view name, std::span<timeline_clip> clips,
                                         std::span<timeline_keyframe> keys = {});
    void                  end_timeline();

    // interactive cubic Bezier curve editor (double-click adds point, right-click removes, drag handles to shape)
    bool curve_editor(std::string_view label, std::vector<curve_point>& points, vec2 size = {0.0f, 180.0f},
                      rect domain = {{0.0f, 0.0f}, {1.0f, 1.0f}});

    // two-column property inspector grid with modified-state indicator, reset button, and mixed-value marker
    bool begin_property_grid(std::string_view id, f32 label_ratio = 0.38f);
    void end_property_grid();
    bool property_row_begin(std::string_view label, const property_options& opt = {});
    void property_row_end();
    template <class Fn>
    bool property_row(std::string_view label, const property_options& opt, Fn&& draw_value)
    {
        const bool reset = property_row_begin(label, opt);
        draw_value();
        property_row_end();
        return reset;
    }

    // selectable text ----------------------------------------------------------
    // wrapped, mouse-selectable, copyable. the one-argument form keys on the text, so changing text needs an `id`.
    void text_selectable(std::string_view text) { text_selectable(text, text); }
    void text_selectable(std::string_view text, std::string_view id);
    // while alive, text() / text_dim() / textf() / text_wrapped() are selectable
    void push_selectable_text() noexcept;
    void pop_selectable_text() noexcept;
    [[nodiscard]] selectable_text_scope selectable_text() noexcept { push_selectable_text(); return selectable_text_scope{*this}; }

    // modal windows and dialogs ---------------------------------------------------
    // open_modal("Confirm") once, then every frame: if (auto m = ui.modal("Confirm")) { ... ui.close_modal(); }
    // centred, dims and blocks below; modals stack, the top one has input.
    void open_modal(std::string_view title);
    void close_modal();                 // closes the topmost
    [[nodiscard]] bool modal_open() const noexcept;
    [[nodiscard]] modal_scope modal(std::string_view title, vec2 size = {420.0f, 0.0f}, modal_flags flags = modal_flags::esc_closes)
    {
        return {*this, begin_modal(title, size, flags)};
    }
    bool begin_modal(std::string_view title, vec2 size = {420.0f, 0.0f}, modal_flags flags = modal_flags::esc_closes);
    void end_modal();
    // 0 while open / never opened, 1..n = button pressed, -1 = Esc / outside click. closes itself on a result.
    //   switch (ui.dialog("Delete?", "This cannot be undone.", {"Delete", "Cancel"})) { case 1: ...; }
    int dialog(std::string_view title, std::string_view message, std::initializer_list<std::string_view> buttons,
               modal_flags flags = modal_flags::esc_closes | modal_flags::backdrop_closes);

    // self-managing confirmation that carries its subject, so the caller keeps no state:
    //   if (ui.button("Delete")) { ui.ask_confirm("del", "Delete this object?", object_id); }
    //   switch (ui.confirm("del", {"Delete", "Cancel"}, {.remember = &never_ask})) {
    //       case 1: destroy(static_cast<u32>(ui.confirm_data())); break;
    //   }
    // returns 0 idle, 1..n button, -1 Esc / outside. with *remember true it never opens and returns `remembered` on
    // the ask_confirm() frame. `id` is global like a modal title.
    void ask_confirm(std::string_view id, std::string_view message, u64 user_data = 0);
    int  confirm(std::string_view id, std::initializer_list<std::string_view> buttons, const confirm_options& options = {});
    // ask_confirm()'s data, valid while open and on the answering frame
    [[nodiscard]] u64 confirm_data() const noexcept;

    // menus ------------------------------------------------------------------------------------
    // a bar across the top of the display:
    //   if (auto bar = ui.main_menu_bar()) { if (auto m = ui.menu("File")) { if (ui.menu_item("Open", "Ctrl+O")) ...; } }
    bool begin_main_menu_bar();
    void end_main_menu_bar();
    [[nodiscard]] menu_scope main_menu_bar() { return {*this, begin_main_menu_bar(), menu_scope::kind::main_bar}; }
    [[nodiscard]] f32 main_menu_bar_height() const noexcept;
    // menu in the bar, or a submenu
    bool begin_menu(std::string_view label, bool enabled = true);
    void end_menu();
    [[nodiscard]] menu_scope menu(std::string_view label, bool enabled = true)
    {
        return {*this, begin_menu(label, enabled), menu_scope::kind::submenu};
    }
    // true when clicked (closes all menus unless options.keep_open). '&' marks a mnemonic ("&&" = literal);
    // Alt + mnemonic opens a bar menu.
    bool menu_item(std::string_view label, std::string_view shortcut = {}, bool selected = false, bool enabled = true);
    bool menu_item(std::string_view label, bool& checked, std::string_view shortcut = {}, bool enabled = true);
    bool menu_item(std::string_view label, const menu_item_options& options);
    bool menu_item(std::string_view label, bool& checked, const menu_item_options& options);
    // true on the frame the combination ("Ctrl+O", "F5" ...) is pressed, modifiers exact. with a text field focused only
    // Ctrl / Alt combinations count, except the field's own (Ctrl+A/C/V/X/Z/Y)
    [[nodiscard]] bool accelerator(std::string_view combo) const;
    // same for a stored chord (see keybinds). never fires while a hotkey field is capturing
    [[nodiscard]] bool chord_pressed(const key_chord& chord) const;
    // true when the last step is pressed, each within key_sequence_timeout (Esc or a pause resets).
    // a one-step sequence behaves like chord_pressed
    [[nodiscard]] bool sequence_pressed(const key_sequence& seq) const;
    void menu_separator();
    // opens on right-click of the last widget or the given area:
    //   if (auto m = ui.context_menu("row")) { if (ui.menu_item("Delete")) ...; }
    bool begin_context_menu(std::string_view id);
    bool begin_context_menu(std::string_view id, const rect& area);
    // without the right click: open_popup_menu("id", pos), then begin_popup_menu("id") every frame
    void open_popup_menu(std::string_view id, vec2 pos);
    bool begin_popup_menu(std::string_view id);
    void end_popup_menu();
    [[nodiscard]] menu_scope context_menu(std::string_view id) { return {*this, begin_context_menu(id), menu_scope::kind::popup}; }
    [[nodiscard]] menu_scope context_menu(std::string_view id, const rect& area)
    {
        return {*this, begin_context_menu(id, area), menu_scope::kind::popup};
    }
    [[nodiscard]] menu_scope popup_menu(std::string_view id) { return {*this, begin_popup_menu(id), menu_scope::kind::popup}; }
    [[nodiscard]] bool menu_open() const noexcept;
    // closes every open menu (the host lost the foreground, or took the mouse away from them)
    void close_menus() noexcept;

    // toasts -----------------------------------------------------------------------------------
    // notifications stacked in a corner. hover pauses, click dismisses.
    toast_handle toast(std::string_view text, toast_kind kind = toast_kind::info, f32 seconds = 3.5f) { return toast({}, text, kind, seconds); }
    toast_handle toast(std::string_view title, std::string_view text, toast_kind kind = toast_kind::info, f32 seconds = 3.5f);
    // with buttons and / or progress (closed by its x only).
    //   toast_handle h = ui.toast({.title = "Deleted", .text = "3 files", .seconds = 8, .actions = acts});
    //   every frame:  if (ui.toast_action(h) == 0) undo();
    //   h = ui.toast({.title = "Downloading", .seconds = 0, .progress = 0});  ui.toast_progress(h, 0.4f, "40%");
    toast_handle toast(const toast_options& options);
    // index of the button pressed since the last call, once; -1 if none or closed
    [[nodiscard]] int toast_action(toast_handle h);
    // >= 1 completes (closes 2 s later); toast_busy = indeterminate
    void toast_progress(toast_handle h, f32 fraction, std::string_view text = {});
    void toast_close(toast_handle h);
    [[nodiscard]] bool toast_alive(toast_handle h) const noexcept;
    void clear_toasts() noexcept;
    void set_toast_corner(screen_corner corner) noexcept;
    [[nodiscard]] std::size_t toast_count() const noexcept;

    // log view ---------------------------------------------------------------------------------
    // toolbar (filter, level, follow, copy, clear) over `log`; only visible rows are drawn. size.y == 0 fills down.
    void log_view(std::string_view id, log_buffer& log, vec2 size = {0.0f, 0.0f}, log_view_flags flags = log_view_flags::none);

    // docking animation -----------------------------------------------------------------------
    // panes slide on dock / undock / close (default on)
    void set_dock_animation(bool on) noexcept;

    // smooth wheel scrolling over ~0.1 s (default on)
    void set_scroll_smoothing(bool on) noexcept;

    // true when pressed with exactly these modifiers (auto-repeat included). one press per frame, so presses between two
    // slow frames all fire in turn. quiet while a hotkey field captures, and for the keys a focused text field uses
    // (typing, caret, Backspace / Delete, its Ctrl shortcuts): Enter, Esc, Tab, arrows up / down, F-keys still arrive
    [[nodiscard]] bool key_pressed(key k, bool ctrl = false, bool shift = false, bool alt = false) const noexcept;
    // held now (input_state::keys_held); quiet while a text field has the keyboard
    [[nodiscard]] bool key_down(key k) const noexcept;
    // focuses the field with this label (current id scope) next time it is drawn, text selected. safe to call every
    // frame: an already focused field is left alone.
    void request_text_focus(std::string_view label) noexcept;
    // same, selecting only byte range [sel_start, sel_end) instead of the entire string (clamped to text length)
    void request_text_focus(std::string_view label, std::size_t sel_start, std::size_t sel_end) noexcept;
    // focused text field id (0 = none), and the same by label
    [[nodiscard]] id   focused_field() const noexcept;
    [[nodiscard]] bool field_focused(std::string_view label) const noexcept;

    // raw buttons, not widget-bound (see item_clicked()); clicked / released are this frame's edges
    [[nodiscard]] bool mouse_down(mouse_button b = mouse_button::left) const noexcept;
    [[nodiscard]] bool mouse_clicked(mouse_button b = mouse_button::left) const noexcept;
    [[nodiscard]] bool mouse_released(mouse_button b = mouse_button::left) const noexcept;

    // wheel notches of this frame (positive = up), once: marks them used so scroll regions around the caller leave them
    // alone, and returns 0 if a widget already took them. call only while the pointer is over the widget
    [[nodiscard]] f32 take_wheel() noexcept;

    // focused window. window_focused() asks about the window being submitted, for panel-scoped shortcuts:
    //   if (ui.window_focused() && ui.key_pressed(strata::key::del)) { destroy(); }
    [[nodiscard]] bool window_focused() const noexcept;
    [[nodiscard]] bool window_focused(std::string_view title) const noexcept;

    // modifier keys (as of this frame)
    [[nodiscard]] bool ctrl_down() const noexcept;
    [[nodiscard]] bool shift_down() const noexcept;
    [[nodiscard]] bool alt_down() const noexcept;

    // custom drawing -------------------------------------------------------
    // the frame's draw list, screen space. lands between neighbouring widgets; outside a window, behind all windows.
    [[nodiscard]] draw_list& draw() noexcept;
    // draws into a layer from anywhere, inside a window or not; clipped to the display, screen space, no input:
    //     { auto fg = ui.layer(layer::foreground); ui.draw().text(...); }   // a crosshair above everything
    [[nodiscard]] layer_scope layer(strata::layer which);
    void begin_layer(strata::layer which);
    void end_layer();

    // reserves a layout slot; returns its rect and hover / held / pressed. draw into it with draw()
    [[nodiscard]] item_result custom_item(std::string_view label, vec2 size);
    // ... with the identity kept apart from the label
    [[nodiscard]] item_result custom_item(std::string_view label, std::string_view id, vec2 size);
    // draws `s` cut with "..." past `max_width`; returns the drawn width
    f32 label_clipped(vec2 pos, f32 max_width, color c, std::string_view s, font_id f);
    f32 label_clipped(vec2 pos, f32 max_width, color c, std::string_view s) { return label_clipped(pos, max_width, c, s, current_font()); }

    // the last frame's items submitted / culled, geometry, and begin / end_frame times
    [[nodiscard]] const frame_stats& stats() const noexcept;

    // idling ------------------------------------------------------------------
    // an untouched ui produces identical geometry every frame:
    //
    //   ui.end_frame();
    //   if (ui.can_idle()) { /* skip render + present, sleep until the next message */ }
    //   else { renderer.render(ui.render_data()); present(); }
    //
    // frame_unchanged() hashes the geometry against the last frame (~0.1 ms per MB); animations_settling() is true while
    // any animation still moves (its last frames can repeat geometry, so the hash alone would stop it a pixel short).
    // an overlay must still re-render into the game's frame; the renderers skip the buffer upload when unchanged.
    [[nodiscard]] bool frame_unchanged() const noexcept;
    [[nodiscard]] bool animations_settling() const noexcept;
    // both: nothing new to draw
    [[nodiscard]] bool can_idle() const noexcept;
    // forces the next frame to count as changed (texture replaced, theme edited, resize with host-owned back buffers)
    void invalidate() noexcept;

    // how long a sleeping host may wait for input before the next frame (caret blink, pending tooltip ...).
    // 0 = run now (changed or animating); no_deadline = wait for input.
    //
    //   ui.end_frame();
    //   if (!ui.frame_unchanged()) { renderer.render(ui.render_data()); present(); }
    //   const f64 wait = ui.next_wake_seconds();
    //   MsgWaitForMultipleObjects(0, nullptr, FALSE, wait == no_deadline ? INFINITE : DWORD(wait * 1000), QS_ALLINPUT);
    //
    // pass the real elapsed time, sleep included, as the next delta_time.
    [[nodiscard]] f64 next_wake_seconds() const noexcept;

    // widget ids --------------------------------------------------------------
    // widgets hashing to one id share animation, press and focus state. debug builds count collisions
    // (stats().id_collisions) and name the first -- usually a repeated label: use "label##suffix" or push_id().
    // release builds return 0 / empty.
    [[nodiscard]] id   id_collision() const noexcept;
    [[nodiscard]] std::string_view id_collision_label() const noexcept;

    // draws everything stats() reports, overflows and collisions in red. call every frame; draws nothing while `open`
    // is false. an ordinary window with ids under "##strata_metrics".
    //   ui.debug_metrics_window(show_metrics);
    void debug_metrics_window(bool& open);
    // the live draw commands (clip, index count, texture, blur), one row each: shows what failed to merge
    void debug_draw_list_window(bool& open);
    // widget inspector: every item of the last frame (label, id, rect, window) with a filter, and a pick mode that
    // outlines the item under the pointer and keeps the clicked one selected (the click does not reach the
    // application's widgets). records widgets only while open; shows the previous frame, so a widget appears one frame
    // after it is first submitted
    void debug_inspector_window(bool& open);
    // pick mode from code (a hotkey), and the id of the item last clicked in it (0 = none)
    void debug_inspector_pick(bool on) noexcept;
    [[nodiscard]] id debug_inspector_picked() const noexcept;

    // semantic UI tree (opt-in; zero overhead while disabled): exposes roles, bounds, values, deterministic
    // actions, JSON snapshots, and automated UX layout / APCA contrast audits
    void set_semantics_enabled(bool on) noexcept;
    [[nodiscard]] bool semantics_enabled() const noexcept;
    [[nodiscard]] std::span<const semantic_node> semantic_tree() const noexcept;
    [[nodiscard]] const semantic_node* find_semantic(std::string_view label, semantic_role role = semantic_role::unknown) const noexcept;
    void queue_semantic_action(id target, semantic_action_kind action = semantic_action_kind::click);
    [[nodiscard]] std::vector<semantic_audit_issue> audit_ui() const;
    [[nodiscard]] std::string semantic_json() const;

    using spring_params = strata::spring_params;

    // per-key value easing toward `target` at the theme's speed (or `speed`, 1/s); starts at `target`
    [[nodiscard]] f32 animate(std::string_view key, f32 target, f32 speed = 0.0f);
    // per-key analytical spring simulation toward `target` with continuous velocity; starts at `target`
    [[nodiscard]] f32 animate_spring(std::string_view key, f32 target, spring_params params = {});
    // automatic FLIP layout transition: springs all four edges of a rect toward `target` with continuous momentum
    [[nodiscard]] rect animate_rect(std::string_view key, const rect& target, spring_params params = {});

    [[nodiscard]] f32  content_width() const noexcept;
    // scrollbar width (already subtracted from content_width() when shown), and the visible rect of the innermost
    // scrolling region in logical screen coordinates
    [[nodiscard]] static constexpr f32 scrollbar_width() noexcept { return 10.0f; }
    [[nodiscard]] rect content_rect() const noexcept;
    // the press that activated the last tree row hit its arrow (what tree_flags::arrow_only tests)
    [[nodiscard]] bool item_arrow_hit() const noexcept;
    // the last row / text_ellipsis label was cut with "..." (add a tooltip)
    [[nodiscard]] bool item_truncated() const noexcept;
    [[nodiscard]] f32  frame_height() const noexcept;
    [[nodiscard]] vec2 mouse_pos() const noexcept;
    [[nodiscard]] vec2 display_size() const noexcept;

    // popups in windows of their own ------------------------------------------
    // where menus may open, in this ui's logical pixels (default: the display). a host that shows popups in windows of their own
    // passes the work area of the monitor under the pointer, which can reach past the display (negative or larger coordinates)
    void set_popup_bounds(const rect& bounds) noexcept;
    void clear_popup_bounds() noexcept;
    // draws the popup layers (menus, popups, tooltips) last and reports in render_data() where they start (overlay_first) and what
    // they cover (overlay_bounds), so the host can draw them into a window of its own, per frame, only when they leave the main one
    void set_detach_overlay(bool on) noexcept;

    // multi-viewport support: floating windows dragged outside display_size (or flagged window_flags::detached) are
    // split out of render_data() into viewports(), each rendered via viewport_render_data(window_id)
    void set_multi_viewport(bool on) noexcept;
    [[nodiscard]] bool multi_viewport() const noexcept;
    [[nodiscard]] std::span<const viewport_desc> viewports() const noexcept;
    [[nodiscard]] draw_data viewport_render_data(id window_id) const noexcept;
    void set_viewport_bounds(id window_id, vec2 pos, vec2 size) noexcept;

    // fonts ----------------------------------------------------------------
    // ids: context_config::font, then extra_fonts. applies to text and widget sizes until popped; titles use font 0.
    void push_font(font_id f) noexcept;
    void pop_font() noexcept;
    [[nodiscard]] font_scope with_font(font_id f) noexcept { push_font(f); return font_scope{*this}; }
    [[nodiscard]] font_id    current_font() const noexcept;

    // disabled items -------------------------------------------------------
    // until end_disabled(): faded and inert, but item_hovered() still works (for a tooltip). nests; an inner enabled
    // scope stays disabled.
    //   { auto d = ui.disabled_if(selection.empty()); if (ui.button("Delete")) { ... } ui.tooltip("select something first"); }
    void begin_disabled(bool disabled = true) noexcept;
    void end_disabled() noexcept;
    [[nodiscard]] disabled_scope disabled_if(bool disabled = true) noexcept { begin_disabled(disabled); return disabled_scope{*this}; }
    [[nodiscard]] bool item_enabled() const noexcept;

    // clipboard ------------------------------------------------------------
    // the text fields' clipboard hooks, for app copy / paste
    bool copy_text(std::string_view text) const;
    bool paste_text(std::string& out) const;

    // style overrides ------------------------------------------------------
    // apply until popped; unbalanced pushes are undone at the next begin_frame
    void push_color(style_color which, color c) noexcept;
    void pop_color(u32 count = 1) noexcept;
    void push_var(style_var which, f32 value) noexcept;
    void pop_var(u32 count = 1) noexcept;

    // several at once, popped at scope end
    //   auto danger = ui.style_overrides({override_color(style_color::accent, red), override_var(style_var::rounding, 14)});
    [[nodiscard]] style_scope style_overrides(std::initializer_list<style_override> list) noexcept;

    // scoped corner geometry override (restores corner_shape, corner_mask, and optional rounding on destruction)
    class corner_scope {
    public:
        corner_scope(context& ui, corner_kind shape, corners mask, f32 rounding) noexcept
            : ui_{&ui}
            , prev_shape_{ui.theme().corner_shape}
            , prev_mask_{ui.theme().corner_mask}
            , prev_rounding_{ui.theme().rounding}
        {
            ui.theme().corner_shape = shape;
            ui.theme().corner_mask  = mask;
            if (rounding >= 0.0f) { ui.theme().rounding = rounding; }
        }
        ~corner_scope()
        {
            if (ui_ != nullptr) {
                ui_->theme().corner_shape = prev_shape_;
                ui_->theme().corner_mask  = prev_mask_;
                ui_->theme().rounding     = prev_rounding_;
            }
        }
        corner_scope(const corner_scope&)            = delete;
        corner_scope& operator=(const corner_scope&) = delete;
        corner_scope(corner_scope&& o) noexcept
            : ui_{std::exchange(o.ui_, nullptr)}
            , prev_shape_{o.prev_shape_}
            , prev_mask_{o.prev_mask_}
            , prev_rounding_{o.prev_rounding_}
        {}
        corner_scope& operator=(corner_scope&&) = delete;

    private:
        context*    ui_{};
        corner_kind prev_shape_{};
        corners     prev_mask_{};
        f32         prev_rounding_{};
    };

    [[nodiscard]] corner_scope with_corners(corner_kind shape, corners mask = corners::all, f32 rounding = -1.0f) noexcept
    {
        return corner_scope{*this, shape, mask, rounding};
    }

    // access ---------------------------------------------------------------
    [[nodiscard]] strata::style&       theme() noexcept;
    [[nodiscard]] const strata::style& theme() const noexcept;
    // the words widgets show on their own (see ui_strings)
    [[nodiscard]] const ui_strings& strings() const noexcept;
    void set_strings(const ui_strings& s) noexcept;
    [[nodiscard]] const font_atlas&    font() const noexcept;
    [[nodiscard]] u64                  frame_index() const noexcept;
    // ui time: sum of frame deltas
    [[nodiscard]] f64                  time() const noexcept;

    // frees the cpu copy of the font bitmap; call once the renderer exists
    void release_font_pixels() noexcept;

private:
    friend class list_clipper;
    // the free helpers in src/ (context_helpers.hpp, and each file's own) reach the private state through this
    friend struct internal::context_access;

    // list_clipper: reserve the space above / below the visible rows (`item_height` 0 = one text line; in a table, its
    // row height)
    void list_clip_begin(int count, f32 item_height, int& first, int& last);
    void list_clip_end(int count, f32 item_height, int last);

    // used by slider<T> above
    bool slider_f32(std::string_view label, f32& value, f32 lo, f32 hi, int decimals);

    // private state (src/context_impl.hpp), so changes to it do not touch this header
    struct impl;
    std::unique_ptr<impl> m_;
};


// submits only the visible rows of a long list; the rest is reserved space so layout and scrollbar match the whole
// list. use inside a scrolling area; all rows must have the same height.
//   strata::list_clipper clip(ui, rows.size(), ui.frame_height());
//   while (clip.step()) { for (int i = clip.begin(); i < clip.end(); ++i) { draw_row(rows[i]); } }
class list_clipper {
public:
    list_clipper(context& ui, std::size_t count, f32 item_height = 0.0f) noexcept
        : ui_{&ui}, count_{static_cast<int>(count)}, height_{item_height} {}
    ~list_clipper()
    {
        if (state_ == 1) { ui_->list_clip_end(count_, height_, end_); } // the loop was left early
    }
    list_clipper(const list_clipper&)            = delete;
    list_clipper& operator=(const list_clipper&) = delete;

    // true once (submit begin() .. end()), then false
    [[nodiscard]] bool step()
    {
        if (state_ == 0) {
            ui_->list_clip_begin(count_, height_, begin_, end_);
            state_ = 1;
            return true;
        }
        if (state_ == 1) {
            ui_->list_clip_end(count_, height_, end_);
            state_ = 2;
        }
        return false;
    }
    [[nodiscard]] int begin() const noexcept { return begin_; }
    [[nodiscard]] int end() const noexcept { return end_; }

private:
    context* ui_;
    int      count_;
    f32      height_;
    int      begin_{};
    int      end_{};
    int      state_{};
};

} // namespace strata
