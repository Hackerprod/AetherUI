// P0-10: default HTML semantics of the native UA sheet. Expected values were measured
// in Chrome 159 (getComputedStyle / getBoundingClientRect, parent font 16px, no author
// CSS). Where the engine deliberately differs from Chrome the comment says so.
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

static int g_failures = 0;
static void check(bool ok, const std::string& what) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what.c_str()); ++g_failures; }
}
static bool near_(float a, float b, float eps = 0.01f) { return std::fabs(a - b) <= eps; }

struct Page {
    aether_doc_t doc{};
    aether_style_runtime_t rt{};
    aether_style_environment_t env{800, 600, 1, 16, 0, 0, 0};
    std::map<std::string, aether_computed_style_t> styles;
    std::map<std::string, aether_node_t> nodes;
    bool ok = true;

    // ua: add the engine defaults at layer 0. author: layer 2.
    Page(const std::string& html, const std::string& author = "", bool ua = true) {
        aether_doc_create(&doc);
        aether_doc_parse_html(doc, html.c_str());
        aether_style_runtime_create(nullptr, &env, nullptr, nullptr, &rt);
        int64_t sh{};
        int32_t rules{};
        if (ua) ok &= aether_style_runtime_add_stylesheet(rt, aether_style_runtime_defaults_css(), 0, "ua", &sh, &rules) == AETHER_OK;
        if (!author.empty()) ok &= aether_style_runtime_add_stylesheet(rt, author.c_str(), 2, "author", &sh, &rules) == AETHER_OK;
        resolve();
    }
    aether_node_t root() { return aether_doc_get_document_element(doc); }
    void collect(aether_node_t n) {
        if (aether_node_get_type(n) == AETHER_NODE_ELEMENT) {
            char* id = aether_element_get_attribute(n, "id");
            if (id && *id) nodes[id] = n;
        }
        for (int i = 0; i < aether_node_get_child_count(n); ++i) collect(aether_node_get_child(n, i));
    }
    void resolve() {
        for (auto& kv : styles) aether_computed_style_free(&kv.second);
        styles.clear();
        nodes.clear();
        collect(root());
        aether_style_transaction_t tx{};
        aether_style_runtime_prepare_revision(rt, root(), &env, &tx);
        aether_style_revision_t rev{};
        aether_style_runtime_commit_revision(rt, tx, &rev);
        aether_style_transaction_destroy(tx);
        for (int k = 0; k < aether_style_revision_style_count(rev); ++k) {
            aether_node_t n{};
            aether_computed_style_handle_t h{};
            uint32_t im{};
            aether_style_revision_get_style(rev, k, &n, &h, &im);
            if (aether_node_get_type(n) == AETHER_NODE_ELEMENT) {
                char* id = aether_element_get_attribute(n, "id");
                if (id && *id) {
                    aether_computed_style_t s{};
                    aether_computed_style_copy(h, &s);
                    styles[id] = s;
                }
            }
            aether_computed_style_handle_destroy(h);
        }
    }
    const aether_computed_style_t& S(const std::string& id) {
        auto it = styles.find(id);
        if (it == styles.end()) { std::fprintf(stderr, "FAIL: no style for #%s\n", id.c_str()); ++g_failures; static aether_computed_style_t z{}; return z; }
        return it->second;
    }
};

static float px(const aether_css_length& l, float fs) { return aether_css_length_resolve(l, 0, fs, 16, 800, 600); }

struct Box { bool has = false; float x = 0, y = 0, w = 0, h = 0; };

static aether_text_metrics_t fake_measure(const char* t, const aether_computed_style_t* st, float maxw, void*) {
    int lines = 1, cur = 0, mx = 0;
    for (const char* p = t; *p; ++p) {
        if (*p == '\n' && st->white_space == AETHER_WHITE_SPACE_PRE) { ++lines; mx = mx > cur ? mx : cur; cur = 0; }
        else ++cur;
    }
    mx = mx > cur ? mx : cur;
    float w = mx * 8.f;
    const float lh = 20;
    if (maxw > 0 && w > maxw) { int n = (int)(w / maxw) + 1; lines *= n; w = maxw; }
    return {w, lh * lines, lh * 0.8f};
}

static std::map<std::string, Box> layout(Page& p, float width = 800, float height = 600) {
    std::map<std::string, Box> out;
    aether_style_map_t map{};
    check(aether_style_runtime_create_resolved_style_map(p.rt, p.doc, &map) == AETHER_OK, "style map");
    aether_layout_engine_t le{};
    aether_layout_create(fake_measure, nullptr, &le);
    aether_layout_result_t res{};
    check(aether_layout_layout(le, p.doc, map, width, height, nullptr, nullptr, &res) == AETHER_OK, "layout");
    for (auto& kv : p.nodes) {
        Box b;
        if (auto bx = aether_layout_result_find_primary_box(res, kv.second)) {
            auto r = aether_layout_box_get_border_box(bx);
            b = {true, r.x, r.y, r.width, r.height};
        }
        out[kv.first] = b;
    }
    return out;
}

static void expect_box(const std::map<std::string, Box>& m, const char* id, float x, float y, float w, float h) {
    auto it = m.find(id);
    if (it == m.end() || !it->second.has) { check(false, std::string("box #") + id + " missing"); return; }
    const Box& b = it->second;
    char buf[200];
    std::snprintf(buf, sizeof buf, "box #%s expected %g,%g,%g,%g got %g,%g,%g,%g", id, x, y, w, h, b.x, b.y, b.w, b.h);
    check(near_(b.x, x, .01f) && near_(b.y, y, .01f) && near_(b.w, w, .01f) && near_(b.h, h, .01f), buf);
}
static void expect_nobox(const std::map<std::string, Box>& m, const char* id) {
    auto it = m.find(id);
    check(it != m.end() && !it->second.has, std::string("#") + id + " must have no box");
}

struct Row { const char* id; int display; float m[4]; float p[4]; };

static void t1_display_and_box() {
    const char* html =
        "<!doctype html><html><body>"
        "<aside id=aside>a</aside>"
        "<ul id=ul><li id=li>x<ul id=ulin><li>y</li></ul></li></ul>"
        "<ol id=ol><li>z</li></ol>"
        "<menu id=menu><li>m</li></menu>"
        "<dl id=dl><dt id=dt>t</dt><dd id=dd>d</dd></dl>"
        "<pre id=pre>p</pre>"
        "<p><code id=code>c</code><kbd id=kbd>k</kbd><samp id=samp>s</samp><b id=b>b</b><strong id=strong>s</strong>"
        "<i id=i>i</i><em id=em>e</em><small id=small>s</small><sub id=sub>s</sub><sup id=sup>s</sup>"
        "<img id=img><br id=br><label id=label>l</label><a id=a href=#>a</a></p>"
        "<details id=det open><summary id=sum>s</summary><div>d</div></details>"
        "<summary id=sumalone>s</summary>"
        "<table id=tbl><caption id=cap>c</caption><thead id=thead><tr id=tr><th id=th>h</th></tr></thead>"
        "<tbody id=tbody><tr><td id=td>d</td></tr></tbody><tfoot id=tfoot><tr><td>f</td></tr></tfoot></table>"
        "<hr id=hr><h5 id=h5>5</h5><h6 id=h6>6</h6>"
        "<div id=hdiv hidden>h</div><span id=hspan hidden>h</span><input id=ihid type=hidden>"
        "<datalist id=datalist><option>o</option></datalist><template id=tpl><p>t</p></template>"
        "<input id=itext type=text><button id=btn>b</button>"
        "</body></html>";
    Page p(html);
    check(p.ok, "UA sheet accepted");
    const int B = AETHER_DISPLAY_BLOCK, I = AETHER_DISPLAY_INLINE;
    const Row rows[] = {
        {"aside", B, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"ul", B, {16, 0, 16, 0}, {0, 0, 0, 40}},
        {"ulin", B, {0, 0, 0, 0}, {0, 0, 0, 40}},   // nested list margin rule
        {"ol", B, {16, 0, 16, 0}, {0, 0, 0, 40}},
        {"menu", B, {16, 0, 16, 0}, {0, 0, 0, 40}},
        {"li", AETHER_DISPLAY_LIST_ITEM, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"dl", B, {16, 0, 16, 0}, {0, 0, 0, 0}},
        {"dt", B, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"dd", B, {0, 0, 0, 40}, {0, 0, 0, 0}},
        // Chrome computes margin 13 (1em of the 13px monospace quirk size); the engine keeps the
        // inherited 16px size on purpose (proposal 5.2), so 16 is the engine value.
        {"pre", B, {16, 0, 16, 0}, {0, 0, 0, 0}},
        {"code", I, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"kbd", I, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"samp", I, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"b", I, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"strong", I, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"i", I, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"em", I, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"small", I, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"sub", I, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"sup", I, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"img", I, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"br", AETHER_DISPLAY_LINE_BREAK, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"label", I, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"a", I, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"det", B, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"sum", AETHER_DISPLAY_LIST_ITEM, {0, 0, 0, 0}, {0, 0, 0, 0}},   // details > summary:first-of-type
        {"sumalone", B, {0, 0, 0, 0}, {0, 0, 0, 0}},                      // bare summary is block
        {"tbl", AETHER_DISPLAY_TABLE, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"cap", AETHER_DISPLAY_TABLE_CAPTION, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"thead", AETHER_DISPLAY_TABLE_HEADER_GROUP, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"tbody", AETHER_DISPLAY_TABLE_ROW_GROUP, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"tfoot", AETHER_DISPLAY_TABLE_FOOTER_GROUP, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"tr", AETHER_DISPLAY_TABLE_ROW, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"th", AETHER_DISPLAY_TABLE_CELL, {0, 0, 0, 0}, {1, 1, 1, 1}},
        {"td", AETHER_DISPLAY_TABLE_CELL, {0, 0, 0, 0}, {1, 1, 1, 1}},
        {"hr", B, {8, 0, 8, 0}, {0, 0, 0, 0}},
        {"hdiv", AETHER_DISPLAY_NONE, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"hspan", AETHER_DISPLAY_NONE, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"ihid", AETHER_DISPLAY_NONE, {0, 0, 0, 0}, {1, 0, 1, 0}},  // keeps the generic input padding
        {"datalist", AETHER_DISPLAY_NONE, {0, 0, 0, 0}, {0, 0, 0, 0}},
        {"tpl", AETHER_DISPLAY_NONE, {0, 0, 0, 0}, {0, 0, 0, 0}},
    };
    for (const Row& r : rows) {
        const auto& s = p.S(r.id);
        const float fs = s.font_size;
        char buf[160];
        std::snprintf(buf, sizeof buf, "#%s display %d expected %d", r.id, s.display, r.display);
        check(s.display == r.display, buf);
        const float mm[4] = {px(s.margin.top, fs), px(s.margin.right, fs), px(s.margin.bottom, fs), px(s.margin.left, fs)};
        const float pp[4] = {px(s.padding.top, fs), px(s.padding.right, fs), px(s.padding.bottom, fs), px(s.padding.left, fs)};
        for (int k = 0; k < 4; ++k) {
            // hr auto side margins resolve to 0 here: the left/right are checked as 'auto' below.
            if (std::strcmp(r.id, "hr") == 0 && (k == 1 || k == 3)) continue;
            std::snprintf(buf, sizeof buf, "#%s margin[%d] %g expected %g", r.id, k, mm[k], r.m[k]);
            check(near_(mm[k], r.m[k]), buf);
            std::snprintf(buf, sizeof buf, "#%s padding[%d] %g expected %g", r.id, k, pp[k], r.p[k]);
            check(near_(pp[k], r.p[k]), buf);
        }
    }
    // hr: auto side margins, border 1px inset on all sides, overflow hidden.
    const auto& hr = p.S("hr");
    check(hr.margin.left.unit == AETHER_CSS_UNIT_AUTO && hr.margin.right.unit == AETHER_CSS_UNIT_AUTO, "hr margin-left/right auto");
    check(near_(hr.border_width.top.value, 1) && near_(hr.border_width.right.value, 1) &&
          near_(hr.border_width.bottom.value, 1) && near_(hr.border_width.left.value, 1), "hr border width 1px");
    check(hr.border_styles.top == AETHER_BORDER_STYLE_INSET && hr.border_styles.left == AETHER_BORDER_STYLE_INSET, "hr border inset");
    check(hr.overflow_x == AETHER_OVERFLOW_HIDDEN && hr.overflow_y == AETHER_OVERFLOW_HIDDEN, "hr overflow hidden");
    // pre / code family and white-space.
    check(std::strcmp(p.S("pre").font_family, "monospace") == 0 && p.S("pre").white_space == AETHER_WHITE_SPACE_PRE, "pre monospace + white-space pre");
    for (const char* id : {"code", "kbd", "samp"})
        check(std::strcmp(p.S(id).font_family, "monospace") == 0, std::string("#") + id + " monospace");
    // Weights: Chrome b/strong 700 under a 400 parent (bolder/lighter is not implemented, see report).
    check(p.S("b").font_weight == 700 && p.S("strong").font_weight == 700, "b/strong 700");
    check(p.S("th").font_weight == 700 && p.S("td").font_weight == 400, "th 700, td 400");
    // th text-align: plain center. UA-C 2 removed the old divergence: th is `-internal-center` like Chrome, so an explicit
    // ancestor alignment is inherited (matrix in test_ua_c_defaults.cpp); with nothing set the result is still center.
    check(p.S("th").text_align == AETHER_TEXT_ALIGN_CENTER, "th text-align center");
    check(p.S("cap").text_align == AETHER_TEXT_ALIGN_CENTER, "caption text-align center");
    // h5 / h6 (Chrome: 13.28px / 10.72px, margins 22.1776 / 24.9776, bold).
    check(near_(p.S("h5").font_size, 13.28f) && p.S("h5").font_weight == 700, "h5 13.28px bold");
    check(near_(px(p.S("h5").margin.top, p.S("h5").font_size), 22.1776f, 0.001f), "h5 margin 22.1776");
    check(near_(p.S("h6").font_size, 10.72f) && p.S("h6").font_weight == 700, "h6 10.72px bold");
    check(near_(px(p.S("h6").margin.top, p.S("h6").font_size), 24.9776f, 0.001f), "h6 margin 24.9776");
    // small/sub/sup: font-size smaller of 16 -> 13.3333.
    for (const char* id : {"small", "sub", "sup"})
        check(near_(p.S(id).font_size, 13.3333f, 0.001f), std::string("#") + id + " font-size 13.3333");
    // T4 regression guard for the pre-existing rules.
    const auto& btn = p.S("btn");
    check(near_(px(btn.padding.top, 14), 2) && near_(px(btn.padding.right, 14), 6) && near_(px(btn.padding.bottom, 14), 3) && near_(px(btn.padding.left, 14), 6), "button padding 2/6/3/6");
    check(btn.border_styles.top == AETHER_BORDER_STYLE_OUTSET && near_(btn.border_width.top.value, 2), "button border 2px outset");
    const auto& in = p.S("itext");
    check(near_(px(in.padding.top, 14), 1) && near_(px(in.padding.left, 14), 0), "input padding 1px 0");
    check(in.display == AETHER_DISPLAY_INLINE_BLOCK, "input inline-block");
}

static void t2_hidden_cascade() {
    const std::string html =
        "<!doctype html><html><body>"
        "<div id=h1 hidden>1</div>"
        "<div id=h2 hidden class=show>2</div>"
        "<div id=h3 hidden style='display:block'>3</div>"
        "<div id=h4 hidden class=imp>4</div>"
        "<span id=h5 hidden>5</span>"
        "<div id=h6 hidden=until-found>6</div>"
        "<div id=h7 hidden=''>7</div>"
        "<input id=i1 type=hidden><input id=i2 type=HIDDEN class=show><input id=i3 type=hidden style='display:block'>"
        "<input id=i4 type=hidden class=imp>"
        "</body></html>";
    {
        Page p(html, ".show{display:block}.imp{display:block !important}");
        check(p.S("h1").display == AETHER_DISPLAY_NONE, "[hidden] alone is none");
        check(p.S("h2").display == AETHER_DISPLAY_BLOCK, "author class beats UA [hidden]");
        check(p.S("h3").display == AETHER_DISPLAY_BLOCK, "inline style beats UA [hidden]");
        check(p.S("h4").display == AETHER_DISPLAY_BLOCK, "author !important beats UA [hidden]");
        check(p.S("h5").display == AETHER_DISPLAY_NONE, "span[hidden] is none");
        // hidden=until-found: the UA does not force none. Chrome renders a zero-height box
        // (content-visibility:hidden); the engine shows the content: documented divergence.
        check(p.S("h6").display == AETHER_DISPLAY_BLOCK, "hidden=until-found is not display:none");
        check(p.S("h7").display == AETHER_DISPLAY_NONE, "hidden='' is none");
        // input[type=hidden] !important in the UA beats non-important author/inline display (as Chrome).
        check(p.S("i1").display == AETHER_DISPLAY_NONE, "input hidden none");
        check(p.S("i2").display == AETHER_DISPLAY_NONE, "input TYPE=HIDDEN none (case-insensitive) despite author display");
        check(p.S("i3").display == AETHER_DISPLAY_NONE, "input hidden none despite inline display");
        // Accepted divergence (cascade compares important before layer): an author !important wins
        // over the UA !important, Chrome keeps none. Pinned so a cascade change is noticed.
        check(p.S("i4").display == AETHER_DISPLAY_BLOCK, "author !important shows a hidden input (documented divergence)");
    }
    {
        // Tailwind preflight (v3.4/v4): an author !important [hidden] rule keeps hidden elements hidden
        // even against author display utilities; until-found stays excluded.
        Page p(html,
               "[hidden]:where(:not([hidden=\"until-found\"])){display:none!important}"
               ".show{display:flex}.imp{display:block !important}");
        check(p.S("h1").display == AETHER_DISPLAY_NONE, "preflight: plain hidden none");
        check(p.S("h2").display == AETHER_DISPLAY_NONE, "preflight: .show (non-important) no longer shows hidden");
        check(p.S("h4").display == AETHER_DISPLAY_BLOCK, "preflight: later !important class wins by source order");
        check(p.S("h6").display == AETHER_DISPLAY_BLOCK, "preflight: until-found excluded");
    }
    {
        // Incremental path: changing the attribute re-resolves the element.
        Page p("<!doctype html><html><body><div id=x hidden>x</div></body></html>");
        check(p.S("x").display == AETHER_DISPLAY_NONE, "initially hidden");
        aether_element_set_attribute(p.nodes["x"], "hidden", "until-found");
        p.resolve();
        check(p.S("x").display == AETHER_DISPLAY_BLOCK, "after hidden -> until-found the block display returns");
        aether_element_set_attribute(p.nodes["x"], "hidden", "");
        p.resolve();
        check(p.S("x").display == AETHER_DISPLAY_NONE, "hidden again none");
    }
}

static void t3_fixture_geometry() {
    const char* html =
        "<!doctype html><html><head><meta charset=utf-8></head><body>"
        "<div id=top>top</div>"
        "<aside id=aside>Aside</aside>"
        "<ul id=ul><li id=li1>One</li><li id=li2>Two</li></ul>"
        "<ol id=ol><li id=oli>Item</li></ol>"
        "<dl id=dl><dt id=dt>Term</dt><dd id=dd>Definition</dd></dl>"
        "<pre id=pre>a  b\n  c</pre>"
        "<details id=det open><summary id=sum>Summary</summary><div id=body2>Body</div></details>"
        "<hr id=hr>"
        "<div id=hid1 hidden>H1</div>"
        "<div id=hid2 hidden class=show>H2 shown by author class</div>"
        "<div id=hid3 hidden style='display:block'>H3 shown by inline</div>"
        "<div id=hid4 hidden class=imp>H4</div>"
        "<span id=hid5 hidden>H5</span>"
        "<div id=end>end</div></body></html>";
    Page p(html,
           "html,body{margin:0;padding:0}"
           "body{font-family:Arial;font-size:16px;line-height:20px;width:400px;color:#000}"
           ".show{display:block}.imp{display:block !important}");
    auto m = layout(p);
    // Border boxes from Chrome 159 for the same markup (identical here: fake 8px/char measurer, line-height 20).
    expect_box(m, "top", 0, 0, 400, 20);
    expect_box(m, "aside", 0, 20, 400, 20);
    expect_box(m, "ul", 0, 56, 400, 40);
    expect_box(m, "li1", 40, 56, 360, 20);
    expect_box(m, "li2", 40, 76, 360, 20);
    expect_box(m, "ol", 0, 112, 400, 20);
    expect_box(m, "oli", 40, 112, 360, 20);
    expect_box(m, "dl", 0, 148, 400, 40);
    expect_box(m, "dt", 0, 148, 400, 20);
    expect_box(m, "dd", 40, 168, 360, 20);
    expect_box(m, "pre", 0, 204, 400, 40);
    expect_box(m, "det", 0, 260, 400, 40);
    expect_box(m, "sum", 0, 260, 400, 20);
    expect_box(m, "body2", 0, 280, 400, 20);
    expect_box(m, "hr", 0, 308, 400, 2);
    expect_nobox(m, "hid1");
    expect_box(m, "hid2", 0, 318, 400, 20);
    expect_box(m, "hid3", 0, 338, 400, 20);
    expect_box(m, "hid4", 0, 358, 400, 20);
    expect_nobox(m, "hid5");
    expect_box(m, "end", 0, 378, 400, 20);
}

static std::string table_html() {
    return "<!doctype html><html><body>"
           "<table id=t><caption id=cap>Cap</caption>"
           "<thead id=thead><tr id=r1><th id=c1>H1</th><th id=c2>Head2</th></tr></thead>"
           "<tbody id=tbody><tr id=r2><td id=c3>a</td><td id=c4>bbbbbb</td></tr>"
           "<tr id=r3><td id=c5>cc</td><td id=c6>d</td></tr></tbody>"
           "<tfoot id=tfoot><tr id=r4><td id=c7>f</td><td id=c8>g</td></tr></tfoot></table>"
           "<div id=after>after</div>"
           "<div style='display:flex'><table id=tf><tbody><tr><td id=f1>x</td></tr></tbody></table></div>"
           "<table id=ta style='position:absolute;left:10px;top:300px'><tbody><tr><td id=a1>y</td></tr></tbody></table>"
           "</body></html>";
}

static void t3b_table_geometry_unchanged() {
    // Row groups and captions are blockified for layout: geometry must equal what the pre-P0-10
    // engine produced (display inline, transparent row groups). Reference: the same page with the
    // author forcing the old transparent/inline values, and with the UA sheet absent for the group rules.
    Page withUa(table_html(), "html,body{margin:0}td,th{padding:3px}");
    Page asBlock(table_html(), "html,body{margin:0}td,th{padding:3px}thead,tbody,tfoot,caption{display:block}");
    Page asInline(table_html(), "html,body{margin:0}td,th{padding:3px}thead,tbody,tfoot,caption{display:inline}");
    auto a = layout(withUa), b = layout(asBlock), c = layout(asInline);
    check(a.size() == b.size() && a.size() == c.size(), "same element sets");
    for (const auto& kv : a) {
        for (auto* other : {&b, &c}) {
            const Box& o = other->at(kv.first);
            const Box& x = kv.second;
            char buf[160];
            std::snprintf(buf, sizeof buf, "table geometry #%s differs (%g,%g,%g,%g) vs (%g,%g,%g,%g)", kv.first.c_str(),
                          x.x, x.y, x.w, x.h, o.x, o.y, o.w, o.h);
            if (kv.first == "thead" || kv.first == "tbody" || kv.first == "tfoot" || kv.first == "cap") {
                // groups/caption boxes are not part of the geometry contract; cells and the table are.
                continue;
            }
            check(x.has == o.has && near_(x.x, o.x) && near_(x.y, o.y) && near_(x.w, o.w) && near_(x.h, o.h), buf);
        }
    }
    check(a["c1"].has && a["c8"].has && a["c8"].x > a["c1"].x, "table cells are laid out");
}

static void t5_display_keywords() {
    const char* names[] = {"list-item", "table-row-group", "table-header-group", "table-footer-group", "table-caption"};
    const int vals[] = {AETHER_DISPLAY_LIST_ITEM, AETHER_DISPLAY_TABLE_ROW_GROUP, AETHER_DISPLAY_TABLE_HEADER_GROUP,
                        AETHER_DISPLAY_TABLE_FOOTER_GROUP, AETHER_DISPLAY_TABLE_CAPTION};
    check(vals[0] == 10 && vals[1] == 11 && vals[2] == 12 && vals[3] == 13 && vals[4] == 14, "enum values 10..14");
    for (int i = 0; i < 5; ++i) {
        std::string css = std::string("#x{display:") + names[i] + "}";
        Page p("<!doctype html><html><body><span id=x>x</span></body></html>", css, false);
        check(p.S("x").display == vals[i], std::string("author display:") + names[i] + " computes to its keyword");
        // @supports reports the keyword as supported.
        Page q("<!doctype html><html><body><span id=y>x</span></body></html>",
               std::string("@supports (display:") + names[i] + "){#y{display:block}}", false);
        check(q.S("y").display == AETHER_DISPLAY_BLOCK, std::string("@supports (display:") + names[i] + ") true");
    }
    {
        Page p("<!doctype html><html><body><span id=x>x</span></body></html>", "#x{display:block}#x{display:foo}", false);
        check(p.S("x").display == AETHER_DISPLAY_BLOCK, "display:foo is still rejected (previous valid value survives)");
    }
    // list-item normalisation: layout equals block, including flex items and absolute positioning.
    const char* html = "<!doctype html><html><body><div id=f style='display:flex;width:300px'>"
                       "<div id=i1 class=k>aaaa</div><div id=i2 class=k>bb</div></div>"
                       "<div id=abs class=k style='position:absolute;left:5px;top:100px;width:80px'>cc</div>"
                       "<div id=blk class=k>dd</div></body></html>";
    Page a(html, "html,body{margin:0}.k{display:list-item}");
    Page b(html, "html,body{margin:0}.k{display:block}");
    check(a.S("i1").display == AETHER_DISPLAY_LIST_ITEM, "computed list-item preserved in the ABI");
    auto ma = layout(a), mb = layout(b);
    for (const auto& kv : ma) {
        const Box& o = mb.at(kv.first);
        const Box& x = kv.second;
        char buf[160];
        std::snprintf(buf, sizeof buf, "list-item layout #%s differs from block", kv.first.c_str());
        check(x.has == o.has && near_(x.x, o.x) && near_(x.y, o.y) && near_(x.w, o.w) && near_(x.h, o.h), buf);
    }
}

// LH-03: UA text defaults sit on the root, so author rules on `html` are not shadowed.
static bool col_is(const aether_color_rgba& c, float r, float g, float b) {
    return near_(c.r * 255.f, r, .6f) && near_(c.g * 255.f, g, .6f) && near_(c.b * 255.f, b, .6f);
}
// LH-03b: the UA sheet no longer sets line-height, so the laid out line height is `normal` (Chrome:
// Segoe UI 21px, Arial 18px at 16px). The flat factor 1.25 asserted below is only the flat struct
// default (aether_computed_style_default) that `normal` leaves untouched, not a UA value.
static void expect_text(Page& p, const char* id, const char* family, float size, float r, float g, float b, float lh_factor, const std::string& what) {
    const aether_computed_style_t& s = p.S(id);
    check(std::strcmp(s.font_family, family) == 0, what + ": font-family of #" + id + " is " + s.font_family + ", expected " + family);
    check(near_(s.font_size, size), what + ": font-size of #" + id);
    check(col_is(s.color, r, g, b), what + ": color of #" + id);
    if (lh_factor > 0) check(near_(s.line_height, lh_factor), what + ": line-height factor of #" + id);
}
static float line_h(const std::string& html, const std::string& css, const char* id = "d") {
    Page p(html, css);
    auto m = layout(p);
    auto it = m.find(id);
    return it != m.end() && it->second.has ? it->second.h : -1.f;
}

static void t6_root_inheritance() {
    const std::string doc = "<!doctype html><html><body id=b><div id=d>Hxg</div></body></html>";
    const std::string seg = "Segoe UI";
    {
        Page p(doc);
        expect_text(p, "d", "Segoe UI", 16, 32, 33, 36, 1.25f, "no author");
        expect_text(p, "b", "Segoe UI", 16, 32, 33, 36, 1.25f, "no author");
        check(near_(px(p.S("b").margin.top, 16), 8) && near_(px(p.S("b").margin.left, 16), 8), "body margin 8 kept");
        check(line_h(doc, "") == 20.f, "no author: one line 20");
    }
    {
        Page p(doc, "html{font-family:Arial;line-height:1.5}");
        expect_text(p, "d", "Arial", 16, 32, 33, 36, 1.5f, "html family+lh");
        expect_text(p, "b", "Arial", 16, 32, 33, 36, 1.5f, "html family+lh");
        check(line_h(doc, "html{font-family:Arial;line-height:1.5}") == 24.f, "html lh 1.5 -> 24");
    }
    check(line_h(doc, "html{line-height:24px}") == 24.f, "html lh 24px -> 24");
    {
        Page p(doc, "html{font-size:20px;color:#ff0000}");
        expect_text(p, "d", "Segoe UI", 20, 255, 0, 0, 1.25f, "html size+color");
        expect_text(p, "b", "Segoe UI", 20, 255, 0, 0, 1.25f, "html size+color");
    }
    {
        Page p(doc, "html{color:#f00}");
        expect_text(p, "d", "Segoe UI", 16, 255, 0, 0, 1.25f, "html color only");
    }
    {
        Page p(doc, "html{font-family:Arial;line-height:1} body{font-family:Times;line-height:1.5}");
        expect_text(p, "b", "Times", 16, 32, 33, 36, 1.5f, "html+body");
        expect_text(p, "d", "Times", 16, 32, 33, 36, 1.5f, "html+body");
        check(line_h(doc, "html{font-family:Arial;line-height:1} body{font-family:Times;line-height:1.5}") == 24.f, "body wins: 24");
    }
    {
        Page p(doc, "body{font-family:Times;line-height:1.5}");
        expect_text(p, "d", "Times", 16, 32, 33, 36, 1.5f, "body only");
    }
    {
        Page p(doc, "*{font-family:Arial;line-height:1}");
        expect_text(p, "b", "Arial", 16, 32, 33, 36, 1.f, "star");
        expect_text(p, "d", "Arial", 16, 32, 33, 36, 1.f, "star");
    }
    {
        Page p(doc, ":root{font-family:Arial;line-height:1.5;color:#00aa00}");
        expect_text(p, "d", "Arial", 16, 0, 170, 0, 1.5f, ":root");
        // :root beats html in specificity (Chrome parity), source order irrelevant.
        Page q(doc, ":root{line-height:2} html{line-height:1}");
        check(near_(q.S("d").line_height, 2.f), ":root specificity beats html");
    }
    {
        Page p(doc, "html{line-height:1.5 !important;font-family:Arial !important;color:#0a0 !important}");
        expect_text(p, "d", "Arial", 16, 0, 170, 0, 1.5f, "html !important");
        Page q(doc, "html{line-height:2 !important} body{line-height:1}");
        check(near_(q.S("b").line_height, 1.f), "body direct author rule beats inherited !important html");
    }
    {
        Page p("<!doctype html><html style='line-height:1.5;font-family:Arial;color:#f00'><body id=b><div id=d>Hxg</div></body></html>");
        expect_text(p, "d", "Arial", 16, 255, 0, 0, 1.5f, "inline style on html");
        check(line_h("<!doctype html><html style='line-height:1.5'><body><div id=d>Hxg</div></body></html>", "") == 24.f, "inline html lh 1.5 -> 24");
    }
    {
        // rem resolves from the html font size, author html size wins over the UA 16px.
        const std::string rd = "<!doctype html><html><body id=b><div id=d style='width:10rem'>Hxg</div></body></html>";
        Page p(rd, "html{font-size:15px}");
        expect_text(p, "d", "Segoe UI", 15, 32, 33, 36, -1, "html font-size 15");
        auto m = layout(p);
        check(near_(m["d"].w, 150.f), "10rem with html 15px = 150");
        Page q(rd, "html{font-size:62.5%}");
        auto mq = layout(q);
        check(near_(mq["d"].w, 100.f), "10rem with html 62.5% = 100");
        Page r(rd, "html{font-size:20px} body{font-size:1rem}");
        expect_text(r, "d", "Segoe UI", 20, 32, 33, 36, -1, "html 20px, body 1rem");
    }
    {
        // The flat factor of `normal` is not a round trip; use the laid out height (fake measurer: 20).
        check(line_h(doc, "html{line-height:1.5} body{line-height:normal}") == 20.f, "body line-height:normal wins over html 1.5");
        check(line_h(doc, "html{line-height:1.5}") == 24.f, "control: html 1.5 alone gives 24");
    }
    {
        // Body-rooted documents (no html element) keep the UA defaults on body.
        Page p("<body id=b><div id=d>Hxg</div></body>");
        expect_text(p, "b", "Segoe UI", 16, 32, 33, 36, 1.25f, "body-rooted");
        expect_text(p, "d", "Segoe UI", 16, 32, 33, 36, 1.25f, "body-rooted");
        check(near_(px(p.S("b").margin.top, 16), 8), "body-rooted margin 8");
        Page q("<style>#d{padding:1px}</style><body id=b><div id=d>Hxg</div></body>");
        expect_text(q, "b", "Segoe UI", 16, 32, 33, 36, 1.25f, "style+body-rooted");
        expect_text(q, "d", "Segoe UI", 16, 32, 33, 36, 1.25f, "style+body-rooted");
        Page r("<body id=b><div id=d>Hxg</div></body>", "body{font-family:Arial}");
        expect_text(r, "d", "Arial", 16, 32, 33, 36, 1.25f, "body-rooted author body");
    }
    {
        // html itself has no margin; body keeps 8 in a normal document.
        Page p(doc);
        check(near_(px(p.S("b").margin.bottom, 16), 8), "body margin bottom 8");
    }
    (void)seg;
}

int main() {
    t1_display_and_box();
    t2_hidden_cascade();
    t3_fixture_geometry();
    t3b_table_geometry_unchanged();
    t5_display_keywords();
    t6_root_inheritance();
    if (g_failures) { std::fprintf(stderr, "%d failure(s)\n", g_failures); return 1; }
    std::puts("OK: UA HTML defaults");
    return 0;
}
