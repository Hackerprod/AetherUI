// TABLES T2: automatic table layout, column widths (Blink table_layout_utils.cc / table_layout_algorithm.cc port).
// Every number is Chrome 159 getBoundingClientRect of the same markup (work/TABLES/impl_scratch2/cases/n*.html, text-free cells made of
// inline-block boxes: max-content = 10px x boxes, min-content = 10px). The proportional column distribution of the surplus above
// max-content (kAboveMax :690-760), shrink-to-fit width, the min-content floor, percentage columns, margin:auto and width clamps.
#include "table_test_support.h"
using table_test::Page;

int main() {
    {   // n1: surplus 490 over max 10/70/30 in width:600px: proportional to max-content (engine used to split it equally)
        Page p(R"HTML(<table id=t><tr id=r><td id=a><span class=b></span></td><td id=b><span class=b></span><span class=b></span><span class=b></span><span class=b></span><span class=b></span><span class=b></span><span class=b></span></td><td id=c><span class=b></span><span class=b></span><span class=b></span></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}table{width:600px})CSS");
        // cells hold inline-block boxes: x / width (and y of the single row) only, see table_test_support.h
        p.expect_xyw("t", 0, 0, 600);
        p.expect_xyw("r", 0, 0, 600);
        p.expect_xyw("a", 0, 0, 54.5312);
        p.expect_xyw("b", 54.5312, 0, 381.8125);
        p.expect_xyw("c", 436.3438, 0, 163.6562);
    }
    {   // n2: width:auto = shrink-to-fit = max-content + border-spacing + table border (124)
        Page p(R"HTML(<table id=t><tr id=r><td id=a><span class=b></span></td><td id=b><span class=b></span><span class=b></span><span class=b></span><span class=b></span><span class=b></span><span class=b></span><span class=b></span></td><td id=c><span class=b></span><span class=b></span><span class=b></span></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}table{border-spacing:2px;border:3px solid #000})CSS");
        // cells hold inline-block boxes: x / width (and y of the single row) only, see table_test_support.h
        p.expect_xyw("t", 0, 0, 124);
        p.expect_xyw("r", 5, 5, 114);
        p.expect_xyw("a", 5, 5, 10);
        p.expect_xyw("b", 17, 5, 70);
        p.expect_xyw("c", 89, 5, 30);
    }
    {   // n3: shrink-to-fit inside a 150px box: 110 wide (max-content < available)
        Page p(R"HTML(<div id=box><table id=t><tr id=r><td id=a><span class=b></span></td><td id=b><span class=b></span><span class=b></span><span class=b></span><span class=b></span><span class=b></span><span class=b></span><span class=b></span></td><td id=c><span class=b></span><span class=b></span><span class=b></span></td></tr></table></div>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}#box{width:150px})CSS");
        // cells hold inline-block boxes: x / width (and y of the single row) only, see table_test_support.h
        p.expect_xyw("box", 0, 0, 150);
        p.expect_xyw("t", 0, 0, 110);
        p.expect_xyw("r", 0, 0, 110);
        p.expect_xyw("a", 0, 0, 10);
        p.expect_xyw("b", 10, 0, 70);
        p.expect_xyw("c", 80, 0, 30);
    }
    {   // n4: width:40px smaller than the min-content (2 x 50): the table keeps its min-content floor (100)
        Page p(R"HTML(<table id=t><tr id=r><td id=a><div class=w></div></td><td id=b><div class=w></div></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}table{width:40px}.w{display:block;width:50px;height:10px})CSS");
        p.expect("t", 0, 0, 100, 10);
        p.expect("r", 0, 0, 100, 10);
        p.expect("a", 0, 0, 50, 10);
        p.expect("b", 50, 0, 50, 10);
    }
    {   // n5: a 50% column: 200 / 150 / 50
        Page p(R"HTML(<table id=t><tr id=r><td id=a style="width:50%"><span class=b></span><span class=b></span></td><td id=b><span class=b></span><span class=b></span><span class=b></span></td><td id=c><span class=b></span></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}table{width:400px})CSS");
        // cells hold inline-block boxes: x / width (and y of the single row) only, see table_test_support.h
        p.expect_xyw("t", 0, 0, 400);
        p.expect_xyw("r", 0, 0, 400);
        p.expect_xyw("a", 0, 0, 200);
        p.expect_xyw("b", 200, 0, 150);
        p.expect_xyw("c", 350, 0, 50);
    }
    {   // n12: width:auto table with margin:0 auto centres at (600-44)/2 = 278
        Page p(R"HTML(<div id=box><table id=t><tr id=r><td id=a><span class=b></span></td><td id=b><span class=b></span><span class=b></span><span class=b></span></td></tr></table></div>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}#box{width:600px}table{margin:0 auto;border:2px solid #000})CSS");
        // cells hold inline-block boxes: x / width (and y of the single row) only, see table_test_support.h
        p.expect_xyw("box", 0, 0, 600);
        p.expect_xyw("t", 278, 0, 44);
        p.expect_xyw("r", 280, 2, 40);
        p.expect_xyw("a", 280, 2, 10);
        p.expect_xyw("b", 290, 2, 30);
    }
    {   // n14: width:100% with max-width:300px: 300, columns equal
        Page p(R"HTML(<table id=t><tr id=r><td id=a><span class=b></span><span class=b></span></td><td id=b><span class=b></span><span class=b></span></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}table{width:100%;max-width:300px})CSS");
        // cells hold inline-block boxes: x / width (and y of the single row) only, see table_test_support.h
        p.expect_xyw("t", 0, 0, 300);
        p.expect_xyw("r", 0, 0, 300);
        p.expect_xyw("a", 0, 0, 150);
        p.expect_xyw("b", 150, 0, 150);
    }
    {   // n16: width:100% with a td{padding:10px 5%}: the percentage padding adds NOTHING to the column constraint (indefinite while measuring), the cell is laid out with 5% of the table width (30px) and the columns share 550px above max-content in proportion to max-content (120 / 480)
        Page p(R"HTML(<div id=w><table id=t><tr id=r><td id=a style="padding:10px 5%"><span class=b></span></td><td id=b><span class=b></span><span class=b></span><span class=b></span><span class=b></span></td></tr></table></div>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}#w{width:600px}table{width:100%})CSS");
        // cells hold inline-block boxes: x / y / width only, see table_test_support.h
        p.expect_xyw("w", 0, 0, 600);
        p.expect_xyw("t", 0, 0, 600);
        p.expect_xyw("r", 0, 0, 600);
        p.expect_xyw("a", 0, 0, 120);
        p.expect_xyw("b", 120, 0, 480);
    }
    {   // n17: width:auto: shrink-to-fit ignores the percentage padding of the cell (50 = 10 + 40)
        Page p(R"HTML(<div id=w><table id=t><tr id=r><td id=a style="padding:0 5%"><span class=b></span></td><td id=b><span class=b></span><span class=b></span><span class=b></span><span class=b></span></td></tr></table></div>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}#w{width:600px}table{width:auto})CSS");
        // cells hold inline-block boxes: x / y / width only, see table_test_support.h
        p.expect_xyw("w", 0, 0, 600);
        p.expect_xyw("t", 0, 0, 50);
        p.expect_xyw("r", 0, 0, 50);
        p.expect_xyw("a", 0, 0, 10);
        p.expect_xyw("b", 10, 0, 40);
    }
    if (table_test::failures) { std::fprintf(stderr, "%d failure(s)\n", table_test::failures); return 1; }
    std::puts("PASS table columns: proportional distribution, shrink-to-fit, min-content floor, percent column, auto margins");
    return 0;
}
