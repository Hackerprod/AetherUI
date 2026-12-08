// UA-CB (BLK-01 phase 5b): static position of out-of-flow boxes keys off the ORIGINAL display (Blink
// IsOriginalDisplayInlineType, style_resolver.cc:2113; block_layout_algorithm.cc:1675-1717,
// inline_layout_algorithm.cc:851-869). Chrome 159 numbers (16px/24px line, container position:relative;width:300px,
// work/UA-CB/scratch/ab.html): a1 inline span, a2 inline-block, a3 inline-flex (all at the end of "x ", y=0),
// a4 display:block span / a5 div / a9 table-cell (x=0, y=24, next line), a8 first child (0,0), a10 .sr-only (-1,-1 margins).
// The host double widths differ from Arial, so inline-level rows assert "after the text, first line" and
// block-level rows assert x=0 and the next line.
#include "ua_cb_fixture.h"

static int failures = 0;
static void check(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what.c_str()); ++failures; } }
static bool near_(float a, float b) { return std::fabs(a - b) < 0.01f; }

int main() {
    const std::string css = ".r{position:relative;width:300px;font-size:16px;line-height:24px;display:block} .r div,.r span{margin:0}";
    ua_cb_page p(
        "<div class=r id=r1>x <span id=a1 style='position:absolute'>A</span></div>"
        "<div class=r id=r2>x <span id=a2 style='position:absolute;display:inline-block'>A</span></div>"
        "<div class=r id=r3>x <span id=a3 style='position:absolute;display:inline-flex'>A</span></div>"
        "<div class=r id=r4>x <span id=a4 style='position:absolute;display:block'>A</span></div>"
        "<div class=r id=r5>x <div id=a5 style='position:absolute'>A</div></div>"
        "<div class=r id=r6>x <span id=a6 style='position:fixed'>A</span></div>"
        "<div class=r id=r7 style='display:flex'>x<span id=a7 style='position:absolute'>A</span></div>"
        "<div class=r id=r8><span id=a8 style='position:absolute'>A</span> x</div>"
        "<div class=r id=r9>x <span id=a9 style='position:absolute;display:table-cell'>A</span></div>"
        "<div class=r id=r10>x <span id=a10 style='position:absolute;width:1px;height:1px;margin:-1px'>A</span></div>",
        css);
    auto rel = [&](const char* a, const char* r) { auto ra = p.r(a), rr = p.r(r); return aether_rectf{ra.x - rr.x, ra.y - rr.y, ra.width, ra.height}; };
    for (const char* id : {"a1", "a2", "a3", "a6"}) {
        const std::string row = std::string("r") + (id + 1);
        const auto q = rel(id, row.c_str());
        check(q.y == 0.f && q.x > 8.f, std::string(id) + " originally inline-level: inline static position on the first line, after the text (x=" + std::to_string(q.x) + " y=" + std::to_string(q.y) + ")");
    }
    for (const char* id : {"a4", "a5", "a9"}) {
        const std::string row = std::string("r") + (id + 1);
        const auto q = rel(id, row.c_str());
        check(near_(q.x, 0.f) && near_(q.y, 24.f), std::string(id) + " originally block-level: block static position on the next line (x=" + std::to_string(q.x) + " y=" + std::to_string(q.y) + ")");
    }
    {
        const auto q = rel("a7", "r7");
        check(near_(q.x, 0.f) && near_(q.y, 0.f), "a7 abspos child of a flex container: flex static position (0,0)");
        const auto q8 = rel("a8", "r8");
        check(near_(q8.x, 0.f) && near_(q8.y, 0.f), "a8 abspos first child: (0,0)");
        const auto q10 = rel("a10", "r10");
        check(near_(q10.y, -1.f) && q10.x > 7.f, "a10 sr-only inline span with margin:-1px: inline static position minus the margin");
        // a1 and a2 and a3 share the inline static position (a3 inline-flex used to take the block anchor).
        check(near_(rel("a1", "r1").x, rel("a2", "r2").x) && near_(rel("a1", "r1").x, rel("a3", "r3").x), "a1/a2/a3 share x");
    }
    {   // incremental: toggling display between block and inline changes the static position
        aether_element_set_attribute(p.node("a4"), "style", "position:absolute;display:inline-block");
        p.resolve_and_layout();
        const auto q = rel("a4", "r4");
        check(q.y == 0.f && q.x > 8.f, "a4 switched to inline-block: inline static position");
    }
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("OK: UA-CB blockify static positions");
    return 0;
}
