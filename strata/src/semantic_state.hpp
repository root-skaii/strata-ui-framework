#pragma once

// internal: live semantic UI tree and deterministic action queue behind context::impl::sem_.
// only populated while enabled (one branch per widget when off).

#include "strata/context.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <string_view>
#include <vector>

namespace strata::internal {

struct semantic_state {
    static constexpr std::size_t max_nodes   = 16384;
    static constexpr std::size_t max_actions = 16;

    struct label_entry {
        id                   key{};
        std::array<char, 64> text{};
        u8                   len{};
    };

    struct pending_action {
        id                   target{};
        semantic_action_kind kind{semantic_action_kind::click};
    };

    bool                        enabled{};
    std::vector<semantic_node>  cur;
    std::vector<semantic_node>  prev;
    std::vector<label_entry>    labels;
    std::array<pending_action, max_actions> actions{};
    u32                                     action_count{};

    void begin_frame()
    {
        prev.swap(cur);
        cur.clear();
        labels.clear();
    }

    void queue_action(id target, semantic_action_kind kind) noexcept
    {
        if (target == 0 || action_count >= max_actions) { return; }
        actions[action_count++] = {target, kind};
    }

    [[nodiscard]] bool take_action(id target, semantic_action_kind& out_kind) noexcept
    {
        for (u32 i = 0; i < action_count; ++i) {
            if (actions[i].target == target) {
                out_kind = actions[i].kind;
                actions[i] = actions[--action_count];
                return true;
            }
        }
        return false;
    }

    void note_label(id key, std::string_view s)
    {
        if (labels.size() >= max_nodes) { return; }
        label_entry e;
        e.key = key;
        e.len = static_cast<u8>(std::min(s.size(), e.text.size()));
        std::copy_n(s.data(), e.len, e.text.begin());
        labels.push_back(e);
    }

    void note_window(id key, std::string_view title, const rect& bounds)
    {
        if (cur.size() >= max_nodes) { return; }
        semantic_node n;
        n.key    = key;
        n.window = key;
        n.role   = semantic_role::window;
        n.bounds = bounds;
        n.label_len = static_cast<u8>(std::min(title.size(), n.label.size()));
        std::copy_n(title.data(), n.label_len, n.label.begin());
        cur.push_back(n);
    }

    void note_item(id key, const rect& raw_bounds, const rect& clipped, id window, semantic_flags flags)
    {
        if (cur.size() >= max_nodes) { return; }
        semantic_node n;
        n.key    = key;
        n.window = window;
        n.role   = semantic_role::custom;
        n.bounds = clipped.empty() ? raw_bounds : clipped;
        if (clipped.empty()) { flags = flags | semantic_flags::clipped; }
        n.flags  = flags;
        for (auto i = labels.rbegin(); i != labels.rend(); ++i) {
            if (i->key == key) {
                n.label     = i->text;
                n.label_len = i->len;
                break;
            }
        }
        cur.push_back(n);
    }

    [[nodiscard]] semantic_node* find_cur(id key) noexcept
    {
        for (auto i = cur.rbegin(); i != cur.rend(); ++i) {
            if (i->key == key) { return &(*i); }
        }
        return nullptr;
    }

    void annotate(id key, semantic_role role, semantic_flags extra = semantic_flags::none,
                  std::string_view val = {}) noexcept
    {
        if (semantic_node* n = find_cur(key)) {
            n->role  = role;
            n->flags = n->flags | extra;
            if (!val.empty()) {
                n->value_len = static_cast<u8>(std::min(val.size(), n->value.size()));
                std::copy_n(val.data(), n->value_len, n->value.begin());
            }
        }
    }

    void annotate_range(id key, semantic_role role, f32 val, f32 lo, f32 hi) noexcept
    {
        if (semantic_node* n = find_cur(key)) {
            n->role      = role;
            n->num_value = val;
            n->num_min   = lo;
            n->num_max   = hi;
            n->has_range = true;
            char buf[32];
            const int len = std::snprintf(buf, sizeof buf, "%.3g", static_cast<double>(val));
            if (len > 0) {
                n->value_len = static_cast<u8>(std::min<std::size_t>(static_cast<std::size_t>(len), n->value.size()));
                std::copy_n(buf, n->value_len, n->value.begin());
            }
        }
    }
};

} // namespace strata::internal
