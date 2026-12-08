// UA-CB (part A): native checkbox / radio. Chrome 159 expectations (work/UA-CB/scratch/m1.html, fx.html, m3.html; Blink
// layout_theme.cc:294-351/528-565, html.css:811-842/902-907, native_theme_base.cc:46,599-648,909-935,1082-1137).
// The host double has no Arial advances, so layout rows compare y, sizes and relative x only; x is exact in the visual gate.
#include "ua_cb_fixture.h"
#include <string>
#include <vector>

static int failures = 0;
static void check(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what.c_str()); ++failures; } }
static bool near_(float a, float b, float eps = 0.01f) { return std::fabs(a - b) <= eps; }
static float px(aether_css_length l) { return l.unit == AETHER_CSS_UNIT_PX ? l.value : -9999.f; }

struct cmd_s {
    aether_paint_command_tag_t tag{};
    aether_rectf rect{};
    float radius = 0.f, stroke = 0.f;
    aether_color_rgba color{};
    aether_transform_matrix matrix{};
};

static aether_text_metrics_t measure_cb(const char*, const aether_computed_style_t*, float, void*) { return {0.f, 0.f, 0.f}; }

static std::vector<cmd_s> commands_for(ua_cb_page& p, const char* id, const char* focused = nullptr) {
    aether_display_list_builder_t builder{};
    REQUIRE(aether_display_list_builder_create(measure_cb, nullptr, &builder) == AETHER_OK);
    aether_display_list_t list{};
    REQUIRE(aether_display_list_build_node_with_styles(builder, p.layout, p.map, p.node(id), focused ? p.node(focused) : nullptr, &list) == AETHER_OK);
    std::vector<cmd_s> out;
    for (int i = 0; i < aether_display_list_get_count(list); ++i) {
        aether_paint_command_t c{};
        REQUIRE(aether_display_list_get_command(list, i, &c) == AETHER_OK);
        cmd_s o;
        o.tag = c.tag;
        switch (c.tag) {
        case AETHER_PAINT_FILL_ROUNDED_RECT: o.rect = c.data.fill_rounded_rect.rect; o.radius = c.data.fill_rounded_rect.radii.top_left_x; o.color = c.data.fill_rounded_rect.color; break;
        case AETHER_PAINT_STROKE_ROUNDED_RECT: o.rect = c.data.stroke_rounded_rect.rect; o.radius = c.data.stroke_rounded_rect.radii.top_left_x; o.stroke = c.data.stroke_rounded_rect.stroke_width; o.color = c.data.stroke_rounded_rect.color; break;
        case AETHER_PAINT_PUSH_TRANSFORM: o.matrix = c.data.push_transform.matrix; break;
        default: break;
        }
        if (c.tag == AETHER_PAINT_FILL_ROUNDED_RECT || c.tag == AETHER_PAINT_STROKE_ROUNDED_RECT || c.tag == AETHER_PAINT_PUSH_TRANSFORM ||
            c.tag == AETHER_PAINT_POP_TRANSFORM || c.tag == AETHER_PAINT_DRAW_TEXT)
            out.push_back(o);   // the node bracket (scope push/pop tags) is not part of the control's own paint
        aether_paint_command_free(&c);
    }
    aether_display_list_destroy(list);
    aether_display_list_builder_destroy(builder);
    return out;
}
static int count(const std::vector<cmd_s>& v, aether_paint_command_tag_t tag) { int n = 0; for (auto& c : v) n += c.tag == tag; return n; }
static bool color_is(aether_color_rgba c, int r, int g, int b, float a = 1.f) {
    return near_(c.r * 255.f, float(r), 0.6f) && near_(c.g * 255.f, float(g), 0.6f) && near_(c.b * 255.f, float(b), 0.6f) && near_(c.a, a, 0.005f);
}
static bool rect_is(aether_rectf r, float x, float y, float w, float h) { return near_(r.x, x) && near_(r.y, y) && near_(r.width, w) && near_(r.height, h); }

static void dump(const char* what, aether_rectf r) { std::fprintf(stderr, "  %s = [%.3f %.3f %.3f %.3f]\n", what, r.x, r.y, r.width, r.height); }
static void computed_style_tests() {
    ua_cb_page p("<input id=cb type=checkbox><input id=rd type=radio><input id=up type=CheckBox><input id=sp type='checkbox '>"
                 "<input id=sty type=checkbox class=styled><input id=styr type=radio class=styled>"
                 "<input id=calc type=checkbox style='padding:calc(1px + 2px);border-radius:calc(1px + 2px);border:calc(1px) solid red'>"
                 "<input id=none class=styled type=checkbox style='appearance:none;width:16px;height:16px'>"
                 "<input id=wnone class=styled type=checkbox style='-webkit-appearance:none;width:16px;height:16px'>"
                 "<div style='appearance:none' id=par><input id=inh type=checkbox class=styled style='appearance:inherit'></div>"
                 "<input id=dsp type=checkbox style='display:inline'><input id=ab type=checkbox style='position:absolute;display:inline'>",
                 ".styled{border:1px solid red;border-radius:4px;background:#000;padding:5px}");
    auto cb = p.style("cb"), rd = p.style("rd"), up = p.style("up"), sp = p.style("sp");
    check(cb.display == AETHER_DISPLAY_INLINE_BLOCK, "checkbox display inline-block");
    check(px(cb.margin.top) == 3 && px(cb.margin.right) == 3 && px(cb.margin.bottom) == 3 && px(cb.margin.left) == 4, "checkbox margin 3 3 3 4");
    check(px(rd.margin.top) == 3 && px(rd.margin.right) == 3 && px(rd.margin.bottom) == 0 && px(rd.margin.left) == 5, "radio margin 3 3 0 5");
    check(px(cb.padding.top) == 0 && px(cb.border_width.top) == 0 && cb.border_styles.top == AETHER_BORDER_STYLE_NONE, "checkbox padding 0, border none/0");
    check(px(cb.border_radii.top_left.horizontal) == 0, "checkbox radius 0");
    check(rd.border_radii.top_left.horizontal.unit == AETHER_CSS_UNIT_PERCENT && rd.border_radii.top_left.horizontal.value == 50.f &&
          rd.border_radii.bottom_right.vertical.value == 50.f, "radio radius 50% on every corner");
    check(up.display == AETHER_DISPLAY_INLINE_BLOCK && px(up.margin.left) == 4 && px(up.border_width.top) == 0, "type=CheckBox (case) is a checkbox");
    check(sp.border_styles.top != AETHER_BORDER_STYLE_NONE && px(sp.border_width.top) > 0, "type='checkbox ' (trailing space) stays a plain text input");
    for (const char* id : {"sty", "styr", "calc"}) {
        const auto s = p.style(id);
        check(s.border_styles.top == AETHER_BORDER_STYLE_NONE && px(s.border_width.top) == 0 && px(s.padding.left) == 0 &&
              (std::string(id) == "styr" ? s.border_radii.top_left.horizontal.unit == AETHER_CSS_UNIT_PERCENT : px(s.border_radii.top_left.horizontal) == 0),
              std::string("author border/padding/radius ignored when appearance is auto: ") + id);
    }
    check(near_(p.style("sty").background_color.r, 0.f) && near_(p.style("sty").background_color.a, 1.f), "author background-color stays in the computed style (not painted)");
    for (const char* id : {"none", "wnone", "inh"}) {
        const auto s = p.style(id);
        check(s.border_styles.top == AETHER_BORDER_STYLE_SOLID && px(s.border_width.top) == 1 && px(s.border_radii.top_left.horizontal) == 4 &&
              px(s.padding.left) == 5, std::string("appearance:none keeps the author box: ") + id);
    }
    check(p.style("dsp").display == AETHER_DISPLAY_INLINE_BLOCK, "display:inline checkbox computes inline-block (layout_theme.cc:313-331)");
    check(p.style("ab").display == AETHER_DISPLAY_BLOCK, "abspos display:inline checkbox: blockified (5b), the theme keeps block");
    check(cb.cursor == AETHER_CURSOR_DEFAULT, "checkbox cursor default");
}

static void layout_tests() {
    const std::string css =
        ".row{margin:0 0 6px 0;padding:0;height:30px;font-size:14px;line-height:18px}"
        ".dark{background:#0a0a0a;padding:6px 0} .dark *{box-sizing:border-box;border:0 solid #e5e7eb;margin:0;padding:0}"
        ".flexrow{display:flex;align-items:center;gap:8px;height:24px}"
        ".styled{border:1px solid #f00;border-radius:4px;background:#000;padding:5px}"
        "#m3 input{margin:0}"
        ".bare{appearance:none;-webkit-appearance:none;width:16px;height:16px;border:1px solid #00f;border-radius:4px;margin:0}";
    ua_cb_page p(
        "<div class=row id=r1>a<input id=cb type=checkbox>b<input id=cbc type=checkbox checked>c<input id=rd type=radio>d<input id=rdd type=radio disabled></div>"
        "<div class=row id=r2><input id=w16 type=checkbox style='width:16px;height:16px'><input id=w20 type=checkbox style='width:20px;height:20px' checked>"
        "<input id=sty class=styled type=checkbox><input id=bare class=bare type=checkbox><input id=bare2 type=checkbox style='appearance:none'></div>"
        "<div class=row id=r4 style='line-height:24px;font-size:16px'>text <input id=bl type=checkbox style='margin:0'> <input id=blr type=radio> <span id=sp style='display:inline-block;width:10px;height:10px'></span> end</div>"
        "<div class=dark id=r5><div class=flexrow id=fr><input id=fcb type=checkbox><span id=fsp>Remember me</span></div>"
        "<label class=flexrow id=fl2 style='display:flex'><input id=fcb2 type=checkbox checked style='width:20px;height:20px'><span>label</span></label></div>"
        "<div class=row id=r6 style='position:relative'><input id=abs type=checkbox style='position:absolute;left:100px;top:5px'></div>"
        "<div id=m3 style='width:300px'>"
        "<div id=rowflex style='display:flex;height:50px'><input id=rfx type=checkbox></div>"
        "<div id=colflex style='display:flex;flex-direction:column'><input id=cfx type=checkbox></div>"
        "<div id=flex1 style='display:flex'><input id=f1 type=checkbox style='flex:1'></div>"
        "<input id=blk type=checkbox style='display:block'><input id=pct type=checkbox style='display:block;width:50%'>"
        "<input id=mw type=checkbox style='min-width:40px;padding:5px;border:3px solid'>"
        "<input id=cbx type=checkbox style='width:10px;height:30px;box-sizing:content-box;padding:4px'></div>",
        css);
    auto top = [&](const char* id, const char* row) { return p.r(id).y - p.r(row).y; };
    for (const char* id : {"cb", "cbc", "rd", "rdd"}) {
        const auto r = p.r(id);
        check(near_(r.width, 13) && near_(r.height, 13) && near_(top(id, "r1"), 3), std::string("r1 ") + id + " is 13x13 at y=3 (14px/18px line, baseline = border-box bottom)");
    }
    check(near_(p.r("cbc").x - p.r("cb").x, p.r("cbc").x - p.r("cb").x) && p.r("cbc").x > p.r("cb").x + 13, "r1 inline order");
    check(near_(p.r("w16").width, 16) && near_(p.r("w16").height, 16), "w16 16x16");
    check(near_(p.r("w20").width, 20) && near_(p.r("w20").height, 20), "w20 20x20");
    check(near_(top("w16", "r2"), 43 - 36) && near_(top("w20", "r2"), 39 - 36), "w16 / w20 sit on the baseline (y 7 / 3 in the row, Chrome 43 / 39 at row top 36)");
    check(near_(p.r("sty").width, 13) && near_(p.r("sty").height, 13), "styled checkbox ignores author padding/border (13x13)");
    check(near_(p.r("bare").width, 16) && near_(p.r("bare").height, 16), "appearance:none sized box 16x16 with border (border-box)");
    check(near_(p.r("bare2").width, 0) && near_(p.r("bare2").height, 0), "appearance:none unsized checkbox is 0x0 (Chrome)");
    // A1: baseline alignment inside a 16px / 24px line: Chrome puts the checkbox at +4 from the row top (margin 0).
    check(near_(top("bl", "r4"), 4), "r4: checkbox with margin 0 in a 16px/24px line is 4px below the row top (baseline aligned)");
    check(near_(p.r("bl").width, 13) && near_(p.r("blr").width, 13) && near_(p.r("blr").height, 13), "r4 sizes");
    check(p.r("blr").x > p.r("bl").x + 13, "r4 radio after the checkbox");
    // login pattern: block-level flex item, centred in a 24px row (row top = r5 top + 6)
    check(near_(p.r("fcb").width, 13) && near_(p.r("fcb").height, 13) && near_(p.r("fcb").y - p.r("fr").y, 5.5f), "flex row: checkbox 13x13 centred in the 24px row (5.5)");
    check(near_(p.r("fcb2").width, 20) && near_(p.r("fcb2").y - p.r("fl2").y, 2), "checked 20x20 item centred in the 24px label");
    check(near_(p.r("abs").x - p.r("r6").x, 104) && near_(p.r("abs").y - p.r("r6").y, 8) && near_(p.r("abs").width, 13),
          "abspos checkbox left:100px;top:5px: border box at +4 (margin-left 4) / +8 (margin-top 3), 13x13 (Chrome 104 / 8 relative to the row)");
    // m3 sizing contexts
    if (getenv("UACB_DUMP")) { for (const char* i : {"rfx","cfx","f1","blk","pct","mw","cbx"}) dump(i, p.r(i)); }
    check(near_(p.r("rfx").width, 13) && near_(p.r("rfx").height, 50), "row flex: height stretches to 50, width stays 13");
    check(near_(p.r("cfx").width, 300) && near_(p.r("cfx").height, 13), "column flex: width stretches to 300, height 13");
    check(near_(p.r("f1").width, 300), "flex:1 fills the row");
    check(near_(p.r("blk").width, 13) && near_(p.r("blk").height, 13), "display:block checkbox stays 13x13");
    check(near_(p.r("pct").width, 150), "width:50% -> 150");
    check(near_(p.r("mw").width, 40) && near_(p.r("mw").height, 13), "min-width:40px (padding/border reset) -> 40x13");
    check(near_(p.r("cbx").width, 10) && near_(p.r("cbx").height, 30), "content-box width:10px height:30px (padding reset) -> 10x30");
}

static void dpi_layout() {
    ua_cb_page p("<div style='font-size:14px;line-height:18px'>a<input id=cb type=checkbox>b<input id=rd type=radio checked></div>", "", 2.f);
    if (getenv("UACB_DUMP")) dump("dpi cb", p.r("cb"));
    check(near_(p.r("cb").width, 26) && near_(p.r("cb").height, 26), "DSF 2: intrinsic size 13 x 2 = 26 device px through the px path");
}

static void incremental_tests() {
    ua_cb_page p("<div style='font-size:14px;line-height:18px'><input id=cb type=checkbox></div>", "");
    check(near_(p.r("cb").width, 13), "incremental: before");
    aether_element_set_attribute(p.node("cb"), "checked", "");
    p.resolve_and_layout();
    auto c = commands_for(p, "cb");
    check(count(c, AETHER_PAINT_PUSH_TRANSFORM) == 2, "incremental: the checked attribute re-lays out and repaints the control as checked");
    aether_element_set_attribute(p.node("cb"), "style", "appearance:none");
    p.resolve_and_layout();
    check(near_(p.r("cb").width, 0), "incremental: appearance:none removes the intrinsic size");
}

static void paint_tests() {
    ua_cb_page p(
        "<div style='position:absolute;left:10px;top:20px'><input id=cb type=checkbox style='position:absolute;left:0;top:0;margin:0'></div>"
        "<div style='position:absolute;left:10px;top:60px'><input id=cbc type=checkbox checked style='position:absolute;left:0;top:0;margin:0'></div>"
        "<div style='position:absolute;left:10px;top:80px'><input id=cbd type=checkbox disabled style='position:absolute;left:0;top:0;margin:0'></div>"
        "<div style='position:absolute;left:10px;top:100px'><input id=cbcd type=checkbox disabled checked style='position:absolute;left:0;top:0;margin:0'></div>"
        "<div style='position:absolute;left:10px;top:120px'><input id=rd type=radio style='position:absolute;left:0;top:0;margin:0'></div>"
        "<div style='position:absolute;left:10px;top:140px'><input id=rdc type=radio checked style='position:absolute;left:0;top:0;margin:0'></div>"
        "<div style='position:absolute;left:10px;top:160px'><input id=op type=checkbox style='position:absolute;left:0;top:0;margin:0;opacity:.5'></div>"
        "<div style='position:absolute;left:10px;top:180px'><input id=sn type=checkbox style='position:absolute;left:0;top:.5px;margin:0'></div>"
        "<div style='position:absolute;left:10px;top:200px'><input id=ap type=checkbox value=true style='position:absolute;left:0;top:0;margin:0;appearance:none;width:16px;height:16px;background:#0f0;border:1px solid #00f'></div>"
        "<div style='position:absolute;left:10px;top:230px'><input id=sm type=checkbox style='position:absolute;left:0;top:0;margin:0;width:2px;height:2px'></div>",
        "");
    {   // unchecked: white fill inset 0.2, #767676 1px stroke inset 0.5
        auto c = commands_for(p, "cb");
        check(count(c, AETHER_PAINT_FILL_ROUNDED_RECT) == 1 && count(c, AETHER_PAINT_STROKE_ROUNDED_RECT) == 1 && count(c, AETHER_PAINT_DRAW_TEXT) == 0, "unchecked: one fill + one stroke, no text");
        for (auto& k : c) {
            if (k.tag == AETHER_PAINT_FILL_ROUNDED_RECT) check(rect_is(k.rect, 10.2f, 20.2f, 12.6f, 12.6f) && color_is(k.color, 255, 255, 255) && near_(k.radius, 1.8f), "unchecked fill: white, inset 0.2, radius 1.8");
            if (k.tag == AETHER_PAINT_STROKE_ROUNDED_RECT) check(rect_is(k.rect, 10.5f, 20.5f, 12.f, 12.f) && color_is(k.color, 118, 118, 118) && near_(k.stroke, 1.f) && near_(k.radius, 1.5f), "unchecked stroke: #767676, 1px, inset 0.5, radius 1.5");
        }
    }
    {   // checked checkbox: accent square + two rotated segments + join disc
        auto c = commands_for(p, "cbc");
        check(count(c, AETHER_PAINT_PUSH_TRANSFORM) == 2 && count(c, AETHER_PAINT_POP_TRANSFORM) == 2 && count(c, AETHER_PAINT_STROKE_ROUNDED_RECT) == 0 &&
              count(c, AETHER_PAINT_FILL_ROUNDED_RECT) == 5, "checked: white fill, accent fill, 2 segments, join disc; no stroke; 2 push/pop");
        int fills = 0;
        for (auto& k : c) if (k.tag == AETHER_PAINT_FILL_ROUNDED_RECT && fills++ == 1) check(rect_is(k.rect, 10, 60, 13, 13) && color_is(k.color, 0, 117, 255) && near_(k.radius, 2.f), "checked fill #0075ff over the whole square, radius 2");
    }
    {   auto c = commands_for(p, "cbd");
        for (auto& k : c) {
            if (k.tag == AETHER_PAINT_FILL_ROUNDED_RECT) check(color_is(k.color, 245, 245, 245, .68f), "disabled unchecked fill (translucent)");
            if (k.tag == AETHER_PAINT_STROKE_ROUNDED_RECT) check(color_is(k.color, 190, 190, 190, .69f), "disabled unchecked border (translucent)");
        }
        auto d = commands_for(p, "cbcd");
        check(count(d, AETHER_PAINT_FILL_ROUNDED_RECT) == 4 && count(d, AETHER_PAINT_PUSH_TRANSFORM) == 2, "disabled checked: translucent fill replaces the underlay");
    }
    {   auto c = commands_for(p, "rd");
        check(count(c, AETHER_PAINT_FILL_ROUNDED_RECT) == 1 && count(c, AETHER_PAINT_STROKE_ROUNDED_RECT) == 1, "radio: disc + ring");
        for (auto& k : c) if (k.tag == AETHER_PAINT_STROKE_ROUNDED_RECT) check(near_(k.radius, 6.f), "radio ring radius = size/2 - 0.5");
        auto d = commands_for(p, "rdc"); if (getenv("UACB_DUMP")) for (auto& k : d) std::fprintf(stderr, "  rdc tag=%d rect=%.2f,%.2f,%.2f,%.2f r=%.2f\n", (int)k.tag, k.rect.x,k.rect.y,k.rect.width,k.rect.height,k.radius);
        check(count(d, AETHER_PAINT_FILL_ROUNDED_RECT) == 2 && count(d, AETHER_PAINT_STROKE_ROUNDED_RECT) == 1, "checked radio: disc, ring, dot");
        for (auto& k : d) {
            if (k.tag == AETHER_PAINT_STROKE_ROUNDED_RECT) check(color_is(k.color, 0, 117, 255), "checked radio ring is the accent");
        }
        check(rect_is(d.back().rect, 12.6f, 140.f + 2.6f, 7.8f, 7.8f) && color_is(d.back().color, 0, 117, 255), "radio dot: accent, inset 0.2 of the size");
    }
    {   auto c = commands_for(p, "op");
        check(near_(c.front().color.a, .5f), "opacity .5 scales the colours");
    }
    {   auto c = commands_for(p, "sn");   // y = 180.5 snaps to 181 (SnapRectForPaint)
        for (auto& k : c) if (k.tag == AETHER_PAINT_STROKE_ROUNDED_RECT) check(near_(k.rect.y, 181.5f), "layout y 180.5 paints at 181");
    }
    {   auto c = commands_for(p, "ap");
        check(count(c, AETHER_PAINT_PUSH_TRANSFORM) == 0 && count(c, AETHER_PAINT_DRAW_TEXT) == 0, "appearance:none: normal box path, no theme commands, value text not shown");
        bool green = false; for (auto& k : c) if (k.tag == AETHER_PAINT_FILL_ROUNDED_RECT && color_is(k.color, 0, 255, 0)) green = true;
        check(green, "appearance:none paints the author background");
    }
    {   auto c = commands_for(p, "sm");
        check(c.size() == 1 && color_is(c[0].color, 118, 118, 118) && rect_is(c[0].rect, 10, 230, 2, 2), "size <= 2: one border-coloured square");
    }
    {   // a focused checkbox draws no text caret: only the focus ring stroke next to the control's own stroke
        auto c = commands_for(p, "cb", "cb");
        check(count(c, AETHER_PAINT_FILL_ROUNDED_RECT) == 1 && count(c, AETHER_PAINT_STROKE_ROUNDED_RECT) == 2 && count(c, AETHER_PAINT_DRAW_TEXT) == 0,
              "focused checkbox: no caret (one fill), control stroke + focus ring");
    }
}

static void paint_dpi() {
    ua_cb_page p("<div style='position:absolute;left:10px;top:20px'><input id=cb type=checkbox style='position:absolute;left:0;top:0;margin:0'></div>", "", 2.f);
    auto c = commands_for(p, "cb");
    if (getenv("UACB_DUMP")) for (auto& k : c) std::fprintf(stderr, "  dsf2 tag=%d rect=%.2f,%.2f,%.2f,%.2f r=%.2f w=%.2f\n", (int)k.tag, k.rect.x,k.rect.y,k.rect.width,k.rect.height,k.radius,k.stroke);
    for (auto& k : c) {
        if (k.tag == AETHER_PAINT_STROKE_ROUNDED_RECT) check(near_(k.stroke, 2.f) && near_(k.radius, 3.f), "DSF 2: border is 2 device px (radius 4 - 1)");
        if (k.tag == AETHER_PAINT_FILL_ROUNDED_RECT) check(near_(k.radius, 3.6f), "DSF 2: fill radius 4 - 0.4");
    }
    check(!c.empty(), "DSF 2: painted");
}

int main() {
    computed_style_tests();
    layout_tests();
    dpi_layout();
    incremental_tests();
    paint_tests();
    paint_dpi();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("OK: UA-CB checkable");
    return 0;
}
