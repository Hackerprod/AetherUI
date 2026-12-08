// UA-C: Chromium-parity UA defaults (cursor, th text-align, overflow:clip, blockified display).
// Expected values were measured in Chrome 159 (getComputedStyle) and cross-checked against the Blink
// sources named in ua_stylesheet.cpp / style_runtime_core.cpp.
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


static aether_node_t node_of(Page& p, const char* id) { return p.nodes.at(id); }

// ---- 1. cursor -------------------------------------------------------------------------------------------------
static void t1_cursor() {
    {
        // Chrome: a[href] and every descendant (img, i, span) pointer; a without href auto (folds to default).
        Page p(R"(<body><a id="a1" href="x"><img id="i1"><i id="i2"></i><span id="s1">t</span></a><a id="a2">n</a>
<a id="a3" href="x" style="cursor:default"><span id="s3">d</span></a>
<a id="a4" href="x"><span id="s4" style="cursor:auto">auto</span></a>
<a id="a5" href="x" style="cursor:not-allowed"><span id="s5">na</span></a>
<a id="a6" href="x"><label id="l6">lab</label><button id="b6">b</button></a>
<area id="ar" href="x"></body>)");
        check(p.ok, "t1 setup");
        for (const char* id : {"a1", "i1", "i2", "s1"})
            check(p.S(id).cursor == AETHER_CURSOR_POINTER, std::string("a[href] subtree #") + id + " pointer");
        check(p.S("a2").cursor == AETHER_CURSOR_DEFAULT, "a without href: default");
        check(p.S("a3").cursor == AETHER_CURSOR_DEFAULT && p.S("s3").cursor == AETHER_CURSOR_DEFAULT, "author cursor:default on the link wins and inherits");
        check(p.S("s4").cursor == AETHER_CURSOR_DEFAULT, "cursor:auto is a valid declaration and overrides the inherited pointer");
        check(p.S("s5").cursor == AETHER_CURSOR_DEFAULT, "not-allowed is accepted (folds to default until the ABI grows)");
        check(p.S("l6").cursor == AETHER_CURSOR_DEFAULT, "label is default even under a pointer link (html.css:400)");
        check(p.S("b6").cursor == AETHER_CURSOR_DEFAULT, "button is default under a pointer link");
        check(p.S("ar").cursor == AETHER_CURSOR_POINTER, "area[href] pointer");
    }
    {
        // Control cursors, Chrome 159: text-like input and textarea text; checkbox/radio/submit/button/reset/range/file/color
        // default; image pointer; button default; disabled controls default (attribute, not the host state).
        Page p(R"(<body><input id="t"><input id="tp" type="password"><textarea id="ta"></textarea>
<input id="cb" type="checkbox"><input id="rd" type="RADIO"><input id="sb" type="submit"><input id="bt" type="button">
<input id="rs" type="reset"><input id="rg" type="range"><input id="fl" type="file"><input id="co" type="color">
<input id="im" type="image"><button id="bn">b</button><label id="lb"><span id="ls">x</span></label>
<input id="dt" disabled><input id="di" type="image" disabled><textarea id="dta" disabled></textarea><select id="ds" disabled></select><button id="dbn" disabled>b</button></body>)");
        for (const char* id : {"t", "tp", "ta"}) check(p.S(id).cursor == AETHER_CURSOR_TEXT, std::string("#") + id + " text");
        for (const char* id : {"cb", "rd", "sb", "bt", "rs", "rg", "fl", "co", "bn", "lb", "ls"})
            check(p.S(id).cursor == AETHER_CURSOR_DEFAULT, std::string("#") + id + " default");
        check(p.S("im").cursor == AETHER_CURSOR_POINTER, "input[type=image] pointer");
        for (const char* id : {"dt", "di", "dta", "ds", "dbn"})
            check(p.S(id).cursor == AETHER_CURSOR_DEFAULT, std::string("disabled #") + id + " default");
    }
    {
        // Author rules beat the UA layer: a{cursor:text}, and the preflight form [role=button],button{cursor:pointer}.
        Page p(R"(<body><a id="a" href="x">l</a><button id="b">b</button><div id="r" role="button">r</div></body>)",
               "a{cursor:text} [role=button],button{cursor:pointer}");
        check(p.S("a").cursor == AETHER_CURSOR_TEXT, "author a{cursor:text} beats the UA a[href] rule");
        check(p.S("b").cursor == AETHER_CURSOR_POINTER && p.S("r").cursor == AETHER_CURSOR_POINTER, "author preflight button/role=button pointer");
    }
    {
        // Re-resolving after the href attribute is added switches the cursor.
        Page p(R"(<body><a id="a">l</a></body>)");
        check(p.S("a").cursor == AETHER_CURSOR_DEFAULT, "a without href default");
        aether_element_set_attribute(node_of(p, "a"), "href", "x");
        p.resolve();
        check(p.S("a").cursor == AETHER_CURSOR_POINTER, "adding href re-resolves to pointer");
    }
}

// ---- 2. th text-align (-internal-center) -----------------------------------------------------------------------
static int ta(Page& p, const char* id) { return p.S(id).text_align; }

static void t2_th_text_align() {
    // Chrome 159 matrix (getComputedStyle, table > tr > th): the th takes the immediate parent's text-align unless it is the
    // initial `start`, in which case it is center (Blink longhands_custom.cc:9987-9997).
    Page p(R"(<body>
<table id="t0"><tr><th id="h0">a</th></tr></table>
<table id="tl" style="text-align:left"><tr><th id="hl">a</th></tr></table>
<table id="tr" style="text-align:right"><tr><th id="hr">a</th></tr></table>
<table id="tc" style="text-align:center"><tr><th id="hc">a</th></tr></table>
<table id="tj" style="text-align:justify"><tr><th id="hj">a</th></tr></table>
<table id="ts" style="text-align:start"><tr><th id="hs">a</th></tr></table>
<table id="te" style="text-align:end"><tr><th id="he">a</th></tr></table>
<table style="text-align:left"><tr style="text-align:start"><th id="hrs">a</th></tr></table>
<table style="text-align:left"><thead><tr><th id="hth">a</th></tr></thead></table>
<table style="text-align:right"><tr><th id="hn"><span id="sn">x</span></th><td id="td">d</td></tr></table>
<div style="text-align:right"><table><tr><th id="hdiv">a</th></tr></table></div>
<table style="text-align:left"><tr><th id="hexp" style="text-align:right">a</th><th id="hinh" style="text-align:inherit">b</th></tr></table>
</body>)", "");
    check(p.ok, "t2 setup");
    check(ta(p, "h0") == AETHER_TEXT_ALIGN_CENTER, "plain th center");
    check(ta(p, "hl") == AETHER_TEXT_ALIGN_LEFT, "th under left table -> left");
    check(ta(p, "hr") == AETHER_TEXT_ALIGN_RIGHT, "th under right table -> right");
    check(ta(p, "hc") == AETHER_TEXT_ALIGN_CENTER, "th under center table -> center");
    check(ta(p, "hj") == AETHER_TEXT_ALIGN_JUSTIFY, "th under justify table -> justify");
    check(ta(p, "hs") == AETHER_TEXT_ALIGN_CENTER, "th under explicit start -> center");
    check(ta(p, "he") == AETHER_TEXT_ALIGN_END, "th under end table -> end (not the initial value)");
    check(ta(p, "hrs") == AETHER_TEXT_ALIGN_CENTER, "tr{start} under a left table: only the immediate parent counts -> center");
    check(ta(p, "hth") == AETHER_TEXT_ALIGN_LEFT, "left reaches th through thead/tr by inheritance");
    check(ta(p, "hn") == AETHER_TEXT_ALIGN_RIGHT && ta(p, "sn") == AETHER_TEXT_ALIGN_RIGHT, "th under right table, children inherit the resolved value");
    check(ta(p, "td") == AETHER_TEXT_ALIGN_RIGHT, "td has no UA alignment: inherits right");
    check(ta(p, "hdiv") == AETHER_TEXT_ALIGN_RIGHT, "right from a div ancestor reaches the th");
    check(ta(p, "hexp") == AETHER_TEXT_ALIGN_RIGHT, "author text-align on the th wins");
    check(ta(p, "hinh") == AETHER_TEXT_ALIGN_LEFT, "th{text-align:inherit} = parent's left");
    for (const char* id : {"h0", "hl", "hr", "hc", "hj", "hs", "he", "hrs", "hth", "hn", "sn", "td", "hdiv", "hexp", "hinh"})
        check(p.S(id).text_align != 100, std::string("private keyword never leaks on #") + id);
    {
        // Author th{text-align:inherit} under a start parent reads start (Chrome: start).
        Page q(R"(<body><table><tr><th id="h">a</th></tr></table></body>)", "th{text-align:inherit}");
        check(ta(q, "h") == AETHER_TEXT_ALIGN_START, "author th{text-align:inherit} under start parent = start");
    }
    {
        // Re-resolving after the parent alignment changes re-resolves the th.
        Page q(R"(<body><table id="t"><tr><th id="h">a</th></tr></table></body>)");
        check(ta(q, "h") == AETHER_TEXT_ALIGN_CENTER, "th center before");
        aether_element_set_attribute(node_of(q, "t"), "style", "text-align:right");
        q.resolve();
        check(ta(q, "h") == AETHER_TEXT_ALIGN_RIGHT, "th follows the parent's new alignment on re-resolve");
    }
}

// ---- 3. overflow:clip for replaced elements and controls ---------------------------------------------------------
static bool ov(Page& p, const char* id, int v) { return p.S(id).overflow_x == v && p.S(id).overflow_y == v; }

static void t3_overflow_clip() {
    // Chrome 159: img video canvas iframe object embed select = clip; input except checkbox/radio/range = clip; checkbox/radio/
    // range, button, span, div = visible. textarea (auto) and inline svg (hidden) are NOT modelled (documented in the UA sheet).
    Page p(R"(<body><img id="img"><video id="video"></video><canvas id="canvas"></canvas><iframe id="iframe"></iframe>
<object id="object"></object><embed id="embed"><select id="select"></select>
<input id="text"><input id="pw" type="password"><input id="email" type="email"><input id="num" type="number"><input id="search" type="search">
<input id="tel" type="tel"><input id="url" type="url"><input id="date" type="date"><input id="file" type="file"><input id="color" type="color">
<input id="sub" type="submit"><input id="btn" type="button"><input id="rst" type="reset"><input id="image" type="image"><input id="TEXTU" type="TEXT">
<input id="cb" type="checkbox"><input id="rd" type="radio"><input id="rg" type="range"><input id="CB" type="CheckBox">
<button id="button">b</button><span id="span">s</span><div id="div">d</div><textarea id="ta"></textarea></body>)");
    check(p.ok, "t3 setup");
    for (const char* id : {"img", "video", "canvas", "iframe", "object", "embed", "select", "text", "pw", "email", "num", "search", "tel",
                           "url", "date", "file", "color", "sub", "btn", "rst", "image", "TEXTU"})
        check(ov(p, id, AETHER_OVERFLOW_CLIP), std::string("#") + id + " overflow clip");
    for (const char* id : {"cb", "rd", "rg", "CB", "button", "span", "div", "ta"})
        check(ov(p, id, AETHER_OVERFLOW_VISIBLE), std::string("#") + id + " overflow visible");
    {
        // img/video/canvas are NOT important: an author overflow wins (Chrome: visible / hidden). The important group
        // (input, select, iframe, object, embed) ignores author normal declarations (Chrome: author visible/hidden/auto -> clip).
        Page q(R"(<body><img id="i1" style="overflow:visible"><img id="i2" style="overflow:hidden"><canvas id="c1" style="overflow:auto"></canvas>
<input id="t1" style="overflow:visible"><input id="t2" style="overflow:hidden"><input id="t3" style="overflow:auto">
<select id="s1" style="overflow:visible"></select><iframe id="f1" style="overflow:hidden"></iframe><embed id="e1" style="overflow:visible">
<input id="cb1" type="checkbox" style="overflow:hidden"><button id="b1" style="overflow:hidden">b</button></body>)");
        check(ov(q, "i1", AETHER_OVERFLOW_VISIBLE), "author overflow:visible on img wins");
        check(ov(q, "i2", AETHER_OVERFLOW_HIDDEN), "author overflow:hidden on img wins");
        check(ov(q, "c1", AETHER_OVERFLOW_AUTO), "author overflow:auto on canvas wins");
        for (const char* id : {"t1", "t2", "t3", "s1", "f1", "e1"})
            check(ov(q, id, AETHER_OVERFLOW_CLIP), std::string("UA !important beats author normal on #") + id);
        check(ov(q, "cb1", AETHER_OVERFLOW_HIDDEN), "checkbox takes the author overflow");
        check(ov(q, "b1", AETHER_OVERFLOW_HIDDEN), "button takes the author overflow");
    }
    {
        // A plain author stylesheet rule loses to the UA !important (an author !important would win by layer order: documented
        // divergence of the same kind as the existing input[type=hidden] rule).
        Page q(R"(<body><input id="t1"></body>)", "input{overflow:visible}");
        check(ov(q, "t1", AETHER_OVERFLOW_CLIP), "author stylesheet overflow:visible loses to the UA !important");
    }
}

int main() {
    t1_cursor();
    t2_th_text_align();
    t3_overflow_clip();
    if (g_failures) { std::fprintf(stderr, "%d failure(s)\n", g_failures); return 1; }
    std::puts("OK: UA-C defaults");
    return 0;
}
