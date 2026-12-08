// TABLES T1b: border-collapse:collapse. Collapsed edge resolution (hidden / width / style / source order), HALF borders on the
// cells and the outer halves on the table, rows that grow with the shared edges, the table padding that does not apply, and the
// collapsed edge bands on the table box. Numbers are Chrome 159 getBoundingClientRect of the same HTML
// (work/TABLES/impl_scratch/cases/c1-c4.html); cells have explicit sizes and no text. Blink: table_borders.cc:24-45 (conflict rule),
// :335-398 (half borders), :433 (merge order). Cases whose columns are not symmetric only compare the block axis: the column
// distribution (surplus proportional to max-content in Chrome) is T2.
#include "table_test_support.h"
using table_test::Page;

static void expect_block(Page& p, const char* id, float y, float h) {
    const auto r = p.rect(id);
    if (std::fabs(r.y - y) > 0.02f || std::fabs(r.height - h) > 0.02f) {
        std::fprintf(stderr, "FAIL #%s: engine y=%g h=%g chrome y=%g h=%g\n", id, r.y, r.height, y, h);
        ++table_test::failures;
    }
}

int main() {
    {   // c1: 1px borders everywhere: halves 0.5, table 200 x 43, cells 99.5 wide, rows 21 (20 + 0.5 + 0.5)
        Page p("<table id=t><tbody id=g><tr id=r1><td id=a></td><td id=b></td></tr><tr id=r2><td id=c></td><td id=d></td></tr></tbody></table>",
               "body{margin:0}table{border-collapse:collapse;width:200px}td{width:40px;height:20px;padding:0;margin:0;border:1px solid #000}");
        p.expect("t", 0, 0, 200, 43);
        p.expect("g", 0.5f, 0.5f, 199, 42); p.expect("r1", 0.5f, 0.5f, 199, 21);
        p.expect("a", 0.5f, 0.5f, 99.5f, 21); p.expect("b", 100, 0.5f, 99.5f, 21);
        p.expect("r2", 0.5f, 21.5f, 199, 21); p.expect("c", 0.5f, 21.5f, 99.5f, 21); p.expect("d", 100, 21.5f, 99.5f, 21);
    }
    {   // c2: 4px table border wins over 2px cell borders; halves 2 / 1; the 6px table padding does not apply
        Page p("<table id=t><tbody id=g><tr id=r1><td id=a></td><td id=b></td></tr><tr id=r2><td id=c></td><td id=d></td></tr></tbody></table>",
               "body{margin:0}table{border-collapse:collapse;width:200px;border:4px solid #468;padding:6px}"
               "td{width:40px;height:20px;padding:0;margin:0;border:2px solid #000}");
        p.expect("t", 0, 0, 200, 50);
        p.expect("g", 2, 2, 196, 46); p.expect("r1", 2, 2, 196, 23);
        p.expect("a", 2, 2, 98, 23); p.expect("b", 100, 2, 98, 23);
        p.expect("r2", 2, 25, 196, 23); p.expect("c", 2, 25, 98, 23); p.expect("d", 100, 25, 98, 23);
    }
    {   // c3: conflicts. 5px (b) beats 1px (a); hidden (c) removes the shared edges of c; row top 1px and group bottom 2px
        Page p("<table id=t><tbody id=g><tr id=r1><td id=a></td><td id=b></td></tr><tr id=r2><td id=c></td><td id=d></td></tr></tbody></table>",
               "body{margin:0}table{border-collapse:collapse;width:200px}td{width:40px;height:20px;padding:0;margin:0}"
               "#b{border:5px solid #c00}#c{border:3px hidden #00c}#a{border:1px solid #000}#d{border:3px solid #0c0}"
               "#r2{border-top:1px solid #888}#g{border-bottom:2px solid #f0f}");
        expect_block(p, "t", 0, 53);
        expect_block(p, "g", 2.5f, 49); expect_block(p, "r1", 2.5f, 25); expect_block(p, "a", 2.5f, 25); expect_block(p, "b", 2.5f, 25);
        expect_block(p, "r2", 27.5f, 24); expect_block(p, "c", 27.5f, 24); expect_block(p, "d", 27.5f, 24);
    }
    {   // c4: thead row border-bottom 2px, tbody border-top 1px, row border-bottom 1px (the real "divide-y" shape)
        Page p("<table id=t><thead id=th><tr id=r0 style='border-bottom:2px solid #000'><td id=h1></td><td id=h2></td></tr></thead>"
               "<tbody id=tb><tr id=r1><td id=a></td><td id=b></td></tr><tr id=r2><td id=c></td><td id=d></td></tr></tbody></table>",
               "body{margin:0}table{border-collapse:collapse;width:200px}"
               "td{width:40px;height:20px;padding:0;margin:0;border-left:3px solid #000;border-bottom:1px solid #000}"
               "tr{border-bottom:1px solid #888}#tb{border-top:1px solid #444}");
        expect_block(p, "t", 0, 64);
        expect_block(p, "th", 0, 21); expect_block(p, "r0", 0, 21); expect_block(p, "h1", 0, 21);
        expect_block(p, "tb", 21, 42.5f); expect_block(p, "r1", 21, 21.5f); expect_block(p, "a", 21, 21.5f);
        expect_block(p, "r2", 42.5f, 21); expect_block(p, "c", 42.5f, 21);
    }
    {   // a separated table is untouched by the collapse code (no edge bands, own borders)
        Page p("<table id=t><tbody><tr><td id=a></td></tr></tbody></table>",
               "body{margin:0}table{border-spacing:0;width:100px;border:2px solid #000}td{width:40px;height:20px;padding:0;border:1px solid #000}");
        p.expect("a", 2, 2, 96, 22);
    }
    if (table_test::failures) { std::fprintf(stderr, "%d failure(s)\n", table_test::failures); return 1; }
    std::puts("PASS table collapse: conflict resolution, half borders, table border, padding ignored");
    return 0;
}
