// semantic UI tree, deterministic action queue, JSON export, and automated UX auditor

#include "strata/context.hpp"
#include "strata/themes.hpp"

#include "context_impl.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>

namespace strata {

namespace {

[[nodiscard]] std::string_view role_name(semantic_role r) noexcept
{
    switch (r) {
    case semantic_role::window:     return "window";
    case semantic_role::button:     return "button";
    case semantic_role::checkbox:   return "checkbox";
    case semantic_role::toggle:     return "toggle";
    case semantic_role::radio:      return "radio";
    case semantic_role::slider:     return "slider";
    case semantic_role::text_input: return "text_input";
    case semantic_role::combo:      return "combo";
    case semantic_role::tab:        return "tab";
    case semantic_role::selectable: return "selectable";
    case semantic_role::tree_item:  return "tree_item";
    case semantic_role::menu_item:  return "menu_item";
    case semantic_role::custom:     return "custom";
    default:                        return "unknown";
    }
}

void append_json_string(std::string& out, std::string_view s)
{
    out.push_back('"');
    for (const char c : s) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (static_cast<u8>(c) < 0x20u) {
                out += std::format("\\u{:04x}", static_cast<u32>(static_cast<u8>(c)));
            } else {
                out.push_back(c);
            }
            break;
        }
    }
    out.push_back('"');
}

[[nodiscard]] const std::vector<semantic_node>& active_nodes(const internal::semantic_state& s) noexcept
{
    // during end_frame / post-frame inspection, `cur` holds the just-finished frame;
    // mid-frame before any nodes are emitted, fall back to `prev`
    return !s.cur.empty() ? s.cur : s.prev;
}

} // namespace

void context::set_semantics_enabled(bool on) noexcept
{
    m_->sem_.enabled = on;
    if (!on) {
        m_->sem_.cur.clear();
        m_->sem_.prev.clear();
        m_->sem_.labels.clear();
        m_->sem_.action_count = 0;
    }
}

bool context::semantics_enabled() const noexcept { return m_->sem_.enabled; }

std::span<const semantic_node> context::semantic_tree() const noexcept
{
    const auto& nodes = active_nodes(m_->sem_);
    return {nodes.data(), nodes.size()};
}

const semantic_node* context::find_semantic(std::string_view label, semantic_role role) const noexcept
{
    for (const semantic_node& n : semantic_tree()) {
        if (role != semantic_role::unknown && n.role != role) { continue; }
        if (n.name() == label) { return &n; }
    }
    return nullptr;
}

void context::queue_semantic_action(id target, semantic_action_kind action)
{
    m_->sem_.queue_action(target, action);
}

std::vector<semantic_audit_issue> context::audit_ui() const
{
    std::vector<semantic_audit_issue> out;
    const auto nodes = semantic_tree();

    // 1. APCA perceptual contrast audit on active theme
    const color base{m_->style_.window_bg.r, m_->style_.window_bg.g, m_->style_.window_bg.b, 255};
    const f32   lc_text = themes::apca_contrast(m_->style_.text, base);
    if (std::abs(lc_text) < 60.0f) {
        out.push_back({"contrast", 0, 0,
                       std::format("text on window_bg APCA Lc = {:.1f} (recommended |Lc| >= 60)", lc_text)});
    }
    const f32 lc_accent = themes::apca_contrast(m_->style_.accent, base);
    if (std::abs(lc_accent) < 42.0f) {
        out.push_back({"contrast", 0, 0,
                       std::format("accent on window_bg APCA Lc = {:.1f} (recommended |Lc| >= 42)", lc_accent)});
    }

    // 2. Interactive node overlap & zero-size checks within each window
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const semantic_node& a = nodes[i];
        if (a.role == semantic_role::window) { continue; }
        const bool a_clipped = has_semantic_flag(a.flags, semantic_flags::clipped);
        if (!a_clipped && (a.bounds.width() < 1.0f || a.bounds.height() < 1.0f)) {
            out.push_back({"degenerate", a.key, 0,
                           std::format("{} '{}' has zero-area bounds", role_name(a.role), a.name())});
            continue;
        }
        if (a_clipped || a.name().empty()) { continue; }

        for (std::size_t j = i + 1; j < nodes.size(); ++j) {
            const semantic_node& b = nodes[j];
            if (b.role == semantic_role::window || b.window != a.window || b.key == a.key) { continue; }
            if (has_semantic_flag(b.flags, semantic_flags::clipped) || b.name().empty()) { continue; }
            const rect ov = a.bounds.intersect(b.bounds);
            if (ov.width() >= 2.0f && ov.height() >= 2.0f) {
                // ignore intentional parent/child containment where one fully wraps the other (e.g. card / row accessories)
                const bool a_in_b = ov == a.bounds;
                const bool b_in_a = ov == b.bounds;
                if (a_in_b || b_in_a) { continue; }
                out.push_back({"overlap", a.key, b.key,
                               std::format("'{}' ({}) overlaps '{}' ({}) by {:.0f}x{:.0f} px",
                                           a.name(), role_name(a.role), b.name(), role_name(b.role),
                                           ov.width(), ov.height())});
                if (out.size() >= 64) { return out; }
            }
        }
    }
    return out;
}

std::string context::semantic_json() const
{
    const auto nodes  = semantic_tree();
    const auto issues = audit_ui();
    const color base{m_->style_.window_bg.r, m_->style_.window_bg.g, m_->style_.window_bg.b, 255};
    const f32   lc_text   = themes::apca_contrast(m_->style_.text, base);
    const f32   lc_accent = themes::apca_contrast(m_->style_.accent, base);

    std::string out;
    out.reserve(nodes.size() * 140 + 512);
    out += std::format("{{\n  \"frame\": {},\n  \"display\": [{:.1f}, {:.1f}],\n",
                       m_->frame_, m_->display_.x, m_->display_.y);
    out += std::format("  \"theme_apca\": {{\"text_lc\": {:.1f}, \"accent_lc\": {:.1f}}},\n", lc_text, lc_accent);
    out += "  \"nodes\": [\n";
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const semantic_node& n = nodes[i];
        out += std::format("    {{\"id\": \"{:016x}\", \"window\": \"{:016x}\", \"role\": \"{}\", \"label\": ",
                           n.key, n.window, role_name(n.role));
        append_json_string(out, n.name());
        out += std::format(", \"bounds\": [{:.1f}, {:.1f}, {:.1f}, {:.1f}]",
                           n.bounds.min.x, n.bounds.min.y, n.bounds.width(), n.bounds.height());
        if (!n.value_text().empty()) {
            out += ", \"value\": ";
            append_json_string(out, n.value_text());
        }
        if (n.has_range) {
            out += std::format(", \"range\": [{:.4g}, {:.4g}]", n.num_min, n.num_max);
        }
        if (n.flags != semantic_flags::none) {
            out += ", \"flags\": [";
            bool first = true;
            const auto add_f = [&](semantic_flags f, std::string_view name) {
                if (has_semantic_flag(n.flags, f)) {
                    if (!first) { out += ", "; }
                    out.push_back('"');
                    out += name;
                    out.push_back('"');
                    first = false;
                }
            };
            add_f(semantic_flags::hovered,  "hovered");
            add_f(semantic_flags::held,     "held");
            add_f(semantic_flags::pressed,  "pressed");
            add_f(semantic_flags::focused,  "focused");
            add_f(semantic_flags::disabled, "disabled");
            add_f(semantic_flags::checked,  "checked");
            add_f(semantic_flags::selected, "selected");
            add_f(semantic_flags::expanded, "expanded");
            add_f(semantic_flags::clipped,  "clipped");
            out += "]";
        }
        out += (i + 1 < nodes.size()) ? "},\n" : "}\n";
    }
    out += "  ],\n  \"audit\": [\n";
    for (std::size_t i = 0; i < issues.size(); ++i) {
        const semantic_audit_issue& is = issues[i];
        out += std::format("    {{\"kind\": \"{}\", \"a\": \"{:016x}\", \"b\": \"{:016x}\", \"detail\": ",
                           is.kind, is.a, is.b);
        append_json_string(out, is.detail);
        out += (i + 1 < issues.size()) ? "},\n" : "}\n";
    }
    out += "  ]\n}\n";
    return out;
}

} // namespace strata
