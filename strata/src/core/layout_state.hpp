#pragma once

// internal: the layout cursor snapshot -- context::impl::layout_ is the one being built; menu_frame/child_frame/
// card_frame/table_frame/popup_frame each save and restore one of these around nested content. context::
// layout_state (declared in context.hpp) aliases internal::layout_state below, so the structs and call sites
// that write "layout_state saved{};" / "layout_state& l = m_->layout_;" unqualified need no change.

#include "strata/types.hpp"

namespace strata::internal {

struct layout_state {
    vec2 origin{};
    f32  width{};
    f32  cursor_x{};
    f32  line_top{};
    f32  line_h{};
    f32  line_h_seed{};  // expected height for the line about to start (e.g. a table row's known height),
                          // so its first item centers against siblings that haven't been placed yet this frame
    f32  bottom{};
    f32  next_width{};
    f32  bound_bottom{}; // bottom limit for fill-height children / strips (0 = none)
    f32  right{};        // the furthest right edge of anything placed
    f32  gutter{};       // taken off `width` by push_right_gutter (same_line_right adds it back)
    bool same_line{};
    bool first{true};
    bool flex_wrap{};
    bool flex_first{}; // first item of a flex block starts a new line without resetting origin.y
    f32  flex_gap_x{};
    f32  flex_gap_y{};
    f32  flex_right{};
    f32  flex_top{};
    f32  flex_avail_w{};
    u32  box_seq{};
    u8   line_valign{1}; // 0 = top, 1 = center, 2 = bottom
    u8   next_halign{0}; // 0 = left, 1 = center, 2 = right, 3 = stretch
    bool in_hstack{};
};

} // namespace strata::internal
