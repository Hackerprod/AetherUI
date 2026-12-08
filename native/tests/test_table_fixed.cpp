// TABLES T2: table-layout:fixed (Blink table_layout_utils.cc:779 SynchronizeAssignableTableInlineSizeAndColumnsFixed).
// Chrome 159 numbers of work/TABLES/impl_scratch2/cases/n10-n11. The first row alone decides the column widths (auto columns share the rest
// equally, content does not matter) and the fixed algorithm only applies to a table with a definite width (ComputedStyle::IsFixedTableLayout).
#include "table_test_support.h"
using table_test::Page;

int main() {
    {   // n10: table-layout:fixed;width:300px: a 50px column, two auto columns 125 / 125 although the content is 200px wide
        Page p(R"HTML(<table id=t><tr id=r1><td id=a style="width:50px"><div class=w></div></td><td id=b><div class=w></div></td><td id=c></td></tr><tr id=r2><td id=d style="width:200px"></td><td id=e></td><td id=f></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}table{table-layout:fixed;width:300px}.w{display:block;width:200px;height:10px})CSS");
        p.expect("t", 0, 0, 300, 10);
        p.expect("r1", 0, 0, 300, 10);
        p.expect("a", 0, 0, 50, 10);
        p.expect("b", 50, 0, 125, 10);
        p.expect("c", 175, 0, 125, 10);
        p.expect("r2", 0, 10, 300, 0);
        p.expect("d", 0, 10, 50, 0);
        p.expect("e", 50, 10, 125, 0);
        p.expect("f", 175, 10, 125, 0);
    }
    {   // n11: table-layout:fixed with width:auto lays out as AUTO (Chrome: 10 / 70 / 30)
        Page p(R"HTML(<table id=t><tr id=r><td id=a><span class=b></span></td><td id=b><span class=b></span><span class=b></span><span class=b></span><span class=b></span><span class=b></span><span class=b></span><span class=b></span></td><td id=c><span class=b></span><span class=b></span><span class=b></span></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}table{table-layout:fixed})CSS");
        // cells hold inline-block boxes: x / width (and y of the single row) only, see table_test_support.h
        p.expect_xyw("t", 0, 0, 110);
        p.expect_xyw("r", 0, 0, 110);
        p.expect_xyw("a", 0, 0, 10);
        p.expect_xyw("b", 10, 0, 70);
        p.expect_xyw("c", 80, 0, 30);
    }
    if (table_test::failures) { std::fprintf(stderr, "%d failure(s)\n", table_test::failures); return 1; }
    std::puts("PASS table fixed layout: first row decides, auto width falls back to the automatic algorithm");
    return 0;
}
