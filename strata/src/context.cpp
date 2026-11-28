#include "strata/context.hpp"

#include "context_impl.hpp"
#include "context_helpers.hpp"
#include "core/part_id.hpp"
#include "widget_util.hpp"

#include "strata/bidi.hpp"
#include "dock_state.hpp"
#include "hash.hpp"
#include "limits.hpp"
#include "text_util.hpp"

#include <algorithm>
#include <cassert>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <ranges>
#include <utility>
#include <vector>

namespace strata {

using namespace text;
using namespace internal;

// debug only: records `key` for this frame, counting repeats
static void check_id(context& ui, id key, const rect& r) noexcept;
static std::expected<void, font_error> build_font_atlas(context& ui, f32 scale);
// sends `message` to the diagnostics hook (or stderr) unless `once_key` was seen
static void diagnose(context& ui, diagnostic_kind kind, std::string_view message, u64 once_key, const rect& box = {}) noexcept;
// non-interactive content: becomes the "last item", no press
static void note_passive_item(context& ui, id key, const rect& r) noexcept;
// accessory strip of the row just submitted; false if there is no row
[[nodiscard]] static bool accessory_slot(context& ui, f32 width, rect& out, f32 inset = 0.0f) noexcept;
static void allow_item_overlap_at(context& ui, id key, const rect& r) noexcept;
// this frame's wheel scroll for a region: `unit` = one line / row, `page` = visible extent (0 if none), times
// style::scroll_speed
[[nodiscard]] static f32 scroll_step(const context& ui, f32 unit, f32 page) noexcept;
[[nodiscard]] static color& color_ref(context& ui, style_color which) noexcept;
[[nodiscard]] static f32& var_ref(context& ui, style_var which) noexcept;
static void apply_layer_order(context& ui);

namespace {

[[nodiscard]] std::string_view format_fixed(std::span<char> buf, f32 value, int decimals) noexcept
{
    const auto r = std::to_chars(buf.data(), buf.data() + buf.size(), value, std::chars_format::fixed, decimals);
    return {buf.data(), r.ptr};
}



// wall clock for the frame timings in frame_stats; not used for anything the ui shows
[[nodiscard]] f64 now_ms() noexcept
{
    const auto t = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration<f64, std::milli>(t).count();
}

} // namespace

window_scope::~window_scope()
{
    ctx_->end_window();
}

layer_scope::~layer_scope()
{
    ctx_->end_layer();
}

font_scope::~font_scope()
{
    ctx_->pop_font();
}

rich_scope::~rich_scope()
{
    ctx_->pop_rich_labels();
}

selectable_text_scope::~selectable_text_scope()
{
    ctx_->pop_selectable_text();
}

modal_scope::~modal_scope()
{
    if (open_) { ctx_->end_modal(); }
}

menu_scope::~menu_scope()
{
    if (!open_) { return; }
    switch (kind_) {
    case kind::submenu:  ctx_->end_menu(); break;
    case kind::popup:    ctx_->end_popup_menu(); break;
    case kind::main_bar: ctx_->end_main_menu_bar(); break;
    }
}

style_scope::~style_scope()
{
    ctx_->pop_color(colors_);
    ctx_->pop_var(vars_);
}

nav_scope::~nav_scope()
{
    ctx_->nav_end();
}

gutter_scope::~gutter_scope()
{
    ctx_->pop_right_gutter();
}

row_scope::~row_scope()
{
    if (open_) { ctx_->end_row(); }
}

hstack_scope::~hstack_scope()
{
    if (open_) { ctx_->end_hstack(); }
}

grid_scope::~grid_scope()
{
    if (open_) { ctx_->end_grid(); }
}

indent_scope::~indent_scope()
{
    ctx_->pop_indent();
}

disabled_scope::~disabled_scope()
{
    ctx_->end_disabled();
}

std::expected<context, font_error> context::create(const context_config& cfg)
{
    std::vector<font_config> fonts;
    fonts.reserve(1 + cfg.extra_fonts.size());
    fonts.push_back(cfg.font);
    fonts.insert(fonts.end(), cfg.extra_fonts.begin(), cfg.extra_fonts.end());

    const f32 scale = std::clamp(cfg.scale, 0.5f, 4.0f);
    std::expected<font_atlas, font_error> atlas = (!cfg.dynamic_glyphs && cfg.prebuilt != nullptr && cfg.prebuilt->scale() == scale && cfg.prebuilt->font_count() == fonts.size())
                                                      ? std::expected<font_atlas, font_error>{*cfg.prebuilt}
                                                      : font_atlas::build(fonts, cfg.max_atlas_size, scale, cfg.dynamic_glyphs);
    if (!atlas) {
        return std::unexpected{atlas.error()};
    }
    context ctx{std::move(*atlas), cfg.theme, cfg.limits, cfg.capacity};
    ctx.m_->scale_          = scale;
    ctx.m_->max_atlas_size_ = cfg.max_atlas_size;
    ctx.m_->dynamic_glyphs_ = cfg.dynamic_glyphs;
    ctx.m_->multi_viewport_ = cfg.multi_viewport;
    ctx.m_->diag_           = cfg.diagnostics;
    ctx.m_->strings_        = cfg.strings;
    ctx.m_->font_sources_.reserve(fonts.size());
    for (const font_config& f : fonts) {
        ctx.m_->font_sources_.push_back({std::string{f.face}, std::string{f.file}, f});
    }
    return ctx;
}

std::expected<void, font_error> context::set_scale(f32 scale)
{
    scale = std::clamp(scale, 0.5f, 4.0f);
    if (scale == m_->scale_) {
        return {};
    }
    return build_font_atlas(*this, scale);
}

std::expected<void, font_error> context::rebuild_font_atlas()
{
    return build_font_atlas(*this, m_->scale_);
}

static std::expected<void, font_error> build_font_atlas(context& ui, f32 scale)
{
    auto& m = context_access::of(ui);
    if (m.font_sources_.empty()) {
        return std::unexpected{font_error::no_fonts};
    }
    std::vector<font_config> configs;
    configs.reserve(m.font_sources_.size());
    for (const font_source& src : m.font_sources_) {
        font_config c = src.cfg;
        c.face = src.face; // (the views in the stored config may dangle after a move of the context)
        c.file = src.file;
        configs.push_back(c);
    }
    auto atlas = font_atlas::build(configs, m.max_atlas_size_, scale, m.dynamic_glyphs_);
    if (!atlas) {
        return std::unexpected{atlas.error()};
    }
    m.font_ = std::move(*atlas);
    m.scale_ = scale;
    ++m.font_generation_;
    return {};
}

context::context(font_atlas atlas, const strata::style& theme, draw_list_limits limits, const capacity_config& capacity)
    : m_{std::make_unique<impl>(std::move(atlas), theme, limits, capacity)}
{}

context::impl::impl(font_atlas atlas, const strata::style& theme, draw_list_limits limits, const capacity_config& capacity)
    : font_{std::move(atlas)}
    , dl_{limits}
    , style_{theme}
    , dock_(std::make_unique<internal::dock_state>())
{
    const u32 windows = std::clamp<u32>(capacity.windows, 1, max_windows);
    win_.windows_.resize(windows);
    win_.z_order_.resize(windows);
    win_.frame_windows_.resize(windows);
    tree_table_.tables_.resize(std::max<u32>(capacity.tables, 1));
    children_cards_.children_.resize(std::max<u32>(capacity.children, 1));
    children_cards_.cards_.resize(std::max<u32>(capacity.cards, 1));
}

context::context(context&&) noexcept = default;
context& context::operator=(context&&) noexcept = default;

// frame lifecycle ----------------------------------------------------------

context::~context()
{
    if (m_ == nullptr) {
        return; // (moved from)
    }
    wipe_edit_buffer(*this);
    detail::secure_wipe(m_->input_.typed_.data(), m_->input_.typed_.size());
}

void internal::wipe_edit_buffer(context& ui) noexcept
{
    auto& m = context_access::of(ui);
    // also clears the bytes beyond size() that an earlier, longer text left in the buffer
    m.edit_.edit_buf_.resize(m.edit_.edit_buf_.capacity());
    detail::secure_wipe(m.edit_.edit_buf_.data(), m.edit_.edit_buf_.size());
    m.edit_.edit_buf_.clear();
    m.edit_.edit_cursor_ = 0;
    m.edit_.edit_anchor_ = 0;
    m.edit_.edit_pref_x_ = -1.0f;
    m.edit_.ml_cache_key_ = 0;
    edit_history_clear(ui); // the undo history holds typed text as well
}

void context::begin_frame(input_state&& in)
{
    begin_frame(static_cast<const input_state&>(in));
    detail::secure_wipe(in.typed.data(), in.typed.size());
    in.typed_len = 0;
}

void context::begin_frame(const input_state& in)
{
    assert(m_->cur_ == nullptr && "begin_frame called inside a window");
    m_->frame_clock_ = now_ms();
    ++m_->frame_;
    m_->inspect_.begin_frame();
    if (m_->sem_.enabled) { m_->sem_.begin_frame(); }

    // undo overrides the previous frame forgot to pop
    pop_color(m_->style_stack_.color_depth());
    pop_var(m_->style_stack_.var_depth());

    // only the top is clamped (stalls must not fast-forward animations); a lower clamp would speed up ui time at
    // high frame rates
    m_->dt_      = std::clamp(in.delta_time, 1.0e-6f, 0.1f);
    // timers take the whole delta (a host sleeping to a deadline must find it reached); one hour caps nonsense
    m_->wall_dt_ = std::clamp(in.delta_time, 1.0e-6f, 3600.0f);
    m_->time_   += m_->wall_dt_;
    m_->caret_blink_  = std::max(in.caret_blink_time, 0.0f);
    m_->input_.wheel_lines_  = std::min(in.wheel_lines, 100.0f); // (<= 0 is "a screenful", see scroll_step)
    m_->double_click_ = std::clamp(static_cast<f64>(in.double_click_time), 0.05, 5.0);
    const f32 inv_scale = 1.0f / m_->scale_;
    // a minimized window reports a near-zero display size, but layout clamps downstream assume roughly window-sized
    // bounds (fixed lower bounds like 150 or title_h + 48) and would trip std::clamp's debug assertion. nothing is
    // visible while minimized, so flooring is free.
    m_->display_ = {std::max(in.display_size.x * inv_scale, 200.0f), std::max(in.display_size.y * inv_scale, 200.0f)};
    // smooth scrolling: notches add to the backlog and a share of it is applied per frame (all of it when small).
    // reversing direction drops the old backlog
    const auto smooth = [this](f32& pending, f32 fresh) noexcept {
        if (!m_->scroll_smoothing_ || m_->style_.reduce_motion) {
            pending = 0.0f;
            return fresh;
        }
        // a gesture's first frame follows an idle wait whose long dt would apply most of the notch at once (a visible
        // jump from rest): it eases in as if the previous frame was a normal one
        const f32 step = pending == 0.0f ? std::min(m_->dt_, 1.0f / 60.0f) : m_->dt_;
        pending = fresh * pending < 0.0f ? fresh : pending + fresh;
        f32 out = pending * (1.0f - std::exp(-18.0f * step));
        if (std::abs(pending - out) < 0.02f) { out = pending; }
        pending -= out;
        return out;
    };
    m_->input_.wheel_        = smooth(m_->input_.wheel_pending_, in.wheel);
    m_->input_.wheel_x_      = smooth(m_->input_.wheel_x_pending_, in.wheel_x);
    m_->input_.wheel_moving_ = m_->input_.wheel_pending_ != 0.0f || m_->input_.wheel_x_pending_ != 0.0f;
    m_->wheel_consumed_ = false;
    m_->wheel_x_consumed_ = false;
    m_->cursor_  = cursor_kind::arrow;

    const vec2 mouse_logical = in.mouse_pos * inv_scale;
    m_->input_.mouse_delta_ = m_->input_.have_mouse_ ? mouse_logical - m_->input_.mouse_ : vec2{};
    m_->input_.mouse_       = mouse_logical;
    m_->input_.have_mouse_  = true;

    const bool down = in.mouse_down[0];
    m_->input_.mouse_pressed_  = down && !m_->input_.mouse_down_;
    m_->input_.mouse_released_ = !down && m_->input_.mouse_down_;
    m_->input_.mouse_down_     = down;

    m_->input_.mouse_right_pressed_   = in.mouse_down[1] && !m_->input_.mouse_right_down_;
    m_->input_.mouse_right_released_  = !in.mouse_down[1] && m_->input_.mouse_right_down_;
    m_->input_.mouse_right_down_      = in.mouse_down[1];
    m_->input_.mouse_middle_pressed_  = in.mouse_down[2] && !m_->input_.mouse_middle_down_;
    m_->input_.mouse_middle_released_ = !in.mouse_down[2] && m_->input_.mouse_middle_down_;
    m_->input_.mouse_middle_down_     = in.mouse_down[2];
    m_->input_.mod_ctrl_  = in.ctrl;
    m_->input_.mod_shift_ = in.shift;
    m_->input_.mod_alt_   = in.alt;

    // a key_sequence's pending prefix is cleared one frame after a key failed to advance it, so every
    // sequence_pressed() call sharing that prefix sees the key before it is dropped. do not clear it inside
    // sequence_pressed: the first non-matching sequence would tear down a prefix a later one still matches
    if (m_->hotkey_.seq_pending_count_ > 0 && m_->input_.pressed_key_ != key::none && !m_->hotkey_.seq_pending_touched_) {
        m_->hotkey_.seq_pending_count_ = 0;
    }
    m_->hotkey_.seq_pending_touched_ = false;

    // key presses: this frame's join the queue, and the oldest one is this frame's press
    // (text fields and lists read this frame's presses directly: the editing keys, and Ctrl + A / C / V / X / Z / Y)
    const u32 key_count = std::min(in.key_count, max_key_events);
    m_->input_.key_count_ = 0;
    for (u32 i = 0; i < key_count; ++i) {
        const key_event& e = in.keys[i];
        if (e.k == key::none) { continue; }
        if (m_->input_.press_queued_ < m_->input_.press_queue_.size()) { m_->input_.press_queue_[m_->input_.press_queued_++] = e; }
        const bool editing = e.k == key::left || e.k == key::right || e.k == key::up || e.k == key::down || e.k == key::home ||
                             e.k == key::end || e.k == key::backspace || e.k == key::del || e.k == key::enter ||
                             e.k == key::escape || e.k == key::tab || e.k == key::page_up || e.k == key::page_down;
        const bool shortcut = e.ctrl && (e.k == key::a || e.k == key::c || e.k == key::v || e.k == key::x || e.k == key::z || e.k == key::y);
        if (editing || shortcut) { m_->input_.keys_[m_->input_.key_count_++] = e; }
    }
    if (m_->input_.press_queued_ > 0) {
        const key_event p = m_->input_.press_queue_[0];
        std::copy(m_->input_.press_queue_.begin() + 1, m_->input_.press_queue_.begin() + m_->input_.press_queued_, m_->input_.press_queue_.begin());
        --m_->input_.press_queued_;
        m_->input_.pressed_key_ = p.k;
        m_->input_.press_ctrl_  = p.ctrl;
        m_->input_.press_shift_ = p.shift;
        m_->input_.press_alt_   = p.alt;
    } else {
        m_->input_.pressed_key_ = key::none;
        m_->input_.press_ctrl_  = in.ctrl;
        m_->input_.press_shift_ = in.shift;
        m_->input_.press_alt_   = in.alt;
    }
    m_->input_.ime_text_    = in.ime;
    m_->input_.ime_len_     = std::min<u32>(in.ime_len, static_cast<u32>(in.ime.size()));
    m_->input_.ime_cursor_  = std::min(in.ime_cursor, m_->input_.ime_len_);
    m_->edit_.ime_want_    = false;
    m_->input_.typed_     = in.typed;
    m_->input_.typed_len_ = std::min(in.typed_len, max_typed_bytes);

    m_->anim_moved_   = m_->input_.wheel_moving_; // (a scroll still being let out asks for the next frame like an animation)
    m_->rich_.rich_clicked_.clear();
    m_->rich_.rich_hovered_.clear();

    m_->win_.hovered_window_prev_ = m_->win_.hovered_window_cur_;
    m_->win_.hovered_window_cur_  = 0;
    m_->hovered_docked_prev_ = m_->hovered_docked_cur_;
    m_->hovered_docked_cur_  = false;
    m_->win_.hovered_z_prev_      = m_->win_.hovered_z_;
    m_->win_.hovered_z_           = no_z;
    m_->win_.cur_z_               = no_z;
    const u32 prev_window_count   = m_->win_.frame_window_count_;
    m_->win_.frame_window_count_  = 0;
    m_->style_stack_.reset_font();
    m_->rich_.rich_depth_          = 0;
    m_->tree_table_.table_depth_         = 0;
    m_->tree_table_.table_               = {};

    m_->dock_->any_set     = false;
    for (dock_space& sp : m_->dock_->spaces) {
        sp.set    = false;
        sp.hidden = false;
    }
    m_->dock_->target_prev = m_->dock_->target_cur;
    m_->dock_->target_cur  = {};
    m_->dock_->drag_prev   = m_->dock_->drag_win;
    m_->dock_->drag_win    = 0;
    m_->dock_chrome_prev_ = m_->dock_chrome_cur_;
    m_->dock_chrome_cur_  = false;

    m_->focus_seen_    = false;
    m_->hotkey_.hotkey_seen_   = false;
    m_->children_cards_.child_depth_   = 0;
    m_->child_base_     = 0;
    m_->row_depth_      = 0;
    m_->row_base_       = 0;
    m_->grid_depth_     = 0;
    m_->grid_base_      = 0;
    m_->hstack_depth_   = 0;
    m_->last_row_       = {};
    m_->nest_depth_     = 0;
    m_->nest_overflow_  = 0;
    m_->children_cards_.card_depth_    = 0;
    m_->hover_key_prev_ = m_->hover_key_cur_;
    m_->hover_key_cur_  = 0;
    m_->last_item_hovered_ = false;
    m_->last_item_focused_ = false;
    m_->last_item_pressed_ = false;
    m_->last_item_double_  = false;
    m_->press_claimed_ = false;
    m_->edit_.submitted_     = false;

    m_->input_.keys_held_      = in.keys_held;
    m_->stats_cur_      = {};
    m_->disabled_depth_ = 0;
    m_->disabled_alpha_ = false;
    m_->disabled_count_ = 0;
    m_->accessory_.next_gutter_    = 0.0f;
    m_->accessory_.accessory_row_  = 0;
    m_->accessory_.row_anchor_     = 0;
    m_->last_item_arrow_     = false;
    m_->last_item_truncated_ = false;
    m_->engaged_prev_        = m_->engaged_cur_;
    m_->engaged_prev_count_  = m_->engaged_cur_count_;
    m_->engaged_cur_count_   = 0;
    m_->edit_item_           = 0;
    m_->edit_flags_          = {};
    m_->edit_muted_          = 0;
    m_->overlap_key_        = 0;
    m_->overlap_rect_       = {};
    m_->overlap_stolen_     = false;
    m_->overlap_taken_prev_ = m_->overlap_taken_cur_;
    m_->overlap_taken_cur_  = 0;
    m_->next_open_          = 0;
    m_->gutter_depth_       = 0;
    m_->gutter_base_        = 0;
    m_->indent_depth_       = 0;
    m_->indent_base_        = 0;
    m_->nav_.scope          = 0;
    m_->nav_.active         = false;
    m_->nav_.items.clear();
    m_->nav_.kbd_order.clear();
    if (m_->input_.mouse_pressed_) {
        m_->nav_.kbd_focus    = 0;
        m_->nav_.kbd_activate = 0;
    }
    if (m_->tree_bulk_ != 0 && m_->tree_bulk_frames_ > 0) {
        --m_->tree_bulk_frames_;
    }
    if (m_->tree_bulk_frames_ == 0) {
        m_->tree_bulk_      = 0;
        m_->tree_bulk_seed_ = 0;
    }

    for (internal::popup_level& p : m_->popup_.popups_) {
        p.open_prev   = p.open_cur;
        p.rect_prev   = p.rect_cur;
        p.anchor_prev = p.anchor_cur;
        p.open_cur    = false;
    }
    m_->popup_.popup_depth_    = 0;
    m_->popup_.popup_esc_used_ = false;
    m_->tooltip_open_          = false;
    m_->tooltip_hidden_        = false;
    m_->in_overlay_     = false;
    m_->swallow_press_  = m_->inspect_.swallow_prev && m_->input_.mouse_pressed_;

    // menus: a press outside every open menu closes them all (and only does that)
    m_->menu_.menu_hit_prev_ = false;
    bool menu_any  = false;
    for (menu_level& m : m_->menu_.menu_open_) {
        m.rect_prev = m.rect_cur;
        m.rect_cur  = {};
        m.seen      = false;
        if (m.key != 0) {
            menu_any       = true;
            m_->menu_.menu_hit_prev_ = m_->menu_.menu_hit_prev_ || m.rect_prev.contains(m_->input_.mouse_);
        }
    }
    m_->menu_.menu_depth_ = 0;
    if (menu_any && (m_->input_.mouse_pressed_ || m_->input_.mouse_right_pressed_) && !m_->menu_.menu_hit_prev_ && !m_->menu_.menu_open_[0].anchor.contains(m_->input_.mouse_)) {
        menu_close_all(*this);
        m_->menu_.menu_hit_prev_ = false;
        m_->swallow_press_ = true;
    }

    // popups: a press closes the levels above the highest one it lands in (a level's own opener counts as in it:
    // that widget toggles it itself). outside all of them it closes every one. either way the press only does that.
    // a press on an open menu (e.g. one opened from a popup) is the menu's.
    if (m_->input_.mouse_pressed_ && !m_->menu_.menu_hit_prev_ && m_->popup_.popup_any_prev()) {
        u32 keep = 0; // levels that stay open
        for (u32 i = 0; i < m_->popup_.popup_count_; ++i) {
            const internal::popup_level& p = m_->popup_.popups_[i];
            if (p.open_prev && (p.rect_prev.contains(m_->input_.mouse_) || p.anchor_prev.contains(m_->input_.mouse_))) { keep = i + 1; }
        }
        if (keep < m_->popup_.popup_count_) {
            m_->popup_.popup_close_from(keep);
            m_->swallow_press_ = true;
        }
    }
    m_->toast_.toast_hover_prev_ = m_->toast_.toast_hover_cur_;
    m_->toast_.toast_hover_cur_  = false;
    m_->modal_.modal_top_prev_   = m_->modal_.modal_count_ > 0 ? m_->modal_.modal_stack_[m_->modal_.modal_count_ - 1] : id{};
    m_->modal_.modal_depth_      = 0;

    // A pointer press jumping to a new position in one frame (touch/pen taps, synthetic clicks, or a press after
    // WM_MOUSELEAVE) must hit-test the prior frame's windows at the press position rather than the stale hover.
    if ((m_->input_.mouse_pressed_ || m_->input_.mouse_right_pressed_ || m_->input_.mouse_middle_pressed_) &&
        (m_->input_.mouse_delta_.x != 0.0f || m_->input_.mouse_delta_.y != 0.0f)) {
        id   hit_win    = 0;
        u32  hit_z      = no_z;
        bool hit_docked = false;
        for (u32 i = 0; i < prev_window_count; ++i) {
            const window_state* st = m_->win_.frame_windows_[i];
            if (st == nullptr || st->passive || st->hidden_now) { continue; }
            if (m_->modal_.modal_top_prev_ != 0 && st->key != m_->modal_.modal_top_prev_) { continue; }
            const rect bar = rect::from_size(st->last_bounds.min, {st->last_bounds.width(), st->title_h});
            const bool hit = st->click_through ? (st->title_h > 0.0f && bar.contains(m_->input_.mouse_))
                                               : st->last_bounds.contains(m_->input_.mouse_);
            if (hit && (hit_z == no_z || st->last_z > hit_z)) {
                hit_win    = st->key;
                hit_z      = st->last_z;
                hit_docked = st->docked_now;
            }
        }
        m_->win_.hovered_window_prev_ = hit_win;
        m_->win_.hovered_z_prev_      = hit_z;
        m_->hovered_docked_prev_      = hit_docked;
    }

    m_->ids_.begin_frame(); // id stack, duplicate-id tracking, this frame's collision report

    m_->dl_.begin(in.display_size, m_->font_, m_->scale_);

    m_->run_count_     = 0;
    m_->run_owner_     = run_base;
    m_->run_start_     = 0;
    m_->runs_overflow_ = false;

    m_->begin_frame_ms_ = now_ms() - m_->frame_clock_;
}

void context::end_frame()
{
    const f64 end_start = now_ms();
    // unbalanced begin / end: reported once per kind. the window is closed here (it would otherwise swallow the next
    // frame); begin_frame resets the other stacks, so only this frame's later widgets were placed wrong.
    const auto unbalanced = [&](u32 depth, const char* missing) {
        if (depth == 0) { return; }
#ifndef STRATA_NO_DIAGNOSTICS
        char buf[128];
        const int n = std::snprintf(buf, sizeof buf, "%s missing at end_frame (%u open)", missing, depth);
        diagnose(*this, diagnostic_kind::misuse, {buf, n > 0 ? std::min<std::size_t>(static_cast<std::size_t>(n), sizeof buf - 1) : 0},
                 hash_id(missing));
#else
        (void)missing;
#endif
    };
    unbalanced(m_->popup_.popup_depth_, STRATA_DIAG("end_popup()"));
    if (m_->tooltip_open_) {
        unbalanced(1, STRATA_DIAG("end_tooltip()"));
        end_tooltip();
    }
    unbalanced(m_->menu_.menu_depth_, STRATA_DIAG("end_menu() / end_popup_menu()"));
    unbalanced(m_->modal_.modal_depth_, STRATA_DIAG("end_modal()"));
    unbalanced(m_->children_cards_.child_depth_, STRATA_DIAG("end_child()"));
    unbalanced(m_->children_cards_.card_depth_, STRATA_DIAG("end_card()"));
    unbalanced(m_->tree_table_.table_depth_, STRATA_DIAG("end_table()"));
    unbalanced(m_->tree_table_.tree_depth_, STRATA_DIAG("tree_pop()"));
    unbalanced(m_->style_stack_.font_depth(), STRATA_DIAG("pop_font()"));
    unbalanced(m_->disabled_count_, STRATA_DIAG("end_disabled()"));
    unbalanced(m_->gutter_depth_, STRATA_DIAG("pop_right_gutter()"));
    unbalanced(m_->indent_depth_, STRATA_DIAG("pop_indent()"));
    unbalanced(m_->row_depth_, STRATA_DIAG("end_row()"));
    unbalanced(m_->grid_depth_, STRATA_DIAG("end_grid()"));
    unbalanced(m_->hstack_depth_, STRATA_DIAG("end_hstack()"));
    if (m_->cur_ != nullptr) {
        unbalanced(1, STRATA_DIAG("end_window()"));
        while (m_->cur_ != nullptr) { end_window(); } // (a nested window resumes its parent)
    }
    unbalanced(m_->ids_.depth(), STRATA_DIAG("pop_id()"));
    m_->tree_table_.tree_depth_ = 0;
    m_->popup_.popup_depth_     = 0;
    dock_end_frame(*this);
    toast_end_frame(*this);
#ifndef STRATA_NO_DIAGNOSTICS
    internal::diag_marks_draw(*this);
#endif
    // a menu level not built this frame closes along with everything above it
    for (u32 i = 0; i < max_menu_levels; ++i) {
        if (m_->menu_.menu_open_[i].key != 0 && !m_->menu_.menu_open_[i].seen) {
            menu_close_from(*this, i);
            break;
        }
    }
    if (m_->menu_.menu_close_all_) {
        menu_close_all(*this);
        m_->menu_.menu_close_all_ = false;
    }
    apply_layer_order(*this);
    // (the popup layers' first command stays the first of them: it is where a host splits the frame)
    if (m_->viewports_.empty()) {
        m_->dl_.merge_commands(m_->menu_.detach_overlay_ ? &m_->menu_.overlay_first_ : nullptr);
    }

    if (!m_->input_.mouse_down_) {
        m_->active_       = 0; // a widget that vanished mid-drag must not stay active forever
        m_->dnd_.dd_active_    = false;
        m_->dnd_.dd_candidate_ = 0;
        m_->dnd_.dd_cancelled_ = false;
    }
    // an unclaimed press drops keyboard focus; so does a field that was not drawn
    if ((m_->input_.mouse_pressed_ && !m_->press_claimed_) || (m_->focus_id_ != 0 && !m_->focus_seen_)) {
        m_->focus_id_ = 0;
    }
    if (m_->focus_id_ == 0 && !m_->edit_.edit_buf_.empty()) {
        wipe_edit_buffer(*this);
    }

    // Tab / Shift+Tab keyboard focus cycling across interactive widgets in the focused window
    if (m_->nav_.kbd_enabled && m_->focus_id_ == 0 && m_->hotkey_.hotkey_capture_ == 0 &&
        !m_->popup_.popup_any_prev() && m_->menu_.menu_open_[0].key == 0 && m_->nav_.scope == 0 && !m_->nav_.kbd_order.empty()) {
        if (m_->nav_.kbd_window != m_->win_.focused_window_) {
            m_->nav_.kbd_window   = m_->win_.focused_window_;
            m_->nav_.kbd_focus    = 0;
            m_->nav_.kbd_activate = 0;
        }
        const auto& order = m_->nav_.kbd_order;
        for (u32 k = 0; k < m_->input_.key_count_; ++k) {
            const key_event& ev = m_->input_.keys_[k];
            if (ev.ctrl || ev.alt) { continue; }
            if (ev.k == key::tab) {
                const auto it = std::find(order.begin(), order.end(), m_->nav_.kbd_focus);
                if (it == order.end()) {
                    m_->nav_.kbd_focus = ev.shift ? order.back() : order.front();
                } else {
                    const std::size_t idx = static_cast<std::size_t>(it - order.begin());
                    const std::size_t nxt = ev.shift ? (idx == 0 ? order.size() - 1 : idx - 1) : (idx + 1) % order.size();
                    m_->nav_.kbd_focus = order[nxt];
                }
            } else if ((ev.k == key::space || ev.k == key::enter) && m_->nav_.kbd_focus != 0) {
                m_->nav_.kbd_activate = m_->nav_.kbd_focus;
            } else if (ev.k == key::escape && m_->nav_.kbd_focus != 0) {
                m_->nav_.kbd_focus    = 0;
                m_->nav_.kbd_activate = 0;
            }
        }
        // Space is dispatched via pressed_key_ rather than the editing-key array
        if (m_->nav_.kbd_focus != 0 && m_->input_.pressed_key_ == key::space &&
            !m_->input_.press_ctrl_ && !m_->input_.press_alt_) {
            m_->nav_.kbd_activate = m_->nav_.kbd_focus;
        }
        if (m_->nav_.kbd_focus != 0 && std::find(order.begin(), order.end(), m_->nav_.kbd_focus) == order.end()) {
            m_->nav_.kbd_focus = 0;
        }
    }
    detail::secure_wipe(m_->input_.typed_.data(), m_->input_.typed_.size());
    m_->input_.typed_len_ = 0;
    // a popup level not drawn this frame closes along with everything above it
    for (u32 i = 0; i < m_->popup_.popup_count_; ++i) {
        if (!m_->popup_.popups_[i].open_cur) {
            m_->popup_.popup_close_from(i);
            break;
        }
    }
    if (m_->hotkey_.hotkey_capture_ != 0 && !m_->hotkey_.hotkey_seen_) {
        m_->hotkey_.hotkey_capture_ = 0;
    }
    m_->hover_time_ = (m_->hover_key_cur_ != 0 && m_->hover_key_cur_ == m_->hover_key_prev_) ? m_->hover_time_ + m_->wall_dt_ : 0.0f;

    m_->anim_.maybe_compact(m_->frame_);

    const draw_data dd = m_->dl_.data();

    // changed? the ui is rebuilt every frame, so only a hash can tell: xxh64 over the four packed, trivially copyable
    // arrays, each seeded with the previous hash. any visible difference changes it.
    u64 hash = 0;
    hash = internal::hash_bytes(dd.vertices.data(), dd.vertices.size_bytes(), hash);
    hash = internal::hash_bytes(dd.indices.data(), dd.indices.size_bytes(), hash);
    hash = internal::hash_bytes(dd.commands.data(), dd.commands.size_bytes(), hash);
    hash = internal::hash_bytes(dd.shapes.data(), dd.shapes.size_bytes(), hash);
    hash = internal::hash_bytes(&dd.display_size, sizeof(dd.display_size), hash);
    hash = internal::hash_bytes(&m_->style_.text_contrast, sizeof(m_->style_.text_contrast), hash); // (the shader applies it)
    if (hash == 0) { hash = 1; } // 0 is reserved for "no previous frame" (invalidate)
    // atlas growth mid-frame rescales UVs; force another frame so earlier quads pick up the new coordinates
    if (m_->font_.resized()) {
        m_->frame_unchanged_ = false;
        m_->geometry_hash_   = 0;
    } else {
        m_->frame_unchanged_ = m_->geometry_hash_ != 0 && m_->geometry_hash_ == hash;
        m_->geometry_hash_   = hash;
    }

    // will a later frame differ untouched? animations short of their target, plus the clock-driven cases the values
    // cannot show: toasts expiring / fading and the tooltip delay. without them an idling host would freeze toasts
    // and never show tooltips.
    const bool tooltip_pending = m_->hover_key_cur_ != 0 && m_->hover_time_ < m_->style_.tooltip_delay_s;
    // toasts: sliding, fading or with a moving bar (countdown, busy) change every frame; sticky or hover-paused ones
    // do not
    bool toast_moving = false;
    for (const toast_entry& t : m_->toast_.toasts_) {
        toast_moving = toast_moving || t.dismissed || t.anim < 1.0f || t.progress == toast_busy || (!t.sticky && !t.paused);
    }
    m_->anim_settling_ = m_->anim_moved_ || toast_moving || tooltip_pending;

    // how long a sleeping host may wait: nothing below changes the picture before its deadline
    f64 wake = no_deadline;
    // (one queued key press is handed out per frame: the rest need frames of their own without waiting for more input)
    if (!m_->frame_unchanged_ || m_->anim_moved_ || toast_moving || m_->input_.press_queued_ > 0) {
        wake = 0.0;
    } else {
        if (tooltip_pending) { wake = std::min(wake, static_cast<f64>(m_->style_.tooltip_delay_s - m_->hover_time_)); }
        if (m_->focus_id_ != 0 && m_->caret_blink_ > 0.0f) { // the next flip of the caret
            const f64 period = 2.0 * m_->caret_blink_;
            const f64 phase  = std::fmod(m_->time_ - m_->edit_.caret_time_, period);
            wake = std::min(wake, phase < m_->caret_blink_ ? m_->caret_blink_ - phase : period - phase);
        }
        if (m_->hotkey_.hotkey_capture_ != 0 && m_->hotkey_.seq_edit_count_ > 0) { wake = std::min(wake, m_->hotkey_.seq_edit_deadline_ - m_->time_); }
        // land just past a deadline, not a hair before it
        if (wake != no_deadline) { wake = std::max(wake, 0.0) + 0.001; }
    }
    m_->next_wake_ = wake;

    m_->stats_cur_.vertices         = static_cast<u32>(dd.vertices.size());
    m_->stats_cur_.indices          = static_cast<u32>(dd.indices.size());
    m_->stats_cur_.draw_calls       = static_cast<u32>(dd.commands.size());
    m_->stats_cur_.anim_slots_used  = m_->anim_.used();
    m_->stats_cur_.anim_slots_total = m_->anim_.capacity();
    m_->stats_cur_.draw_overflow    = m_->dl_.overflowed() ? 1u : 0u;
    m_->stats_cur_.clip_overflows   = m_->dl_.clip_stack_overflows();
    m_->stats_cur_.alpha_overflows  = m_->dl_.alpha_stack_overflows();
    if (m_->stats_cur_.draw_overflow != 0) {
        diagnose(*this, diagnostic_kind::draw_overflow, STRATA_DIAG("the draw list ran out of room: geometry was dropped (raise context_config::limits)"), 1);
    }
    if (m_->stats_cur_.clip_overflows != 0 || m_->stats_cur_.alpha_overflows != 0) {
        diagnose(*this, diagnostic_kind::draw_overflow, STRATA_DIAG("clip / alpha nesting deeper than the draw list holds: inner levels were not clipped / faded"), 2);
    }
    m_->stats_cur_.unchanged        = m_->frame_unchanged_;
    m_->stats_cur_.animating        = m_->anim_settling_;
    m_->stats_cur_.begin_frame_ms   = m_->begin_frame_ms_;
    m_->stats_cur_.end_frame_ms     = now_ms() - end_start;
    m_->stats_prev_                 = m_->stats_cur_;
}

// state --------------------------------------------------------------------

// animation state: m_->anim_ is an open-addressing table keyed by widget id (src/core/animation.hpp). slots
// untouched for a couple of frames are stale and reusable; a full table grows, dropping stale ones.

anim_slot* internal::anim_find(context& ui, id key) noexcept
{
    auto& m = context_access::of(ui);
    return m.anim_.find(key);
}

press_anim internal::button_anim(context& ui, id key, const interaction& in) noexcept
{
    auto& m = context_access::of(ui);
    anim_slot* a = anim_find(ui, key);
    if (a == nullptr) {
        if (!in.hovered && !in.held) {
            return {}; // idle and untracked: costs nothing
        }
        a = &anim_for(ui, key);
    }
    a->hover  = approach(ui, a->hover, in.hovered ? 1.0f : 0.0f);
    a->active = approach(ui, a->active, in.held ? 1.0f : 0.0f);

    const press_anim out{a->hover, a->active};
    // back to rest: let the slot go stale so the table doesn't fill up with idle buttons
    a->last_frame = (out.hover == 0.0f && out.active == 0.0f && !in.hovered && !in.held) ? 0 : m.frame_;
    return out;
}

anim_slot& internal::anim_for(context& ui, id key) noexcept
{
    auto& m = context_access::of(ui);
    return m.anim_.for_key(key, m.frame_);
}

f32 internal::approach(const context& ui, f32 current, f32 target, f32 speed) noexcept
{
    auto& m = context_access::of(ui);
    if (m.style_.reduce_motion) { return target; }
    const f32 k = 1.0f - std::exp(-(speed > 0.0f ? speed : m.style_.anim_speed) * m.dt_);
    const f32 v = current + (target - current) * k;
    if (std::abs(target - v) < 0.002f) {
        return target; // close enough: snap, so a settled animation stops producing new geometry
    }
    m.anim_moved_ = true; // still moving (see animations_settling)
    return v;
}

f32 context::animate(std::string_view key, f32 target, f32 speed)
{
    anim_slot& a = anim_for(*this, widget_id(*this, key));
    if (!a.custom_init) {
        a.custom      = target;
        a.custom_vel  = 0.0f;
        a.custom_init = true;
    } else {
        a.custom = approach(*this, a.custom, target, speed);
    }
    return a.custom;
}

static bool step_spring_scalar(f32& pos, f32& vel, f32 target, context::spring_params params, f32 dt) noexcept
{
    const f32 x0 = pos - target;
    const f32 v0 = vel;
    if (std::abs(x0) < 0.001f && std::abs(v0) < 0.01f) {
        pos = target;
        vel = 0.0f;
        return false;
    }

    const f32 k     = std::max(params.stiffness, 1.0e-2f);
    const f32 c     = std::max(params.damping, 0.0f);
    const f32 omega = std::sqrt(k);
    const f32 zeta  = c / (2.0f * omega);

    f32 x = 0.0f;
    f32 v = 0.0f;
    if (zeta < 1.0f - 1.0e-4f) {
        const f32 wd = omega * std::sqrt(1.0f - zeta * zeta);
        const f32 e  = std::exp(-zeta * omega * dt);
        const f32 A  = x0;
        const f32 B  = (v0 + zeta * omega * x0) / wd;
        const f32 cs = std::cos(wd * dt);
        const f32 sn = std::sin(wd * dt);
        x = e * (A * cs + B * sn);
        v = e * ((B * wd - A * zeta * omega) * cs - (A * wd + B * zeta * omega) * sn);
    } else if (zeta > 1.0f + 1.0e-4f) {
        const f32 g  = omega * std::sqrt(zeta * zeta - 1.0f);
        const f32 r1 = -omega * zeta + g;
        const f32 r2 = -omega * zeta - g;
        const f32 c1 = (v0 - r2 * x0) / (2.0f * g);
        const f32 c2 = x0 - c1;
        const f32 e1 = std::exp(r1 * dt);
        const f32 e2 = std::exp(r2 * dt);
        x = c1 * e1 + c2 * e2;
        v = c1 * r1 * e1 + c2 * r2 * e2;
    } else {
        const f32 e = std::exp(-omega * dt);
        const f32 A = x0;
        const f32 B = v0 + omega * x0;
        x = e * (A + B * dt);
        v = e * (B - omega * (A + B * dt));
    }

    if (std::abs(x) < 0.001f && std::abs(v) < 0.01f) {
        pos = target;
        vel = 0.0f;
        return false;
    }
    pos = target + x;
    vel = v;
    return true;
}

f32 context::animate_spring(std::string_view key, f32 target, spring_params params)
{
    anim_slot& a = anim_for(*this, widget_id(*this, key));
    if (!a.custom_init || m_->style_.reduce_motion) {
        a.custom      = target;
        a.custom_vel  = 0.0f;
        a.custom_init = true;
        return a.custom;
    }
    if (step_spring_scalar(a.custom, a.custom_vel, target, params, m_->dt_)) {
        m_->anim_moved_ = true;
    }
    return a.custom;
}

rect context::animate_rect(std::string_view key, const rect& target, spring_params params)
{
    rect_anim_slot& s = m_->anim_.rect_for_key(widget_id(*this, key), m_->frame_);
    const f32 dst[4]  = {target.min.x, target.min.y, target.max.x, target.max.y};
    if (!s.init || m_->style_.reduce_motion) {
        for (int i = 0; i < 4; ++i) { s.val[i] = dst[i]; s.vel[i] = 0.0f; }
        s.init = true;
        return target;
    }
    bool moved = false;
    for (int i = 0; i < 4; ++i) {
        if (step_spring_scalar(s.val[i], s.vel[i], dst[i], params, m_->dt_)) { moved = true; }
    }
    if (moved) { m_->anim_moved_ = true; }
    return {{s.val[0], s.val[1]}, {s.val[2], s.val[3]}};
}

static f32 scroll_step(const context& ui, f32 unit, f32 page) noexcept
{
    auto& m = context_access::of(ui);
    const f32 lines = m.input_.wheel_lines_;
    const f32 step  = lines > 0.0f ? lines * unit : (page > 0.0f ? page * 0.9f : unit * 10.0f);
    return step * std::max(m.style_.scroll_speed, 0.0f);
}

f32 internal::wheel_scroll(const context& ui, f32 unit, f32 page) noexcept { return context_access::of(ui).input_.wheel_ * scroll_step(ui, unit, page); }
f32 internal::wheel_scroll_x(const context& ui, f32 unit, f32 page) noexcept { return context_access::of(ui).input_.wheel_x_ * scroll_step(ui, unit, page); }

void internal::report_limit(context& ui, const char* what, u32 capacity) noexcept
{
    auto& m = context_access::of(ui);
    ++m.stats_cur_.limits_hit;
#ifndef STRATA_NO_DIAGNOSTICS
    char buf[192];
    const int n = std::snprintf(buf, sizeof buf, "limit reached: %s (capacity %u) - what does not fit is dropped", what, capacity);
    diagnose(ui, diagnostic_kind::limit, {buf, n > 0 ? std::min<std::size_t>(static_cast<std::size_t>(n), sizeof buf - 1) : 0},
             static_cast<u64>(hash_id(what)) ^ capacity);
#else
    (void)what; (void)capacity;
#endif
}

static void diagnose(context& ui, diagnostic_kind kind, std::string_view message, u64 once_key, const rect& box) noexcept
{
#ifdef STRATA_NO_DIAGNOSTICS
    (void)ui; (void)kind; (void)message; (void)once_key; (void)box;
#else
    auto& m = context_access::of(ui);
    if (m.diag_.report == nullptr) { // no hook: marked on screen for as long as it keeps happening, see diag_marks_draw
        m.diag_marks_.add(message, box);
        return;
    }
    const u64 key = once_key ^ (static_cast<u64>(kind) << 56);
    if (std::ranges::find(m.diag_seen_, key) != m.diag_seen_.end()) {
        return;
    }
    if (m.diag_seen_.size() < 256) { // (past that, a program has bigger problems than a repeated line)
        m.diag_seen_.push_back(key);
    }
    m.diag_.report(m.diag_.user, diagnostic{kind, message});
#endif
}

void internal::track_edit(context& ui, id session, bool changed, bool engaged) noexcept
{
    auto& m = context_access::of(ui);
    if (m.edit_muted_ > 0) {
        return;
    }
    const bool was = std::find(m.engaged_prev_.begin(), m.engaged_prev_.begin() + m.engaged_prev_count_, session) !=
                     m.engaged_prev_.begin() + m.engaged_prev_count_;
    if (engaged && m.engaged_cur_count_ < m.engaged_cur_.size()) {
        m.engaged_cur_[m.engaged_cur_count_++] = session;
    }
    edit_flags f;
    f.active      = engaged;
    f.activated   = engaged && !was;
    f.deactivated = !engaged && was;
    f.edited      = changed;
    edit_session* open = nullptr;
    for (edit_session& s : m.edit_sessions_) {
        if (s.key == session) { open = &s; }
    }
    if (f.activated) { // a session starts (a stale one with this key starts over)
        if (open == nullptr) {
            open = &m.edit_sessions_[0];
            for (edit_session& s : m.edit_sessions_) {
                if (s.key == 0) { open = &s; break; }
            }
        }
        *open = {session, false};
    }
    if (open != nullptr && (engaged || was)) { open->changed = open->changed || changed; }
    // over: a session that changed something, or a sessionless change (started and ended at once)
    f.after_edit = !engaged && (open != nullptr && was ? open->changed : changed);
    if (!engaged && open != nullptr) { *open = {}; }
    m.edit_flags_ = f;
    m.edit_item_  = m.last_item_key_;
}

void context::push_id(std::string_view s) noexcept
{
    if (!m_->ids_.push(s)) {
        report_limit(*this, STRATA_DIAG("push_id nesting (max_id_depth): ids will collide"), max_id_depth);
    }
}

void context::push_id(const void* p) noexcept
{
    push_id(static_cast<u64>(reinterpret_cast<std::uintptr_t>(p)));
}

void context::push_id(u64 value) noexcept
{
    if (!m_->ids_.push(value)) {
        report_limit(*this, STRATA_DIAG("push_id nesting (max_id_depth): ids will collide"), max_id_depth);
    }
}

void context::pop_id() noexcept
{
    m_->ids_.pop();
}

void context::push_font(font_id f) noexcept
{
    if (f < m_->font_.font_count() && !m_->style_stack_.push_font(f)) {
        report_limit(*this, STRATA_DIAG("push_font nesting (max_font_depth)"), max_font_depth);
    }
}

void context::pop_font() noexcept
{
    m_->style_stack_.pop_font();
}

// layers: window stacking and popups ---------------------------------------------

// closes the current run of draw commands (if it produced any) and starts a new one
void internal::switch_run(context& ui, u32 owner) noexcept
{
    auto& m = context_access::of(ui);
    m.dl_.break_command();
    const u32 now = m.dl_.command_count();
    if (now > m.run_start_) {
        if (m.run_count_ < max_runs) {
            m.runs_[m.run_count_++] = {m.run_start_, now - m.run_start_, m.run_owner_};
        } else {
            m.runs_overflow_ = true;
            report_limit(ui, STRATA_DIAG("draw runs per frame (max_runs): windows will not stack correctly"), max_runs);
        }
    }
    m.run_owner_ = owner;
    m.run_start_ = now;
}

// draw order: outside-window drawing, then windows by stacking order (runs in emission order), then popups.
static void apply_layer_order(context& ui)
{
    auto& m = context_access::of(ui);
    switch_run(ui, run_base);

    const u32 n = m.win_.frame_window_count_;
    m.win_.focused_window_ = 0;

    std::array<u32, max_windows> order{};
    for (u32 i = 0; i < n; ++i) { order[i] = i; }
    // docked windows are part of the background, then the floating ones, the menu bar, and the modals last
    const auto rank = [](const window_state& w) -> u32 {
        if (w.modal_level != 0) { return 3 + w.modal_level; }
        if (w.menubar)          { return 2; }
        return w.docked_now && w.dock_owner == 0 ? 0u : 1u;
    };
    // a window docked in a floating dock stacks with that dock, right above it
    const auto stack_z = [&ui](const window_state& w) -> u32 {
        const u32 z = z_index(ui, w.docked_now && w.dock_owner != 0 ? w.dock_owner : w.key);
        return z == no_z ? 0u : z;
    };
    std::sort(order.begin(), order.begin() + n, [&](u32 a, u32 b) {
        const window_state& wa = *m.win_.frame_windows_[a];
        const window_state& wb = *m.win_.frame_windows_[b];
        if (rank(wa) != rank(wb)) { return rank(wa) < rank(wb); }
        if (stack_z(wa) != stack_z(wb)) { return stack_z(wa) < stack_z(wb); }
        return (wa.dock_owner != 0 && wa.docked_now ? 1 : 0) < (wb.dock_owner != 0 && wb.docked_now ? 1 : 0);
    });
    for (u32 i = n; i-- > 0;) { // topmost window; the menu bar does not take focus from windows below
        if (!m.win_.frame_windows_[order[i]]->menubar && !m.win_.frame_windows_[order[i]]->passive) {
            m.win_.focused_window_ = m.win_.frame_windows_[order[i]]->key;
            break;
        }
    }
    m.menu_.overlay_first_ = ~0u; // (no layering this frame: nothing to detach)
    m.main_cmd_count_      = ~0u;
    m.viewports_.clear();
    if (m.runs_overflow_ || m.run_count_ == 0) {
        return;
    }

    std::array<draw_list::command_range, max_runs> ranges;
    u32 count  = 0;
    u32 placed = 0; // commands in the ranges so far
    const auto add_owner = [&](u32 owner) {
        for (u32 i = 0; i < m.run_count_; ++i) {
            if (m.runs_[i].owner == owner) {
                ranges[count++] = {m.runs_[i].first, m.runs_[i].count};
                placed += m.runs_[i].count;
            }
        }
    };
    add_owner(run_base);
    u32 backdrops_done = 0;
    for (u32 i = 0; i < n; ++i) {
        const window_state* ws = m.win_.frame_windows_[order[i]];
        if (m.multi_viewport_ && ws->detached_now) { continue; }
        const u32 level = ws->modal_level;
        while (level > backdrops_done) { // the dimmed area goes right below the first window of its level
            ++backdrops_done;
            add_owner(run_backdrop + backdrops_done - 1);
        }
        add_owner(order[i]);
    }
    // detached: the popup layers go last, so the commands from `overlay_first` on can be drawn somewhere else
    // (what stays below them: foreground drawing such as toasts, which a popup window then covers where they meet)
    if (m.menu_.detach_overlay_) { add_owner(run_foreground); }
    m.menu_.overlay_first_ = placed;
    add_owner(run_overlay);
    for (u32 level = 1; level < popup_stack::max_popup_levels; ++level) { // nested popups, each above its parent
        add_owner(popup_stack::popup_run(level));
    }
    if (!m.menu_.detach_overlay_) { add_owner(run_foreground); }

    m.main_cmd_count_ = placed;
    if (m.multi_viewport_) {
        for (u32 i = 0; i < n; ++i) {
            const window_state* ws = m.win_.frame_windows_[order[i]];
            if (!ws->detached_now) { continue; }
            const u32 first = placed;
            add_owner(order[i]);
            const u32 cnt = placed - first;
            if (cnt > 0) {
                m.viewports_.push_back(viewport_desc{
                    .window_id = ws->key,
                    .title     = std::string_view{ws->title.data(), ws->title_len},
                    .bounds    = ws->last_bounds,
                    .cmd_first = first,
                    .cmd_count = cnt,
                    .focused   = ws->key == m.win_.focused_window_,
                });
            }
        }
    }

    // nothing to do when the emission order already is the draw order
    u32  cursor   = 0;
    bool identity = true;
    for (u32 i = 0; i < count; ++i) {
        identity = identity && ranges[i].first == cursor;
        cursor  += ranges[i].count;
    }
    if (!identity) {
        m.dl_.reorder_commands({ranges.data(), count});
    }
}

// style overrides ----------------------------------------------------------

static color& color_ref(context& ui, style_color which) noexcept
{
    auto& m = context_access::of(ui);
    switch (which) {
    case style_color::window_bg:     return m.style_.window_bg;
    case style_color::title_bg:      return m.style_.title_bg;
    case style_color::border:        return m.style_.border;
    case style_color::widget_bg:     return m.style_.widget_bg;
    case style_color::widget_hover:  return m.style_.widget_hover;
    case style_color::widget_active: return m.style_.widget_active;
    case style_color::widget_border: return m.style_.widget_border;
    case style_color::accent:        return m.style_.accent;
    case style_color::accent_hover:  return m.style_.accent_hover;
    case style_color::text:          return m.style_.text;
    case style_color::text_dim:      return m.style_.text_dim;
    case style_color::shadow:        return m.style_.shadow;
    case style_color::modal_dim:     return m.style_.modal_dim;
    case style_color::success:       return m.style_.success;
    case style_color::warning:       return m.style_.warning;
    case style_color::error:         return m.style_.error;
    default:                         return m.style_.text;
    }
}

static f32& var_ref(context& ui, style_var which) noexcept
{
    auto& m = context_access::of(ui);
    switch (which) {
    case style_var::padding:         return m.style_.padding;
    case style_var::item_spacing:    return m.style_.item_spacing;
    case style_var::rounding:        return m.style_.rounding;
    case style_var::border_width:    return m.style_.border_width;
    case style_var::shadow_blur:     return m.style_.shadow_blur;
    case style_var::gradient:        return m.style_.gradient;
    case style_var::anim_speed:      return m.style_.anim_speed;
    case style_var::frame_padding_x: return m.style_.frame_padding.x;
    case style_var::frame_padding_y: return m.style_.frame_padding.y;
    case style_var::blur_radius:     return m.style_.blur_radius;
    case style_var::acrylic_alpha:   return m.style_.acrylic_alpha;
    case style_var::acrylic_noise:   return m.style_.acrylic_noise;
    case style_var::acrylic_saturation: return m.style_.acrylic_saturation;
    case style_var::acrylic_brightness: return m.style_.acrylic_brightness;
    case style_var::popup_acrylic:   return m.style_.popup_acrylic;
    case style_var::tooltip_delay:   return m.style_.tooltip_delay_s;
    case style_var::text_contrast:   return m.style_.text_contrast;
    case style_var::scroll_speed:    return m.style_.scroll_speed;
    default:                         return m.style_.rounding;
    }
}

void context::push_color(style_color which, color c) noexcept
{
    color& slot = color_ref(*this, which);
    if (!m_->style_stack_.push_color(which, slot)) {
        report_limit(*this, STRATA_DIAG("push_color nesting (max_overrides)"), max_overrides);
        return;
    }
    slot = c;
}

void context::pop_color(u32 count) noexcept
{
    style_stack::saved_color s;
    while (count-- > 0 && m_->style_stack_.pop_color(s)) {
        color_ref(*this, s.which) = s.previous;
    }
}

void context::push_var(style_var which, f32 value) noexcept
{
    f32& slot = var_ref(*this, which);
    if (!m_->style_stack_.push_var(which, slot)) {
        report_limit(*this, STRATA_DIAG("push_var nesting (max_overrides)"), max_overrides);
        return;
    }
    slot = value;
}

void context::pop_var(u32 count) noexcept
{
    style_stack::saved_var s;
    while (count-- > 0 && m_->style_stack_.pop_var(s)) {
        var_ref(*this, s.which) = s.previous;
    }
}

style_scope context::style_overrides(std::initializer_list<style_override> list) noexcept
{
    u32 colors = 0;
    u32 vars   = 0;
    for (const style_override& o : list) {
        if (o.is_color) {
            const u32 before = m_->style_stack_.color_depth();
            push_color(static_cast<style_color>(o.which), o.c);
            colors += m_->style_stack_.color_depth() - before;
        } else {
            const u32 before = m_->style_stack_.var_depth();
            push_var(static_cast<style_var>(o.which), o.v);
            vars += m_->style_stack_.var_depth() - before;
        }
    }
    return {*this, colors, vars};
}

shape_style internal::widget_shape(const context& ui, color base, f32 radius) noexcept
{
    auto& m = context_access::of(ui);
    shape_style s;
    s.radius          = m.style_.corner_radii(radius);
    s.corner_style    = m.style_.corner_styles();
    s.fill_top        = lighten(base, m.style_.gradient);
    s.fill_bottom     = darken(base, m.style_.gradient * 0.6f);
    s.border          = m.style_.widget_border;
    s.border_width    = m.style_.border_width;
    s.gaussian_shadow = m.style_.gaussian_shadow;
    return s;
}

// layout & input -----------------------------------------------------------

rect internal::layout_place(context& ui, vec2 size) noexcept
{
    auto& m = context_access::of(ui);
    layout_state& l = m.layout_;
    const bool first_item = l.first;

    if (l.in_hstack && m.hstack_depth_ > 0) {
        auto& hs     = m.hstack_stack_[m.hstack_depth_ - 1];
        const u8 idx = hs.cur_index;
        if (idx < hs.widths.size()) {
            hs.widths[idx] = size.x;
            ++hs.cur_index;
        }
        const f32 x   = (idx == 0) ? hs.start_x : (hs.cursor_x + hs.dyn_gap);
        hs.cursor_x   = x + size.x;
        hs.measured_h = std::max(hs.measured_h, size.y);
        l.first       = false;
        l.same_line   = false;
        l.next_halign = 0;
        l.cursor_x    = hs.cursor_x;
        l.line_top    = hs.top;
        l.line_h      = hs.measured_h;
        l.bottom      = hs.top + hs.measured_h;
        l.right       = first_item ? hs.cursor_x : std::max(l.right, hs.cursor_x);

        f32 dy          = 0.0f;
        const f32 ref_h = hs.seeded_h > 0.0f ? std::max(hs.seeded_h, hs.measured_h) : hs.measured_h;
        if (size.y > 0.0f && ref_h > size.y) {
            if (hs.align_y == valign::center)      { dy = std::floor((ref_h - size.y) * 0.5f); }
            else if (hs.align_y == valign::bottom) { dy = std::floor(ref_h - size.y); }
        }
        return rect::from_size({std::round(x), hs.top + dy}, size);
    }

    vec2 pos;
    f32  target_h; // the height to center this item against: siblings already placed on this line, or (for a
                    // line's first item) a caller-supplied expectation such as a table row's known height. Purely
                    // cosmetic: it nudges where the item is *drawn*, never how much room the line is deemed to take.
    if (l.flex_wrap && !l.first && !l.flex_first) {
        const f32 next_x = l.cursor_x + l.flex_gap_x;
        if (next_x + size.x <= l.flex_right + 0.5f) {
            pos      = {next_x, l.line_top};
            target_h = l.line_h;
            l.line_h = std::max(l.line_h, size.y);
        } else {
            pos        = {l.origin.x, l.line_top + l.line_h + l.flex_gap_y};
            l.line_top = pos.y;
            target_h   = l.line_h_seed;
            l.line_h   = size.y;
            if (size.y > 0.0f) { l.line_h_seed = 0.0f; }
        }
    } else if (l.same_line && !l.first) {
        pos      = {l.cursor_x + m.style_.item_spacing, l.line_top};
        target_h = l.line_h;
        l.line_h = std::max(l.line_h, size.y);
    } else {
        f32 item_x = l.origin.x;
        if (l.next_halign == static_cast<u8>(halign::center)) {
            item_x = l.origin.x + std::max(0.0f, std::floor((l.width - size.x) * 0.5f));
        } else if (l.next_halign == static_cast<u8>(halign::right)) {
            item_x = l.origin.x + std::max(0.0f, std::floor(l.width - size.x));
        }
        pos        = {item_x, l.first ? l.origin.y : l.line_top + l.line_h + m.style_.item_spacing};
        l.line_top = pos.y;
        target_h   = l.line_h_seed;
        l.line_h   = size.y; // the line's real height starts at this item's own; a seed only ever centers, it
                              // never inflates this past what the line actually contains
        // a zero-height item is a structural placeholder (begin_table's start marker, say), not visible content:
        // it takes no centering itself, and leaves the seed for whatever real content follows it on this line
        if (size.y > 0.0f) { l.line_h_seed = 0.0f; }
    }
    l.first       = false;
    l.flex_first  = false;
    l.same_line   = false;
    l.next_halign = 0;
    l.cursor_x    = pos.x + size.x;
    // the first item starts the extent: a layout scrolled above the screen has only negative positions, and a
    // `bottom` starting at 0 would inflate the content height. Uses the un-centered position: a short item next
    // to a tall one must not be seen as taking more room just because it was drawn lower to center it.
    l.bottom    = first_item ? pos.y + size.y : std::max(l.bottom, pos.y + size.y);
    l.right     = first_item ? pos.x + size.x : std::max(l.right, pos.x + size.x);
    // shorter items sharing a line with a taller one are aligned on it without inflating line height; a zero-height
    // placeholder has nothing to center and must not be nudged by a seed meant for the content drawn after it
    f32 dy = 0.0f;
    if (size.y > 0.0f && target_h > size.y) {
        if (l.line_valign == static_cast<u8>(valign::center))      { dy = (target_h - size.y) * 0.5f; }
        else if (l.line_valign == static_cast<u8>(valign::bottom)) { dy = target_h - size.y; }
    }
    return rect::from_size({pos.x, pos.y + dy}, size);
}

// rows are submitted whether visible or not (the caller does not know the view), so culled rows skip all their
// work: hit test, animation slot, text measuring, geometry. the layout was already advanced, so positions do not
// change. the margin keeps half-visible rows alive.
bool internal::item_culled(context& ui, const rect& r) noexcept
{
    auto& m = context_access::of(ui);
    ++m.stats_cur_.items_submitted;
    // off-screen measuring passes (popup / drag / tooltip previews) need every item's size: no culling
    if (m.dnd_.dd_hidden_ || m.gpopup_hidden_ || m.tooltip_hidden_) {
        return false;
    }
    constexpr f32 margin = 2.0f;
    const rect&   view   = m.dl_.clip();
    const bool    out    = r.max.y < view.min.y - margin || r.min.y > view.max.y + margin ||
                           r.max.x < view.min.x - margin || r.min.x > view.max.x + margin;
    m.stats_cur_.items_culled += out ? 1u : 0u;
    return out;
}

void internal::note_culled_item(context& ui, id key, const rect& r) noexcept
{
    auto& m = context_access::of(ui);
    m.last_item_key_     = key;
    m.last_item_rect_    = r;
    m.last_item_hovered_ = false;
    m.last_item_focused_ = m.nav_.scope != 0 && m.nav_.cursor == key; // it is still the row the cursor is on
    m.last_item_pressed_ = false;
    m.last_item_double_  = false;
    m.tree_table_.item_pressed_      = false;
}

// the same labels are measured every frame: a direct-mapped (font, text) -> size cache. collisions overwrite, so it
// never grows or needs sweeping.
vec2 internal::measure_cached(context& ui, font_id f, std::string_view s) noexcept
{
    auto& m = context_access::of(ui);
    if (s.empty()) {
        return m.font_.measure(f, s);
    }
    if (m.measure_.measure_cache_.size() != measure_cache_size || m.measure_.measure_cache_gen_ != m.font_generation_) {
        m.measure_.measure_cache_.assign(measure_cache_size, measure_slot{});
        m.measure_.measure_cache_gen_ = m.font_generation_;
    }
    u64 h = 0xcbf29ce484222325ull ^ (static_cast<u64>(f) << 56);
    for (const char c : s) {
        h = (h ^ static_cast<u8>(c)) * 0x100000001b3ull;
    }
    h |= 1ull; // 0 marks an empty slot
    measure_slot& slot = m.measure_.measure_cache_[static_cast<u32>(h >> 20) & (measure_cache_size - 1)];
    if (slot.key == h) {
        ++m.stats_cur_.measure_hits;
        return slot.size;
    }
    ++m.stats_cur_.text_measures;
    slot.key  = h;
    slot.size = m.font_.measure(f, s);
    return slot.size;
}

// a control with an optional caption above it; the caption is drawn here
field_layout internal::layout_field(context& ui, std::string_view shown, f32 control_height)
{
    auto& m = context_access::of(ui);
    const font_id f = ui.current_font();
    const f32 w = m.layout_.next_width > 0.0f ? m.layout_.next_width : m.layout_.width;
    m.layout_.next_width = 0.0f;

    const f32  lh      = shown.empty() ? m.font_.line_height(f) : label_size(ui, f, shown).y;
    const f32  label_h = shown.empty() ? 0.0f : lh + 3.0f;
    const rect all     = layout_place(ui, {w, label_h + control_height});

    field_layout out;
    out.has_label = !shown.empty();
    out.label_row = {all.min, {all.max.x, all.min.y + lh}};
    out.control   = {{all.min.x, all.min.y + label_h}, all.max};
    if (out.has_label) {
        label_draw(ui, {all.min.x + 1.0f, all.min.y}, m.style_.text_dim, shown, f);
    }
    return out;
}

// widget ids ---------------------------------------------------------------

id internal::widget_id(context& ui, std::string_view label) noexcept
{
    auto& m = context_access::of(ui);
    const id key = m.ids_.widget_id(label);
    if (m.inspect_.recording) { m.inspect_.note_label(key, visible_label(label)); }
    if (m.sem_.enabled)       { m.sem_.note_label(key, visible_label(label)); }
    return key;
}

static void check_id([[maybe_unused]] context& ui, [[maybe_unused]] id key, [[maybe_unused]] const rect& r) noexcept
{
#ifndef NDEBUG
    auto& m = context_access::of(ui);
    const auto dup = m.ids_.check_duplicate(key);
    if (dup.is_duplicate) {
        ++m.stats_cur_.id_collisions;
#ifndef STRATA_NO_DIAGNOSTICS
        const std::string message = std::format("duplicate widget id \"{}\": give one of them a \"##suffix\" or ui.push_id() around it", dup.label);
        diagnose(ui, diagnostic_kind::id_collision, message, key, r);
#endif
    }
#endif
}

bool internal::window_accepts_pointer(const context& ui) noexcept
{
    auto& m = context_access::of(ui);
    if (m.in_overlay_) { return true; }
    if (m.cur_window_ == 0 || m.cur_ == nullptr || m.cur_->passive) { return false; }
    if (m.win_.hovered_window_prev_ == m.cur_window_) { return true; }
    if (m.cur_->click_through) {
        const bool modal_ok = m.modal_.modal_top_prev_ == 0 || m.cur_window_ == m.modal_.modal_top_prev_;
        return modal_ok && (m.win_.hovered_z_prev_ == no_z || m.win_.cur_z_ >= m.win_.hovered_z_prev_);
    }
    return false;
}

interaction internal::interact(context& ui, id key, const rect& r) noexcept
{
    return interact_impl(ui, key, r, window_accepts_pointer(ui));
}

static interaction interact_core(context& ui, id key, const rect& r, bool in_window) noexcept;

interaction internal::interact_impl(context& ui, id key, const rect& r, bool in_window) noexcept
{
    interaction out = interact_core(ui, key, r, in_window);
    auto& m = context_access::of(ui);
    if (m.nav_.kbd_enabled && !m.nav_.kbd_suppress && m.disabled_depth_ == 0 && !m.in_overlay_ && key != 0 &&
        m.cur_ != nullptr && m.cur_window_ == m.win_.focused_window_) {
        if (m.nav_.kbd_order.empty() || m.nav_.kbd_order.back() != key) {
            m.nav_.kbd_order.push_back(key);
        }
        if (m.nav_.kbd_activate == key) {
            out.pressed          = true;
            m.last_item_pressed_ = true;
            m.nav_.kbd_activate  = 0;
        }
        if (m.nav_.kbd_focus == key) {
            m.last_item_focused_ = true;
            m.dl_.rect_outline(r.expanded(1.5f), m.style_.accent, m.style_.corner_radii(m.style_.rounding * 0.8f), 2.0f, m.style_.corner_styles());
        }
    }
    if (m.inspect_.recording && key != 0) {
        m.inspect_.note_item(key, r.intersect(m.dl_.clip()), m.cur_window_, static_cast<u8>(m.ids_.depth()),
                               static_cast<u8>((out.hovered ? 1 : 0) | (out.held ? 2 : 0) | (out.pressed ? 4 : 0)),
                               static_cast<u8>(m.style_stack_.color_depth()), static_cast<u8>(m.style_stack_.var_depth()));
    }
    if (m.sem_.enabled && key != 0) {
        semantic_action_kind act{};
        if (m.disabled_depth_ == 0 && m.sem_.take_action(key, act)) {
            if (act == semantic_action_kind::click) {
                out.pressed          = true;
                out.hovered          = true;
                m.last_item_pressed_ = true;
            } else if (act == semantic_action_kind::focus) {
                m.nav_.kbd_focus     = key;
                m.last_item_focused_ = true;
            }
        }
        semantic_flags sf = semantic_flags::none;
        if (out.hovered)                { sf = sf | semantic_flags::hovered; }
        if (out.held)                   { sf = sf | semantic_flags::held; }
        if (out.pressed)                { sf = sf | semantic_flags::pressed; }
        if (m.nav_.kbd_focus == key)    { sf = sf | semantic_flags::focused; }
        if (m.disabled_depth_ > 0)      { sf = sf | semantic_flags::disabled; }
        m.sem_.note_item(key, r, r.intersect(m.dl_.clip()), m.cur_window_, sf);
    }
    return out;
}

static interaction interact_core(context& ui, id key, const rect& r, bool in_window) noexcept
{
    auto& m = context_access::of(ui);
    interaction out;
    check_id(ui, key, r); // before the early-out: a hidden widget still owns its id
    if (m.dl_.alpha() < 0.1f) {
        return out; // (nearly) invisible content, e.g. mid page transition
    }

    // what lies under an open popup (or a popup level above this one, or a menu) gets no pointer
    const bool over      = in_window && !m.pointer_blocked() && m.dl_.clip().contains(m.input_.mouse_) && r.contains(m.input_.mouse_);
    // a click-through window only claims the pointer over its own interactive widgets
    if (over && !m.in_overlay_ && m.cur_ != nullptr && m.cur_->click_through &&
        (m.win_.hovered_z_ == no_z || m.win_.cur_z_ > m.win_.hovered_z_)) {
        m.win_.hovered_window_cur_ = m.cur_window_;
        m.win_.hovered_z_          = m.win_.cur_z_;
        m.hovered_docked_cur_      = m.cur_->docked_now;
    }

    // an allow_item_overlap() item loses the press to anything submitted over it. the press is resolved this frame;
    // the hover can only be removed a frame late (the covering item is submitted after), so it uses last frame's cover.
    const bool ceded = m.overlap_key_ != 0 && key != m.overlap_key_ && m.overlap_rect_.contains(m.input_.mouse_);
    if (ceded && over) {
        m.overlap_taken_cur_ = m.overlap_key_;
    }
    const bool suppressed = key != 0 && key == m.overlap_taken_prev_;

    // a disabled item is still "under the pointer" (for a tooltip explaining why), but gets no hover, press or keyboard
    if (m.disabled_depth_ > 0) {
        m.last_item_key_       = key;
        m.last_item_rect_      = r;
        m.last_item_hovered_   = over;
        m.last_item_pressed_   = false;
        m.last_item_double_    = false;
        m.last_item_focused_   = false;
        // and a not-allowed cursor, so it does not look broken
        if (over) { m.cursor_ = cursor_kind::not_allowed; }
        if (over) { m.hover_key_cur_ = key; }
        return out;
    }

    out.hovered = over && !suppressed && (m.active_ == 0 || m.active_ == key || (ceded && m.active_ == m.overlap_key_));
    if (out.hovered && m.input_.mouse_pressed_ && !m.swallow_press_ && (m.active_ == 0 || (ceded && m.active_ == m.overlap_key_))) {
        if (m.active_ != 0) { m.overlap_stolen_ = true; }
        m.active_ = key;
        // a second press on the same spot within the double-click time, reported on completion below. separate from
        // register_click(), whose 1 / 2 / 3 run belongs to the focused text field
        const vec2 moved  = m.input_.mouse_ - m.item_click_pos_;
        m.item_dbl_pending_ = key == m.item_click_key_ && m.time_ - m.item_click_time_ < m.double_click_ && dot(moved, moved) < 25.0f;
        m.item_click_key_   = key;
        m.item_click_time_  = m.time_;
        m.item_click_pos_   = m.input_.mouse_;
    }
    if (m.active_ == key) {
        out.held = m.input_.mouse_down_;
        if (m.input_.mouse_released_) {
            out.pressed = over && !(m.dnd_.dd_active_ && m.dnd_.dd_source_ == key); // the release that ends a drag is not a click
            out.held    = false;
            m.active_     = 0;
        }
    }
    m.last_item_key_     = key;
    m.last_item_rect_    = r;
    m.last_item_hovered_ = out.hovered;
    m.last_item_pressed_ = out.pressed;
    m.last_item_double_  = out.pressed && m.item_dbl_pending_;
    m.last_item_focused_ = m.nav_.scope != 0 && m.nav_.cursor == key;
    if (out.hovered) {
        m.hover_key_cur_ = key;
    }
    return out;
}

void context::begin_disabled(bool disabled) noexcept
{
    // nesting only tightens: an enabled scope inside a disabled one stays disabled
    const bool now = m_->disabled_depth_ > 0 || disabled;
    if (m_->disabled_count_ < max_disabled_depth) {
        m_->disabled_stack_[m_->disabled_count_++] = now;
    }
    if (!now) {
        return;
    }
    if (m_->disabled_depth_ == 0) {
        m_->dl_.push_alpha(0.45f);
        m_->disabled_alpha_ = true;
    }
    ++m_->disabled_depth_;
}

void context::end_disabled() noexcept
{
    if (m_->disabled_count_ == 0) {
        return;
    }
    if (!m_->disabled_stack_[--m_->disabled_count_] || m_->disabled_depth_ == 0) {
        return;
    }
    --m_->disabled_depth_;
    if (m_->disabled_depth_ == 0 && m_->disabled_alpha_) {
        m_->dl_.pop_alpha();
        m_->disabled_alpha_ = false;
    }
}

bool context::key_pressed(key k, bool ctrl, bool shift, bool alt) const noexcept
{
    if (k == key::none || m_->input_.pressed_key_ != k || m_->hotkey_.hotkey_capture_ != 0) {
        return false;
    }
    if (m_->input_.press_ctrl_ != ctrl || m_->input_.press_shift_ != shift || m_->input_.press_alt_ != alt) {
        return false;
    }
    // a text field being typed into owns what types, moves the caret or deletes, and its own Ctrl shortcuts
    if (want_text_input() && !alt) {
        const auto v = static_cast<u32>(k);
        const bool caret = k == key::left || k == key::right || k == key::home || k == key::end || k == key::backspace ||
                           k == key::del;
        const bool types = !ctrl && (k == key::space || (v >= 0x30 && v <= 0x39) || (v >= 0x41 && v <= 0x5a) ||
                                     (v >= 0x60 && v <= 0x6f) || (v >= 0xba && v <= 0xc0) || (v >= 0xdb && v <= 0xde));
        const bool edit_shortcut = ctrl && !shift && (k == key::a || k == key::c || k == key::v || k == key::x || k == key::z || k == key::y);
        if (caret || types || edit_shortcut) { return false; }
    }
    return true;
}

bool context::key_down(key k) const noexcept
{
    if (want_text_input()) {
        return false;
    }
    const auto i = static_cast<u32>(k);
    return (m_->input_.keys_held_[i >> 3] & (1u << (i & 7))) != 0;
}

f32 context::take_wheel() noexcept
{
    if (m_->wheel_consumed_ || m_->input_.wheel_ == 0.0f) { return 0.0f; }
    m_->wheel_consumed_ = true;
    return m_->input_.wheel_;
}

bool context::mouse_down(mouse_button b) const noexcept
{
    switch (b) {
    case mouse_button::right:  return m_->input_.mouse_right_down_;
    case mouse_button::middle: return m_->input_.mouse_middle_down_;
    default:                   return m_->input_.mouse_down_;
    }
}

bool context::mouse_clicked(mouse_button b) const noexcept
{
    switch (b) {
    case mouse_button::right:  return m_->input_.mouse_right_pressed_;
    case mouse_button::middle: return m_->input_.mouse_middle_pressed_;
    default:                   return m_->input_.mouse_pressed_;
    }
}

bool context::mouse_released(mouse_button b) const noexcept
{
    switch (b) {
    case mouse_button::right:  return m_->input_.mouse_right_released_;
    case mouse_button::middle: return m_->input_.mouse_middle_released_;
    default:                   return m_->input_.mouse_released_;
    }
}

bool context::window_focused() const noexcept
{
    if (m_->cur_window_ == 0) {
        return false;
    }
    // nothing has been clicked yet: the topmost window of the last frame has it
    return m_->key_window_ != 0 ? m_->key_window_ == m_->cur_window_ : m_->win_.focused_window_ == m_->cur_window_;
}

bool context::window_focused(std::string_view title) const noexcept
{
    const id key = hash_id(title, 0);
    return m_->key_window_ != 0 ? m_->key_window_ == key : m_->win_.focused_window_ == key;
}

rect context::content_rect() const noexcept
{
    context& self = *const_cast<context*>(this); // the lookup only reads
    rect     view;
    if (scroll_slot(self, view) != nullptr) {
        return view;
    }
    return m_->dl_.clip();
}

bool context::copy_text(std::string_view text) const
{
    if (m_->clipboard_.set == nullptr) {
        return false;
    }
    m_->clipboard_.set(m_->clipboard_.user, text);
    return true;
}

bool context::paste_text(std::string& out) const
{
    return m_->clipboard_.get != nullptr && m_->clipboard_.get(m_->clipboard_.user, out);
}

// slot for the next accessory of the row just submitted, right to left inside the scrollbar inset. false with no
// row or no room.
static bool accessory_slot(context& ui, f32 width, rect& out, f32 inset) noexcept
{
    auto& m = context_access::of(ui);
    if (m.cur_ == nullptr || m.accessory_.row_anchor_ == 0) {
        return false;
    }
    if (m.accessory_.accessory_row_ != m.accessory_.row_anchor_) { // the first accessory of this row
        m.accessory_.accessory_row_      = m.accessory_.row_anchor_;
        m.accessory_.accessory_row_rect_ = m.accessory_.row_anchor_rect_;
        m.accessory_.accessory_x_        = std::min(m.accessory_.row_anchor_rect_.max.x, m.layout_.origin.x + m.layout_.width + m.layout_.gutter);
        allow_item_overlap_at(ui, m.accessory_.row_anchor_, m.accessory_.row_anchor_rect_); // the row lets go of the press where they sit
        m.accessory_.accessory_x_ -= inset; // (the first control only: the others follow it)
    }
    const rect& row = m.accessory_.accessory_row_rect_;
    const f32   h   = std::min(width, std::max(row.height() - 4.0f, 4.0f));
    const f32   x1  = m.accessory_.accessory_x_ - 2.0f;
    const f32   x0  = x1 - width;
    if (x0 < row.min.x) {
        return false; // the row is too narrow for one more
    }
    m.accessory_.accessory_x_ = x0;
    out = {{x0, row.min.y + (row.height() - h) * 0.5f}, {x1, row.min.y + (row.height() + h) * 0.5f}};
    return true;
}

void context::allow_item_overlap() noexcept
{
    allow_item_overlap_at(*this, m_->last_item_key_, m_->last_item_rect_);
}

static void allow_item_overlap_at(context& ui, id key, const rect& r) noexcept
{
    auto& m = context_access::of(ui);
    m.overlap_key_    = key;
    m.overlap_rect_   = r;
    m.overlap_stolen_ = false;
}

bool context::item_clicked(mouse_button b) const noexcept
{
    switch (b) {
    case mouse_button::right:  return m_->last_item_hovered_ && m_->input_.mouse_right_pressed_;
    case mouse_button::middle: return m_->last_item_hovered_ && m_->input_.mouse_middle_pressed_;
    default:                   return m_->last_item_pressed_;
    }
}

void context::push_right_gutter(f32 w) noexcept
{
    if (m_->gutter_depth_ >= max_gutter_depth) {
        report_limit(*this, STRATA_DIAG("push_right_gutter nesting (max_gutter_depth)"), max_gutter_depth);
        return;
    }
    w = std::clamp(w, 0.0f, std::max(m_->layout_.width - 16.0f, 0.0f));
    m_->gutter_stack_[m_->gutter_depth_++] = w;
    m_->layout_.width  -= w;
    m_->layout_.gutter += w;
}

void context::pop_right_gutter() noexcept
{
    if (m_->gutter_depth_ <= m_->gutter_base_) {
        return;
    }
    const f32 w = m_->gutter_stack_[--m_->gutter_depth_];
    m_->layout_.width  += w;
    m_->layout_.gutter -= w;
}

void context::push_indent(f32 px) noexcept
{
    if (m_->indent_depth_ >= max_indent_depth) {
        report_limit(*this, STRATA_DIAG("push_indent nesting (max_indent_depth)"), max_indent_depth);
        return;
    }
    const f32 step = std::clamp(px > 0.0f ? px : 16.0f, 0.0f, std::max(m_->layout_.width - 16.0f, 0.0f));
    m_->indent_stack_[m_->indent_depth_++] = step;
    m_->layout_.origin.x += step;
    m_->layout_.width    -= step;
}

void context::pop_indent() noexcept
{
    if (m_->indent_depth_ <= m_->indent_base_) {
        return;
    }
    const f32 step = m_->indent_stack_[--m_->indent_depth_];
    m_->layout_.origin.x -= step;
    m_->layout_.width    += step;
}

bool context::begin_row(u32 columns, f32 gap, valign align_y) noexcept
{
    if (columns == 0) { return false; }
    const u32 n = std::min(columns, max_row_cols);
    std::array<layout_col, max_row_cols> equal{};
    for (u32 i = 0; i < n; ++i) { equal[i] = col_weight(1.0f); }
    return begin_row(std::span<const layout_col>{equal.data(), n}, gap, align_y);
}

bool context::begin_row(std::span<const layout_col> columns, f32 gap, valign align_y) noexcept
{
    if (m_->cur_ == nullptr || columns.empty()) {
        return false;
    }
    if (m_->row_depth_ >= max_row_depth) {
        report_limit(*this, STRATA_DIAG("flex row nesting (max_row_depth)"), max_row_depth);
        return false;
    }
    const u32 count   = std::min<u32>(static_cast<u32>(columns.size()), max_row_cols);
    const f32 spacing = gap >= 0.0f ? gap : m_->style_.item_spacing;
    m_->layout_.same_line = false;
    const f32 avail = m_->layout_.next_width > 0.0f ? m_->layout_.next_width : m_->layout_.width;
    m_->layout_.next_width = 0.0f;

    const u32 seq = m_->layout_.box_seq++;
    const id  rkey = hash_id({reinterpret_cast<const char*>(&seq), sizeof(seq)}, current_seed(*this)) | 1ull;
    const auto& hslot = m_->row_h_cache_[static_cast<u32>(rkey >> 16) & (m_->row_h_cache_.size() - 1)];
    const f32 seeded_h = (hslot.key == rkey) ? hslot.height : 0.0f;

    f32 fixed_sum  = 0.0f;
    f32 weight_sum = 0.0f;
    for (u32 i = 0; i < count; ++i) {
        if (columns[i].fixed > 0.0f) { fixed_sum += columns[i].fixed; }
        else                         { weight_sum += columns[i].weight > 0.0f ? columns[i].weight : 1.0f; }
    }
    const f32 gaps       = count > 1 ? spacing * static_cast<f32>(count - 1) : 0.0f;
    const f32 flex_avail = std::max(avail - gaps - fixed_sum, 0.0f);
    const f32 top        = layout_next_y(*this);

    impl::row_frame& f = m_->row_stack_[m_->row_depth_++];
    f.saved      = m_->layout_;
    f.cache_key  = rkey;
    f.top        = top;
    f.avail_w    = avail;
    f.seeded_h   = seeded_h;
    f.max_bottom = top;
    f.col_count  = count;
    f.col_index  = 0;
    f.align_y    = align_y;

    f32 x = m_->layout_.origin.x;
    for (u32 i = 0; i < count; ++i) {
        const f32 w = columns[i].fixed > 0.0f
                          ? columns[i].fixed
                          : (weight_sum > 0.0f ? flex_avail * ((columns[i].weight > 0.0f ? columns[i].weight : 1.0f) / weight_sum) : 0.0f);
        f.col_x[i] = x;
        f.col_w[i] = std::max(w, 1.0f);
        x += f.col_w[i] + spacing;
    }
    f.max_right = x - spacing;

    m_->layout_              = {};
    m_->layout_.origin       = {f.col_x[0], f.top};
    m_->layout_.width        = f.col_w[0];
    m_->layout_.bound_bottom = f.saved.bound_bottom;
    if (align_y != valign::top && seeded_h > 0.0f) {
        m_->layout_.line_h_seed = seeded_h;
        m_->layout_.line_valign = static_cast<u8>(align_y);
    }
    return true;
}

bool context::row_next() noexcept
{
    if (m_->row_depth_ <= m_->row_base_) {
        return false;
    }
    impl::row_frame& f = m_->row_stack_[m_->row_depth_ - 1];
    if (!m_->layout_.first) {
        f.max_bottom = std::max(f.max_bottom, m_->layout_.bottom);
        f.max_right  = std::max(f.max_right, m_->layout_.right);
    }
    if (f.col_index + 1 >= f.col_count) {
        return false;
    }
    ++f.col_index;
    m_->layout_              = {};
    m_->layout_.origin       = {f.col_x[f.col_index], f.top};
    m_->layout_.width        = f.col_w[f.col_index];
    m_->layout_.bound_bottom = f.saved.bound_bottom;
    if (f.align_y != valign::top && f.seeded_h > 0.0f) {
        m_->layout_.line_h_seed = f.seeded_h;
        m_->layout_.line_valign = static_cast<u8>(f.align_y);
    }
    return true;
}

void context::end_row() noexcept
{
    if (m_->row_depth_ <= m_->row_base_) {
        return;
    }
    const impl::row_frame f = m_->row_stack_[--m_->row_depth_];
    const f32 bottom   = m_->layout_.first ? f.max_bottom : std::max(f.max_bottom, m_->layout_.bottom);
    const f32 right    = m_->layout_.first ? f.max_right  : std::max(f.max_right, m_->layout_.right);
    const f32 actual_h = std::max(0.0f, bottom - f.top);

    auto& hslot  = m_->row_h_cache_[static_cast<u32>(f.cache_key >> 16) & (m_->row_h_cache_.size() - 1)];
    hslot.key    = f.cache_key;
    hslot.height = actual_h;

    m_->last_row_.col_x     = f.col_x;
    m_->last_row_.col_w     = f.col_w;
    m_->last_row_.col_count = f.col_count;
    m_->last_row_.top       = f.top;
    m_->last_row_.bottom    = std::max(bottom, f.top);

    m_->layout_           = f.saved;
    m_->layout_.same_line = false;
    if (bottom > f.top) {
        (void)layout_place(*this, {std::max({right - f.saved.origin.x, f.avail_w, 0.0f}), actual_h});
    }
    m_->last_item_key_  = f.cache_key;
    m_->last_item_rect_ = {{f.saved.origin.x, f.top}, {f.saved.origin.x + f.avail_w, std::max(bottom, f.top)}};
}

bool context::begin_grid(u32 columns, f32 gap_x, f32 gap_y) noexcept
{
    if (m_->cur_ == nullptr || columns == 0) {
        return false;
    }
    if (m_->grid_depth_ >= impl::max_grid_depth) {
        report_limit(*this, STRATA_DIAG("grid nesting (max_grid_depth)"), impl::max_grid_depth);
        return false;
    }
    const f32 gx = gap_x >= 0.0f ? gap_x : m_->style_.item_spacing;
    const f32 gy = gap_y >= 0.0f ? gap_y : gx;
    m_->layout_.same_line = false;
    const f32 avail = m_->layout_.next_width > 0.0f ? m_->layout_.next_width : m_->layout_.width;
    m_->layout_.next_width = 0.0f;

    const u32 cols  = std::clamp(columns, 1u, 16u);
    const f32 gaps  = cols > 1 ? gx * static_cast<f32>(cols - 1) : 0.0f;
    const f32 col_w = std::max((avail - gaps) / static_cast<f32>(cols), 1.0f);
    const f32 top   = layout_next_y(*this);

    impl::grid_frame& f = m_->grid_stack_[m_->grid_depth_++];
    f.saved      = m_->layout_;
    f.origin_x   = m_->layout_.origin.x;
    f.top        = top;
    f.avail_w    = avail;
    f.col_w      = col_w;
    f.gap_x      = gx;
    f.gap_y      = gy;
    f.row_top    = top;
    f.row_bottom = top;
    f.max_right  = f.origin_x + avail;
    f.cols       = cols;
    f.col_index  = 0;

    m_->layout_              = {};
    m_->layout_.origin       = {f.origin_x, top};
    m_->layout_.width        = col_w;
    m_->layout_.bound_bottom = f.saved.bound_bottom;
    return true;
}

bool context::begin_grid_auto(f32 min_col_width, f32 gap_x, f32 gap_y, u32 max_cols) noexcept
{
    if (m_->cur_ == nullptr) {
        return false;
    }
    const f32 gx    = gap_x >= 0.0f ? gap_x : m_->style_.item_spacing;
    const f32 avail = m_->layout_.next_width > 0.0f ? m_->layout_.next_width : m_->layout_.width;
    const f32 min_w = std::max(min_col_width, 16.0f);
    const u32 cap   = std::clamp(max_cols, 1u, 16u);
    const u32 fit   = static_cast<u32>(std::floor((avail + gx) / (min_w + gx)));
    return begin_grid(std::clamp(fit, 1u, cap), gx, gap_y);
}

void context::grid_next() noexcept
{
    if (m_->grid_depth_ <= m_->grid_base_) {
        return;
    }
    impl::grid_frame& f = m_->grid_stack_[m_->grid_depth_ - 1];
    if (!m_->layout_.first) {
        f.row_bottom = std::max(f.row_bottom, m_->layout_.bottom);
        f.max_right  = std::max(f.max_right, m_->layout_.right);
    }
    ++f.col_index;
    if (f.col_index >= f.cols) {
        f.col_index  = 0;
        f.row_top    = f.row_bottom > f.row_top ? f.row_bottom + f.gap_y : f.row_top;
        f.row_bottom = f.row_top;
    }
    m_->layout_              = {};
    m_->layout_.origin       = {f.origin_x + static_cast<f32>(f.col_index) * (f.col_w + f.gap_x), f.row_top};
    m_->layout_.width        = f.col_w;
    m_->layout_.bound_bottom = f.saved.bound_bottom;
}

void context::end_grid() noexcept
{
    if (m_->grid_depth_ <= m_->grid_base_) {
        return;
    }
    const impl::grid_frame f = m_->grid_stack_[--m_->grid_depth_];
    const f32 bottom = m_->layout_.first ? f.row_bottom : std::max(f.row_bottom, m_->layout_.bottom);
    const f32 right  = m_->layout_.first ? f.max_right  : std::max(f.max_right, m_->layout_.right);
    const f32 height = std::max(0.0f, bottom - f.top);

    m_->layout_           = f.saved;
    m_->layout_.same_line = false;
    if (height > 0.0f) {
        (void)layout_place(*this, {std::max({right - f.origin_x, f.avail_w, 0.0f}), height});
    }
    m_->last_item_rect_ = {{f.origin_x, f.top}, {f.origin_x + f.avail_w, std::max(bottom, f.top)}};
}

u32 context::grid_columns() const noexcept
{
    return m_->grid_depth_ > m_->grid_base_ ? m_->grid_stack_[m_->grid_depth_ - 1].cols : 0u;
}

bool context::begin_hstack(std::string_view id_label, const hstack_options& opt) noexcept
{
    if (m_->cur_ == nullptr) { return false; }
    if (m_->hstack_depth_ >= max_row_depth) {
        report_limit(*this, STRATA_DIAG("hstack nesting (max_row_depth)"), max_row_depth);
        return false;
    }
    const f32 spacing = opt.gap >= 0.0f ? opt.gap : m_->style_.item_spacing;
    if (opt.wrap) {
        impl::hstack_frame& f = m_->hstack_stack_[m_->hstack_depth_++];
        f         = {};
        f.wrapped = true;
        begin_flex({.gap_x = spacing, .gap_y = spacing});
        m_->layout_.line_valign = static_cast<u8>(opt.align_y);
        return true;
    }

    m_->layout_.same_line = false;
    const f32 avail = m_->layout_.next_width > 0.0f ? m_->layout_.next_width : m_->layout_.width;
    m_->layout_.next_width = 0.0f;

    const u32 seq = m_->layout_.box_seq++;
    const id  key = (id_label.empty()
                         ? hash_id({reinterpret_cast<const char*>(&seq), sizeof(seq)}, current_seed(*this))
                         : widget_id(*this, id_label)) | 1ull;
    const auto& slot = m_->hstack_cache_[static_cast<u32>(key >> 16) & (m_->hstack_cache_.size() - 1)];
    const bool warm  = (slot.key == key && slot.count > 0);

    const f32 origin_x = m_->layout_.origin.x;
    const f32 top      = layout_next_y(*this);
    f32 start_x        = origin_x;
    f32 dyn_gap        = spacing;

    if (warm) {
        f32 sum_w = 0.0f;
        for (u8 i = 0; i < slot.count; ++i) { sum_w += slot.widths[i]; }
        const f32 fixed_gaps = slot.count > 1 ? spacing * static_cast<f32>(slot.count - 1) : 0.0f;
        const f32 total_w    = sum_w + fixed_gaps;
        switch (opt.mode) {
        case justify::start:
            start_x = origin_x;
            break;
        case justify::center:
            start_x = origin_x + std::max(0.0f, std::floor((avail - total_w) * 0.5f));
            break;
        case justify::end:
            start_x = origin_x + std::max(0.0f, std::floor(avail - total_w));
            break;
        case justify::space_between:
            start_x = origin_x;
            if (slot.count >= 2) {
                dyn_gap = std::max(spacing, (avail - sum_w) / static_cast<f32>(slot.count - 1));
            }
            break;
        }
    }

    impl::hstack_frame& f = m_->hstack_stack_[m_->hstack_depth_++];
    f              = {};
    f.saved        = m_->layout_;
    f.key          = key;
    f.origin_x     = origin_x;
    f.avail_w      = avail;
    f.top          = top;
    f.gap          = spacing;
    f.seeded_h     = warm ? slot.height : 0.0f;
    f.start_x      = start_x;
    f.dyn_gap      = dyn_gap;
    f.cursor_x     = start_x;
    f.cached_count = warm ? slot.count : 0;
    f.mode         = opt.mode;
    f.align_y      = opt.align_y;

    m_->layout_              = {};
    m_->layout_.origin       = {origin_x, top};
    m_->layout_.width        = avail;
    m_->layout_.bound_bottom = f.saved.bound_bottom;
    m_->layout_.in_hstack    = true;
    return true;
}

void context::end_hstack() noexcept
{
    if (m_->hstack_depth_ == 0) { return; }
    const impl::hstack_frame f = m_->hstack_stack_[--m_->hstack_depth_];
    if (f.wrapped) {
        end_flex();
        return;
    }

    auto& slot  = m_->hstack_cache_[static_cast<u32>(f.key >> 16) & (m_->hstack_cache_.size() - 1)];
    slot.key    = f.key;
    slot.count  = f.cur_index;
    slot.height = f.measured_h;
    slot.widths = f.widths;

    m_->layout_           = f.saved;
    m_->layout_.same_line = false;
    if (f.cur_index > 0 && f.measured_h > 0.0f) {
        (void)layout_place(*this, {std::max(f.avail_w, f.cursor_x - f.origin_x), f.measured_h});
    }
    m_->last_item_key_  = f.key;
    m_->last_item_rect_ = {{f.origin_x, f.top}, {f.origin_x + f.avail_w, f.top + f.measured_h}};
}

// a small square control laid into the right end of the row just submitted
bool context::row_accessory_button(font_id icon_font, std::string_view icon, std::string_view id_extra)
{
    rect box;
    const f32 side = frame_height() - 6.0f;
    if (!accessory_slot(*this, side, box)) {
        return false;
    }
    const id key = hash_id(icon, hash_id(id_extra, part_id(part::accessory_button, m_->accessory_.accessory_row_)));
    const interaction in = interact(*this, key, box);
    const press_anim  a  = button_anim(*this, key, in);
    if (a.hover > 0.01f || a.active > 0.01f) {
        shape_style hot;
        hot.radius      = radii(m_->style_.rounding * 0.6f);
        hot.fill_top    = lerp(m_->style_.widget_hover, m_->style_.accent, a.active).scaled_alpha(0.25f + 0.6f * a.hover);
        hot.fill_bottom = hot.fill_top;
        m_->dl_.shape(box, hot);
    }
    const vec2 size = m_->font_.measure(icon_font, icon);
    m_->dl_.push_clip(box);
    m_->dl_.text({box.min.x + (box.width() - size.x) * 0.5f, box.min.y + (box.height() - size.y) * 0.5f},
             lerp(m_->style_.text_dim, m_->style_.text, std::max(a.hover, a.active)), icon, icon_font);
    m_->dl_.pop_clip();
    return in.pressed;
}

bool context::row_accessory_checkbox(std::string_view id_extra, bool& value, f32 inset)
{
    rect box;
    const f32 side = std::min(frame_height() - 8.0f, 16.0f);
    if (!accessory_slot(*this, side, box, inset)) {
        return false;
    }
    const id key = hash_id(id_extra, part_id(part::accessory_checkbox, m_->accessory_.accessory_row_));
    const interaction in = interact(*this, key, box);
    if (in.pressed) { value = !value; }

    anim_slot& a = anim_for(*this, key);
    a.hover  = approach(*this, a.hover, in.hovered ? 1.0f : 0.0f);
    a.toggle = approach(*this, a.toggle, value ? 1.0f : 0.0f);

    shape_style bx = widget_shape(*this, lerp(m_->style_.widget_bg, m_->style_.accent, a.toggle), m_->style_.rounding * 0.5f);
    bx.border = lerp(m_->style_.widget_border, m_->style_.accent_hover, std::max(a.hover, a.toggle));
    m_->dl_.shape(box, bx);
    if (a.toggle > 0.05f) { // the tick, drawn as it appears
        const vec2 c = box.center();
        const f32  k = box.width() * 0.5f;
        const f32  t = a.toggle;
        m_->dl_.line({c.x - k * 0.45f, c.y}, {c.x - k * 0.1f, c.y + k * 0.35f}, m_->style_.text.scaled_alpha(t), 1.8f);
        m_->dl_.line({c.x - k * 0.1f, c.y + k * 0.35f}, {c.x + k * 0.5f, c.y - k * 0.4f}, m_->style_.text.scaled_alpha(t), 1.8f);
    }
    track_edit(*this, key, in.pressed, m_->active_ == key);
    return in.pressed;
}

bool context::row_accessory_toggle(std::string_view id_extra, bool& value)
{
    rect box;
    const f32 h = std::min(frame_height() - 10.0f, 15.0f);
    if (!accessory_slot(*this, h * 1.9f, box)) {
        return false;
    }
    const id key = hash_id(id_extra, part_id(part::accessory_toggle, m_->accessory_.accessory_row_));
    const interaction in = interact(*this, key, box);
    if (in.pressed) { value = !value; }

    anim_slot& a = anim_for(*this, key);
    a.hover  = approach(*this, a.hover, in.hovered ? 1.0f : 0.0f);
    a.toggle = approach(*this, a.toggle, value ? 1.0f : 0.0f);

    const f32   r  = box.height() * 0.5f;
    shape_style tr;
    tr.radius      = radii(r);
    tr.fill_top    = lerp(m_->style_.widget_bg, m_->style_.accent, a.toggle);
    tr.fill_bottom = tr.fill_top;
    tr.border      = lerp(m_->style_.widget_border, m_->style_.accent_hover, std::max(a.hover, a.toggle));
    tr.border_width = m_->style_.border_width;
    m_->dl_.shape(box, tr);
    const f32 kx = box.min.x + r + (box.width() - 2.0f * r) * a.toggle;
    m_->dl_.circle_filled({kx, box.center().y}, r - 2.5f, m_->style_.text);
    track_edit(*this, key, in.pressed, m_->active_ == key);
    return in.pressed;
}

void context::skip_item(f32 height)
{
    if (m_->cur_ == nullptr || height <= 0.0f) {
        return;
    }
    (void)layout_place(*this, {0.0f, height});
}

void context::skip_items(int count, f32 item_height)
{
    if (m_->cur_ == nullptr || count <= 0) {
        return;
    }
    const f32 pitch = (item_height > 0.0f ? item_height : m_->font_.line_height(current_font())) + m_->style_.item_spacing;
    (void)layout_place(*this, {0.0f, static_cast<f32>(count) * pitch - m_->style_.item_spacing});
}

item_result context::custom_item(std::string_view label, vec2 size)
{
    return custom_item(label, {}, size);
}

item_result context::custom_item(std::string_view label, std::string_view id_extra, vec2 size)
{
    if (m_->cur_ == nullptr) {
        return {};
    }
    if (size.x <= 0.0f) {
        size.x = m_->layout_.width;
    }
    const id   key = id_extra.empty() ? widget_id(*this, label) : hash_id(id_extra, widget_id(*this, label));
    const rect r   = layout_place(*this, size);
    if (item_culled(*this, r)) {
        note_culled_item(*this, key, r);
        note_row_anchor(*this, key, r);
        return {r, false, false, false};
    }
    const interaction in = interact(*this, key, r);
    note_row_anchor(*this, key, r);
    return {r, in.hovered, in.held, in.pressed};
}

f32 context::label_clipped(vec2 pos, f32 max_width, color c, std::string_view s, font_id f)
{
    m_->last_item_truncated_ = false; // the answer is about this label, not about whatever came before it
    if (s.empty() || max_width <= 0.0f) {
        return 0.0f;
    }
    if (m_->rich_.rich_depth_ > 0) { // markup cannot be cut safely: clip it instead
        const vec2 size = label_size(*this, f, s);
        m_->dl_.push_clip({pos, {pos.x + max_width, pos.y + size.y}});
        label_draw(*this, pos, c, s, f);
        m_->dl_.pop_clip();
        return std::min(size.x, max_width);
    }
    const f32 full = measure_cached(*this, f, s).x;
    if (full <= max_width) {
        label_draw(*this, pos, c, s, f);
        return full;
    }
    m_->last_item_truncated_ = true;

    constexpr std::string_view dots = "...";
    const f32 budget = max_width - measure_cached(*this, f, dots).x;
    std::string_view rest = s;
    f32 used = 0.0f;
    std::size_t taken = 0;
    while (!rest.empty()) {
        const std::string_view before = rest;
        const char32_t cp = decode_utf8(rest);
        const f32 adv = m_->font_.advance(f, cp);
        if (used + adv > budget) { break; }
        used += adv;
        taken += before.size() - rest.size();
    }
    std::array<char, 256> buf;
    const std::size_t n = std::min(taken, buf.size() - dots.size());
    std::memcpy(buf.data(), s.data(), n);
    std::memcpy(buf.data() + n, dots.data(), dots.size());
    const std::string_view cut{buf.data(), n + dots.size()};
    label_draw(*this, pos, c, cut, f);
    return used + (max_width - budget);
}

// scrollbar thumbs ---------------------------------------------------------

namespace {

// one axis of a thumb drag, measured along the track: the new offset while pressed. `grab` = press point in the
// thumb (a press beside it centres it there), `travel` = the thumb's range
[[nodiscard]] f32 thumb_drag_along(f32 along, bool pressed_now, bool held, f32& grab, f32 thumb_lo,
                                   f32 thumb_len, f32 track_lo, f32 travel, f32 max_scroll, f32 scroll) noexcept
{
    if (!held || travel <= 0.0f) {
        return scroll;
    }
    if (pressed_now) {
        const bool on_thumb = along >= thumb_lo && along <= thumb_lo + thumb_len;
        grab = on_thumb ? along - thumb_lo : thumb_len * 0.5f;
    }
    return std::clamp((along - grab - track_lo) / travel, 0.0f, 1.0f) * max_scroll;
}

} // namespace

// the whole track takes the press, so a click beside the thumb jumps there and a drag works from anywhere. the thumb
// is 5 px thick, 3 px in from the track's top / left edge
f32 internal::scrollbar(context& ui, id key, const rect& track, bool horizontal, f32 view, f32 content, f32 scroll, f32& grab)
{
    auto& m = context_access::of(ui);
    const f32 max_scroll = content - view;
    if (max_scroll <= 0.0f || content <= 0.0f) {
        return 0.0f;
    }
    const f32 lo    = horizontal ? track.min.x : track.min.y;
    const f32 len   = horizontal ? track.width() : track.height();
    const f32 thumb = std::max(20.0f, len * view / content);
    const interaction in = interact(ui, key, track);
    const f32 pos0 = lo + (len - thumb) * (scroll / max_scroll);
    scroll = thumb_drag_along(horizontal ? m.input_.mouse_.x : m.input_.mouse_.y, m.input_.mouse_pressed_, in.held, grab,
                              pos0, thumb, lo, len - thumb, max_scroll, scroll);
    const f32 pos = lo + (len - thumb) * (scroll / max_scroll);
    shape_style bar;
    bar.radius      = radii(2.5f);
    bar.fill_top    = m.style_.text_dim.scaled_alpha(in.hovered || in.held ? 0.85f : 0.45f);
    bar.fill_bottom = bar.fill_top;
    m.dl_.shape(horizontal ? rect{{pos, track.min.y + 3.0f}, {pos + thumb, track.min.y + 8.0f}}
                             : rect{{track.min.x + 3.0f, pos}, {track.min.x + 8.0f, pos + thumb}},
                  bar);
    return scroll;
}

// basic widgets ------------------------------------------------------------

void context::text_colored(color c, std::string_view s)
{
    if (m_->cur_ == nullptr) {
        return;
    }
    if (m_->selectable_depth_ > 0 && !s.empty()) {
        m_->ml_color_ = c;
        text_selectable(s, s);
        return;
    }
    const font_id f = current_font();
    const vec2 size = label_size(*this, f, s);
    const rect r    = layout_place(*this, size); // centered on the line by layout_place itself
    label_draw(*this, r.min, c, s, f);
    // plain text is an item too, so item_hovered(), item_rect(), tooltip() and context_menu() work after it. it takes
    // no press.
    note_passive_item(*this, widget_id(*this, s), r);
}

// makes a rect "the last item" without taking the press
static void note_passive_item(context& ui, id key, const rect& r) noexcept
{
    auto& m = context_access::of(ui);
    const bool over = m.cur_window_ != 0 && m.win_.hovered_window_prev_ == m.cur_window_ && m.active_ == 0 &&
                      !m.popup_.popup_covers(m.input_.mouse_) && !m.menu_.menu_hit_prev_ &&
                      m.dl_.clip().contains(m.input_.mouse_) && r.contains(m.input_.mouse_);
    m.last_item_key_       = key;
    m.last_item_rect_      = r;
    m.last_item_hovered_   = over && m.dl_.alpha() >= 0.1f;
    m.last_item_pressed_   = false;
    m.last_item_double_    = false;
    m.last_item_focused_   = false;
    m.last_item_arrow_     = false;
    m.last_item_truncated_ = false;
    if (m.last_item_hovered_) { m.hover_key_cur_ = key; }
}

// picks crisp white or dark ink for maximum legibility over a solid surface fill
static color contrast_fg_for(color bg) noexcept
{
    const auto lin = [](u8 c) noexcept {
        const f32 v = static_cast<f32>(c) * (1.0f / 255.0f);
        return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
    };
    const f32 lum = 0.2126f * lin(bg.r) + 0.7152f * lin(bg.g) + 0.0722f * lin(bg.b);
    return lum > 0.34f ? color{16, 20, 28, 255} : color{255, 255, 255, 255};
}

bool context::button(std::string_view label)
{
    return button(label, {}, button_variant::standard);
}

bool context::button(std::string_view label, std::string_view id_extra)
{
    return button(label, id_extra, button_variant::standard);
}

bool context::button(std::string_view label, button_variant variant)
{
    return button(label, {}, variant);
}

bool context::button(std::string_view label, std::string_view id_extra, button_variant variant)
{
    if (m_->cur_ == nullptr) {
        return false;
    }
    const font_id f = current_font();
    const id key = id_extra.empty() ? widget_id(*this, label) : hash_id(id_extra, widget_id(*this, label));
    const std::string_view shown = visible_label(label);

    const vec2 tsize = label_size(*this, f, shown);
    f32 w = tsize.x + m_->style_.frame_padding.x * 2.0f;
    if (m_->layout_.next_width > 0.0f) {
        w = m_->layout_.next_width;
        m_->layout_.next_width = 0.0f;
    }

    const rect r = layout_place(*this, {w, std::max(frame_height(), tsize.y + m_->style_.frame_padding.y * 2.0f)});
    const interaction in = interact(*this, key, r);
    if (m_->sem_.enabled) { m_->sem_.annotate(key, semantic_role::button); }

    const press_anim a  = button_anim(*this, key, in);
    const style&     st = m_->style_;
    shape_style      s;
    color            fg = st.text;

    switch (variant) {
    case button_variant::standard: {
        const color base = lerp(lerp(st.widget_bg, st.widget_hover, a.hover), st.accent, a.active);
        s        = widget_shape(*this, base, st.rounding * 0.8f);
        s.border = lerp(st.widget_border, st.accent_hover, std::max(a.hover * 0.55f, a.active));
        break;
    }
    case button_variant::primary: {
        const color base = lerp(lerp(st.accent, st.accent_hover, a.hover), darken(st.accent, 0.16f), a.active);
        s        = widget_shape(*this, base, st.rounding * 0.8f);
        s.border = lerp(st.accent_hover, color{255, 255, 255, 160}, a.hover * 0.45f);
        fg       = contrast_fg_for(base);
        break;
    }
    case button_variant::subtle: {
        const f32   vis  = std::max(a.hover * 0.72f, a.active);
        const color base = lerp(st.widget_hover, st.accent, a.active * 0.35f).scaled_alpha(vis);
        s              = widget_shape(*this, base, st.rounding * 0.8f);
        s.border       = st.widget_border.scaled_alpha(vis * 0.65f);
        s.border_width = vis > 0.02f ? st.border_width : 0.0f;
        fg             = lerp(st.text_dim, st.text, std::max(a.hover, a.active));
        break;
    }
    case button_variant::outline: {
        const f32   vis  = std::max(a.hover * 0.16f, a.active * 0.28f);
        const color base = st.accent.scaled_alpha(vis);
        s              = widget_shape(*this, base, st.rounding * 0.8f);
        s.border       = lerp(st.accent, st.accent_hover, std::max(a.hover, a.active));
        s.border_width = std::max(st.border_width, 1.0f);
        fg             = lerp(st.accent_hover, st.text, a.active * 0.5f);
        break;
    }
    case button_variant::danger: {
        const color base = lerp(lerp(st.error, lighten(st.error, 0.12f), a.hover), darken(st.error, 0.16f), a.active);
        s        = widget_shape(*this, base, st.rounding * 0.8f);
        s.border = lighten(st.error, 0.18f);
        fg       = contrast_fg_for(base);
        break;
    }
    case button_variant::glass: {
        const color tint = lerp(st.widget_bg, st.accent, 0.12f + a.hover * 0.14f + a.active * 0.22f).scaled_alpha(0.55f);
        s              = widget_shape(*this, tint, st.rounding * 0.8f);
        s.border       = color{255, 255, 255, static_cast<u8>(85 + static_cast<int>(a.hover * 70.0f))};
        s.border_width = std::max(st.border_width, 1.0f);
        s.inset_shadow = true;
        s.shadow       = color{255, 255, 255, static_cast<u8>(26 + static_cast<int>(a.hover * 28.0f))};
        s.shadow_blur  = 10.0f;
        break;
    }
    }

    m_->dl_.shape(r, s);
    label_draw(*this, {r.min.x + (r.width() - tsize.x) * 0.5f, r.min.y + (r.height() - tsize.y) * 0.5f}, fg, shown, f);
    return in.pressed;
}

void context::skeleton(vec2 size, f32 rounding)
{
    if (m_->cur_ == nullptr) {
        return;
    }
    const f32 w = size.x > 0.0f ? size.x : (m_->layout_.next_width > 0.0f ? m_->layout_.next_width : m_->layout_.width);
    m_->layout_.next_width = 0.0f;
    const f32  h = size.y > 0.0f ? size.y : frame_height() * 0.65f;
    const rect r = layout_place(*this, {w, h});

    const f32 rad  = rounding >= 0.0f ? rounding : std::min(m_->style_.rounding * 0.7f, h * 0.5f);
    const color bg = lerp(m_->style_.widget_bg, m_->style_.widget_border, 0.35f);
    const color hi = lerp(m_->style_.widget_hover, m_->style_.text, 0.14f);

    shape_style base;
    base.radius       = m_->style_.corner_radii(rad);
    base.corner_style = m_->style_.corner_styles();
    base.fill_top     = bg;
    base.fill_bottom  = bg;
    m_->dl_.shape(r, base);

    if (!m_->style_.reduce_motion) {
        const f32 phase = std::fmod(static_cast<f32>(m_->time_) * 0.85f, 1.6f) - 0.3f;
        const f32 band  = std::max(r.width() * 0.38f, 48.0f);
        const f32 cx    = r.min.x + phase * (r.width() + band) - band * 0.5f;
        const rect sweep{{cx - band * 0.5f, r.min.y}, {cx + band * 0.5f, r.max.y}};
        m_->dl_.push_clip(r);
        m_->dl_.rect_gradient_radial(sweep, hi.scaled_alpha(0.55f), hi.scaled_alpha(0.0f), 0.0f);
        m_->dl_.pop_clip();
    }
}

void context::surface_spotlight(const rect& bounds, color tint, f32 radius)
{
    if (m_->cur_ == nullptr || bounds.empty() || radius <= 1.0f) {
        return;
    }
    const vec2 mp = m_->input_.mouse_;
    const rect near = bounds.expanded(radius * 0.5f);
    if (!near.contains(mp)) {
        return;
    }
    const color c = tint.a != 0 ? tint : m_->style_.accent.scaled_alpha(0.16f);
    m_->dl_.push_clip(bounds);
    m_->dl_.rect_gradient_radial({{mp.x - radius, mp.y - radius}, {mp.x + radius, mp.y + radius}},
                                 c, c.scaled_alpha(0.0f), 0.0f);
    m_->dl_.pop_clip();
}

bool context::icon_button(font_id icon_font, std::string_view icon, std::string_view label)
{
    if (m_->cur_ == nullptr) {
        return false;
    }
    const font_id f = current_font();
    const id key = hash_id(icon, widget_id(*this, label));
    const std::string_view shown = visible_label(label);

    const vec2 isize = m_->font_.measure(icon_font, icon);
    const vec2 tsize = shown.empty() ? vec2{} : label_size(*this, f, shown);
    const f32  gap   = shown.empty() ? 0.0f : 7.0f;
    const f32  inner = isize.x + gap + tsize.x;

    f32 w = inner + m_->style_.frame_padding.x * 2.0f;
    if (m_->layout_.next_width > 0.0f) {
        w = m_->layout_.next_width;
        m_->layout_.next_width = 0.0f;
    }
    const rect r = layout_place(*this, {w, frame_height()});
    const interaction in = interact(*this, key, r);
    if (m_->sem_.enabled) { m_->sem_.annotate(key, semantic_role::button); }

    const press_anim a = button_anim(*this, key, in);

    const color base = lerp(lerp(m_->style_.widget_bg, m_->style_.widget_hover, a.hover), m_->style_.accent, a.active);
    shape_style s = widget_shape(*this, base, m_->style_.rounding * 0.8f);
    s.border = lerp(m_->style_.widget_border, m_->style_.accent_hover, std::max(a.hover * 0.55f, a.active));
    m_->dl_.shape(r, s);

    const f32 x = r.min.x + (r.width() - inner) * 0.5f;
    m_->dl_.text({x, r.min.y + (r.height() - isize.y) * 0.5f}, lerp(m_->style_.text, m_->style_.accent_hover, a.hover * 0.6f), icon, icon_font);
    if (!shown.empty()) {
        label_draw(*this, {x + isize.x + gap, r.min.y + (r.height() - tsize.y) * 0.5f}, m_->style_.text, shown, f);
    }
    return in.pressed;
}

void context::icon_label(font_id icon_font, std::string_view icon, std::string_view label)
{
    if (m_->cur_ == nullptr) {
        return;
    }
    const font_id f = current_font();
    const vec2 isize = m_->font_.measure(icon_font, icon);
    const vec2 tsize = label_size(*this, f, label);
    const f32  gap   = 7.0f;
    const f32  h     = std::max(isize.y, tsize.y);
    const rect r     = layout_place(*this, {isize.x + gap + tsize.x, h});
    m_->dl_.text({r.min.x, r.min.y + (h - isize.y) * 0.5f}, m_->style_.accent_hover, icon, icon_font);
    label_draw(*this, {r.min.x + isize.x + gap, r.min.y + (h - tsize.y) * 0.5f}, m_->style_.text, label, f);
}

bool context::checkbox(std::string_view label, bool& value)
{
    if (m_->cur_ == nullptr) {
        return false;
    }
    const font_id f = current_font();
    const id key = widget_id(*this, label);
    const std::string_view shown = visible_label(label);

    const f32  box  = frame_height() - 6.0f;
    const vec2 tsize = label_size(*this, f, shown);
    const f32  gap  = shown.empty() ? 0.0f : m_->style_.item_spacing + 2.0f;

    const rect r   = layout_place(*this, {box + gap + tsize.x, std::max(frame_height(), tsize.y)});
    const rect bx  = rect::from_size({r.min.x, r.min.y + (r.height() - box) * 0.5f}, {box, box});
    const interaction in = interact(*this, key, r);

    bool changed = false;
    if (in.pressed) {
        value   = !value;
        changed = true;
    }
    if (m_->sem_.enabled) {
        m_->sem_.annotate(key, semantic_role::checkbox, value ? semantic_flags::checked : semantic_flags::none,
                          value ? "true" : "false");
    }

    anim_slot& a = anim_for(*this, key);
    a.hover  = approach(*this, a.hover, in.hovered ? 1.0f : 0.0f);
    a.toggle = approach(*this, a.toggle, value ? 1.0f : 0.0f);

    const color idle = lerp(m_->style_.widget_bg, m_->style_.widget_hover, a.hover);
    shape_style s = widget_shape(*this, lerp(idle, m_->style_.accent, a.toggle), m_->style_.rounding * 0.6f);
    s.border = lerp(lerp(m_->style_.widget_border, m_->style_.accent_hover, a.hover * 0.5f), m_->style_.accent_hover, a.toggle);
    m_->dl_.shape(bx, s);

    if (a.toggle > 0.01f) {
        const color mark = color{255, 255, 255, 255}.scaled_alpha(a.toggle);
        const vec2 p0{bx.min.x + box * 0.24f, bx.min.y + box * 0.52f};
        const vec2 p1{bx.min.x + box * 0.43f, bx.min.y + box * 0.72f};
        const vec2 p2{bx.min.x + box * 0.77f, bx.min.y + box * 0.30f};
        m_->dl_.line(p0, p1, mark, 2.0f);
        m_->dl_.line(p1, p2, mark, 2.0f);
    }

    label_draw(*this, {bx.max.x + gap, r.min.y + (r.height() - tsize.y) * 0.5f}, m_->style_.text, shown, f);
    track_edit(*this, key, changed, m_->active_ == key);
    return changed;
}

bool context::toggle(std::string_view label, bool& value)
{
    if (m_->cur_ == nullptr) {
        return false;
    }
    const font_id f = current_font();
    const id key = widget_id(*this, label);
    const std::string_view shown = visible_label(label);

    const f32  track_h = frame_height() - 6.0f;
    const f32  track_w = track_h * 1.85f;
    const vec2 tsize   = label_size(*this, f, shown);
    const f32  gap     = shown.empty() ? 0.0f : m_->style_.item_spacing + 2.0f;

    const rect r     = layout_place(*this, {track_w + gap + tsize.x, std::max(frame_height(), tsize.y)});
    const rect track = rect::from_size({r.min.x, r.min.y + (r.height() - track_h) * 0.5f}, {track_w, track_h});
    const interaction in = interact(*this, key, r);

    bool changed = false;
    if (in.pressed) {
        value   = !value;
        changed = true;
    }
    if (m_->sem_.enabled) {
        m_->sem_.annotate(key, semantic_role::toggle, value ? semantic_flags::checked : semantic_flags::none,
                          value ? "on" : "off");
    }

    anim_slot& a = anim_for(*this, key);
    a.hover  = approach(*this, a.hover, in.hovered ? 1.0f : 0.0f);
    a.toggle = approach(*this, a.toggle, value ? 1.0f : 0.0f, m_->style_.anim_speed * 0.75f);

    const f32   t    = smooth(std::clamp(a.toggle, 0.0f, 1.0f));
    const color idle = lerp(m_->style_.widget_bg, m_->style_.widget_hover, a.hover);
    shape_style ts = widget_shape(*this, lerp(idle, m_->style_.accent, t), track_h * 0.5f);
    ts.border = lerp(m_->style_.widget_border, m_->style_.accent_hover, std::max(t, a.hover * 0.5f));
    m_->dl_.shape(track, ts);

    const f32  knob_r = track_h * 0.5f - 3.0f;
    const f32  x0     = track.min.x + track_h * 0.5f;
    const f32  x1     = track.max.x - track_h * 0.5f;
    const vec2 kc{x0 + (x1 - x0) * t, track.center().y};
    shape_style ks;
    ks.radius        = radii(knob_r);
    ks.fill_top      = color{255, 255, 255, 255};
    ks.fill_bottom   = color{222, 228, 244, 255};
    ks.shadow        = m_->style_.shadow_blur > 0.0f ? color{0, 0, 0, 110} : color{0, 0, 0, 0};
    ks.shadow_blur   = 5.0f;
    ks.shadow_offset = {0.0f, 1.5f};
    m_->dl_.shape({{kc.x - knob_r, kc.y - knob_r}, {kc.x + knob_r, kc.y + knob_r}}, ks);

    label_draw(*this, {track.max.x + gap, r.min.y + (r.height() - tsize.y) * 0.5f}, m_->style_.text, shown, f);
    track_edit(*this, key, changed, m_->active_ == key);
    return changed;
}

bool context::slider_f32(std::string_view label, f32& value, f32 lo, f32 hi, int decimals)
{
    if (m_->cur_ == nullptr) {
        return false;
    }
    const font_id f = current_font();
    const id key = widget_id(*this, label);
    const std::string_view shown = visible_label(label);

    constexpr f32 knob_r = 8.0f;
    const field_layout fl = layout_field(*this, shown, knob_r * 2.0f + 6.0f);

    std::array<char, 32> buf;
    const std::string_view vtext = format_fixed(buf, value, decimals);
    const vec2 vsize = m_->font_.measure(f, vtext);

    // without a caption the value sits to the right of the track instead of above it
    rect area = fl.control;
    if (!fl.has_label) {
        area.max.x -= vsize.x + m_->style_.item_spacing + 2.0f;
    }

    const f32 x0 = area.min.x + knob_r;
    const f32 x1 = area.max.x - knob_r;
    const f32 cy = area.center().y;
    const interaction in = interact(*this, key, area);

    bool changed = false;
    if (in.held && hi > lo && x1 > x0) {
        const f32 t    = std::clamp((m_->input_.mouse_.x - x0) / (x1 - x0), 0.0f, 1.0f);
        const f32 next = lo + t * (hi - lo);
        if (next != value) {
            value   = next;
            changed = true;
        }
    }
    value = std::clamp(value, lo, hi);
    if (m_->sem_.enabled) { m_->sem_.annotate_range(key, semantic_role::slider, value, lo, hi); }

    anim_slot& a = anim_for(*this, key);
    a.hover  = approach(*this, a.hover, in.hovered || in.held ? 1.0f : 0.0f);
    a.active = approach(*this, a.active, in.held ? 1.0f : 0.0f);

    const f32 t  = hi > lo ? (value - lo) / (hi - lo) : 0.0f;
    const f32 kx = x0 + t * (x1 - x0);

    constexpr f32 half_track = 3.0f;
    shape_style track;
    track.radius       = radii(half_track);
    track.fill_top     = darken(m_->style_.widget_bg, 0.22f);
    track.fill_bottom  = m_->style_.widget_bg;
    track.border       = m_->style_.widget_border;
    track.border_width = m_->style_.border_width;
    m_->dl_.shape({{area.min.x, cy - half_track}, {area.max.x, cy + half_track}}, track);

    if (kx > area.min.x + 1.0f) {
        shape_style fill;
        fill.radius      = radii(half_track);
        fill.fill_top    = lighten(m_->style_.accent, m_->style_.gradient * 1.5f);
        fill.fill_bottom = darken(m_->style_.accent, m_->style_.gradient);
        m_->dl_.shape({{area.min.x, cy - half_track}, {kx, cy + half_track}}, fill);
    }

    const f32 kr = knob_r + a.active * 1.5f;
    shape_style knob;
    knob.radius        = radii(kr);
    knob.fill_top      = color{255, 255, 255, 255};
    knob.fill_bottom   = color{224, 230, 246, 255};
    knob.border        = lerp(m_->style_.widget_border, m_->style_.accent, a.hover);
    knob.border_width  = 1.0f + a.hover * 0.75f;
    knob.shadow        = lerp(m_->style_.shadow_blur > 0.0f ? color{0, 0, 0, 120} : color{0, 0, 0, 0},
                              m_->style_.accent.scaled_alpha(0.55f), a.hover);
    knob.shadow_blur   = 5.0f + 5.0f * a.hover;
    knob.shadow_offset = {0.0f, 1.5f * (1.0f - a.hover)};
    m_->dl_.shape({{kx - kr, cy - kr}, {kx + kr, cy + kr}}, knob);

    const color vcolor = lerp(m_->style_.text_dim, m_->style_.text, a.hover);
    if (fl.has_label) {
        m_->dl_.text({fl.label_row.max.x - vsize.x - 1.0f, fl.label_row.min.y}, vcolor, vtext, f);
    } else {
        m_->dl_.text({fl.control.max.x - vsize.x, cy - vsize.y * 0.5f}, vcolor, vtext, f);
    }
    track_edit(*this, key, changed, m_->active_ == key);
    return changed;
}

void context::begin_flex(const flex_options& opt) noexcept
{
    if (m_->cur_ == nullptr) { return; }
    const f32 w = opt.max_width > 0.0f ? opt.max_width : content_width();
    layout_state& l = m_->layout_;
    l.flex_top     = layout_next_y(*this);
    l.flex_avail_w = w;
    l.flex_wrap    = true;
    l.flex_first   = !l.first && !l.same_line;
    l.flex_gap_x   = std::max(opt.gap_x, 0.0f);
    l.flex_gap_y   = std::max(opt.gap_y, 0.0f);
    l.flex_right   = l.origin.x + w;
}

void context::end_flex() noexcept
{
    const f32 bot = m_->layout_.first ? m_->layout_.flex_top : std::max(m_->layout_.bottom, m_->layout_.flex_top);
    m_->last_item_rect_     = {{m_->layout_.origin.x, m_->layout_.flex_top},
                               {m_->layout_.origin.x + m_->layout_.flex_avail_w, bot}};
    m_->layout_.flex_wrap   = false;
    m_->layout_.flex_first  = false;
    m_->layout_.same_line   = false;
    m_->layout_.line_valign = static_cast<u8>(valign::center);
}

void context::set_keyboard_nav(bool on) noexcept
{
    m_->nav_.kbd_enabled = on;
    if (!on) {
        m_->nav_.kbd_focus    = 0;
        m_->nav_.kbd_activate = 0;
    }
}

bool context::keyboard_nav() const noexcept { return m_->nav_.kbd_enabled; }
id   context::keyboard_focus_id() const noexcept { return m_->nav_.kbd_focus; }

bool context::range_slider(std::string_view label, f32& lo_val, f32& hi_val, f32 min_v, f32 max_v, int decimals)
{
    if (m_->cur_ == nullptr) { return false; }
    const font_id          f     = current_font();
    const id               key   = widget_id(*this, label);
    const id               k_lo  = hash_id("##rlo", key);
    const id               k_hi  = hash_id("##rhi", key);
    const std::string_view shown = visible_label(label);

    lo_val = std::clamp(lo_val, min_v, max_v);
    hi_val = std::clamp(hi_val, lo_val, max_v);

    constexpr f32 knob_r = 8.0f;
    const field_layout fl = layout_field(*this, shown, knob_r * 2.0f + 6.0f);

    std::array<char, 32> b0{}, b1{};
    std::string vtext;
    vtext.append(format_fixed(b0, lo_val, decimals));
    vtext.append(" .. ");
    vtext.append(format_fixed(b1, hi_val, decimals));
    const vec2 vsize = m_->font_.measure(f, vtext);

    rect area = fl.control;
    if (!fl.has_label) { area.max.x -= vsize.x + m_->style_.item_spacing + 2.0f; }

    const f32 x0 = area.min.x + knob_r;
    const f32 x1 = area.max.x - knob_r;
    const f32 cy = area.center().y;
    const f32 t0 = max_v > min_v ? (lo_val - min_v) / (max_v - min_v) : 0.0f;
    const f32 t1 = max_v > min_v ? (hi_val - min_v) / (max_v - min_v) : 1.0f;
    const f32 kx0 = x0 + t0 * (x1 - x0);
    const f32 kx1 = x0 + t1 * (x1 - x0);

    // pick whichever handle is closer when pressing the track
    const id target_key = (m_->active_ == k_lo || m_->active_ == k_hi)
                              ? m_->active_
                              : (std::abs(m_->input_.mouse_.x - kx0) <= std::abs(m_->input_.mouse_.x - kx1) ? k_lo : k_hi);
    const interaction in = interact(*this, target_key, area);

    bool changed = false;
    if (in.held && max_v > min_v && x1 > x0) {
        const f32 t    = std::clamp((m_->input_.mouse_.x - x0) / (x1 - x0), 0.0f, 1.0f);
        const f32 next = min_v + t * (max_v - min_v);
        if (target_key == k_lo) {
            const f32 clamped = std::min(next, hi_val);
            if (clamped != lo_val) { lo_val = clamped; changed = true; }
        } else {
            const f32 clamped = std::max(next, lo_val);
            if (clamped != hi_val) { hi_val = clamped; changed = true; }
        }
    }

    anim_slot& a = anim_for(*this, key);
    a.hover = approach(*this, a.hover, in.hovered || in.held ? 1.0f : 0.0f);

    const f32 nx0 = x0 + (max_v > min_v ? (lo_val - min_v) / (max_v - min_v) : 0.0f) * (x1 - x0);
    const f32 nx1 = x0 + (max_v > min_v ? (hi_val - min_v) / (max_v - min_v) : 1.0f) * (x1 - x0);

    constexpr f32 half_track = 3.0f;
    shape_style track;
    track.radius       = radii(half_track);
    track.fill_top     = darken(m_->style_.widget_bg, 0.22f);
    track.fill_bottom  = m_->style_.widget_bg;
    track.border       = m_->style_.widget_border;
    track.border_width = m_->style_.border_width;
    m_->dl_.shape({{area.min.x, cy - half_track}, {area.max.x, cy + half_track}}, track);

    if (nx1 > nx0 + 1.0f) {
        shape_style fill;
        fill.radius      = radii(half_track);
        fill.fill_top    = lighten(m_->style_.accent, m_->style_.gradient * 1.5f);
        fill.fill_bottom = darken(m_->style_.accent, m_->style_.gradient);
        m_->dl_.shape({{nx0, cy - half_track}, {nx1, cy + half_track}}, fill);
    }

    const auto draw_handle = [&](f32 hx, bool active_h) {
        const f32 kr = knob_r + (active_h ? 1.5f : 0.0f);
        shape_style h;
        h.radius        = radii(kr);
        h.fill_top      = color{255, 255, 255, 255};
        h.fill_bottom   = color{224, 230, 246, 255};
        h.border        = lerp(m_->style_.widget_border, m_->style_.accent, active_h ? 1.0f : a.hover);
        h.border_width  = 1.0f + (active_h ? 0.75f : a.hover * 0.5f);
        h.shadow        = m_->style_.shadow_blur > 0.0f ? color{0, 0, 0, 120} : color{0, 0, 0, 0};
        h.shadow_blur   = 5.0f;
        h.shadow_offset = {0.0f, 1.5f};
        m_->dl_.shape({{hx - kr, cy - kr}, {hx + kr, cy + kr}}, h);
    };
    draw_handle(nx0, m_->active_ == k_lo);
    draw_handle(nx1, m_->active_ == k_hi);

    const color vcolor = lerp(m_->style_.text_dim, m_->style_.text, a.hover);
    if (fl.has_label) {
        m_->dl_.text({fl.label_row.max.x - vsize.x - 1.0f, fl.label_row.min.y}, vcolor, vtext, f);
    } else {
        m_->dl_.text({fl.control.max.x - vsize.x, cy - vsize.y * 0.5f}, vcolor, vtext, f);
    }
    track_edit(*this, key, changed, m_->active_ == k_lo || m_->active_ == k_hi);
    return changed;
}

bool context::knob(std::string_view label, f32& value, f32 min_v, f32 max_v, f32 default_v, f32 diameter, int decimals)
{
    if (m_->cur_ == nullptr) { return false; }
    const font_id          f     = current_font();
    const f32              lh    = m_->font_.line_height(f);
    const id               key   = widget_id(*this, label);
    const std::string_view shown = visible_label(label);
    const f32              d     = std::max(diameter, 24.0f);
    const f32              r     = d * 0.5f;

    std::array<char, 32> buf{};
    const std::string_view vtext = format_fixed(buf, value, decimals);
    const f32 label_w = shown.empty() ? 0.0f : label_size(*this, f, shown).x;
    const f32 val_w   = m_->font_.measure(f, vtext).x;
    const f32 total_w = std::max({d + 10.0f, label_w, val_w});
    const f32 top_h   = shown.empty() ? 0.0f : lh + 3.0f;
    const f32 total_h = top_h + d + 4.0f + lh;

    const rect slot = layout_place(*this, {total_w, total_h});
    const vec2 center{slot.center().x, slot.min.y + top_h + r};
    const rect hit{{center.x - r - 2.0f, center.y - r - 2.0f}, {center.x + r + 2.0f, center.y + r + 2.0f}};
    const interaction in = interact(*this, key, hit);

    bool changed = false;
    value = std::clamp(value, min_v, max_v);
    if (item_double_clicked() && !std::isnan(default_v)) {
        const f32 clamped = std::clamp(default_v, min_v, max_v);
        if (clamped != value) { value = clamped; changed = true; }
    } else if (in.held && max_v > min_v && m_->input_.mouse_delta_.y != 0.0f) {
        const f32 sens = m_->input_.mod_shift_ ? 0.001f : (m_->input_.mod_alt_ ? 0.02f : 0.005f);
        const f32 next = std::clamp(value - m_->input_.mouse_delta_.y * sens * (max_v - min_v), min_v, max_v);
        if (next != value) { value = next; changed = true; }
    }

    anim_slot& a = anim_for(*this, key);
    a.hover  = approach(*this, a.hover, in.hovered || in.held ? 1.0f : 0.0f);
    a.active = approach(*this, a.active, in.held ? 1.0f : 0.0f);

    if (!shown.empty()) {
        label_draw(*this, {slot.center().x - label_w * 0.5f, slot.min.y}, m_->style_.text, shown, f);
    }

    // 270 deg sweep from bottom-left (135 deg) clockwise to bottom-right (405 deg)
    constexpr f32 pi      = 3.14159265358979323846f;
    constexpr f32 a_start = pi * 0.75f;
    constexpr f32 a_span  = pi * 1.50f;
    const f32     t       = max_v > min_v ? (value - min_v) / (max_v - min_v) : 0.0f;
    const f32     a_val   = a_start + t * a_span;

    m_->dl_.arc(center, r, a_start, a_start + a_span, darken(m_->style_.widget_bg, 0.25f), 3.0f);
    if (t > 0.001f) {
        m_->dl_.arc(center, r, a_start, a_val, lerp(m_->style_.accent, m_->style_.accent_hover, a.hover), 3.0f);
    }

    const f32 br = r - 5.0f;
    shape_style body;
    body.radius        = radii(br);
    body.fill_top      = lighten(m_->style_.widget_bg, 0.08f + 0.06f * a.hover);
    body.fill_bottom   = darken(m_->style_.widget_bg, 0.14f);
    body.border        = lerp(m_->style_.widget_border, m_->style_.accent, a.hover);
    body.border_width  = 1.0f + 0.5f * a.active;
    body.shadow        = m_->style_.shadow_blur > 0.0f ? color{0, 0, 0, 110} : color{0, 0, 0, 0};
    body.shadow_blur   = 6.0f;
    body.shadow_offset = {0.0f, 2.0f};
    m_->dl_.shape({{center.x - br, center.y - br}, {center.x + br, center.y + br}}, body);

    const vec2 dir{std::cos(a_val), std::sin(a_val)};
    m_->dl_.line(center + dir * (br * 0.28f), center + dir * (br * 0.82f),
                 lerp(m_->style_.text, m_->style_.accent, a.active), 2.0f);

    const std::string_view vtext2 = format_fixed(buf, value, decimals);
    const f32              vw2    = m_->font_.measure(f, vtext2).x;
    m_->dl_.text({slot.center().x - vw2 * 0.5f, center.y + r + 3.0f},
                 lerp(m_->style_.text_dim, m_->style_.text, a.hover), vtext2, f);

    track_edit(*this, key, changed, m_->active_ == key);
    return changed;
}

void context::progress_bar(f32 fraction, std::string_view overlay)
{
    if (m_->cur_ == nullptr) {
        return;
    }
    const font_id f = current_font();
    fraction = std::clamp(fraction, 0.0f, 1.0f);

    const f32  w = m_->layout_.next_width > 0.0f ? m_->layout_.next_width : m_->layout_.width;
    m_->layout_.next_width = 0.0f;
    const f32  h = m_->font_.line_height(f) + 6.0f;
    const rect r = layout_place(*this, {w, h});

    m_->dl_.shape(r, widget_shape(*this, m_->style_.widget_bg, h * 0.5f));

    if (fraction > 0.0f) {
        shape_style fill;
        fill.radius       = radii(h * 0.5f);
        fill.fill_top     = lighten(m_->style_.accent, m_->style_.gradient * 1.5f);
        fill.fill_bottom  = darken(m_->style_.accent, m_->style_.gradient);
        fill.border       = m_->style_.accent_hover;
        fill.border_width = m_->style_.border_width;
        m_->dl_.shape({r.min, {r.min.x + std::max(r.width() * fraction, h * 0.6f), r.max.y}}, fill);
    }

    std::array<char, 32> buf;
    std::string_view label = overlay;
    if (label.empty()) {
        const auto res = std::to_chars(buf.data(), buf.data() + buf.size() - 1, static_cast<int>(fraction * 100.0f + 0.5f));
        *res.ptr = '%';
        label = {buf.data(), res.ptr + 1};
    }
    const vec2 tsize = label_size(*this, f, label);
    label_draw(*this, {r.min.x + (r.width() - tsize.x) * 0.5f, r.min.y + (r.height() - tsize.y) * 0.5f}, m_->style_.text, label, f);
}

bool context::radio_button(std::string_view label, bool active)
{
    if (m_->cur_ == nullptr) {
        return false;
    }
    const font_id          f     = current_font();
    const id               key   = widget_id(*this, label);
    const std::string_view shown = visible_label(label);
    const vec2             ts    = shown.empty() ? vec2{0.0f, m_->font_.line_height(f)} : label_size(*this, f, shown);
    const f32              diam  = std::max(std::round(m_->font_.line_height(f) * 0.95f), 14.0f);
    const f32              gap   = shown.empty() ? 0.0f : 8.0f;
    const f32              h     = std::max(diam, ts.y) + 4.0f;
    const rect             r     = layout_place(*this, {diam + gap + ts.x, h});

    const interaction in   = interact(*this, key, r);
    const press_anim  anim = button_anim(*this, key, in);
    anim_slot&        sa   = anim_for(*this, key);
    sa.toggle = approach(*this, sa.toggle, active ? 1.0f : 0.0f);

    const vec2  center{r.min.x + diam * 0.5f, r.min.y + r.height() * 0.5f};
    const f32   rad = diam * 0.5f;
    const color ring_fill = lerp(m_->style_.widget_bg, m_->style_.widget_hover, anim.hover);
    const color ring_col  = lerp(m_->style_.widget_border, m_->style_.accent, std::max(sa.toggle, anim.hover * 0.6f));
    m_->dl_.circle_filled(center, rad, ring_fill);
    m_->dl_.circle(center, rad, ring_col, std::max(m_->style_.border_width, 1.25f));
    if (sa.toggle > 0.02f) {
        m_->dl_.circle_filled(center, (rad - 3.5f) * sa.toggle, m_->style_.accent);
    }
    if (!shown.empty()) {
        label_draw(*this, {r.min.x + diam + gap, r.min.y + (r.height() - ts.y) * 0.5f}, m_->style_.text, shown, f);
    }
    return in.pressed;
}

bool context::radio_button(std::string_view label, int& value, int option)
{
    const bool clicked = radio_button(label, value == option);
    if (clicked && value != option) {
        value = option;
        return true;
    }
    return false;
}

bool context::segmented(std::string_view id_label, const item_list& items, int& current)
{
    if (m_->cur_ == nullptr || items.empty()) {
        return false;
    }
    const font_id f = current_font();
    const id      key = widget_id(*this, id_label);
    const f32     w   = m_->layout_.next_width > 0.0f ? m_->layout_.next_width : m_->layout_.width;
    m_->layout_.next_width = 0.0f;
    const f32     h   = frame_height();
    const rect    bar = layout_place(*this, {w, h});

    shape_style outer;
    outer.radius       = m_->style_.corner_radii(m_->style_.rounding);
    outer.corner_style = m_->style_.corner_styles();
    outer.fill_top     = darken(m_->style_.widget_bg, 0.22f);
    outer.fill_bottom  = outer.fill_top;
    outer.border       = m_->style_.widget_border;
    outer.border_width = m_->style_.border_width;
    m_->dl_.shape(bar, outer);

    const std::size_t n     = items.size();
    const f32         seg_w = bar.width() / static_cast<f32>(n);
    bool changed = false;
    int  hovered_i = -1;
    push_id_value(*this, key);
    for (std::size_t i = 0; i < n; ++i) {
        const rect cell{{bar.min.x + seg_w * static_cast<f32>(i), bar.min.y},
                        {i + 1 == n ? bar.max.x : bar.min.x + seg_w * static_cast<f32>(i + 1), bar.max.y}};
        push_id(static_cast<u64>(i));
        const id skey = current_seed(*this);
        pop_id();
        const interaction in = interact(*this, skey, cell);
        const bool sel = static_cast<int>(i) == current;
        if (in.hovered) { hovered_i = static_cast<int>(i); }
        if (in.pressed && !sel) {
            current = static_cast<int>(i);
            changed = true;
        }
        if (!sel && in.hovered) {
            const rect pill = cell.expanded(-2.0f);
            shape_style bg;
            bg.radius       = m_->style_.corner_radii(std::max(m_->style_.rounding - 2.0f, 2.0f));
            bg.corner_style = m_->style_.corner_styles();
            bg.fill_top     = m_->style_.widget_hover.scaled_alpha(0.65f);
            bg.fill_bottom  = bg.fill_top;
            m_->dl_.shape(pill, bg);
        }
    }
    pop_id();

    // spring-animated active indicator pill (snaps under reduce_motion)
    if (current >= 0 && current < static_cast<int>(n)) {
        anim_slot& sa = anim_for(*this, key);
        const f32  target_idx = static_cast<f32>(current);
        if (!sa.custom_init || m_->style_.reduce_motion) {
            sa.custom      = target_idx;
            sa.custom_vel  = 0.0f;
            sa.custom_init = true;
        } else if (step_spring_scalar(sa.custom, sa.custom_vel, target_idx, spring_params::snappy(), m_->dt_)) {
            m_->anim_moved_ = true;
        }
        const f32 px0 = bar.min.x + std::clamp(sa.custom, 0.0f, static_cast<f32>(n - 1)) * seg_w;
        const rect pill = rect{{px0, bar.min.y}, {std::min(px0 + seg_w, bar.max.x), bar.max.y}}.expanded(-2.0f);
        shape_style bg;
        bg.radius       = m_->style_.corner_radii(std::max(m_->style_.rounding - 2.0f, 2.0f));
        bg.corner_style = m_->style_.corner_styles();
        bg.fill_top     = m_->style_.accent;
        bg.fill_bottom  = darken(m_->style_.accent, 0.12f);
        m_->dl_.shape(pill, bg);
    }

    const color active_fg = contrast_fg_for(m_->style_.accent);
    for (std::size_t i = 0; i < n; ++i) {
        const rect cell{{bar.min.x + seg_w * static_cast<f32>(i), bar.min.y},
                        {i + 1 == n ? bar.max.x : bar.min.x + seg_w * static_cast<f32>(i + 1), bar.max.y}};
        const std::string_view label = items[i];
        const vec2  ts  = label_size(*this, f, label);
        const bool  sel = static_cast<int>(i) == current;
        const color tc  = sel ? active_fg : (static_cast<int>(i) == hovered_i ? m_->style_.text : m_->style_.text_dim);
        label_draw(*this, {cell.min.x + (cell.width() - ts.x) * 0.5f, cell.min.y + (cell.height() - ts.y) * 0.5f}, tc, label, f);
    }
    return changed;
}

bool context::splitter(std::string_view id_label, f32& size, f32 min_size, f32 max_size, bool vertical, f32 length)
{
    if (m_->cur_ == nullptr) {
        return false;
    }
    const id  key       = widget_id(*this, id_label);
    constexpr f32 thick = 6.0f;
    f32 span = length;
    if (span <= 0.0f) {
        if (vertical) {
            const f32 next_y = m_->layout_.same_line && !m_->layout_.first ? m_->layout_.line_top : layout_next_y(*this);
            span = m_->layout_.bound_bottom > next_y ? m_->layout_.bound_bottom - next_y : 120.0f;
        } else {
            span = m_->layout_.width;
        }
    }
    span = std::max(span, 16.0f);
    const rect r = layout_place(*this, vertical ? vec2{thick, span} : vec2{span, thick});

    const interaction in = interact(*this, key, r.expanded(1.5f));
    if (in.hovered || in.held) {
        m_->cursor_ = vertical ? cursor_kind::resize_ew : cursor_kind::resize_ns;
    }
    bool changed = false;
    if (in.held) {
        const f32 delta = vertical ? m_->input_.mouse_delta_.x : m_->input_.mouse_delta_.y;
        const f32 lo    = std::min(min_size, max_size);
        const f32 hi    = std::max(min_size, max_size);
        const f32 next  = std::clamp(size + delta, lo, hi);
        if (next != size) {
            size    = next;
            changed = true;
        }
    }
    const press_anim anim = button_anim(*this, key, in);
    const color col = lerp(m_->style_.border, m_->style_.accent, in.held ? 1.0f : 0.75f * anim.hover);
    const rect  bar = vertical ? rect{{r.min.x + 2.0f, r.min.y + 2.0f}, {r.max.x - 2.0f, r.max.y - 2.0f}}
                               : rect{{r.min.x + 2.0f, r.min.y + 2.0f}, {r.max.x - 2.0f, r.max.y - 2.0f}};
    m_->dl_.rect_filled(bar, col.scaled_alpha(in.held ? 0.95f : 0.45f + 0.45f * anim.hover));
    return changed;
}

bool context::search_input(std::string_view label, std::string& query, std::string_view hint)
{
    const std::string_view ph = hint.empty() ? ui_str(m_->strings_.filter_hint, "type to filter") : hint;
    return input_text(label, query, ph, input_flags::clear_button);
}

void context::separator()
{
    if (m_->cur_ == nullptr) {
        return;
    }
    const rect r = layout_place(*this, {m_->layout_.width, 1.0f});
    m_->dl_.rect_filled(r, m_->style_.border);
}

void context::separator(std::string_view label)
{
    if (m_->cur_ == nullptr) {
        return;
    }
    if (label.empty()) {
        separator();
        return;
    }
    const font_id f  = current_font();
    const vec2    ts = label_size(*this, f, label);
    const rect    r  = layout_place(*this, {m_->layout_.width, ts.y});
    const f32     y  = std::floor(r.min.y + r.height() * 0.5f);
    constexpr f32 lead = 12.0f;
    constexpr f32 pad  = 6.0f;
    m_->dl_.rect_filled({{r.min.x, y}, {std::min(r.min.x + lead, r.max.x), y + 1.0f}}, m_->style_.border);
    const f32 tx = r.min.x + lead + pad;
    label_draw(*this, {tx, r.min.y}, m_->style_.text_dim, label, f);
    const f32 rx = tx + ts.x + pad;
    if (rx < r.max.x) {
        m_->dl_.rect_filled({{rx, y}, {r.max.x, y + 1.0f}}, m_->style_.border);
    }
}

void context::spacing(f32 height)
{
    if (m_->cur_ == nullptr) {
        return;
    }
    (void)layout_place(*this, {0.0f, height > 0.0f ? height : m_->style_.item_spacing});
}

// page transitions -------------------------------------------------------

transition_scope::~transition_scope()
{
    ctx_->pop_alpha();
}

f32 internal::layout_next_y(const context& ui) noexcept
{
    auto& m = context_access::of(ui);
    const layout_state& l = m.layout_;
    if (l.same_line && !l.first) {
        return l.line_top;
    }
    return l.first ? l.origin.y : l.line_top + l.line_h + m.style_.item_spacing;
}

transition_scope context::page_transition(std::string_view key, int page, f32 slide)
{
    anim_slot& a = anim_for(*this, widget_id(*this, key));
    const f32 pf = static_cast<f32>(page);
    if (!a.custom_init) {
        a.custom_init = true;
        a.custom      = pf;
        a.toggle      = 1.0f;
    } else if (a.custom != pf) {
        a.custom = pf; // a new page: start the fade over
        a.toggle = 0.0f;
    } else {
        a.toggle = approach(*this, a.toggle, 1.0f, m_->style_.anim_speed * 0.65f);
    }
    const f32 t = smooth(std::clamp(a.toggle, 0.0f, 1.0f));

    m_->dl_.push_alpha(t);
    if (m_->layout_.first) {
        m_->layout_.origin.y += (1.0f - t) * slide;
    }
    return transition_scope{*this};
}

} // namespace strata
