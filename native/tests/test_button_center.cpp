// BTN-CENTER: a <button>'s in-flow content is centred in the FINAL border box (explicit height, min-height, max-height, flex/grid
// stretch), with safe alignment (overflow never moves it up). Blink: html.css:430 `button{-internal-align-content-block:center}`,
// block_layout_algorithm.cc:1374/1519 (unconstrained_intrinsic_block_size), block_layout_algorithm_utils.cc:183-201 AlignBlockContent
// (free = FragmentBlockSize - content extent, ClampNegativeToZero for IsButtonOrInputButton, children moved by free / 2).
// Every expected value was derived from the Chrome 159 measurements of D:\SkynetScratch\btn\m.html / m2.html (same markup shapes,
// 20px line) re-expressed for the harness measurer (10 px per char, line box 12). Cases are tagged with the Chrome case they mirror.
#include "table_test_support.h"
#include <cstdio>
using table_test::Page;
namespace {
const char* kReset = "*{margin:0;padding:0;border:0;box-sizing:border-box;line-height:12px}body{margin:0}button{display:inline-block}";
void near(const char* what, float actual, float expected) {
    if (std::fabs(actual - expected) > 0.02f) {
        std::fprintf(stderr, "FAIL %s: engine %g expected %g\n", what, actual, expected);
        ++table_test::failures;
    }
}
// Offset of #child from the top of #box (border box), plus the height of #box.
void centred(const char* name, const std::string& html, const std::string& css, float box_h, float child_dy,
             const char* box = "b", const char* child = "c") {
    Page p(html, std::string(kReset) + css);
    near((std::string(name) + " box height").c_str(), p.rect(box).height, box_h);
    near((std::string(name) + " child dy").c_str(), p.rect(child).y - p.rect(box).y, child_dy);
}
std::string btn(const char* attrs, const char* inner = "<div id=c>ab</div>") {
    return std::string("<button id=b ") + attrs + ">" + inner + "</button>";
}
}
int main() {
    // min-height only: Chrome min-height:40px dy 10 (20px line) -> (40-12)/2 = 14
    centred("min-height", btn(""), "#b{min-height:40px}", 40, 14);
    // border 2 + padding 10: extent 36, free 4 -> 2 + 10 + 2; Chrome border:3px;padding:5px 0 (extent 28): 3 + 5 + 6
    centred("min-height padding border", btn(""), "#b{min-height:40px;padding:10px;border:2px solid #000}", 40, 14);
    centred("min-height border padding 2", btn(""), "#b{min-height:40px;padding:5px 0;border:3px solid #000}", 40, 14);
    // no free space: auto height equals the content
    centred("auto", btn(""), "#b{}", 12, 0);
    centred("auto min-height smaller", btn(""), "#b{min-height:8px}", 12, 0);
    // explicit height (regression guard, same as HEAD)
    centred("height", btn(""), "#b{height:40px}", 40, 14);
    // clamped explicit height: pre-clamp height 10 would have centred in 10 (HEAD), Chrome centres in the final 40
    centred("height then min-height", btn(""), "#b{height:10px;min-height:40px}", 40, 14);
    // fractional free space is kept (Chrome min-height:35px dy 7.5 with a 20px line): (35-12)/2
    centred("fraction", btn(""), "#b{min-height:35px}", 35, 11.5);
    centred("fraction 41", btn(""), "#b{min-height:41px}", 41, 14.5);
    // content-box: min-height 40 + padding 10 -> border box 60, dy 10 + (40-12)/2
    centred("content-box", btn(""), "#b{box-sizing:content-box;min-height:40px;padding:10px}", 60, 24);
    // overflow: safe alignment, no upward shift (Chrome height:8px with a 20px child: dy 0)
    centred("overflow", btn(""), "#b{height:8px}", 8, 0);
    centred("overflow padding", btn(""), "#b{height:8px;padding:3px 0}", 8, 3);
    centred("overflow hidden", btn(""), "#b{height:8px;overflow:hidden}", 8, 0);
    centred("overflow auto", btn("", "<div id=c style='height:80px'></div>"), "#b{height:30px;overflow:auto}", 30, 0);
    centred("max-height below content", btn(""), "#b{max-height:8px}", 8, 0);
    // child bigger than the box, with margins: extent includes margins, overflow clamped, only the leading margin remains
    centred("overflow margins", btn("", "<div id=c style='height:30px;margin:5px 0'></div>"), "#b{height:10px}", 10, 5);
    // children margins are part of the extent (Chrome min-height:40 + p margin 10: p margins do not collapse out of a button)
    centred("child margins", btn("", "<div id=c style='height:12px;margin:10px 0'></div>"), "#b{min-height:50px}", 50, 19);
    centred("child margin top", btn("", "<div id=c style='height:12px;margin-top:7px'></div>"), "#b{min-height:40px}", 40, 17.5f);
    // negative margin: the extent is signed (Chrome height:40 child margin-top:-10, extent 10)
    centred("negative margin", btn("", "<div id=c style='height:20px;margin-top:-10px'></div>"), "#b{height:40px}", 40, 5);
    // percentage height: definite parent centres, an auto parent resolves to auto and min-height centres
    centred("pct definite", "<div id=p style='height:50px'>" + btn("") + "</div>", "#b{height:100%}", 50, 19);
    centred("pct auto", "<div id=p>" + btn("") + "</div>", "#b{height:100%;min-height:40px}", 40, 14);
    {   // flex row, stretch (forced definite height) and flex-start + min-height (no stretch)
        centred("flex stretch", "<div id=f style='display:flex;height:60px;align-items:stretch'>" + btn("") + "</div>", "#f{width:200px}", 60, 24);
        centred("flex start min-height", "<div id=f style='display:flex;height:60px;align-items:flex-start'>" + btn("") + "</div>",
                "#b{min-height:40px}", 40, 14);
        // flex item with margins: stretch minus the margins (Chrome display:block;margin:5px 0 in a 60px flex: 50, dy 15 with 20px line)
        centred("flex stretch margins", "<div id=f style='display:flex;height:60px'>" + btn("") + "</div>", "#b{margin:5px 0}", 50, 19);
        // column flex, grown by flex:1 in a 100px container, and flex:none with min-height
        centred("flex column grow", "<div id=f style='display:flex;flex-direction:column;height:100px'>" + btn("") + "</div>",
                "#b{flex:1}", 100, 44);
        centred("flex column min", "<div id=f style='display:flex;flex-direction:column;height:200px'>" + btn("") + "</div>",
                "#b{flex:none;min-height:60px}", 60, 24);
        // grid stretch
        centred("grid stretch", "<div id=f style='display:grid;height:60px'>" + btn("") + "</div>", "#f{width:200px}", 60, 24);
    }
    // a flex/grid button lays its content out with the flex/grid algorithm: not centred by this rule (Chrome dy 0)
    centred("button display flex", btn(""), "#b{display:flex;min-height:40px}", 40, 0);
    centred("button display grid", btn(""), "#b{display:grid;min-height:40px}", 40, 0);
    // tag based only: div role=button is a plain block
    centred("div role=button", "<div id=b role=button style='min-height:40px'><div id=c>ab</div></div>", "", 40, 0);
    {   // abspos in a positioned button: top:0 stays at the padding edge, static position follows the shifted content, bottom:0 is
        // relative to the final box (Chrome min-height:50 line 20: 0 / 30 / 20 for a 20-high child; here line 12, box 40, child 5)
        const char* inner = "<div id=c>ab</div><div id=s style='position:absolute;height:5px'></div>"
                            "<div id=t style='position:absolute;top:0;height:5px'></div>"
                            "<div id=u style='position:absolute;bottom:0;height:5px'></div>";
        Page p(btn("", inner), std::string(kReset) + "#b{position:relative;min-height:40px}");
        near("abspos static", p.rect("s").y - p.rect("b").y, 14 + 12);
        near("abspos top:0", p.rect("t").y - p.rect("b").y, 0);
        near("abspos bottom:0", p.rect("u").y - p.rect("b").y, 35);
        near("abspos content", p.rect("c").y - p.rect("b").y, 14);
    }
    {   // idempotence: laying out the same document twice produces the same geometry
        Page p(btn(""), std::string(kReset) + "#b{min-height:40px}");
        const float first = p.rect("c").y;
        aether_layout_result_destroy(p.result);
        p.result = nullptr;
        if (aether_layout_layout(p.engine, p.doc, p.styles, 800.f, 600.f, nullptr, nullptr, &p.result) != AETHER_OK) std::abort();
        near("second layout", p.rect("c").y, first);
    }
    if (table_test::failures) { std::fprintf(stderr, "%d button-center failures\n", table_test::failures); return 1; }
    std::puts("button-center ok");
    return 0;
}
