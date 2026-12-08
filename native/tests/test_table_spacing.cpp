// TABLES T1a: UA `table{border-spacing:2px;border-collapse:separate;box-sizing:border-box}`, border-spacing in the
// separated model (x and y, table border + padding), thead/tbody/tfoot row-group BOXES, header-first / footer-last order.
// Every expected number is a Chrome 159 getBoundingClientRect of the same HTML (work/TABLES/impl_scratch/cases/s*.html);
// the cells have explicit sizes and no text, so the numbers do not depend on a font. Blink rules adopted:
// table_layout_algorithm.cc:203 (undistributable space = (columns+1) * spacing-x), :1097 (section x = border-padding + spacing-x),
// :1295-1385 (spacing-y before every non-empty section and after the last), table_section_layout_algorithm.cc (spacing-y between rows).
#include "table_test_support.h"
using table_test::Page;

int main() {
    const std::string cell = "td{width:40px;height:20px;padding:0;margin:0}body{margin:0}";
    {   // s1: UA default 2px, thead + 2 body rows + tfoot, table width 200
        Page p("<table id=t style='width:200px'><thead id=th><tr id=r1><td id=a></td><td id=b></td></tr></thead>"
               "<tbody id=tb><tr id=r2><td id=c></td><td id=d></td></tr><tr id=r3><td id=e></td><td id=f></td></tr></tbody>"
               "<tfoot id=tf><tr id=r4><td id=g></td><td id=h></td></tr></tfoot></table>", cell);
        p.expect("t", 0, 0, 200, 90);
        p.expect("th", 2, 2, 196, 20);  p.expect("r1", 2, 2, 196, 20);  p.expect("a", 2, 2, 97, 20);  p.expect("b", 101, 2, 97, 20);
        p.expect("tb", 2, 24, 196, 42); p.expect("r2", 2, 24, 196, 20); p.expect("c", 2, 24, 97, 20); p.expect("d", 101, 24, 97, 20);
        p.expect("r3", 2, 46, 196, 20); p.expect("e", 2, 46, 97, 20);   p.expect("f", 101, 46, 97, 20);
        p.expect("tf", 2, 68, 196, 20); p.expect("r4", 2, 68, 196, 20); p.expect("g", 2, 68, 97, 20); p.expect("h", 101, 68, 97, 20);
    }
    {   // s2: border-spacing 5px 10px + 3px table border + 4px padding (border-box width 200)
        Page p("<table id=t><tr id=r1><td id=a></td><td id=b></td></tr><tr id=r2><td id=c></td><td id=d></td></tr></table>",
               cell + "table{width:200px;border-spacing:5px 10px;border:3px solid #000;padding:4px}");
        p.expect("t", 0, 0, 200, 84);
        p.expect("r1", 12, 17, 176, 20); p.expect("a", 12, 17, 85.5f, 20); p.expect("b", 102.5f, 17, 85.5f, 20);
        p.expect("r2", 12, 47, 176, 20); p.expect("c", 12, 47, 85.5f, 20); p.expect("d", 102.5f, 47, 85.5f, 20);
    }
    {   // s3: border-spacing:0 keeps the pre-S0 geometry, the tbody now has a box
        Page p("<table id=t><tbody id=g><tr id=r1><td id=a></td><td id=b></td></tr></tbody></table>",
               cell + "table{width:100px;border-spacing:0}");
        p.expect("t", 0, 0, 100, 20); p.expect("g", 0, 0, 100, 20); p.expect("r1", 0, 0, 100, 20);
        p.expect("a", 0, 0, 50, 20);  p.expect("b", 50, 0, 50, 20);
    }
    {   // s4: footer written first and header last: Blink orders header, bodies, footer (table_layout_algorithm_types.cc:298)
        Page p("<table id=t><tfoot id=tf><tr id=r3><td id=e></td></tr></tfoot><tbody id=g><tr id=r1><td id=a></td><td id=b></td><td id=x></td></tr></tbody>"
               "<thead id=th><tr id=r0><td id=h></td></tr></thead></table>",
               cell + "table{width:300px;border-spacing:2px 6px}", 800, 600);
        p.expect("t", 0, 0, 300, 84);
        p.expect("th", 2, 6, 296, 20); p.expect("r0", 2, 6, 296, 20); p.expect("h", 2, 6, 97.3281f, 20, 0.02f);
        p.expect("g", 2, 32, 296, 20); p.expect("r1", 2, 32, 296, 20); p.expect("a", 2, 32, 97.3281f, 20); p.expect("b", 101.3281f, 32, 97.3281f, 20);
        p.expect("tf", 2, 58, 296, 20); p.expect("r3", 2, 58, 296, 20); p.expect("e", 2, 58, 97.3281f, 20);
    }
    {   // inherited: border-spacing set on a wrapper reaches a table that does not declare it only through the UA rule (UA wins at the table)
        Page p("<div style='border-spacing:20px'><table id=t><tr id=r1><td id=a></td></tr></table></div>", cell + "table{width:100px}");
        p.expect("a", 2, 2, 96, 20);   // the UA rule on `table` resets the inherited value: Chrome gives x=2
    }
    if (table_test::failures) { std::fprintf(stderr, "%d failure(s)\n", table_test::failures); return 1; }
    std::puts("PASS table spacing: UA defaults, border-spacing x/y, row-group boxes, header/footer order");
    return 0;
}
