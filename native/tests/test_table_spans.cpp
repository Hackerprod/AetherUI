// TABLES T2: colspan and rowspan (cell placement, column distribution of spanning cells, row growth, collapsed edge marking).
// Chrome 159 numbers of work/TABLES/impl_scratch2/cases/n6-n9,n13,n15. Colspan: table_layout_utils.cc:1010 DistributeColspanCellToColumnsAuto
// (spanning cells are applied after the single-column cells). Rowspan: :1130 DistributeExcessBlockSizeToRows (rows grow in proportion to their
// height, inner border-spacing excluded). n15: the 2px collapsed borders of spanning cells (table_borders.cc:460 MergeBorders, :590 MarkInnerBordersAsDoNotFill).
#include "table_test_support.h"
using table_test::Page;

int main() {
    {   // n6: a colspan=2 cell (100) wider than its two 10px columns: 50 / 50
        Page p(R"HTML(<table id=t><tr id=r1><td id=a><span class=b></span></td><td id=b><span class=b></span></td></tr><tr id=r2><td id=c colspan=2><div class=w></div></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}table{border-spacing:0}.w{display:block;width:100px;height:10px})CSS");
        // cells hold inline-block boxes: x / width (and y of the single row) only, see table_test_support.h
        p.expect_xw("t", 0, 100);
        p.expect_xw("r1", 0, 100);
        p.expect_xw("a", 0, 50);
        p.expect_xw("b", 50, 50);
        p.expect_xw("r2", 0, 100);
        p.expect_xw("c", 0, 100);
    }
    {   // n7: three columns, two colspan=2 cells (one first-column anchored, one second)
        Page p(R"HTML(<table id=t><tr id=r1><td id=a><span class=b></span></td><td id=b><span class=b></span><span class=b></span><span class=b></span></td><td id=c><span class=b></span><span class=b></span></td></tr><tr id=r2><td id=d colspan=2><div class=w></div></td><td id=e><span class=b></span></td></tr><tr id=r3><td id=f><span class=b></span></td><td id=g colspan=2><div class=w></div></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}table{width:500px}.w{display:block;width:160px;height:10px})CSS");
        // cells hold inline-block boxes: x / width (and y of the single row) only, see table_test_support.h
        p.expect_xw("t", 0, 500);
        p.expect_xw("r1", 0, 500);
        p.expect_xw("a", 0, 100);
        p.expect_xw("b", 100, 342.8438);
        p.expect_xw("c", 442.8438, 57.1562);
        p.expect_xw("r2", 0, 500);
        p.expect_xw("d", 0, 442.8438);
        p.expect_xw("e", 442.8438, 57.1562);
        p.expect_xw("r3", 0, 500);
        p.expect_xw("f", 0, 100);
        p.expect_xw("g", 100, 400);
    }
    {   // n8: rowspan=2 (100 high) over rows of 20 and 30: the rows grow 40 / 60
        Page p(R"HTML(<table id=t><tr id=r1><td id=a rowspan=2><div class=h100></div></td><td id=b><div class=h20></div></td></tr><tr id=r2><td id=c><div class=h30></div></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}table{border-spacing:0}.h20{display:block;width:10px;height:20px}.h30{display:block;width:10px;height:30px}.h100{display:block;width:10px;height:100px})CSS");
        p.expect("t", 0, 0, 20, 100);
        p.expect("r1", 0, 0, 20, 40);
        p.expect("a", 0, 0, 10, 100);
        p.expect("b", 10, 0, 10, 40);
        p.expect("r2", 0, 40, 20, 60);
        p.expect("c", 10, 40, 10, 60);
    }
    {   // n9: same with border-spacing:4px: the inner spacing is excluded (38.39 / 57.61)
        Page p(R"HTML(<table id=t><tr id=r1><td id=a rowspan=2><div class=h100></div></td><td id=b><div class=h20></div></td></tr><tr id=r2><td id=c><div class=h30></div></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}table{border-spacing:4px}.h20{display:block;width:10px;height:20px}.h30{display:block;width:10px;height:30px}.h100{display:block;width:10px;height:100px})CSS");
        p.expect("t", 0, 0, 32, 108);
        p.expect("r1", 4, 4, 24, 38.3906);
        p.expect("a", 4, 4, 10, 100);
        p.expect("b", 18, 4, 10, 38.3906);
        p.expect("r2", 4, 46.3906, 24, 57.6094);
        p.expect("c", 18, 46.3906, 10, 57.6094);
    }
    {   // n13: rowspan + colspan combination and a full-width colspan=3 row
        Page p(R"HTML(<table id=t><tr id=r1><td id=a rowspan=2><div class=w></div></td><td id=b colspan=2><div class=w></div></td></tr><tr id=r2><td id=c><div class=w></div></td><td id=d><div class=w></div></td></tr><tr id=r3><td id=e colspan=3><div class=w></div></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}table{border-spacing:0}.w{display:block;width:30px;height:10px})CSS");
        p.expect("t", 0, 0, 90, 30);
        p.expect("r1", 0, 0, 90, 10);
        p.expect("a", 0, 0, 30, 20);
        p.expect("b", 30, 0, 60, 10);
        p.expect("r2", 0, 10, 90, 10);
        p.expect("c", 30, 10, 30, 10);
        p.expect("d", 60, 10, 30, 10);
        p.expect("r3", 0, 20, 90, 10);
        p.expect("e", 0, 20, 90, 10);
    }
    {   // n15: border-collapse with spanning cells: 2px borders, halves 1px, table 98 x 26
        Page p(R"HTML(<table id=t><tr id=r1><td id=a rowspan=2><div class=w></div></td><td id=b colspan=2><div class=w></div></td></tr><tr id=r2><td id=c><div class=w></div></td><td id=d><div class=w></div></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}body{margin:0;font-size:0;line-height:0}table{border-spacing:0;border-collapse:separate}td{padding:0}.b{display:inline-block;width:10px;height:10px}table{border-collapse:collapse}td{border:2px solid #000}.w{display:block;width:30px;height:10px})CSS");
        p.expect("t", 0, 0, 98, 26);
        p.expect("r1", 1, 1, 96, 12);
        p.expect("a", 1, 1, 32, 24);
        p.expect("b", 33, 1, 64, 12);
        p.expect("r2", 1, 13, 96, 12);
        p.expect("c", 33, 13, 32, 12);
        p.expect("d", 65, 13, 32, 12);
    }
    {   // hit testing: a rowspan cell wins over the row it spans into (Blink paints rows under every cell)
        Page p(R"HTML(<table id=t><tr id=r1><td id=a rowspan=2><div id=ad style="width:10px;height:100px"></div></td><td id=b><div style="width:10px;height:20px"></div></td></tr><tr id=r2><td id=c><div id=cd style="width:10px;height:30px"></div></td></tr></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}table{border-spacing:0}td{padding:0})CSS");
        const auto hit = [&](float x, float y) { return aether_layout_result_hit_test(p.result, x, y); };
        auto* node_a = aether_doc_get_element_by_id(p.doc, "ad");
        auto* node_c = aether_doc_get_element_by_id(p.doc, "cd");
        if (hit(5.f, 60.f) != node_a) { std::fprintf(stderr, "FAIL hit (5,60): not #a\n"); ++table_test::failures; }      // inside #a, in the vertical range of row 2
        if (hit(15.f, 60.f) != node_c) { std::fprintf(stderr, "FAIL hit (15,60): not #c\n"); ++table_test::failures; }
    }
    {   // hit testing inside a row group: a rowspan cell wins over the row it spans into (Blink paints rows under every cell)
        Page p(R"HTML(<table id=t><tbody id=g><tr id=r1><td id=a rowspan=2><div id=ad style="width:10px;height:100px"></div></td><td id=b><div style="width:10px;height:20px"></div></td></tr><tr id=r2><td id=c><div id=cd style="width:10px;height:30px"></div></td></tr></tbody></table>)HTML",
               R"CSS(*{margin:0;padding:0;box-sizing:border-box}table{border-spacing:0}td{padding:0})CSS");
        const auto hit = [&](float x, float y) { return aether_layout_result_hit_test(p.result, x, y); };
        auto* node_a = aether_doc_get_element_by_id(p.doc, "ad");
        auto* node_c = aether_doc_get_element_by_id(p.doc, "cd");
        if (hit(5.f, 60.f) != node_a) { std::fprintf(stderr, "FAIL hit (5,60): not #a\n"); ++table_test::failures; }      // inside #a, in the vertical range of row 2
        if (hit(15.f, 60.f) != node_c) { std::fprintf(stderr, "FAIL hit (15,60): not #c\n"); ++table_test::failures; }
    }
    {   // the cols_rowspan fixture shape (collapsed borders, text lines in the spanning cell): same hit result
        Page p(R"HTML(<table id=t><tbody><tr><td id=a rowspan="2"><div id=ad>tall</div><div>cell</div><div>with</div><div>lines</div></td><td>top</td><td>x</td></tr><tr id=r2><td><div>bottom</div><div>two</div></td><td>y</td></tr><tr><td colspan="2">span</td><td rowspan="1">z</td></tr></tbody></table>)HTML",
               R"CSS(body{margin:10px}table{border-spacing:0;border-collapse:collapse}td{padding:2px 6px;border:1px solid #666;vertical-align:top})CSS");
        auto* node_ad = aether_doc_get_element_by_id(p.doc, "ad");
        const auto cell = p.rect("a");
        std::fprintf(stderr, "cell a %g %g %g %g\n", cell.x, cell.y, cell.width, cell.height);
        auto* got = aether_layout_result_hit_test(p.result, cell.x + 20.f, cell.y + cell.height - 10.f);
        auto* tail = aether_doc_get_element_by_id(p.doc, "a");
        if (got == aether_doc_get_element_by_id(p.doc, "r2")) { std::fprintf(stderr, "FAIL hit in the lower half of #a is the row\n"); ++table_test::failures; }
        (void)node_ad; (void)tail;
    }
    if (table_test::failures) { std::fprintf(stderr, "%d failure(s)\n", table_test::failures); return 1; }
    std::puts("PASS table spans: colspan distribution, rowspan row growth, collapsed borders of spanning cells");
    return 0;
}
