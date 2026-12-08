// FCF (flex column fit-content): the auto inline size of a non-stretched item of a COLUMN flex container is fit-content,
// min(max-content, max(min-content, container content width - margins)), not max-content.
// Blink: third_party/blink/renderer/core/layout/length_utils.cc:560-575 (`width:auto` is Length::FitContent() unless the
// constraint space says kStretchExplicit), flex/flex_layout_algorithm.cc:790-798 (kStretchExplicit only for align stretch)
// and :278-291 (ResolvedAlignSelf: an auto cross margin is flex-start, never stretch).
// Every number below was measured in headless Chrome 159 with aethersyn-lb-400.ttf at 10px/12px (every ASCII char 5px,
// space 3px): `aaaa` is 20px wide, 26 of them separated by spaces are 595px (max-content), the min-content is 20px.
// The container is 288px wide unless the row says otherwise. FIRST ROW = the coordinator's minimal case (HEAD engine:
// the item was 595x12 at x=-153.5, Chrome 288x36 at x=0).
#include "text_break_test_support.h"

using namespace tbt;

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }

struct box_s { const char* id; float x, y, w, h; };
struct row_s {
    const char* name;
    std::string css;      // appended to the sheet
    std::string html;     // body
    std::vector<box_s> boxes;
};

static const std::string W26 = rep("aaaa ", 25) + "aaaa";
static const std::string W8 = rep("aaaa ", 7) + "aaaa";
static const std::string LONG = rep("a", 60);
static const std::string BOX = "<span style='display:block;width:100px;height:20px'></span>";

// `#c` column container, 288 wide, `align-items:<ai>`, one item `#i` with `extra` style and text `text`.
static std::string col(const std::string& ai, const std::string& item_style = "", const std::string& text = W26,
                       const std::string& cont_style = "", const std::string& after = "") {
    return "<div id=c style='display:flex;flex-direction:column;width:288px;align-items:" + ai + ";" + cont_style +
           "'><div id=i style='" + item_style + "'>" + text + "</div>" + after + "</div>";
}

static std::vector<row_s> rows() {
    return {
        // 1. the minimal case required by the coordinator
        {"center (minimal case)", "", col("center"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"flex-start", "", col("flex-start"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"flex-end", "", col("flex-end"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"baseline", "", col("baseline"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        // stretch guard: the path is unchanged
        {"stretch", "", col("stretch"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"align-self:stretch in a centred container", "", col("center", "align-self:stretch"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"align-self:center in a stretch container", "",
            col("stretch", "align-self:center", W26, "", "<div id=j>" + W8 + "</div>"),
            {{"c", 0, 0, 288, 48}, {"i", 0, 0, 288, 36}, {"j", 0, 36, 288, 12}}},
        {"align-self:flex-start in a stretch container", "", col("stretch", "align-self:flex-start"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        // wrapping contents
        {"flex-wrap row of three 100x20 boxes, gap 12", ".ch{display:flex;flex-wrap:wrap;gap:12px}",
            "<div id=c style='display:flex;flex-direction:column;width:288px;align-items:center'><div id=i class=ch>" + BOX + BOX + BOX + "</div></div>",
            {{"c", 0, 0, 288, 52}, {"i", 0, 0, 288, 52}}},
        {"three inline-blocks of 100px", "", col("center", "", "<span style='display:inline-block;width:100px;height:20px'></span>"
            "<span style='display:inline-block;width:100px;height:20px'></span><span style='display:inline-block;width:100px;height:20px'></span>"),
            // width only (h < 0 = not checked): the line height of an empty inline-block depends on the host font metrics (strut);
            // the visual fixture col_fit_align pins Chrome's 288x46 with the real host
            {{"c", 0, 0, 288, -1}, {"i", 0, 0, 288, -1}}},
        {"nested row holds the boxes (min-content 300 wins)", "",
            "<div id=c style='display:flex;flex-direction:column;width:288px;align-items:center'><div id=i style='display:flex'>" + BOX + BOX + BOX + "</div></div>",
            {{"c", 0, 0, 288, 20}, {"i", -6, 0, 300, 20}}},
        // container wider than max-content: nothing to clamp
        {"container 900 keeps max-content", "", "<div id=c style='display:flex;flex-direction:column;width:900px;align-items:center'><div id=i>" + W26 + "</div></div>",
            {{"c", 0, 0, 900, 12}, {"i", 152.5f, 0, 595, 12}}},
        // margins
        {"margin 0 20px 0 10px", "", col("flex-start", "margin:0 20px 0 10px"), {{"c", 0, 0, 288, 36}, {"i", 10, 0, 258, 36}}},
        {"margin-left:auto (flex-start by the auto margin)", "", col("center", "margin-left:auto"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"margin:0 auto", "", col("flex-start", "margin:0 auto"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"percent margins 5%", "", col("flex-start", "margin:0 5%"), {{"c", 0, 0, 288, 36}, {"i", 14.4f, 0, 259.2f, 36}}},
        {"percent padding 10%", "", col("flex-start", "padding:0 10%"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"padding and border (content-box)", "", col("flex-start", "padding:0 10px;border:3px solid #000"), {{"c", 0, 0, 288, 42}, {"i", 0, 0, 288, 42}}},
        {"border-box with padding", "", col("flex-start", "box-sizing:border-box;padding:0 20px"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"container padding and border", "", col("center", "", W26, "padding:15px;border:4px solid #888"), {{"c", 0, 0, 326, 74}, {"i", 19, 19, 288, 36}}},
        // own widths are not touched
        {"width:50%", "", col("center", "width:50%"), {{"c", 0, 0, 288, 60}, {"i", 72, 0, 144, 60}}},
        {"width:200px", "", col("center", "width:200px"), {{"c", 0, 0, 288, 48}, {"i", 44, 0, 200, 48}}},
        {"width:fit-content", "", col("center", "width:fit-content"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"max-width:150px", "", col("center", "max-width:150px"), {{"c", 0, 0, 288, 60}, {"i", 69, 0, 150, 60}}},
        {"max-width:100%", "", col("center", "max-width:100%"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"min-width:300px", "", col("center", "min-width:300px"), {{"c", 0, 0, 288, 24}, {"i", -6, 0, 300, 24}}},
        {"min-width:50%", "", col("center", "min-width:50%"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        // unbreakable content: min-content wins over the available width
        {"60-char word", "", col("center", "", LONG), {{"c", 0, 0, 288, 12}, {"i", -6, 0, 300, 12}}},
        {"nowrap keeps max-content", "", col("center", "white-space:nowrap"), {{"c", 0, 0, 288, 12}, {"i", -153.5f, 0, 595, 12}}},
        {"short text keeps max-content", "", col("center", "", "aaaa aa"), {{"c", 0, 0, 288, 12}, {"i", 127.5f, 0, 33, 12}}},
        // text properties that change the intrinsic widths
        {"letter-spacing:2px", "", col("center", "letter-spacing:2px"), {{"c", 0, 0, 288, 48}, {"i", 0, 0, 288, 48}}},
        {"word-break:break-all", "", col("center", "word-break:break-all"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"white-space:pre-wrap", "", col("center", "white-space:pre-wrap"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        // container flavours
        {"column-reverse", "", col("center", "", W26, "flex-direction:column-reverse"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"column wrap, height:60px", "", col("center", "", W26, "flex-wrap:wrap;height:60px"), {{"c", 0, 0, 288, 60}, {"i", 0, 0, 288, 36}}},
        {"column wrap-reverse, height:60px", "", col("flex-start", "", W26, "flex-wrap:wrap-reverse;height:60px"), {{"c", 0, 0, 288, 60}, {"i", 0, 0, 288, 36}}},
        {"stretch + wrap (multi-line stretch item)", "", col("stretch", "", W26, "flex-wrap:wrap;height:200px"), {{"c", 0, 0, 288, 200}, {"i", 0, 0, 288, 36}}},
        {"inline-flex column, max-width:200px", "", col("center", "", W26, "display:inline-flex;max-width:200px;width:auto"), {{"c", 0, 0, 200, 48}, {"i", 0, 0, 200, 48}}},
        {"inline-flex column, no max-width", "", col("center", "", W26, "display:inline-flex;width:auto"), {{"c", 0, 0, 595, 12}, {"i", 0, 0, 595, 12}}},
        {"definite height + flex:1", "", col("center", "flex:1 1 0;min-width:0", W26, "height:200px"), {{"c", 0, 0, 288, 200}, {"i", 0, 0, 288, 200}}},
        {"container max-height", "", col("center", "", W26, "max-height:20px"), {{"c", 0, 0, 288, 20}, {"i", 0, 0, 288, 36}}},
        {"overflow:hidden item", "", col("center", "overflow:hidden"), {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        // text in the container directly: an anonymous flex item
        {"anonymous text item", "", "<div id=c style='display:flex;flex-direction:column;width:288px;align-items:center'>" + W26 + "</div>",
            {{"c", 0, 0, 288, 36}}},
        // nested containers
        {"nested column flex", "", "<div id=c style='display:flex;flex-direction:column;width:288px;align-items:center'>"
            "<div id=i style='display:flex;flex-direction:column'><div>" + W26 + "</div></div></div>", {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"nested centred column flex", "", "<div id=c style='display:flex;flex-direction:column;width:288px;align-items:center'>"
            "<div id=i style='display:flex;flex-direction:column;align-items:center'><div>" + W26 + "</div></div></div>", {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        {"grid item (already fit-content)", "", "<div id=c style='display:flex;flex-direction:column;width:288px;align-items:center'>"
            "<div id=i style='display:grid;grid-template-columns:1fr'><div>" + W26 + "</div></div></div>", {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        // several items: the second one is centred, heights add
        {"two items", "", col("center", "", W26, "", "<div id=j>aaaa aa</div>"), {{"c", 0, 0, 288, 48}, {"i", 0, 0, 288, 36}, {"j", 127.5f, 36, 33, 12}}},
        {"two items with gap", "", col("center", "", W26, "gap:7px", "<div id=j>" + W8 + "</div>"),
            {{"c", 0, 0, 288, 55}, {"i", 0, 0, 288, 36}, {"j", 53.5f, 43, 181, 12}}},
        // unchanged: a ROW container keeps shrinking its item by flex-shrink (text 288 wide, three lines)
        {"row container unchanged", "", "<div id=c style='display:flex;flex-direction:row;align-items:center;width:288px'><div id=i>" + W26 + "</div></div>",
            {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
        // the grid guard: justify-items:center sizes the item fit-content (unchanged by FCF)
        {"grid justify-items:center", "", "<div id=c style='display:grid;width:288px;grid-template-columns:288px;justify-items:center'><div id=i>" + W26 + "</div></div>",
            {{"c", 0, 0, 288, 36}, {"i", 0, 0, 288, 36}}},
    };
}

int main() {
    lb_advances() = true;
    for (const auto& r : rows()) {
        fixture f(r.css, r.html);
        expect(f.status == AETHER_OK, std::string(r.name) + ": layout status");
        if (f.status != AETHER_OK) continue;
        for (const auto& b : r.boxes) {
            const auto got = f.rect(b.id);
            const bool ok = near(got.x, b.x, .6f) && near(got.y, b.y, .6f) && near(got.width, b.w, .6f) && (b.h < 0 || near(got.height, b.h, .6f));
            expect(ok, std::string(r.name) + " #" + b.id + ": " + std::to_string(got.x) + "," + std::to_string(got.y) + " " + std::to_string(got.width) + "x" +
                std::to_string(got.height) + " != " + std::to_string(b.x) + "," + std::to_string(b.y) + " " + std::to_string(b.w) + "x" + std::to_string(b.h));
        }
    }
    if (failures) { std::fprintf(stderr, "%d failures\n", failures); return 1; }
    std::puts("flex column fit tests passed");
    return 0;
}
