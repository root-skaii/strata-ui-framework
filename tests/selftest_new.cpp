// clip / alpha stacks failing safely, text needing several draw commands, horizontal scrolling, rich-text links,
// duplicate-id detection and the idle predicates.

#include "selftest_common.hpp"
#include "strata/backend/software.hpp"

namespace {

void test_stack_overflow()
{
    std::fprintf(stderr, "[draw list: clip / alpha stacks fail safely]\n");
    harness h;
    h.frames([&] {}, 1);
    font_atlas atlas = font_atlas::build().value();
    draw_list  dl;
    dl.begin({800, 600}, atlas, 1.0f);

    // pushing past the fixed clip stack must not corrupt the levels that fit
    // (every later pop must restore the right rect).
    const rect outer{{100, 100}, {400, 400}};
    dl.push_clip(outer);
    const rect at_one = dl.clip();
    CHECK(at_one == outer);

    // 200 nested pushes, far past the capacity, then unwind all of them
    for (int i = 0; i < 200; ++i) {
        dl.push_clip({{110.0f + static_cast<f32>(i), 110.0f}, {390.0f, 390.0f}});
    }
    CHECK(dl.clip_stack_overflows() > 0); // it reports that it ran out ...
    for (int i = 0; i < 200; ++i) {
        dl.pop_clip();
    }
    CHECK(dl.clip() == at_one); // ... and the level that did fit is exactly where it was
    dl.pop_clip();
    CHECK(dl.clip().min.x == 0.0f && dl.clip().min.y == 0.0f); // back to the whole display

    // the alpha stack the same way: unwinding has to land back on 1
    dl.push_alpha(0.5f);
    CHECK(near_eq(dl.alpha(), 0.5f, 0.01f));
    for (int i = 0; i < 100; ++i) { dl.push_alpha(0.9f); }
    CHECK(dl.alpha_stack_overflows() > 0);
    for (int i = 0; i < 100; ++i) { dl.pop_alpha(); }
    CHECK(near_eq(dl.alpha(), 0.5f, 0.01f));
    dl.pop_alpha();
    CHECK(near_eq(dl.alpha(), 1.0f, 0.01f));

    // begin() clears the counters for the new frame
    dl.begin({800, 600}, atlas, 1.0f);
    CHECK(dl.clip_stack_overflows() == 0 && dl.alpha_stack_overflows() == 0);
}

void test_long_text_chunks()
{
    std::fprintf(stderr, "[draw list: text longer than one draw command]\n");
    harness h;
    h.frames([&] {}, 1);
    font_atlas atlas = font_atlas::build().value();
    draw_list  dl;
    // big enough that nothing is clipped: this measures emitted glyphs, not culling
    dl.begin({20000, 20000}, atlas, 1.0f);

    // one command indexes at most 65536 vertices (16384 glyphs), so longer text must split across commands without
    // losing glyphs. many short lines, because one long line would mostly be culled off the right.
    constexpr std::size_t per_line = 40;
    constexpr std::size_t lines    = 750;
    constexpr std::size_t glyphs   = per_line * lines; // 30000
    std::string many;
    for (std::size_t i = 0; i < lines; ++i) {
        if (i != 0) { many.push_back('\n'); }
        many.append(per_line, 'm');
    }
    dl.text({0, 0}, color{255, 255, 255, 255}, many);
    const draw_data dd = dl.data();
    CHECK(dd.vertices.size() == glyphs * 4);
    CHECK(dd.indices.size() == glyphs * 6);
    CHECK(dd.commands.size() >= 2); // it did split

    // every command's indices stay within 16 bits relative to its own vtx_offset (the point of splitting)
    bool in_range = true;
    std::size_t total = 0;
    for (const draw_cmd& c : dd.commands) {
        total += c.idx_count;
        const std::size_t span = (c.vtx_offset <= dd.vertices.size() ? dd.vertices.size() - c.vtx_offset : 0);
        for (u32 k = 0; k < c.idx_count; ++k) {
            if (dd.indices[c.idx_offset + k] >= std::min<std::size_t>(span, max_command_vertices)) {
                in_range = false;
                break;
            }
        }
        if (!in_range) { break; }
    }
    CHECK(in_range);
    CHECK(total == dd.indices.size()); // the commands cover the index buffer exactly, with no gaps

    // ... and a bold run, which emits two quads per glyph and so splits twice as often
    dl.begin({20000, 20000}, atlas, 1.0f);
    dl.text({0, 0}, color{255, 255, 255, 255}, many, 0, text_flags::bold);
    CHECK(dl.data().vertices.size() == glyphs * 8);
    CHECK(!dl.overflowed());
}

void test_horizontal_scroll()
{
    std::fprintf(stderr, "[horizontal scrolling in child regions]\n");
    harness h;
    f32 seen_max = 0.0f;
    f32 seen_x   = 0.0f;
    // a child 200 wide holding an 800-wide item: 600 of overflow
    const auto build = [&] {
        if (auto w = h.ui.window("t", {0, 0}, {400, 300}, plain_window)) {
            if (h.ui.begin_child("pane", {200, 120}, child_flags::horizontal | child_flags::frame)) {
                seen_max = h.ui.scroll_max_x();
                seen_x   = h.ui.scroll_x();
                h.ui.set_next_item_width(800.0f);
                h.ui.button("wide");
                h.ui.end_child();
            }
        }
    };
    h.frames(build, 3);
    CHECK(seen_max > 400.0f); // it noticed the overflow (content 800 vs a ~186 wide view)
    CHECK(near_eq(seen_x, 0.0f, 0.5f));

    // a tilt wheel over the pane scrolls it sideways
    h.scroll_x({80, 80}, 2.0f, build);
    CHECK(seen_x > 0.0f);
    const f32 after_wheel = seen_x;

    // ... and shift + the ordinary wheel does the same
    h.modifiers(false, true);
    h.scroll({80, 80}, -1.0f, build);
    h.modifiers();
    h.frames(build, 2);
    CHECK(seen_x > after_wheel);

    // set_scroll_x is clamped to the content on the next frame
    const auto build_set = [&] {
        if (auto w = h.ui.window("t", {0, 0}, {400, 300}, plain_window)) {
            if (h.ui.begin_child("pane", {200, 120}, child_flags::horizontal | child_flags::frame)) {
                h.ui.set_scroll_x(100000.0f);
                h.ui.set_next_item_width(800.0f);
                h.ui.button("wide");
                h.ui.end_child();
            }
        }
    };
    h.frames(build_set, 2);
    h.frames(build, 2);
    CHECK(seen_x <= seen_max + 0.5f && seen_x > 0.0f);

    // without the flag there is no horizontal scrolling at all
    f32 plain_max = -1.0f;
    h.frames([&] {
        if (auto w = h.ui.window("t2", {0, 0}, {400, 300}, plain_window)) {
            if (h.ui.begin_child("plain", {200, 120})) {
                plain_max = h.ui.scroll_max_x();
                h.ui.set_next_item_width(800.0f);
                h.ui.button("wide");
                h.ui.end_child();
            }
        }
    }, 3);
    CHECK(plain_max == 0.0f);
}

void test_horizontal_scroll_window_and_table()
{
    std::fprintf(stderr, "[horizontal scrolling in windows and tables]\n");
    {
        harness h;
        f32 seen_max = 0.0f;
        f32 seen_x   = 0.0f;
        const auto build = [&] {
            if (auto w = h.ui.window("hw", {0, 0}, {300, 200}, plain_window | window_flags::horizontal)) {
                seen_max = h.ui.scroll_max_x();
                seen_x   = h.ui.scroll_x();
                h.ui.set_next_item_width(900.0f);
                h.ui.button("wide");
            }
        };
        h.frames(build, 3);
        CHECK(seen_max > 500.0f);
        CHECK(near_eq(seen_x, 0.0f, 0.5f));
        h.scroll_x({100, 60}, 2.0f, build);
        CHECK(seen_x > 0.0f);
        const f32 after_wheel = seen_x;
        h.modifiers(false, true);
        h.scroll({100, 60}, -1.0f, build);
        h.modifiers();
        h.frames(build, 2);
        CHECK(seen_x > after_wheel);
        h.frames([&] {
            if (auto w = h.ui.window("hw", {0, 0}, {300, 200}, plain_window | window_flags::horizontal)) {
                h.ui.set_scroll_x(100000.0f);
                h.ui.set_next_item_width(900.0f);
                h.ui.button("wide");
            }
        }, 2);
        h.frames(build, 2);
        CHECK(seen_x > 0.0f && seen_x <= seen_max + 0.5f);

        // without the flag, or with content that fits, nothing scrolls
        f32 plain_max = -1.0f, fits_max = -1.0f;
        h.frames([&] {
            if (auto w = h.ui.window("plain", {0, 0}, {300, 200}, plain_window)) {
                plain_max = h.ui.scroll_max_x();
                h.ui.set_next_item_width(900.0f);
                h.ui.button("wide");
            }
            if (auto w = h.ui.window("fits", {320, 0}, {300, 200}, plain_window | window_flags::horizontal)) {
                fits_max = h.ui.scroll_max_x();
                h.ui.button("small");
            }
        }, 3);
        CHECK(plain_max == 0.0f);
        CHECK(fits_max == 0.0f);
    }
    {
        harness h;
        std::string layout;
        const auto build = [&] {
            if (auto w = h.ui.window("tw", {0, 0}, {400, 300}, plain_window)) {
                if (h.ui.begin_table("tbl", 3, table_default | table_flags::scroll_x)) {
                    h.ui.table_setup_column("a", 300);
                    h.ui.table_setup_column("b", 300);
                    h.ui.table_setup_column("c", 300);
                    (void)h.ui.table_headers_row();
                    for (int i = 0; i < 3; ++i) {
                        h.ui.table_next_row();
                        for (int c = 0; c < 3; ++c) { h.ui.table_next_column(); h.ui.text("cell"); }
                    }
                    h.ui.end_table();
                }
                layout = h.ui.table_save_layout("tbl");
            }
        };
        h.frames(build, 3);
        CHECK(layout.find("span=900") != std::string::npos); // the fixed widths add up to more than the 370 px table
        h.scroll_x({100, 60}, 2.0f, build);
        h.frames(build, 2);
        h.frames(build, 1);
    }
}

void test_rich_links()
{
    std::fprintf(stderr, "[rich text links]\n");
    harness h;
    std::string clicked;
    std::string hovered;
    const auto build = [&] {
        if (auto w = h.ui.window("t", {0, 0}, {420, 200}, plain_window)) {
            h.ui.rich_text("go to <a=https://example.com>the manual</a> now");
            if (!h.ui.rich_link_clicked().empty()) { clicked.assign(h.ui.rich_link_clicked()); }
            if (!h.ui.rich_link_hovered().empty()) { hovered.assign(h.ui.rich_link_hovered()); }
        }
    };
    h.frames(build, 2);
    CHECK(clicked.empty() && hovered.empty()); // nothing under the pointer yet

    // the link: content starts one padding in, after "go to " on the first line
    const f32 pad = h.ui.theme().padding;
    const f32 pre = h.ui.font().measure(0, "go to ").x;
    const f32 mid = pad + pre + h.ui.font().measure(0, "the manual").x * 0.5f;
    const f32 y   = pad + h.ui.font().line_height(0) * 0.5f;
    h.click({mid, y}, build);
    CHECK(clicked == "https://example.com");
    CHECK(hovered == "https://example.com");

    // the frame after the click reports nothing again: it is an event, not a state
    clicked.clear();
    h.frames(build, 1);
    CHECK(clicked.empty());

    // clicking the plain text before the link is not a link click
    clicked.clear();
    h.click({pad + 2.0f, y}, build);
    CHECK(clicked.empty());

    // a link in a widget's caption is drawn but the widget owns the click
    bool pressed = false;
    std::string from_button;
    const auto button_build = [&] {
        if (auto w = h.ui.window("b", {0, 0}, {420, 200}, plain_window)) {
            auto rich = h.ui.rich_labels();
            if (h.ui.button("save <a=cmd:help>?</a>")) { pressed = true; }
            if (!h.ui.rich_link_clicked().empty()) { from_button.assign(h.ui.rich_link_clicked()); }
        }
    };
    h.frames(button_build, 2);
    h.click({pad + 20.0f, pad + h.ui.frame_height() * 0.5f}, button_build);
    CHECK(pressed);
    CHECK(from_button.empty());
}

void test_id_collisions()
{
    std::fprintf(stderr, "[duplicate widget ids are reported]\n");
    harness h;
    // two same-label buttons in one scope share an id, hence hover / press state
    h.frames([&] {
        if (auto w = h.ui.window("t", {0, 0}, {300, 200}, plain_window)) {
            h.ui.button("save");
            h.ui.button("save");
        }
    }, 2);
#ifndef NDEBUG
    CHECK(h.ui.stats().id_collisions >= 1);
    CHECK(h.ui.id_collision_label() == "save");
#endif

    // "##suffix" and push_id are the two ways out, and neither reports anything
    h.frames([&] {
        if (auto w = h.ui.window("t", {0, 0}, {300, 200}, plain_window)) {
            h.ui.button("save##first");
            h.ui.button("save##second");
            for (int i = 0; i < 3; ++i) {
                h.ui.push_id(i);
                h.ui.button("row");
                h.ui.pop_id();
            }
        }
    }, 2);
    CHECK(h.ui.stats().id_collisions == 0);
    CHECK(h.ui.id_collision() == 0);
}

void test_idle_predicates()
{
    std::fprintf(stderr, "[frame_unchanged / can_idle]\n");
    harness h;
    int counter = 0;
    const auto steady = [&] {
        if (auto w = h.ui.window("t", {0, 0}, {300, 200}, plain_window)) {
            h.ui.text("nothing moves here");
        }
    };
    // the pointer is off-screen in the harness, so nothing hovers and nothing animates
    h.frames(steady, 12);
    CHECK(h.ui.frame_unchanged());
    CHECK(!h.ui.animations_settling());
    CHECK(h.ui.can_idle());
    CHECK(h.ui.stats().unchanged);

    // content that changes is reported as changed
    const auto changing = [&] {
        if (auto w = h.ui.window("t", {0, 0}, {300, 200}, plain_window)) {
            h.ui.textf("frame {}", ++counter);
        }
    };
    h.frames(changing, 3);
    CHECK(!h.ui.frame_unchanged());
    CHECK(!h.ui.can_idle());

    // invalidate() forces the next frame to count as changed even when it is identical
    h.frames(steady, 6);
    CHECK(h.ui.frame_unchanged());
    h.ui.invalidate();
    h.frames(steady, 1);
    CHECK(!h.ui.frame_unchanged());
    h.frames(steady, 1);
    CHECK(h.ui.frame_unchanged());

    // a live toast keeps requesting frames: its timer runs even though the geometry does not change
    h.ui.toast("hello");
    h.frames(steady, 3);
    CHECK(h.ui.animations_settling());
    CHECK(!h.ui.can_idle());
    h.ui.clear_toasts();
    h.frames(steady, 4);
    CHECK(h.ui.can_idle());

    // the content hash reaches the renderer through render_data
    CHECK(h.ui.render_data().content_hash != 0);
}

void test_corner_shapes_and_software_sdf()
{
    std::fprintf(stderr, "[corner shapes: chamfer / squircle / scoop / mixed / erf shadow]\n");
    font_atlas atlas = font_atlas::build().value();
    software_renderer sw;
    CHECK(sw.create(atlas));
    sw.resize(160, 160);

    const auto pixel_alpha = [&](u32 x, u32 y) -> u8 {
        return sw.pixels()[(static_cast<std::size_t>(y) * 160u + x) * 4u + 3u];
    };

    // 1. asymmetric chamfered rect: tl & br chamfered (r=24), tr & bl sharp (r=0)
    draw_list dl;
    dl.begin({160, 160}, atlas, 1.0f);
    shape_style st;
    st.radius       = radii(24.0f, 0.0f, 24.0f, 0.0f);
    st.corner_style = corners_all(corner_kind::chamfer);
    st.fill_top     = color{255, 255, 255, 255};
    st.fill_bottom  = st.fill_top;
    dl.shape({{20, 20}, {140, 140}}, st);
    sw.clear(color{0, 0, 0, 0});
    sw.render(dl.data());

    CHECK(pixel_alpha(22, 22) == 0);     // cut away by 45-degree tl chamfer
    CHECK(pixel_alpha(34, 34) == 255);   // inside past the tl chamfer line (14 + 14 = 28 > 24)
    CHECK(pixel_alpha(137, 22) == 255);  // tr is sharp (radius 0)
    CHECK(pixel_alpha(22, 137) == 255);  // bl is sharp (radius 0)
    CHECK(pixel_alpha(137, 137) == 0);   // cut away by 45-degree br chamfer

    // 2. concave scoop: inner corner arc cuts inward into the box while straight edges stay solid
    dl.begin({160, 160}, atlas, 1.0f);
    shape_style sc;
    sc.radius       = radii(24.0f);
    sc.corner_style = corners_all(corner_kind::scoop);
    sc.fill_top     = color{255, 255, 255, 255};
    sc.fill_bottom  = sc.fill_top;
    dl.shape({{20, 20}, {140, 140}}, sc);
    sw.clear(color{0, 0, 0, 0});
    sw.render(dl.data());

    CHECK(pixel_alpha(30, 30) == 0);    // carved out by concave notch (dist from (20,20) = 14.1 < 24)
    CHECK(pixel_alpha(80, 22) == 255);  // mid-top straight edge intact
    CHECK(pixel_alpha(44, 44) == 255);  // past the concave arc (dist from (20,20) = 33.9 > 24)

    // 3. squircle + erf gaussian shadow + mixed per-corner kinds on one quad
    dl.begin({160, 160}, atlas, 1.0f);
    shape_style sq;
    sq.radius          = radii(24.0f, 0.0f, 24.0f, 24.0f);
    sq.corner_style    = {corner_kind::squircle, corner_kind::round, corner_kind::chamfer, corner_kind::scoop};
    sq.fill_top        = color{255, 255, 255, 255};
    sq.fill_bottom     = sq.fill_top;
    sq.shadow          = color{0, 0, 0, 220};
    sq.shadow_blur     = 14.0f;
    sq.shadow_offset   = {0.0f, 4.0f};
    sq.gaussian_shadow = true;
    dl.shape({{30, 30}, {130, 130}}, sq);
    sw.clear(color{0, 0, 0, 0});
    sw.render(dl.data());

    CHECK(pixel_alpha(127, 32) == 255); // tr sharp
    CHECK(pixel_alpha(80, 136) > 0);    // gaussian shadow falls softly below the box
    CHECK(pixel_alpha(80, 136) > pixel_alpha(80, 142)); // monotonic shadow decay

    // 4. theme I/O round-trip for corner_shape, corner_mask, gaussian_shadow, glass_refract
    const style tac = themes::tactical();
    const std::string txt = themes::to_string(tac, "tactical");
    style parsed;
    const themes::theme_result tr = themes::from_string(txt, parsed);
    CHECK(tr.ok());
    CHECK(parsed.corner_shape == corner_kind::chamfer);
    CHECK(parsed.corner_mask == (corners::tl | corners::br | corners::bl));
    CHECK(parsed.gaussian_shadow);
    CHECK(!parsed.glass_refract);

    const style pr = themes::prism();
    style parsed_pr;
    CHECK(themes::from_string(themes::to_string(pr, "prism"), parsed_pr).ok());
    CHECK(parsed_pr.corner_shape == corner_kind::squircle);
    CHECK(parsed_pr.glass_refract);
    CHECK(parsed_pr.gaussian_shadow);
}

void test_oklch_apca_and_theme_gen()
{
    std::fprintf(stderr, "[color: OKLCH, Oklab blend, APCA contrast & theme generator]\n");

    // OKLCH round-trip accuracy
    for (const color c : {color::from_hex(0x3b82f6ff), color::from_hex(0xf59e0bff),
                          color::from_hex(0x10b981ff), color::from_hex(0xf43f5eff), color::from_hex(0x282a36ff)}) {
        const color back = themes::from_oklch(themes::to_oklch(c));
        CHECK(std::abs(static_cast<int>(c.r) - static_cast<int>(back.r)) <= 2);
        CHECK(std::abs(static_cast<int>(c.g) - static_cast<int>(back.g)) <= 2);
        CHECK(std::abs(static_cast<int>(c.b) - static_cast<int>(back.b)) <= 2);
    }

    // Oklab interpolation keeps uniform lightness and chroma compared to sRGB lerp
    const color c_a    = color::from_hex(0x2563ebff);
    const color c_b    = color::from_hex(0xec4899ff);
    const color mid_ok = themes::lerp_oklab(c_a, c_b, 0.5f);
    const f32   avg_l  = 0.5f * (themes::to_oklch(c_a).l + themes::to_oklch(c_b).l);
    CHECK(near_eq(themes::to_oklch(mid_ok).l, avg_l, 0.03f));
    CHECK(themes::to_oklch(mid_ok).c > 0.14f);

    // APCA polarity & bounds
    const f32 dark_on_light = themes::apca_contrast(color{0, 0, 0, 255}, color{255, 255, 255, 255});
    const f32 light_on_dark = themes::apca_contrast(color{255, 255, 255, 255}, color{0, 0, 0, 255});
    CHECK(dark_on_light > 100.0f);
    CHECK(light_on_dark < -100.0f);
    CHECK(near_eq(themes::apca_contrast(color{120, 120, 120, 255}, color{120, 120, 120, 255}), 0.0f, 0.01f));

    // ensure_apca_contrast lifts illegible text to target Lc
    const color fixed_dark = themes::ensure_apca_contrast(color{45, 50, 60, 255}, color{20, 22, 28, 255}, 65.0f);
    CHECK(std::abs(themes::apca_contrast(fixed_dark, color{20, 22, 28, 255})) >= 64.0f);
    const color fixed_light = themes::ensure_apca_contrast(color{210, 210, 215, 255}, color{248, 249, 252, 255}, 65.0f);
    CHECK(std::abs(themes::apca_contrast(fixed_light, color{248, 249, 252, 255})) >= 64.0f);

    // algorithmic theme generator passes WCAG and APCA checks across the hue wheel
    for (const bool dark : {true, false}) {
        for (const f32 hue : {0.0f, 60.0f, 120.0f, 180.0f, 240.0f, 300.0f}) {
            const style gen = themes::generate({.dark = dark, .accent_hue = hue, .corner_shape = corner_kind::chamfer});
            CHECK(gen.corner_shape == corner_kind::chamfer);
            CHECK(themes::check_contrast(gen).empty());
            CHECK(std::abs(themes::apca_contrast(gen.text, color{gen.window_bg.r, gen.window_bg.g, gen.window_bg.b, 255})) >= 80.0f);
        }
    }

    // new built-in themes registered and contrast-clean
    style s;
    CHECK(themes::by_name("tactical", s) && s.corner_shape == corner_kind::chamfer);
    CHECK(themes::check_contrast(s).empty());
    CHECK(themes::by_name("prism", s) && s.corner_shape == corner_kind::squircle && s.glass_refract);
    CHECK(themes::check_contrast(s).empty());
}

void test_spring_animation()
{
    std::fprintf(stderr, "[animation: analytical spring solver]\n");
    harness h;
    f32 target = 0.0f;
    f32 val_bouncy = 0.0f;
    f32 val_crit   = 0.0f;
    const auto step = [&] {
        if (auto w = h.ui.window("sp", {0, 0}, {240, 120}, plain_window)) {
            val_bouncy = h.ui.animate_spring("b", target, context::spring_params::bouncy());
            val_crit   = h.ui.animate_spring("c", target, {400.0f, 40.0f}); // zeta = 1.0
        }
    };

    // starts at initial target with no motion
    h.frames(step, 2);
    CHECK(near_eq(val_bouncy, 0.0f, 0.001f));
    CHECK(near_eq(val_crit, 0.0f, 0.001f));

    // step to 1.0: bouncy overshoots (> 1.05), critically damped stays <= 1.001, both converge and idle
    target = 1.0f;
    f32 peak_bouncy = 0.0f;
    f32 peak_crit   = 0.0f;
    for (int i = 0; i < 120; ++i) {
        h.frames(step, 1);
        peak_bouncy = std::max(peak_bouncy, val_bouncy);
        peak_crit   = std::max(peak_crit, val_crit);
    }
    CHECK(peak_bouncy > 1.05f);
    CHECK(peak_crit <= 1.002f);
    CHECK(near_eq(val_bouncy, 1.0f, 0.002f));
    CHECK(near_eq(val_crit, 1.0f, 0.002f));
    h.frames(step, 4);
    CHECK(h.ui.can_idle());

    // reduce_motion snaps immediately in one frame
    h.ui.theme().reduce_motion = true;
    target = 0.0f;
    h.frames(step, 1);
    CHECK(near_eq(val_bouncy, 0.0f, 0.0001f));
    CHECK(near_eq(val_crit, 0.0f, 0.0001f));
}

void test_borders_inset_flip_and_semantics()
{
    std::fprintf(stderr, "[surfaces: selective borders, dashes, inset shadow, FLIP & semantic tree]\n");
    font_atlas atlas = font_atlas::build().value();
    software_renderer sw;
    CHECK(sw.create(atlas));
    sw.resize(160, 160);

    const auto px_at = [&](u32 x, u32 y) -> color {
        const std::size_t o = (static_cast<std::size_t>(y) * 160u + x) * 4u;
        const auto p = sw.pixels();
        return {p[o], p[o + 1], p[o + 2], p[o + 3]};
    };

    // 1. selective left border only: left edge is red, right/top edges stay blue fill
    draw_list dl;
    dl.begin({160, 160}, atlas, 1.0f);
    shape_style lb;
    lb.fill_top     = color{20, 40, 200, 255};
    lb.fill_bottom  = lb.fill_top;
    lb.border       = color{240, 20, 20, 255};
    lb.border_width = 6.0f;
    lb.border_edges = border_sides::left;
    dl.shape({{20, 20}, {140, 140}}, lb);
    sw.clear(color{0, 0, 0, 0});
    sw.render(dl.data());

    CHECK(px_at(22, 80).r > 200);  // left border active
    CHECK(px_at(137, 80).b > 160); // right border absent -> fill shows
    CHECK(px_at(80, 22).b > 160);  // top border absent -> fill shows

    // 2. dashed border alternates painted dashes and transparent gaps along the top edge
    dl.begin({160, 160}, atlas, 1.0f);
    shape_style db;
    db.border       = color{255, 255, 255, 255};
    db.border_width = 4.0f;
    db.border_dash  = 16.0f;
    dl.shape({{20, 20}, {140, 140}}, db);
    sw.clear(color{0, 0, 0, 0});
    sw.render(dl.data());

    int solid_px = 0, gap_px = 0;
    for (u32 x = 28; x < 132; ++x) {
        const u8 a = px_at(x, 22).a;
        if (a > 200) { ++solid_px; }
        else if (a < 20) { ++gap_px; }
    }
    CHECK(solid_px > 20 && gap_px > 20);

    // 3. inset inner glow illuminates pixels inside the border without bleeding outside the box
    dl.begin({160, 160}, atlas, 1.0f);
    shape_style ig;
    ig.fill_top        = color{0, 0, 0, 255};
    ig.fill_bottom     = ig.fill_top;
    ig.shadow          = color{0, 255, 120, 220};
    ig.shadow_blur     = 16.0f;
    ig.gaussian_shadow = true;
    ig.inset_shadow    = true;
    dl.shape({{20, 20}, {140, 140}}, ig);
    sw.clear(color{0, 0, 0, 0});
    sw.render(dl.data());

    CHECK(px_at(16, 80).a == 0);   // zero bleed outside the box
    CHECK(px_at(23, 80).g > 80);   // bright green glow inside near the edge
    CHECK(px_at(23, 80).g > px_at(80, 80).g); // glow fades toward center

    // 4. scoped corner override + FLIP rect spring transition
    harness h;
    rect dst{{10, 10}, {90, 40}};
    rect cur{};
    const auto flip_fn = [&] {
        if (auto w = h.ui.window("flip", {0, 0}, {320, 200}, plain_window)) {
            const corner_kind before = h.ui.theme().corner_shape;
            {
                auto sc = h.ui.with_corners(corner_kind::chamfer, corners::tl | corners::br, 12.0f);
                CHECK(h.ui.theme().corner_shape == corner_kind::chamfer);
                CHECK(h.ui.theme().corner_mask == (corners::tl | corners::br));
                CHECK(near_eq(h.ui.theme().rounding, 12.0f, 0.01f));
            }
            CHECK(h.ui.theme().corner_shape == before);
            cur = h.ui.animate_rect("box", dst, context::spring_params::snappy());
        }
    };
    h.frames(flip_fn, 2);
    CHECK(near_eq(cur.min.x, 10.0f, 0.1f));
    dst = {{150, 80}, {260, 120}};
    h.frames(flip_fn, 10);
    CHECK(cur.min.x > 30.0f && cur.min.x < 150.0f); // mid-flight
    h.frames(flip_fn, 100);
    CHECK(near_eq(cur.min.x, 150.0f, 0.2f));
    CHECK(near_eq(cur.max.x, 260.0f, 0.2f));
    h.frames(flip_fn, 4);
    CHECK(h.ui.can_idle());

    // 5. semantic UI tree: capture, role lookup, deterministic action execution, JSON export & UX audit
    h.ui.set_semantics_enabled(true);
    CHECK(h.ui.semantics_enabled());
    bool clicked = false;
    bool checked = false;
    f32  gain    = 0.5f;
    const auto sem_fn = [&] {
        if (auto w = h.ui.window("AgentPanel", {10, 10}, {300, 220}, plain_window)) {
            if (h.ui.button("Deploy")) { clicked = true; }
            h.ui.checkbox("Enable Flag", checked);
            h.ui.slider("Gain", gain, 0.0f, 1.0f);
        }
    };
    h.frames(sem_fn, 2);

    const semantic_node* btn = h.ui.find_semantic("Deploy", semantic_role::button);
    const semantic_node* chk = h.ui.find_semantic("Enable Flag", semantic_role::checkbox);
    const semantic_node* sld = h.ui.find_semantic("Gain", semantic_role::slider);
    CHECK(btn != nullptr && btn->bounds.width() > 20.0f);
    CHECK(chk != nullptr && chk->value_text() == "false");
    CHECK(sld != nullptr && sld->has_range && near_eq(sld->num_value, 0.5f, 0.01f));

    // drive both the button and checkbox deterministically via semantic IDs (no mouse coords!)
    h.ui.queue_semantic_action(btn->key, semantic_action_kind::click);
    h.ui.queue_semantic_action(chk->key, semantic_action_kind::click);
    h.frames(sem_fn, 1);
    CHECK(clicked);
    CHECK(checked);
    const semantic_node* chk2 = h.ui.find_semantic("Enable Flag", semantic_role::checkbox);
    CHECK(chk2 != nullptr && has_semantic_flag(chk2->flags, semantic_flags::checked));

    // UX audit passes on clean theme & non-overlapping controls; JSON contains expected fields
    CHECK(h.ui.audit_ui().empty());
    const std::string json = h.ui.semantic_json();
    CHECK(json.find("\"Deploy\"") != std::string::npos);
    CHECK(json.find("\"theme_apca\"") != std::string::npos);

    // deliberate bad contrast is caught by audit_ui()
    h.ui.theme().text = h.ui.theme().window_bg;
    const auto issues = h.ui.audit_ui();
    CHECK(!issues.empty() && issues[0].kind == "contrast");

    h.ui.set_semantics_enabled(false);
    CHECK(h.ui.semantic_tree().empty());
}

void test_layout_solver()
{
    std::fprintf(stderr, "[layout: two-pass Flexbox / Grid / container-adaptive solver]\n");
    layout_solver ls;

    // 1. Flexbox row with fixed + grow(1) + grow(2) + min/max clamp + padding + gap
    ls.begin({{0, 0}, {1000, 500}}, {.axis = layout_axis::row, .pad = 20.0f, .gap = 10.0f});
    const auto a = ls.add(0, {.width = track::fixed(200.0f)});
    const auto b = ls.add(0, {.width = track::grow(1.0f, 100.0f, 220.0f)}); // clamped to 220
    const auto c = ls.add(0, {.width = track::grow(2.0f)});                 // takes remaining 520
    ls.solve();

    // inner width = 960, gaps = 20 -> 940; a=200 -> 740 left; b share = 246.6 -> clamped 220 -> c = 520
    CHECK(near_eq(ls.width(a), 200.0f, 1.0f));
    CHECK(near_eq(ls.width(b), 220.0f, 1.0f));
    CHECK(near_eq(ls.width(c), 520.0f, 1.0f));
    CHECK(near_eq(ls.height(a), 460.0f, 1.0f));
    CHECK(near_eq(ls.bounds(b).min.x, 230.0f, 1.0f));

    // 2. Responsive @container auto-fit grid adapts column count purely from container width
    ls.begin({{0, 0}, {900, 400}}, {.axis = layout_axis::grid, .gap = 10.0f, .grid_min_col = 280.0f});
    for (int i = 0; i < 6; ++i) { (void)ls.add(0); }
    ls.solve();
    CHECK(ls.resolved_cols(0) == 3u);
    CHECK(!ls.is_compact(0, 600.0f));

    ls.begin({{0, 0}, {500, 400}}, {.axis = layout_axis::grid, .gap = 10.0f, .grid_min_col = 280.0f});
    for (int i = 0; i < 6; ++i) { (void)ls.add(0); }
    ls.solve();
    CHECK(ls.resolved_cols(0) == 1u);
    CHECK(ls.is_compact(0, 600.0f));

    // 3. Center alignment + justification places a fixed sheet cleanly at exact center
    ls.begin({{0, 0}, {800, 600}}, {.axis = layout_axis::column, .align = layout_align::center, .justify = layout_justify::center});
    const auto sheet = ls.add(0, {.width = track::fixed(400.0f), .height = track::fixed(200.0f)});
    ls.solve();
    CHECK(near_eq(ls.bounds(sheet).min.x, 200.0f, 1.0f));
    CHECK(near_eq(ls.bounds(sheet).min.y, 200.0f, 1.0f));
    CHECK(near_eq(ls.width(sheet), 400.0f, 1.0f));
    CHECK(near_eq(ls.height(sheet), 200.0f, 1.0f));
}

void test_variants_skeleton_grid_and_spans()
{
    std::fprintf(stderr, "[button variants, skeleton, spotlight, grid_auto, segmented spring, text_span inherit]\n");
    int misuse_count = 0;
    context_config cfg;
    cfg.diagnostics = {[](void* user, const diagnostic& d) noexcept {
        if (d.kind == diagnostic_kind::misuse) { ++*static_cast<int*>(user); }
    }, &misuse_count};
    harness h{cfg};
    const auto count_misuse = [&] { return misuse_count; };

    // 1. All 6 button variants, skeleton (normal + reduce_motion), spotlight, and spring segmented
    int seg = 0;
    bool danger_clicked = false;
    rect danger_rect{};
    const auto build_controls = [&] {
        if (auto w = h.ui.window("fx", {0, 0}, {520, 400}, plain_window)) {
            h.ui.surface_spotlight({{0, 0}, {520, 400}});
            (void)h.ui.button("Std", button_variant::standard);
            (void)h.ui.button("Pri", button_variant::primary);
            (void)h.ui.button("Sub", button_variant::subtle);
            (void)h.ui.button("Out", button_variant::outline);
            if (h.ui.button("Del", button_variant::danger)) { danger_clicked = true; }
            danger_rect = h.ui.item_rect();
            (void)h.ui.button("Gls", button_variant::glass);
            h.ui.skeleton({160.0f, 14.0f});
            (void)h.ui.segmented("seg", {"One", "Two", "Three"}, seg);
        }
    };
    h.frames(build_controls, 2);
    CHECK(danger_rect.width() > 20.0f && danger_rect.height() > 16.0f);
    h.click(danger_rect.center(), build_controls);
    CHECK(danger_clicked);
    CHECK(count_misuse() == 0);

    // 2. Responsive grid_auto reflows columns on wide vs narrow windows and wraps rows cleanly
    u32 wide_cols = 0, narrow_cols = 0;
    rect r0{}, r1{}, r3{};
    h.frames([&] {
        if (auto w = h.ui.window("gw", {0, 0}, {720, 360}, plain_window)) {
            if (auto g = h.ui.grid_auto(200.0f, 10.0f)) {
                wide_cols = g.columns();
                for (int i = 0; i < 6; ++i) {
                    if (i > 0) { h.ui.grid_next(); }
                    (void)h.ui.button("item", std::to_string(i));
                    if (i == 0) { r0 = h.ui.item_rect(); }
                    if (i == 1) { r1 = h.ui.item_rect(); }
                    if (i == 3) { r3 = h.ui.item_rect(); }
                }
            }
        }
        if (auto w = h.ui.window("gn", {740, 0}, {240, 360}, plain_window)) {
            if (auto g = h.ui.grid_auto(200.0f, 10.0f)) {
                narrow_cols = g.columns();
                (void)h.ui.button("only");
            }
        }
    }, 2);
    CHECK(wide_cols == 3u);
    CHECK(narrow_cols == 1u);
    CHECK(r1.min.x > r0.max.x);  // column 1 to the right of column 0
    CHECK(r3.min.y > r0.max.y);  // item 3 wrapped to row 2
    CHECK(near_eq(r3.min.x, r0.min.x, 1.0f));

    // 3. Unbalanced begin_grid() is reported as misuse
    h.frames([&] {
        if (auto w = h.ui.window("bad_grid", {0, 0}, {300, 120}, plain_window)) {
            (void)h.ui.begin_grid(2);
            (void)h.ui.button("oops");
        }
    }, 1);
#ifndef STRATA_NO_DIAGNOSTICS
    CHECK(count_misuse() >= 1);
#endif
    misuse_count = 0;

    // 4. text_span defaults to inherit_font (~font_id{0}), keeping field font intact
    CHECK(text_span{}.font == text_span::inherit_font);
    std::string code = "auto x = 42;";
    const std::array<text_span, 2> spans = {{
        text_span{.start = 0, .end = 4, .col = color{200, 120, 255, 255}},
        text_span{.start = 9, .end = 11, .col = color{255, 190, 60, 255}},
    }};
    h.frames([&] {
        if (auto w = h.ui.window("code_test", {0, 0}, {420, 200}, plain_window)) {
            h.ui.input_spans(spans);
            (void)h.ui.input_code("##c", code, {0.0f, 120.0f});
        }
    }, 2);
    CHECK(count_misuse() == 0);
}

} // namespace

void run_new_tests()
{
    test_stack_overflow();
    test_long_text_chunks();
    test_horizontal_scroll();
    test_horizontal_scroll_window_and_table();
    test_rich_links();
    test_id_collisions();
    test_idle_predicates();
    test_corner_shapes_and_software_sdf();
    test_oklch_apca_and_theme_gen();
    test_spring_animation();
    test_borders_inset_flip_and_semantics();
    test_layout_solver();
    test_variants_skeleton_grid_and_spans();
}
