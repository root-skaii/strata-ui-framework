#include "strata/layout.hpp"

#include <cmath>

namespace strata {

namespace {

[[nodiscard]] f32 resolve_pad_x(const box_spec& s) noexcept { return s.pad_x >= 0.0f ? s.pad_x : s.pad; }
[[nodiscard]] f32 resolve_pad_y(const box_spec& s) noexcept { return s.pad_y >= 0.0f ? s.pad_y : s.pad; }

[[nodiscard]] f32 clamp_track(const track& t, f32 v) noexcept
{
    return std::clamp(v, std::max(t.min_px, 0.0f), std::max(t.max_px, t.min_px));
}

[[nodiscard]] f32 resolve_cross(const track& t, f32 avail, f32 measured, layout_align align) noexcept
{
    switch (t.type) {
    case track::kind::fixed:   return clamp_track(t, t.value);
    case track::kind::percent: return clamp_track(t, avail * std::clamp(t.value, 0.0f, 1.0f));
    case track::kind::fit:     return clamp_track(t, measured);
    case track::kind::grow:
        return align == layout_align::stretch ? clamp_track(t, avail) : clamp_track(t, measured > 0.0f ? measured : avail);
    }
    return avail;
}

} // namespace

layout_solver::node layout_solver::begin(const rect& root_bounds, const box_spec& root_spec)
{
    nodes_.clear();
    root_bounds_ = root_bounds;
    entry root;
    root.spec     = root_spec;
    root.resolved = root_bounds;
    nodes_.push_back(root);
    return 0;
}

layout_solver::node layout_solver::add(node parent, const box_spec& spec)
{
    if (parent >= nodes_.size()) { return invalid; }
    const node id = static_cast<node>(nodes_.size());
    entry e;
    e.spec   = spec;
    e.parent = parent;
    nodes_.push_back(e);

    entry& p = nodes_[parent];
    if (p.first_child == invalid) {
        p.first_child = id;
    } else {
        nodes_[p.last_child].next_sibling = id;
    }
    p.last_child = id;
    ++p.child_count;
    return id;
}

void layout_solver::solve() noexcept
{
    if (nodes_.empty()) { return; }
    // pass 1: bottom-up intrinsic measurement (reverse insertion order guarantees children before parents)
    for (std::size_t i = nodes_.size(); i-- > 0;) {
        measure_node(static_cast<node>(i));
    }
    // pass 2: top-down Flexbox / Grid arrangement (insertion order guarantees parents before children)
    nodes_[0].resolved = root_bounds_;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        arrange_node(static_cast<node>(i));
    }
}

rect layout_solver::bounds(node n) const noexcept
{
    return n < nodes_.size() ? nodes_[n].resolved : rect{};
}

u32 layout_solver::resolved_cols(node n) const noexcept
{
    return n < nodes_.size() ? nodes_[n].cols : 1u;
}

void layout_solver::measure_node(node n) noexcept
{
    entry&          e  = nodes_[n];
    const box_spec& s  = e.spec;
    const f32       px = resolve_pad_x(s);
    const f32       py = resolve_pad_y(s);

    f32 cw = 0.0f;
    f32 ch = 0.0f;
    if (e.child_count > 0) {
        if (s.axis == layout_axis::row) {
            f32 sum = 0.0f;
            f32 mx  = 0.0f;
            for (node c = e.first_child; c != invalid; c = nodes_[c].next_sibling) {
                sum += nodes_[c].measured.x;
                mx   = std::max(mx, nodes_[c].measured.y);
            }
            cw = sum + s.gap * static_cast<f32>(e.child_count - 1);
            ch = mx;
        } else if (s.axis == layout_axis::column) {
            f32 mx  = 0.0f;
            f32 sum = 0.0f;
            for (node c = e.first_child; c != invalid; c = nodes_[c].next_sibling) {
                mx   = std::max(mx, nodes_[c].measured.x);
                sum += nodes_[c].measured.y;
            }
            cw = mx;
            ch = sum + s.gap * static_cast<f32>(e.child_count - 1);
        } else {
            const u32 cols = s.grid_cols > 0 ? s.grid_cols : 1u;
            const u32 rows = (e.child_count + cols - 1u) / cols;
            f32       max_w = s.grid_min_col;
            f32       max_h = s.grid_row_height;
            for (node c = e.first_child; c != invalid; c = nodes_[c].next_sibling) {
                max_w = std::max(max_w, nodes_[c].measured.x);
                max_h = std::max(max_h, nodes_[c].measured.y);
            }
            cw = max_w * static_cast<f32>(cols) + s.gap * static_cast<f32>(cols - 1u);
            ch = max_h * static_cast<f32>(rows) + s.gap * static_cast<f32>(rows > 0 ? rows - 1u : 0u);
        }
    }

    const f32 iw = s.width.type == track::kind::fixed ? s.width.value : (cw + 2.0f * px);
    const f32 ih = s.height.type == track::kind::fixed ? s.height.value : (ch + 2.0f * py);
    e.measured   = {clamp_track(s.width, iw), clamp_track(s.height, ih)};
}

void layout_solver::arrange_node(node n) noexcept
{
    const entry& e = nodes_[n];
    if (e.child_count == 0) { return; }

    const f32  px = resolve_pad_x(e.spec);
    const f32  py = resolve_pad_y(e.spec);
    const rect inner{
        {e.resolved.min.x + px, e.resolved.min.y + py},
        {std::max(e.resolved.min.x + px, e.resolved.max.x - px),
         std::max(e.resolved.min.y + py, e.resolved.max.y - py)},
    };

    if (e.spec.axis == layout_axis::grid) {
        arrange_grid(n, inner);
    } else {
        arrange_flex(n, inner, e.spec.axis == layout_axis::row);
    }
}

void layout_solver::arrange_flex(node n, const rect& inner, bool horizontal) noexcept
{
    const entry&    p          = nodes_[n];
    const u32       count      = p.child_count;
    const f32       gap        = std::max(p.spec.gap, 0.0f);
    const f32       total_gap  = count > 1 ? gap * static_cast<f32>(count - 1) : 0.0f;
    const f32       avail_main = std::max((horizontal ? inner.width() : inner.height()) - total_gap, 0.0f);
    const f32       avail_cross = std::max(horizontal ? inner.height() : inner.width(), 0.0f);

    if (scratch_.size() < count) { scratch_.resize(count); }
    if (locked_.size() < count)  { locked_.resize(count); }

    f32 remaining = avail_main;
    u32 idx       = 0;
    for (node c = p.first_child; c != invalid; c = nodes_[c].next_sibling, ++idx) {
        const entry& ce = nodes_[c];
        const track& mt = horizontal ? ce.spec.width : ce.spec.height;
        const f32    cm = horizontal ? ce.measured.x : ce.measured.y;
        if (mt.type == track::kind::grow) {
            scratch_[idx] = 0.0f;
            locked_[idx]  = 0;
        } else {
            const f32 base = mt.type == track::kind::fixed ? mt.value
                           : mt.type == track::kind::percent ? avail_main * std::clamp(mt.value, 0.0f, 1.0f)
                                                             : cm;
            scratch_[idx] = clamp_track(mt, base);
            locked_[idx]  = 1;
            remaining    -= scratch_[idx];
        }
    }

    // iterative min/max clamping pass for grow children so clamped tracks redistribute surplus accurately
    for (int iter = 0; iter < 4; ++iter) {
        f32 weight_sum = 0.0f;
        idx            = 0;
        for (node c = p.first_child; c != invalid; c = nodes_[c].next_sibling, ++idx) {
            if (locked_[idx] == 0) {
                const track& mt = horizontal ? nodes_[c].spec.width : nodes_[c].spec.height;
                weight_sum += std::max(mt.value, 0.0f);
            }
        }
        if (weight_sum <= 1.0e-6f) { break; }

        bool any_clamped = false;
        const f32 pool   = std::max(remaining, 0.0f);
        idx              = 0;
        for (node c = p.first_child; c != invalid; c = nodes_[c].next_sibling, ++idx) {
            if (locked_[idx] != 0) { continue; }
            const track& mt    = horizontal ? nodes_[c].spec.width : nodes_[c].spec.height;
            const f32    share = pool * (std::max(mt.value, 0.0f) / weight_sum);
            const f32    clmp  = clamp_track(mt, share);
            scratch_[idx]      = clmp;
            if (std::abs(clmp - share) > 0.01f) {
                locked_[idx]  = 1;
                remaining    -= clmp;
                any_clamped   = true;
            }
        }
        if (!any_clamped) { break; }
    }

    f32 used_main = total_gap;
    for (u32 i = 0; i < count; ++i) { used_main += scratch_[i]; }
    const f32 slack = std::max((horizontal ? inner.width() : inner.height()) - used_main, 0.0f);

    f32 cursor = horizontal ? inner.min.x : inner.min.y;
    f32 step_gap = gap;
    switch (p.spec.justify) {
    case layout_justify::center:        cursor += slack * 0.5f; break;
    case layout_justify::end:           cursor += slack; break;
    case layout_justify::space_between: if (count > 1) { step_gap = gap + slack / static_cast<f32>(count - 1); } break;
    case layout_justify::start:         break;
    }

    idx = 0;
    for (node c = p.first_child; c != invalid; c = nodes_[c].next_sibling, ++idx) {
        entry&       ce = nodes_[c];
        const track& ct = horizontal ? ce.spec.height : ce.spec.width;
        const f32    cm = horizontal ? ce.measured.y : ce.measured.x;
        const f32    ms = scratch_[idx];
        const f32    cs = resolve_cross(ct, avail_cross, cm, p.spec.align);

        f32 cross_pos = horizontal ? inner.min.y : inner.min.x;
        switch (p.spec.align) {
        case layout_align::center:  cross_pos += (avail_cross - cs) * 0.5f; break;
        case layout_align::end:     cross_pos += (avail_cross - cs); break;
        case layout_align::start:
        case layout_align::stretch: break;
        }

        if (horizontal) {
            ce.resolved = {{std::round(cursor), std::round(cross_pos)},
                           {std::round(cursor + ms), std::round(cross_pos + cs)}};
        } else {
            ce.resolved = {{std::round(cross_pos), std::round(cursor)},
                           {std::round(cross_pos + cs), std::round(cursor + ms)}};
        }
        cursor += ms + step_gap;
    }
}

void layout_solver::arrange_grid(node n, const rect& inner) noexcept
{
    entry&    p   = nodes_[n];
    const f32 gap = std::max(p.spec.gap, 0.0f);
    const f32 w   = std::max(inner.width(), 0.0f);
    const f32 h   = std::max(inner.height(), 0.0f);

    u32 cols = 1u;
    if (p.spec.grid_min_col > 0.0f) {
        cols = std::max(1u, static_cast<u32>(std::floor((w + gap) / (p.spec.grid_min_col + gap))));
        if (p.spec.grid_cols > 0) { cols = std::min(cols, p.spec.grid_cols); }
    } else if (p.spec.grid_cols > 0) {
        cols = p.spec.grid_cols;
    }
    cols   = std::min(cols, std::max(p.child_count, 1u));
    p.cols = cols;

    const u32 rows   = (p.child_count + cols - 1u) / cols;
    const f32 cell_w = std::max((w - gap * static_cast<f32>(cols - 1u)) / static_cast<f32>(cols), 1.0f);
    const f32 cell_h = p.spec.grid_row_height > 0.0f
                           ? p.spec.grid_row_height
                           : std::max((h - gap * static_cast<f32>(rows > 0 ? rows - 1u : 0u)) / static_cast<f32>(std::max(rows, 1u)), 1.0f);

    u32 i = 0;
    for (node c = p.first_child; c != invalid; c = nodes_[c].next_sibling, ++i) {
        const u32 col = i % cols;
        const u32 row = i / cols;
        const f32 x0  = inner.min.x + static_cast<f32>(col) * (cell_w + gap);
        const f32 y0  = inner.min.y + static_cast<f32>(row) * (cell_h + gap);
        nodes_[c].resolved = {{std::round(x0), std::round(y0)},
                              {std::round(x0 + cell_w), std::round(y0 + cell_h)}};
    }
}

} // namespace strata
