// P0-06b phase 1: intrinsic sizes of words with line-break opportunities. Every expectation was measured in headless
// Chrome 159 with aethersyn-lb-400.ttf at 10px/12px (every ASCII character 5px): T = `aaaa-bbbb` is 45px wide, its widest
// atom `aaaa-` / `bbbb` 25px. min-content of a word is its widest atom (not the whole word), which feeds flex
// `min-width:auto`, grid `auto` tracks, table cells, shrink-to-fit boxes and `width:min-content` through the
// same measurer. Each row runs twice: with T and with the non-ASCII twin (`aaaa` -> four U+00E9, same advances).
#include "text_break_test_support.h"

using namespace tbt;

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }

struct box_s { const char* id; float x, y, w, h; };
struct row_s {
    const char* name;
    std::string css;
    std::string html;     // `%T` is replaced by the text
    std::vector<box_s> boxes;
    // backlog (not part of this item): a flex column with align-items:flex-start sizes the item to max-content without clamping it
    // to the container (45 instead of Chrome's 40, see the P0-06 xfail column_gap_synth). Strict xfail: must start failing the day it is fixed.
    bool xfail = false;
};

static std::vector<row_s> rows() {
    const std::string sib = "<div id=s style='width:5px;height:5px'></div>";
    return {
        {"flex row min-width:auto", "", "<div id=c style='display:flex;width:40px'><div id=i>%T</div>" + sib + "</div>",
            {{"c", 0, 0, 40, 24}, {"i", 0, 0, 36, 24}, {"s", 36, 0, 4, 5}}},
        {"flex row min-width:0", "", "<div id=c style='display:flex;width:40px'><div id=i style='min-width:0'>%T</div>" + sib + "</div>",
            {{"c", 0, 0, 40, 24}, {"i", 0, 0, 36, 24}, {"s", 36, 0, 4, 5}}},
        {"flex row fits", "", "<div id=c style='display:flex;width:100px'><div id=i>%T</div><div id=s>%T</div></div>",
            {{"c", 0, 0, 100, 12}, {"i", 0, 0, 45, 12}, {"s", 45, 0, 45, 12}}},
        {"shrink-to-fit inline-block", "", "<div id=c style='width:40px'><span id=i style='display:inline-block'>%T</span></div>",
            {{"c", 0, 0, 40, 24}, {"i", 0, 0, 40, 24}}},
        {"width:min-content", "", "<div id=c style='width:min-content'>%T</div>", {{"c", 0, 0, 25, 24}}},
        {"fit-content max-width", "", "<div id=c style='width:fit-content;max-width:30px'>%T</div>", {{"c", 0, 0, 30, 24}}},
        {"grid auto tracks", "", "<div id=c style='display:grid;grid-template-columns:auto auto;width:60px'><div id=i>%T</div><div id=s>%T</div></div>",
            {{"c", 0, 0, 60, 24}, {"i", 0, 0, 30, 24}, {"s", 30, 0, 30, 24}}},
        {"grid 1fr tracks", "", "<div id=c style='display:grid;grid-template-columns:1fr 1fr;width:60px'><div id=i>%T</div><div id=s>%T</div></div>",
            {{"c", 0, 0, 60, 24}, {"i", 0, 0, 30, 24}, {"s", 30, 0, 30, 24}}},
        {"table cell", "", "<div id=c style='display:table;width:40px'><div style='display:table-row'><div style='display:table-cell' id=i>%T</div></div></div>",
            {{"c", 0, 0, 40, 24}, {"i", 0, 0, 40, 24}}},
        {"absolute max-width", "", "<div style='position:relative;width:200px;height:40px' id=c><div id=i style='position:absolute;left:0;top:0;max-width:30px'>%T</div></div>",
            {{"c", 0, 0, 200, 40}, {"i", 0, 0, 30, 24}}},
        {"column flex align-items:flex-start", "", "<div id=c style='display:flex;flex-direction:column;align-items:flex-start;width:40px'><div id=i>%T</div></div>",
            {{"c", 0, 0, 40, 24}, {"i", 0, 0, 40, 24}}, true},
        {"break-word flex min-width:0", "", "<div id=c style='display:flex;width:40px'><div id=i style='min-width:0;overflow-wrap:break-word'>%T-ccccccccc</div>" + sib + "</div>",
            {{"c", 0, 0, 40, 48}, {"i", 0, 0, 38, 48}, {"s", 38, 0, 2, 5}}},
        {"break-word inline-block", "", "<div id=c style='width:40px'><span id=i style='display:inline-block;overflow-wrap:break-word'>%T-ccccccccc</span></div>",
            {{"c", 0, 0, 40, 36}, {"i", 0, 0, 45, 36}}},
        {"anywhere min-content", "", "<div id=c style='width:min-content;overflow-wrap:anywhere'>%T</div>", {{"c", 0, 0, 5, 108}}},
        {"nowrap min-content", "", "<div id=c style='width:min-content;white-space:nowrap'>%T</div>", {{"c", 0, 0, 45, 12}}},
        {"pre-wrap min-content", "", "<div id=c style='width:min-content;white-space:pre-wrap'>%T</div>", {{"c", 0, 0, 25, 24}}},
        // a long path: min-content is the widest atom `/usr/local/bin/some-` (100px), the sibling gets nothing
        {"path in flex", "", "<div id=c style='display:flex;width:70px'><div id=i>/usr/local/bin/some-tool</div>" + sib + "</div>",
            {{"c", 0, 0, 70, 24}, {"i", 0, 0, 100, 24}, {"s", 100, 0, 0, 5}}},
        // text-overflow on a nowrap line is unaffected by atoms
        {"ellipsis nowrap", "", "<div id=c style='width:42px;overflow:hidden;text-overflow:ellipsis;white-space:nowrap'>%T-cccc</div>", {{"c", 0, 0, 42, 12}}},
    };
}

static std::string replace_all(std::string s, const std::string& from, const std::string& to) {
    for (size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += to.size()) s.replace(at, from.size(), to);
    return s;
}

int main() {
    lb_advances() = true;
    const std::string twin = u8({0xE9, 0xE9, 0xE9, 0xE9}) + "-bbbb";
    for (const auto& r : rows()) {
        for (const std::string text : {std::string("aaaa-bbbb"), twin}) {
            if (r.html.find("/usr/") != std::string::npos && text == twin) continue;
            const std::string who = std::string(r.name) + (text == twin ? " (non-ASCII twin)" : "");
            fixture f("#c,#i,#s{margin:0}" + r.css, replace_all(r.html, "%T", text));
            expect(f.status == AETHER_OK, who + ": layout status");
            if (f.status != AETHER_OK) continue;
            bool row_ok = true;
            for (const auto& b : r.boxes) {
                const auto got = f.rect(b.id);
                const bool ok = near(got.x, b.x, .6f) && near(got.y, b.y, .6f) && near(got.width, b.w, .6f) && near(got.height, b.h, .6f);
                row_ok = row_ok && ok;
                if (!r.xfail) expect(ok, who + " #" + b.id + ": " + std::to_string(got.x) + "," + std::to_string(got.y) + " " + std::to_string(got.width) + "x" +
                           std::to_string(got.height) + " != " + std::to_string(b.x) + "," + std::to_string(b.y) + " " + std::to_string(b.w) + "x" + std::to_string(b.h));
            }
            if (r.xfail) expect(!row_ok, who + ": known divergence now matches Chrome, remove the xfail flag");
        }
    }
    // min-content of a two-item word (`aaaa-` + `bb` + `b`): the opportunity crosses the item boundary, the widest atom is `aaaa-`
    // (25px) and the sibling items `bbb` (15px), Chrome 25 x 24.
    {
        fixture f("#c{width:min-content}", "<div id=c>aaaa-<b>bb</b>b</div>");
        expect(f.status == AETHER_OK, "two items: status");
        const auto r = f.rect("c");
        expect(near(r.width, 25.f, .6f) && near(r.height, 24.f, .6f), "two items: min-content " + std::to_string(r.width) + "x" + std::to_string(r.height));
    }
    // max-content is unchanged: the whole word
    {
        fixture f("#c{width:max-content}", "<div id=c>aaaa-bbbb</div>");
        expect(f.status == AETHER_OK, "max-content status");
        expect(near(f.rect("c").width, 45.f, .6f), "max-content stays the whole word");
    }
    if (failures) { std::fprintf(stderr, "%d failures\n", failures); return 1; }
    std::puts("text wrap intrinsic tests passed");
    return 0;
}
