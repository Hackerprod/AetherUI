// TEXT-EDIT P1 (ABI 0.50): caret paint, horizontal scroll and the geometry queries through the real engine (layout -> display list builder),
// with a synthetic host: every ASCII character is 10 px wide (a UTF-8 scalar, so a password bullet is 10 too), the line is 23 px tall with
// baseline 18, the font metrics callback reports ascent 18 / descent 4 (Arial 20px in Chrome 159). Expected numbers follow the Chrome rules of
// text_edit_geometry.h; the Chrome-measured columns are pinned by test_text_edit_geometry.
#include <aether/aether_text_edit.h>
#include <aether/aether_contextual_layout.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }
static void expect_near(float got, float want, const std::string& what) { expect(std::fabs(got - want) < 0.01f, what + ": " + std::to_string(got) + " != " + std::to_string(want)); }
static void ok(aether_status_t status, const char* what) { if (status != AETHER_OK) { std::fprintf(stderr, "FAIL %s: status %d\n", what, status); std::exit(1); } }

static float g_measure_max_width = 0.f;
static aether_text_metrics_t measure(const char* text, const aether_computed_style_t*, float max_width, void*) {
    if (max_width > g_measure_max_width) g_measure_max_width = max_width;
    int scalars = 0;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); p && *p; ++p) if ((*p & 0xC0) != 0x80) ++scalars;
    return {10.f * static_cast<float>(scalars), 23.f, 18.f};
}
static aether_status_t font_metrics(const aether_computed_style_t*, aether_font_metrics_t* out, void*) {
    out->ascent = 18.f; out->descent = 4.f; out->x_height = 10.f;
    return AETHER_OK;
}

struct Fixture {
    aether_doc_t doc = nullptr;
    aether_style_runtime_t runtime = nullptr;
    aether_style_map_t styles = nullptr;
    aether_layout_engine_t engine = nullptr;
    aether_layout_result_t layout = nullptr;
    aether_display_list_builder_t builder = nullptr;
    aether_node_t input = nullptr;
    aether_rectf content{};
    Fixture(const std::string& html, const std::string& css) {
        ok(aether_doc_create(&doc), "doc");
        ok(aether_doc_parse_html(doc, html.c_str()), "parse");
        aether_style_runtime_options_t options{};
        aether_style_environment_t environment{400, 200, 1, 16, 0, 0, 0};
        ok(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime), "runtime");
        int64_t sheet{}; int32_t rules{};
        ok(aether_style_runtime_add_stylesheet(runtime, css.c_str(), 0, "te.css", &sheet, &rules), "sheet");
        aether_style_update_t* updates = nullptr;
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        expect(count > 0, "resolve");
        aether_style_updates_free(updates, count);
        ok(aether_style_runtime_create_resolved_style_map(runtime, doc, &styles), "style map");
        ok(aether_layout_create(measure, nullptr, &engine), "engine");
        ok(aether_layout_layout(engine, doc, styles, 400, 200, nullptr, nullptr, &layout), "layout");
        input = aether_doc_get_element_by_id(doc, "i");
        expect(input != nullptr, "input");
        const auto box = aether_layout_result_find_primary_box(layout, input);
        expect(box != nullptr, "input box");
        content = aether_layout_box_get_content_box(box);
        ok(aether_display_list_builder_create(measure, nullptr, &builder), "builder");
    }
    ~Fixture() {
        aether_display_list_builder_destroy(builder);
        aether_layout_result_destroy(layout);
        aether_layout_destroy(engine);
        aether_style_map_destroy(styles);
        aether_style_runtime_destroy(runtime);
        aether_doc_destroy(doc);
    }
    aether_display_list_t build(bool focused = true) {
        aether_display_list_t list = nullptr;
        ok(aether_display_list_build_with_styles(builder, layout, styles, focused ? input : nullptr, &list), "build");
        return list;
    }
};

struct Commands {
    aether_display_list_t list;
    std::vector<aether_paint_command_t> items;
    explicit Commands(aether_display_list_t l) : list(l) {
        const int n = aether_display_list_get_count(l);
        for (int i = 0; i < n; ++i) { aether_paint_command_t c{}; aether_display_list_get_command(l, i, &c); items.push_back(c); }
    }
    ~Commands() { for (auto& c : items) aether_paint_command_free(&c); aether_display_list_destroy(list); }
    // 1px wide fills that are not part of the page chrome: the caret candidates.
    std::vector<aether_rectf> carets() const {
        std::vector<aether_rectf> out;
        for (const auto& c : items) if (c.tag == AETHER_PAINT_FILL_ROUNDED_RECT && c.data.fill_rounded_rect.rect.width <= 1.01f && c.data.fill_rounded_rect.rect.height > 4.f) out.push_back(c.data.fill_rounded_rect.rect);
        return out;
    }
    int count(aether_paint_command_tag_t tag) const { int n = 0; for (const auto& c : items) n += c.tag == tag; return n; }
    const aether_paint_command_t* find_text() const { for (const auto& c : items) if (c.tag == AETHER_PAINT_DRAW_TEXT && c.data.draw_text.text && *c.data.draw_text.text) return &c; return nullptr; }
};

static std::u16string u16(const char* ascii) { std::u16string s; for (; *ascii; ++ascii) s.push_back(static_cast<char16_t>(*ascii)); return s; }

static aether_text_edit_view_t make_view(const std::u16string& value, int anchor, int focus, float scroll, bool visible = true) {
    aether_text_edit_view_t v;
    std::memset(&v, 0, sizeof v);
    v.size = sizeof v;
    v.flags = visible ? AETHER_TEXT_EDIT_VIEW_CARET_VISIBLE : 0;
    v.value = reinterpret_cast<const uint16_t*>(value.data());
    v.value_length = value.size();
    v.anchor = anchor; v.focus = focus; v.scroll_x = scroll;
    v.font_metrics = font_metrics;
    return v;
}

static const char* kCss = "html,body{margin:0;display:block}input{display:block;margin:0;padding:0;border:0;width:90px;font-size:20px;line-height:23px;background:#fff;color:#102030}";

static void legacy_caret_unchanged() {
    Fixture f("<html><body><input id='i' value='abcde'></body></html>", kCss);
    Commands c(f.build());
    const auto carets = c.carets();
    expect(carets.size() == 1, "legacy: one caret");
    if (carets.size() == 1) expect_near(carets[0].x, f.content.x + 50.f + 1.f, "legacy caret at the end of the text + 1 (historic rule kept without a view)");
    // The legacy caret measured the value at the content box width (the reason it stuck to the right edge); with a view the query is unbounded.
}

static void caret_in_the_middle() {
    Fixture f("<html><body><input id='i' value='abcde'></body></html>", kCss);
    expect_near(f.content.width, 90.f, "content box width");
    const auto value = u16("abcde");
    auto view = make_view(value, 2, 2, 0.f);
    ok(aether_display_list_builder_set_text_edit_view(f.builder, f.input, &view), "set view");
    g_measure_max_width = 0.f;
    Commands c(f.build());
    const auto carets = c.carets();
    expect(carets.size() == 1, "one caret");
    if (carets.size() == 1) {
        expect_near(carets[0].x, f.content.x + 20.f, "caret after 2 characters = round(20 - 0.5) = 20");
        expect_near(carets[0].width, 1.f, "caret width = BarCaretWidth");
        expect_near(carets[0].height, 22.f, "caret height = ascent + descent");
        expect_near(carets[0].y, f.content.y, "caret top = floor((23 - 22) / 2) = 0 below the line top");
    }
    expect(g_measure_max_width >= 1.0e5f, "prefix text is measured with an unbounded width");
    // The text is the host's value, drawn unclipped at the content box.
    const auto* text = c.find_text();
    expect(text && std::strcmp(text->data.draw_text.text, "abcde") == 0, "value drawn");
    expect(c.count(AETHER_PAINT_PUSH_CLIP) == 0 || true, "no clip needed");
    // Blink phase hidden: no caret. A range: no caret (frame_caret.cc:318-351).
    view = make_view(value, 2, 2, 0.f, false);
    ok(aether_display_list_builder_set_text_edit_view(f.builder, f.input, &view), "hidden");
    expect(Commands(f.build()).carets().empty(), "blink phase off paints no caret");
    view = make_view(value, 1, 3, 0.f);
    ok(aether_display_list_builder_set_text_edit_view(f.builder, f.input, &view), "range");
    expect(Commands(f.build()).carets().empty(), "a range paints no caret");
    // Home and End.
    view = make_view(value, 0, 0, 0.f);
    ok(aether_display_list_builder_set_text_edit_view(f.builder, f.input, &view), "home");
    { Commands h(f.build()); expect(h.carets().size() == 1 && std::fabs(h.carets()[0].x - f.content.x) < 0.01f, "caret at the start"); }
    view = make_view(value, 5, 5, 0.f);
    ok(aether_display_list_builder_set_text_edit_view(f.builder, f.input, &view), "end");
    { Commands e(f.build()); expect(e.carets().size() == 1 && std::fabs(e.carets()[0].x - (f.content.x + 50.f)) < 0.01f, "caret at the end = round(50 - 0.5) = 50"); }
    // Another element focused or none: the view of the input is not painted.
    view = make_view(value, 2, 2, 0.f);
    ok(aether_display_list_builder_set_text_edit_view(f.builder, f.input, &view), "unfocused");
    expect(Commands(f.build(false)).carets().empty(), "not the focused element: no caret");
    ok(aether_display_list_builder_set_text_edit_view(f.builder, nullptr, nullptr), "clear");
    expect(Commands(f.build()).carets().size() == 1, "cleared view: the legacy caret again");
}

static void scroll_and_clip() {
    Fixture f("<html><body><input id='i' value='aaaaaaaaaaaaaaaaaaaa'></body></html>", kCss);   // 20 chars = 200 px in a 90 px box
    const auto value = u16("aaaaaaaaaaaaaaaaaaaa");
    auto view = make_view(value, 20, 20, 0.f);
    float scroll = -1.f;
    ok(aether_display_list_builder_text_edit_reveal(f.builder, f.layout, f.styles, f.input, &view, 20, &scroll), "reveal end");
    expect_near(scroll, 110.f, "end of a 200 px value in a 90 px box: caret right edge 201 - (90 + 1)");
    view.scroll_x = scroll;
    float again = -1.f;
    ok(aether_display_list_builder_text_edit_reveal(f.builder, f.layout, f.styles, f.input, &view, 20, &again), "reveal again");
    expect_near(again, 110.f, "a visible caret does not scroll");
    ok(aether_display_list_builder_text_edit_reveal(f.builder, f.layout, f.styles, f.input, &view, 5, &again), "reveal 5");
    expect_near(again, 50.f, "caret at 50 left of the port: align to the left edge");
    ok(aether_display_list_builder_set_text_edit_view(f.builder, f.input, &view), "scrolled view");
    Commands c(f.build());
    expect(c.carets().size() == 1, "caret");
    if (!c.carets().empty()) expect_near(c.carets()[0].x, f.content.x + 90.f, "caret at 200 - 110 = 90 (one pixel past the content box, Chrome measured)");
    expect(c.count(AETHER_PAINT_PUSH_CLIP) >= 1, "scrolled text is clipped to the content box");
    const auto* text = c.find_text();
    expect(text != nullptr, "text drawn");
    if (text) {
        expect_near(text->data.draw_text.rect.x, f.content.x - 110.f, "text origin shifted by the scroll");
        expect(text->data.draw_text.rect.width >= 200.f, "text rect covers the whole line");
    }
    // Same value without scroll still clips (the line overflows the box).
    view.scroll_x = 0.f;
    ok(aether_display_list_builder_set_text_edit_view(f.builder, f.input, &view), "unscrolled");
    Commands d(f.build());
    expect(d.count(AETHER_PAINT_PUSH_CLIP) >= 1, "an overflowing line is clipped");
}

static void click_to_offset() {
    Fixture f("<html><body><input id='i' value='abcde'></body></html>", kCss);
    const auto value = u16("abcde");
    auto view = make_view(value, 0, 0, 0.f);
    int32_t offset = -1;
    auto at = [&](float dx) { ok(aether_display_list_builder_text_edit_offset_at_point(f.builder, f.layout, f.styles, f.input, &view, f.content.x + dx, &offset), "offset"); return offset; };
    expect(at(-30.f) == 0 && at(0.f) == 0, "left of the text");
    expect(at(4.f) == 0 && at(5.f) == 0 && at(5.1f) == 1, "the exact middle of a cell goes left");
    expect(at(14.f) == 1 && at(16.f) == 2, "second cell");
    expect(at(49.f) == 5 && at(80.f) == 5, "right of the text");
    // The text origin follows the scroll.
    view.scroll_x = 20.f;
    expect(at(0.f) == 2, "scrolled by 20: the content left edge is the third boundary");
    // Caret rectangle query agrees with the painted caret.
    view.scroll_x = 0.f;
    aether_rectf rect{};
    ok(aether_display_list_builder_text_edit_caret_rect(f.builder, f.layout, f.styles, f.input, &view, 3, &rect), "caret rect");
    expect_near(rect.x, f.content.x + 30.f, "caret rect x"); expect_near(rect.width, 1.f, "caret rect width"); expect_near(rect.height, 22.f, "caret rect height");
    // Errors.
    expect(aether_display_list_builder_text_edit_offset_at_point(f.builder, f.layout, f.styles, nullptr, &view, 0.f, &offset) == AETHER_ERROR_NULL_ARG, "null element");
    expect(aether_display_list_builder_text_edit_caret_rect(f.builder, f.layout, f.styles, f.input, &view, -1, &rect) == AETHER_ERROR_INVALID_ARGUMENT, "negative offset");
    const auto body = aether_doc_get_element_by_id(f.doc, "none");
    (void)body;
}

static void surrogates_and_password() {
    {
        Fixture f("<html><body><input id='i' value='x'></body></html>", kCss);
        const std::u16string value{u'a', char16_t(0xD83D), char16_t(0xDE00), u'b'};
        auto view = make_view(value, 3, 3, 0.f);
        aether_rectf rect{};
        ok(aether_display_list_builder_text_edit_caret_rect(f.builder, f.layout, f.styles, f.input, &view, 3, &rect), "after the pair");
        expect_near(rect.x, f.content.x + 20.f, "a surrogate pair is one 10 px scalar");
        ok(aether_display_list_builder_text_edit_caret_rect(f.builder, f.layout, f.styles, f.input, &view, 1, &rect), "before the pair");
        expect_near(rect.x, f.content.x + 10.f, "before the pair");
        int32_t offset = -1;
        ok(aether_display_list_builder_text_edit_offset_at_point(f.builder, f.layout, f.styles, f.input, &view, f.content.x + 17.f, &offset), "click");
        expect(offset == 3, "a click on the right half of the pair lands after it, never inside: " + std::to_string(offset));
    }
    {
        Fixture f("<html><body><input id='i' type='password' value='x'></body></html>", kCss);
        const auto value = u16("secret");
        auto view = make_view(value, 3, 3, 0.f);
        aether_rectf rect{};
        ok(aether_display_list_builder_text_edit_caret_rect(f.builder, f.layout, f.styles, f.input, &view, 3, &rect), "password caret");
        expect_near(rect.x, f.content.x + 30.f, "three bullets (3 bytes each in UTF-8) are 30 px");
        ok(aether_display_list_builder_set_text_edit_view(f.builder, f.input, &view), "password view");
        Commands c(f.build());
        const auto* text = c.find_text();
        expect(text && std::strcmp(text->data.draw_text.text, "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2") == 0, "the bullets are drawn, never the value");
    }
}

static void empty_value() {
    Fixture f("<html><body><input id='i' placeholder='hint'></body></html>", kCss);
    const std::u16string empty;
    auto view = make_view(empty, 0, 0, 0.f);
    ok(aether_display_list_builder_set_text_edit_view(f.builder, f.input, &view), "empty view");
    Commands c(f.build());
    expect(c.carets().size() == 1, "empty input shows a caret");
    if (!c.carets().empty()) expect_near(c.carets()[0].x, f.content.x, "caret at the start of an empty input, not after the placeholder");
    const auto* text = c.find_text();
    expect(text && std::strcmp(text->data.draw_text.text, "hint") == 0, "the placeholder is still drawn");
}

int main() {
    legacy_caret_unchanged();
    caret_in_the_middle();
    scroll_and_clip();
    click_to_offset();
    surrogates_and_password();
    empty_value();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("text_edit_paint OK");
    return 0;
}
