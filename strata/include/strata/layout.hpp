#pragma once

// two-pass, steady-state zero-heap Flexbox / Grid / container-adaptive layout solver.
// build a tree of box_spec nodes each frame (reusing arena capacity), call solve(), then read
// resolved logical rects with bounds(node) and container queries with is_compact(node) / resolved_cols(node).

#include "strata/types.hpp"

#include <algorithm>
#include <vector>

namespace strata {

struct track {
    enum class kind : u8 { fixed, grow, percent, fit };

    kind type{kind::grow};
    f32  value{1.0f};
    f32  min_px{0.0f};
    f32  max_px{1.0e9f};

    [[nodiscard]] static constexpr track fixed(f32 px) noexcept
    {
        return {kind::fixed, px, px, px};
    }
    [[nodiscard]] static constexpr track grow(f32 weight = 1.0f, f32 min_px = 0.0f, f32 max_px = 1.0e9f) noexcept
    {
        return {kind::grow, weight, min_px, max_px};
    }
    [[nodiscard]] static constexpr track percent(f32 frac, f32 min_px = 0.0f, f32 max_px = 1.0e9f) noexcept
    {
        return {kind::percent, frac, min_px, max_px};
    }
    [[nodiscard]] static constexpr track fit(f32 min_px = 0.0f, f32 max_px = 1.0e9f) noexcept
    {
        return {kind::fit, 0.0f, min_px, max_px};
    }
};

enum class layout_axis : u8 {
    row,
    column,
    grid,
};

enum class layout_align : u8 {
    start,
    center,
    end,
    stretch,
};

enum class layout_justify : u8 {
    start,
    center,
    end,
    space_between,
};

struct box_spec {
    layout_axis    axis{layout_axis::column};
    track          width{track::grow()};
    track          height{track::grow()};
    f32            pad{0.0f};     // uniform inner padding when pad_x / pad_y are negative
    f32            pad_x{-1.0f};
    f32            pad_y{-1.0f};
    f32            gap{0.0f};
    layout_align   align{layout_align::stretch};
    layout_justify justify{layout_justify::start};
    u32            grid_cols{0};        // explicit column count when > 0
    f32            grid_min_col{0.0f};  // container-adaptive auto-fit minimum column width when > 0
    f32            grid_row_height{0.0f}; // explicit row height when > 0; 0 distributes available height evenly
};

class layout_solver {
public:
    using node = u32;
    static constexpr node invalid = ~0u;

    // clears the arena (retaining capacity) and creates node 0 spanning `root_bounds`
    node begin(const rect& root_bounds, const box_spec& root_spec = {});
    // appends a child box under `parent` and returns its handle
    [[nodiscard]] node add(node parent, const box_spec& spec = {});
    // runs bottom-up intrinsic measure followed by top-down Flexbox / Grid arrangement
    void solve() noexcept;

    [[nodiscard]] rect bounds(node n) const noexcept;
    [[nodiscard]] f32  width(node n) const noexcept  { return bounds(n).width(); }
    [[nodiscard]] f32  height(node n) const noexcept { return bounds(n).height(); }
    // container query helper: true when `n` resolved narrower than `threshold` logical pixels
    [[nodiscard]] bool is_compact(node n, f32 threshold = 560.0f) const noexcept { return width(n) < threshold; }
    // actual column count resolved for a grid node (useful with grid_min_col)
    [[nodiscard]] u32  resolved_cols(node n) const noexcept;
    [[nodiscard]] u32  node_count() const noexcept { return static_cast<u32>(nodes_.size()); }

private:
    struct entry {
        box_spec spec{};
        node     parent{invalid};
        node     first_child{invalid};
        node     last_child{invalid};
        node     next_sibling{invalid};
        u32      child_count{};
        vec2     measured{};
        rect     resolved{};
        u32      cols{1};
    };

    void measure_node(node n) noexcept;
    void arrange_node(node n) noexcept;
    void arrange_flex(node n, const rect& inner, bool horizontal) noexcept;
    void arrange_grid(node n, const rect& inner) noexcept;

    std::vector<entry> nodes_;
    std::vector<f32>   scratch_; // reused per solve() for flex distribution (zero steady-state allocs)
    std::vector<u8>    locked_;
    rect               root_bounds_{};
};

} // namespace strata
