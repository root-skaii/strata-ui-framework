#pragma once

#include "strata/bidi.hpp"
#include "strata/font.hpp"
#include "strata/types.hpp"
#include "strata/vmem.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace strata {

// 16 bytes: half a naive float2 + float2 + rgba layout
struct vertex {
    vec2  pos;
    u16   u{};
    u16   v{};
    color col;
};
static_assert(sizeof(vertex) == 16);

// one rounded rectangle shaded analytically per pixel: per-corner radii, angled / radial gradient, inner border
// and soft shadow in a single quad. 80 bytes, same layout as `struct shape` in ui.hlsl. physical pixels.
struct shape_record {
    vec2               center;
    vec2               half_size;
    std::array<f32, 4> radius;       // tl, tr, br, bl
    color              fill_top;     // gradient start (top by default)
    color              fill_bottom;  // gradient end
    color              border;
    color              shadow;
    f32                border_width;
    f32                shadow_blur;
    vec2               shadow_offset;
    vec2               gradient_dir;  // unit fill direction; (0, 1) = top to bottom
    // bitfield packed as exact integer f32: bit 0 radial, bits 1..8 per-corner kind (tl..bl),
    // bit 9 gaussian erf shadow, bit 10 backdrop refraction, bit 11 selective border,
    // bits 12..15 border sides (top/right/bottom/left), bit 16 inset shadow / inner glow
    f32                gradient_kind;
    f32                extra;         // shape: border dash period (px, 0 = solid); backdrop: noise amount
};
static_assert(sizeof(shape_record) == 80);

// 16-bit indices relative to the command's `vtx_offset`, so a command spans at most `max_command_vertices`
// vertices; longer runs are split like on a clip or texture change.
using index_t = u16;
inline constexpr u32 max_command_vertices = 1u << 16;

struct draw_cmd {
    rect       clip;              // physical pixels
    u32        idx_offset{};
    u32        idx_count{};
    u32        vtx_offset{};      // base for this command's indices (BaseVertexLocation)
    texture_id texture{};         // 0: font atlas (glyphs, shapes); else the command's image
    f32        blur{};            // > 0: backdrop command showing the frame so far, blurred this much
};

// what a renderer consumes; spans are valid until the next begin().
struct draw_data {
    std::span<const vertex>   vertices;
    std::span<const index_t>  indices;
    std::span<const draw_cmd> commands;
    std::span<const shape_record> shapes;
    vec2                      display_size; // physical pixels
    // where the target's top-left sits in the ui's physical pixels. {0, 0} for a normal frame; a host that shows a part of the
    // frame in a window of its own (see overlay_first) sets the window's offset and its size as display_size
    vec2                      origin{};
    // set by context::render_data() when context::set_detach_overlay(true): the commands from `overlay_first` on are the
    // popup layers (menus, popups, tooltips) and `overlay_bounds` (physical pixels, shadows included) is what they cover.
    // draw commands [0, overlay_first) into the window, [overlay_first, end) wherever the overlay is shown. no overlay: first
    // == commands.size()
    u32                       overlay_first{};
    rect                      overlay_bounds{};
    // a copy that holds only the commands [first, end) / [0, count)
    [[nodiscard]] draw_data tail(u32 first) const noexcept
    {
        draw_data d = *this;
        d.commands  = commands.subspan(std::min<std::size_t>(first, commands.size()));
        return d;
    }
    [[nodiscard]] draw_data head(u32 count) const noexcept
    {
        draw_data d = *this;
        d.commands  = commands.first(std::min<std::size_t>(count, commands.size()));
        return d;
    }
    // content hash so a renderer can skip re-uploading unchanged buffers (set by context::end_frame).
    // 0 = unknown, always upload. a hint only.
    u64                       content_hash{};
    // glyph edge thickening for light text (style::text_contrast), applied by the shader
    f32                       text_contrast{};
};

// how a renderer encodes colours into its target. ui colours are srgb and written as is unless the target differs
enum class output_space : u8 {
    srgb,      // default: 8 / 10-bit UNORM target shown as srgb
    srgb_view, // *_UNORM_SRGB view: encodes on write, so the shader writes linear (and blends in linear light)
    scrgb,     // FP16 scRGB (linear, 1.0 = 80 nits): Windows HDR / advanced colour
    hdr10,     // 10-bit HDR10 (BT.2020, PQ): a game's HDR swap chain
};

struct output_desc {
    output_space space{output_space::srgb};
    // hdr only: ui white in nits. Windows' "SDR content brightness" is the natural value;
    // 200 sits well beside game highlights
    f32 paper_white_nits{200.0f};
};

enum class corners : u8 {
    none   = 0,
    tl     = 1,
    tr     = 2,
    br     = 4,
    bl     = 8,
    top    = tl | tr,
    bottom = bl | br,
    all    = tl | tr | br | bl,
};

[[nodiscard]] constexpr corners operator|(corners a, corners b) noexcept
{
    return static_cast<corners>(static_cast<u8>(a) | static_cast<u8>(b));
}

[[nodiscard]] constexpr corners operator&(corners a, corners b) noexcept
{
    return static_cast<corners>(static_cast<u8>(a) & static_cast<u8>(b));
}

// synthesized styles (one face per font id): bold = double strike, italic = slanted quads, underline / strike = lines.
// advances are unchanged, so layout matches plain text
enum class text_flags : u8 {
    none      = 0,
    bold      = 1,
    italic    = 2,
    underline = 4,
    strike    = 8,
};

[[nodiscard]] constexpr text_flags operator|(text_flags a, text_flags b) noexcept
{
    return static_cast<text_flags>(static_cast<u8>(a) | static_cast<u8>(b));
}

[[nodiscard]] constexpr bool has_text_flag(text_flags set, text_flags f) noexcept
{
    return (static_cast<u8>(set) & static_cast<u8>(f)) != 0;
}

[[nodiscard]] constexpr bool has_corner(corners set, corners c) noexcept
{
    return (static_cast<u8>(set) & static_cast<u8>(c)) != 0;
}

// per-corner geometry evaluated analytically by the shape shader
enum class corner_kind : u8 {
    round    = 0, // circular arc
    chamfer  = 1, // straight 45-degree diagonal cut
    squircle = 2, // continuous-curvature superellipse (n = 4)
    scoop    = 3, // concave inward circular notch
};

using corner_kinds = std::array<corner_kind, 4>; // tl, tr, br, bl

[[nodiscard]] constexpr corner_kinds corners_all(corner_kind k) noexcept { return {k, k, k, k}; }

[[nodiscard]] constexpr corner_kinds corners_for(corner_kind k, corners which, corner_kind other = corner_kind::round) noexcept
{
    return {has_corner(which, corners::tl) ? k : other, has_corner(which, corners::tr) ? k : other,
            has_corner(which, corners::br) ? k : other, has_corner(which, corners::bl) ? k : other};
}

// selective sides for shape_style::border_edges (e.g. left accent bar, underline-only input)
enum class border_sides : u8 {
    none   = 0,
    top    = 1,
    right  = 2,
    bottom = 4,
    left   = 8,
    horiz  = top | bottom,
    vert   = left | right,
    all    = top | right | bottom | left,
};

[[nodiscard]] constexpr border_sides operator|(border_sides a, border_sides b) noexcept
{
    return static_cast<border_sides>(static_cast<u8>(a) | static_cast<u8>(b));
}

[[nodiscard]] constexpr border_sides operator&(border_sides a, border_sides b) noexcept
{
    return static_cast<border_sides>(static_cast<u8>(a) & static_cast<u8>(b));
}

// a rounded / chamfered / squircle / scooped rectangle for draw_list::shape(). straight alpha; alpha 0 disables a part.
struct shape_style {
    std::array<f32, 4> radius{};             // tl, tr, br, bl (0 = sharp corner)
    corner_kinds       corner_style{};       // per-corner geometry (tl, tr, br, bl)
    color              fill_top{0, 0, 0, 0}; // start of the gradient
    color              fill_bottom{0, 0, 0, 0}; // end of the gradient
    vec2               gradient_dir{0.0f, 1.0f}; // gradient direction (any length); default top to bottom
    bool               radial{};             // fill_top at the centre to fill_bottom at the edge
    color              border{0, 0, 0, 0};   // drawn inside the edge
    f32                border_width{};
    border_sides       border_edges{border_sides::all}; // sides that draw the border
    f32                border_dash{};        // dash+gap period in logical px (0 = solid border)
    color              shadow{0, 0, 0, 0};
    f32                shadow_blur{};        // reach of the shadow in pixels
    vec2               shadow_offset{};
    bool               gaussian_shadow{};    // true = analytical erf Gaussian falloff, false = classic smoothstep
    bool               inset_shadow{};       // true = inner shadow / recessed well / inner glow instead of outer drop shadow
};

[[nodiscard]] constexpr std::array<f32, 4> radii(f32 all) noexcept { return {all, all, all, all}; }

[[nodiscard]] constexpr std::array<f32, 4> radii(f32 tl, f32 tr, f32 br, f32 bl) noexcept { return {tl, tr, br, bl}; }

[[nodiscard]] constexpr std::array<f32, 4> radii(f32 r, corners which) noexcept
{
    return {has_corner(which, corners::tl) ? r : 0.0f, has_corner(which, corners::tr) ? r : 0.0f,
            has_corner(which, corners::br) ? r : 0.0f, has_corner(which, corners::bl) ? r : 0.0f};
}

// unit direction for a gradient angle in degrees: 0 = left to right, 90 = top to bottom
[[nodiscard]] vec2 gradient_direction(f32 degrees) noexcept;

// reservations are address space only; memory is committed on demand
struct draw_list_limits {
    std::size_t max_vertices = 1u << 20;
    std::size_t max_indices  = 1u << 22;
    std::size_t max_commands = 1u << 14;
    std::size_t max_shapes   = 1u << 17;
};

// input coordinates are logical pixels, scaled to physical on output.
class draw_list {
public:
    explicit draw_list(draw_list_limits limits = {});

    // `display_size` is physical
    void begin(vec2 display_size, const font_atlas& atlas, f32 scale = 1.0f);

    // corner brackets only (selection / hover in a viewport). `arm` = leg length (0 = a quarter of the shorter side),
    // capped at half of it
    void corner_brackets(const rect& r, color c, f32 thickness = 2.0f, f32 arm = 0.0f);

    void push_clip(const rect& r) noexcept;
    void pop_clip() noexcept;
    // replaces the clip instead of intersecting (popups escape their window); pop_clip() undoes it
    void push_clip_absolute(const rect& r) noexcept;
    [[nodiscard]] const rect& clip() const noexcept { return clip_; } // logical
    [[nodiscard]] f32 scale() const noexcept { return scale_; }

    // multiplies alpha until the matching pop_alpha()
    void push_alpha(f32 a) noexcept;
    void pop_alpha() noexcept;
    [[nodiscard]] f32 alpha() const noexcept { return alpha_; }

    // general primitive: rounded rect with gradient, border and shadow
    void shape(const rect& r, const shape_style& style);

    void rect_filled(const rect& r, color c, f32 rounding = 0, corners which = corners::all, corner_kinds kinds = {});
    void rect_filled(const rect& r, color c, const std::array<f32, 4>& radius, corner_kinds kinds = {});
    void rect_outline(const rect& r, color c, f32 rounding = 0, f32 thickness = 1, corners which = corners::all, corner_kinds kinds = {});
    void rect_outline(const rect& r, color c, const std::array<f32, 4>& radius, f32 thickness = 1, corner_kinds kinds = {});
    void rect_gradient_v(const rect& r, color top, color bottom);
    // untextured quad, one bilinearly interpolated color per corner, square corners
    void rect_gradient(const rect& r, color tl, color tr, color br, color bl);
    // gradient in any direction (see gradient_direction), rounded corners allowed
    void rect_gradient_angle(const rect& r, color from, color to, f32 degrees, f32 rounding = 0);
    // `inner` at the centre fading to `outer` at the edge
    void rect_gradient_radial(const rect& r, color inner, color outer, f32 rounding = 0);
    void line(vec2 a, vec2 b, color c, f32 thickness = 1);
    void triangle_filled(vec2 a, vec2 b, vec2 c, color col);
    // convex polygon, antialiased edge, up to 64 points
    void polygon_filled(std::span<const vec2> points, color col);
    // area between a polyline and y = base_y (logical), shaded `top_col` to `base_col`: area charts.
    // x must not decrease.
    void area_fill(std::span<const vec2> top, f32 base_y, color top_col, color base_col);
    // `letter_spacing` adds logical pixels between consecutive glyphs on a line
    void text(vec2 pos, color c, std::string_view s, font_id font = 0, text_flags style = text_flags::none, f32 letter_spacing = 0.0f);
    // optically centers single-line text inside `r` using the font's capital ink bounds
    void text_centered(const rect& r, color c, std::string_view s, font_id font = 0, text_flags style = text_flags::none, f32 letter_spacing = 0.0f);

    // antialiased polyline, mitred joins, butt ends. `thickness` is logical.
    void polyline(std::span<const vec2> points, color c, f32 thickness = 1.0f, bool closed = false);
    // tessellated to a polyline (segments == 0: chosen by length)
    void bezier_cubic(vec2 p0, vec2 p1, vec2 p2, vec2 p3, color c, f32 thickness = 1.0f, u32 segments = 0);
    void bezier_quadratic(vec2 p0, vec2 p1, vec2 p2, color c, f32 thickness = 1.0f, u32 segments = 0);
    // arc from a0 to a1 (radians, 0 = +x, clockwise on screen)
    void arc(vec2 center, f32 radius, f32 a0, f32 a1, color c, f32 thickness = 1.0f, u32 segments = 0);
    void circle_filled(vec2 center, f32 radius, color c);
    void circle(vec2 center, f32 radius, color c, f32 thickness = 1.0f);

    // renderer texture over `r`: [uv0, uv1] is the visible part, `tint` multiplies, `radius` (tl, tr, br, bl) rounds.
    // own command, merges with nothing. uses a shape_record: shadow_offset = uv0, (border_width, shadow_blur) = uv1.
    void image(const rect& r, texture_id tex, vec2 uv0 = {0.0f, 0.0f}, vec2 uv1 = {1.0f, 1.0f},
               color tint = {255, 255, 255, 255}, const std::array<f32, 4>& radius = {}, corner_kinds kinds = {});
    // frosted glass: the content behind blurred by `blur_radius` (logical), graded by `saturation` / `brightness`
    // (1 = as is), covered by `tint` and `noise` (0..1). renderers that cannot read back fill `tint` only, so give it
    // alpha. `refract` enables optical bevel refraction and rim specular lighting. own command.
    void backdrop(const rect& r, f32 blur_radius, color tint, const std::array<f32, 4>& radius = {}, f32 noise = 0.03f,
                  f32 saturation = 1.0f, f32 brightness = 1.0f, corner_kinds kinds = {}, bool refract = false);

    // draw order: reordering whole command runs restacks without touching vertices. a run starts with break_command().
    struct command_range {
        u32 first{};
        u32 count{};
    };
    [[nodiscard]] u32 command_count() const noexcept { return static_cast<u32>(commands_.size()); }
    // physical bounding box of command `index`'s vertices (empty if out of range or no geometry)
    [[nodiscard]] rect command_bounds(u32 index) const noexcept;
    void break_command() noexcept { force_new_command_ = true; } // next primitive opens a new command
    // rewrites the command list as `order`: slices covering every command exactly once
    void reorder_commands(std::span<const command_range> order);
    // joins neighbouring commands whose clips make no difference to their geometry (end_frame, after reordering)
    // `barrier`: a command index nothing is joined across; on return the index that command has after the merge
    void merge_commands(u32* barrier = nullptr) noexcept;

    [[nodiscard]] draw_data data() const noexcept;
    // vertex / index / command reservation ran out this frame
    [[nodiscard]] bool overflowed() const noexcept { return overflow_; }
    // pushes past the clip / alpha stack this frame: the innermost levels were not clipped / faded.
    [[nodiscard]] u32 clip_stack_overflows() const noexcept { return clip_overflows_; }
    [[nodiscard]] u32 alpha_stack_overflows() const noexcept { return alpha_overflows_; }

private:
    static constexpr u32 max_polygon_points = 64;
    static constexpr u32 max_clip_depth     = 32;
    static constexpr u32 max_alpha_depth    = 16;

    struct prim {
        vertex*  v{};
        index_t* i{};
        u32      base{}; // first vertex of this primitive, relative to vtx_offset
        // 16-bit index for the primitive's vertex `offset`
        [[nodiscard]] index_t idx(u32 offset) const noexcept { return static_cast<index_t>(base + offset); }
    };

    // `vertex_count` <= max_command_vertices; input-sized callers (text, polyline, area_fill) emit in chunks.
    [[nodiscard]] bool reserve(u32 vertex_count, u32 index_count, prim& out) noexcept;
    [[nodiscard]] color fade(color c) const noexcept { return alpha_ >= 0.999f ? c : c.scaled_alpha(alpha_); }
    void set_clip(const rect& logical) noexcept;
    void add_quad(const rect& r, color tl, color tr, color br, color bl) noexcept;
    void fill_convex_aa(std::span<const vec2> pts, color c) noexcept; // logical points
    // one quad over `bounds` (logical) shaded from shape record `record_index`; false if out of space.
    // texture_ / blur_ pick the command flavour
    [[nodiscard]] bool emit_quad_for(const rect& bounds, u32 record_index, color vertex_color) noexcept;

    // parallel per-command bounds and vertex count kept outside draw_cmd so its public / C ABI stays untouched
    struct cmd_meta {
        rect bounds{};
        u32  vtx_count{};
        bool has_bounds{};
    };

    void note_bounds(vec2 lo, vec2 hi) noexcept
    {
        cmd_meta& m = cmd_meta_.back();
        if (!m.has_bounds) {
            m.bounds     = {lo, hi};
            m.has_bounds = true;
        } else {
            m.bounds.min = {std::min(m.bounds.min.x, lo.x), std::min(m.bounds.min.y, lo.y)};
            m.bounds.max = {std::max(m.bounds.max.x, hi.x), std::max(m.bounds.max.y, hi.y)};
        }
    }

    vmem_array<vertex>   vertices_;
    vmem_array<index_t>  indices_;
    vmem_array<draw_cmd> commands_;
    vmem_array<shape_record> shapes_;
    vmem_array<draw_cmd> reorder_scratch_;
    vmem_array<cmd_meta> cmd_meta_;
    vmem_array<cmd_meta> reorder_meta_scratch_;

    const font_atlas* atlas_{};
    vec2              display_size_{};
    rect              clip_{};      // logical
    rect              phys_clip_{}; // physical pixels, as commands carry it
    u16               white_u_{};
    u16               white_v_{};
    bool              overflow_{};
    bool              force_new_command_{};
    texture_id        texture_{}; // texture of the primitive being reserved
    f32               blur_{};    // blur radius of the backdrop being reserved
    f32               scale_{1.0f};
    f32               alpha_{1.0f};
    std::array<f32, max_alpha_depth> alpha_stack_{};
    u32               alpha_depth_{};
    // pushes past capacity are counted, not stored, so the matching pop skips instead of restoring the wrong level.
    // *_dropped_ is the live excess depth; *_overflows_ only grows, so a balanced frame still reports it.
    u32               alpha_dropped_{};
    u32               clip_dropped_{};
    u32               alpha_overflows_{};
    u32               clip_overflows_{};

    std::array<rect, max_clip_depth> clip_stack_{};
    u32                              clip_depth_{};

    // underline / strike bars, drawn after the glyphs. a vector because a wrapped paragraph has one per line.
    struct span_line {
        f32 x0{}, x1{}, base{};
    };

    std::vector<vec2>      poly_pts_;    // scratch of polyline()
    std::vector<vec2>      poly_nrm_;
    std::vector<span_line> text_spans_;  // scratch of text()
    std::string            rtl_scratch_; // text(): the run reordered into visual order
    visual_scratch         bidi_scratch_;
};

} // namespace strata
