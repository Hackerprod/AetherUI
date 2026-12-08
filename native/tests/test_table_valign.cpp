// TABLES T3a: table-cell `vertical-align` (block alignment of the cell content). Blink: html.css:262-306 (UA rows),
// block_layout_algorithm_utils.cc:30 ComputeContentAlignment, table_layout_utils.cc:1578 FinalizeTableCellLayout (shift of the
// in-flow children by free/2, free, or row baseline - cell baseline), :1683 RowBaselineTabulator (row growth ascent + descent).
// Every rect below is a getBoundingClientRect of Chrome 159 on the same markup (text-free cells: explicit-height divs, so the
// numbers do not depend on fonts). The "text baseline" block at the end uses the harness measurer (line 12, ascent 9) and its
// numbers are derived by hand from the same algorithm.
#include "table_test_support.h"
#include <cstdio>
using table_test::Page;
// y / height only: the harness measurer widths are not the subject of the hand-derived text cases
static void yh(Page& p, const char* id, float y, float h) {
    const auto r = p.rect(id);
    if (std::fabs(r.y - y) > 0.02f || std::fabs(r.height - h) > 0.02f) {
        std::fprintf(stderr, "FAIL #%s: engine y=%g h=%g expected y=%g h=%g\n", id, r.y, r.height, y, h);
        ++table_test::failures;
    }
}
int main() {
    {   // default_tbody
        Page p(R"HTML(<table id=t ><tbody><tr id=r ><td id=ta ><div id=ax style='height:60px'></div></td><td id=tb ><div id=bx style='height:20px'></div></td><td id=tc ><div id=cx style='height:30px'></div></td></tr></tbody></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 66);
        p.expect("r", 0, 0, 10, 66);
        p.expect("ta", 0, 0, 6, 66);
        p.expect("tb", 6, 0, 2, 66);
        p.expect("tc", 8, 0, 2, 66);
        p.expect("ax", 3, 3, 0, 60);
        p.expect("bx", 7, 23, 0, 20);
        p.expect("cx", 9, 20, 0, 30);
    }
    {   // default_no_tbody
        Page p(R"HTML(<table id=t ><tr id=r ><td id=ta ><div id=ax style='height:60px'></div></td><td id=tb ><div id=bx style='height:20px'></div></td><td id=tc ><div id=cx style='height:30px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 66);
        p.expect("r", 0, 0, 10, 66);
        p.expect("ta", 0, 0, 6, 66);
        p.expect("tb", 6, 0, 2, 66);
        p.expect("tc", 8, 0, 2, 66);
        p.expect("ax", 3, 3, 0, 60);
        p.expect("bx", 7, 23, 0, 20);
        p.expect("cx", 9, 20, 0, 30);
    }
    {   // top
        Page p(R"HTML(<table id=t ><tr id=r ><td id=ta style='vertical-align:top'><div id=ax style='height:60px'></div></td><td id=tb style='vertical-align:top'><div id=bx style='height:20px'></div></td><td id=tc style='vertical-align:top'><div id=cx style='height:30px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 66);
        p.expect("r", 0, 0, 10, 66);
        p.expect("ta", 0, 0, 6, 66);
        p.expect("tb", 6, 0, 2, 66);
        p.expect("tc", 8, 0, 2, 66);
        p.expect("ax", 3, 3, 0, 60);
        p.expect("bx", 7, 1, 0, 20);
        p.expect("cx", 9, 5, 0, 30);
    }
    {   // middle
        Page p(R"HTML(<table id=t ><tr id=r ><td id=ta style='vertical-align:middle'><div id=ax style='height:60px'></div></td><td id=tb style='vertical-align:middle'><div id=bx style='height:20px'></div></td><td id=tc style='vertical-align:middle'><div id=cx style='height:30px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 66);
        p.expect("r", 0, 0, 10, 66);
        p.expect("ta", 0, 0, 6, 66);
        p.expect("tb", 6, 0, 2, 66);
        p.expect("tc", 8, 0, 2, 66);
        p.expect("ax", 3, 3, 0, 60);
        p.expect("bx", 7, 23, 0, 20);
        p.expect("cx", 9, 20, 0, 30);
    }
    {   // bottom
        Page p(R"HTML(<table id=t ><tr id=r ><td id=ta style='vertical-align:bottom'><div id=ax style='height:60px'></div></td><td id=tb style='vertical-align:bottom'><div id=bx style='height:20px'></div></td><td id=tc style='vertical-align:bottom'><div id=cx style='height:30px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 66);
        p.expect("r", 0, 0, 10, 66);
        p.expect("ta", 0, 0, 6, 66);
        p.expect("tb", 6, 0, 2, 66);
        p.expect("tc", 8, 0, 2, 66);
        p.expect("ax", 3, 3, 0, 60);
        p.expect("bx", 7, 45, 0, 20);
        p.expect("cx", 9, 35, 0, 30);
    }
    {   // tr_top_inherit
        Page p(R"HTML(<table id=t ><tr id=r style='vertical-align:top'><td id=ta ><div id=ax style='height:60px'></div></td><td id=tb ><div id=bx style='height:20px'></div></td><td id=tc ><div id=cx style='height:30px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 66);
        p.expect("r", 0, 0, 10, 66);
        p.expect("ta", 0, 0, 6, 66);
        p.expect("tb", 6, 0, 2, 66);
        p.expect("tc", 8, 0, 2, 66);
        p.expect("ax", 3, 3, 0, 60);
        p.expect("bx", 7, 1, 0, 20);
        p.expect("cx", 9, 5, 0, 30);
    }
    {   // tbody_bottom_inherit
        Page p(R"HTML(<table id=t ><tbody style='vertical-align:bottom'><tr id=r ><td id=ta ><div id=ax style='height:60px'></div></td><td id=tb ><div id=bx style='height:20px'></div></td><td id=tc ><div id=cx style='height:30px'></div></td></tr></tbody></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 66);
        p.expect("r", 0, 0, 10, 66);
        p.expect("ta", 0, 0, 6, 66);
        p.expect("tb", 6, 0, 2, 66);
        p.expect("tc", 8, 0, 2, 66);
        p.expect("ax", 3, 3, 0, 60);
        p.expect("bx", 7, 45, 0, 20);
        p.expect("cx", 9, 35, 0, 30);
    }
    {   // td_top_in_middle_tbody
        Page p(R"HTML(<table id=t ><tbody><tr id=r ><td id=ta ><div id=ax style='height:60px'></div></td><td id=tb style='vertical-align:top'><div id=bx style='height:20px'></div></td><td id=tc ><div id=cx style='height:30px'></div></td></tr></tbody></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 66);
        p.expect("r", 0, 0, 10, 66);
        p.expect("ta", 0, 0, 6, 66);
        p.expect("tb", 6, 0, 2, 66);
        p.expect("tc", 8, 0, 2, 66);
        p.expect("ax", 3, 3, 0, 60);
        p.expect("bx", 7, 1, 0, 20);
        p.expect("cx", 9, 20, 0, 30);
    }
    {   // tr_top_td_bottom
        Page p(R"HTML(<table id=t ><tr id=r style='vertical-align:top'><td id=ta ><div id=ax style='height:60px'></div></td><td id=tb style='vertical-align:bottom'><div id=bx style='height:20px'></div></td><td id=tc ><div id=cx style='height:30px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 66);
        p.expect("r", 0, 0, 10, 66);
        p.expect("ta", 0, 0, 6, 66);
        p.expect("tb", 6, 0, 2, 66);
        p.expect("tc", 8, 0, 2, 66);
        p.expect("ax", 3, 3, 0, 60);
        p.expect("bx", 7, 45, 0, 20);
        p.expect("cx", 9, 5, 0, 30);
    }
    {   // thead_middle
        Page p(R"HTML(<table id=t ><thead><tr id=r ><td id=ta ><div id=ax style='height:60px'></div></td><td id=tb ><div id=bx style='height:20px'></div></td><td id=tc ><div id=cx style='height:30px'></div></td></tr></thead></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 66);
        p.expect("r", 0, 0, 10, 66);
        p.expect("ta", 0, 0, 6, 66);
        p.expect("tb", 6, 0, 2, 66);
        p.expect("tc", 8, 0, 2, 66);
        p.expect("ax", 3, 3, 0, 60);
        p.expect("bx", 7, 23, 0, 20);
        p.expect("cx", 9, 20, 0, 30);
    }
    {   // th_cells
        Page p(R"HTML(<table id=t ><tr id=r><th id=ta><div id=ax style='height:60px'></div></th><th id=tb><div id=bx style='height:20px'></div></th><th id=tc><div id=cx style='height:30px'></div></th></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 66);
        p.expect("r", 0, 0, 10, 66);
        p.expect("ta", 0, 0, 6, 66);
        p.expect("tb", 6, 0, 2, 66);
        p.expect("tc", 8, 0, 2, 66);
        p.expect("ax", 3, 3, 0, 60);
        p.expect("bx", 7, 23, 0, 20);
        p.expect("cx", 9, 20, 0, 30);
    }
    {   // baseline_divs
        Page p(R"HTML(<table id=t ><tr id=r ><td id=ta style='vertical-align:baseline'><div id=ax style='height:60px'></div></td><td id=tb style='vertical-align:baseline'><div id=bx style='height:20px'></div></td><td id=tc style='vertical-align:baseline'><div id=cx style='height:30px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 66);
        p.expect("r", 0, 0, 10, 66);
        p.expect("ta", 0, 0, 6, 66);
        p.expect("tb", 6, 0, 2, 66);
        p.expect("tc", 8, 0, 2, 66);
        p.expect("ax", 3, 3, 0, 60);
        p.expect("bx", 7, 43, 0, 20);
        p.expect("cx", 9, 33, 0, 30);
    }
    {   // baseline_div_vs_div
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta style='vertical-align:baseline'><div id=ax style='height:40px'></div></td><td id=tb style='vertical-align:baseline'><div id=bx style='height:20px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 46);
        p.expect("r", 0, 0, 8, 46);
        p.expect("ta", 0, 0, 6, 46);
        p.expect("tb", 6, 0, 2, 46);
        p.expect("ax", 3, 3, 0, 40);
        p.expect("bx", 7, 23, 0, 20);
    }
    {   // baseline_padding_top
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta style='vertical-align:baseline;padding-top:10px'><div id=ax style='height:20px'></div></td><td id=tb style='vertical-align:baseline'><div id=bx style='height:40px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 44);
        p.expect("r", 0, 0, 8, 44);
        p.expect("ta", 0, 0, 6, 44);
        p.expect("tb", 6, 0, 2, 44);
        p.expect("ax", 3, 21, 0, 20);
        p.expect("bx", 7, 1, 0, 40);
    }
    {   // css_height_middle
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta style='height:80px'><div id=ax style='height:20px'></div></td><td id=tb><div id=bx style='height:10px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 80);
        p.expect("r", 0, 0, 8, 80);
        p.expect("ta", 0, 0, 6, 80);
        p.expect("tb", 6, 0, 2, 80);
        p.expect("ax", 3, 30, 0, 20);
        p.expect("bx", 7, 35, 0, 10);
    }
    {   // css_height_baseline
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta style='height:80px;vertical-align:baseline'><div id=ax style='height:20px'></div></td><td id=tb style='vertical-align:baseline'><div id=bx style='height:10px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 80);
        p.expect("r", 0, 0, 8, 80);
        p.expect("ta", 0, 0, 6, 80);
        p.expect("tb", 6, 0, 2, 80);
        p.expect("ax", 3, 3, 0, 20);
        p.expect("bx", 7, 13, 0, 10);
    }
    {   // css_height_bottom
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta style='height:80px;vertical-align:bottom'><div id=ax style='height:20px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 6, 80);
        p.expect("r", 0, 0, 6, 80);
        p.expect("ta", 0, 0, 6, 80);
        p.expect("ax", 3, 57, 0, 20);
    }
    {   // empty_baseline_fixed
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta style='vertical-align:baseline'></td><td id=tb style='height:80px;vertical-align:baseline'><div id=bx style='height:20px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 80);
        p.expect("r", 0, 0, 8, 80);
        p.expect("ta", 0, 0, 6, 80);
        p.expect("tb", 6, 0, 2, 80);
        p.expect("bx", 7, 1, 0, 20);
    }
    {   // rowspan_default
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta rowspan=2 ><div id=ax style='height:20px'></div></td><td id=tb><div id=bx style='height:30px'></div></td></tr><tr id=r2><td id=tc><div id=cx style='height:30px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 68);
        p.expect("r", 0, 0, 8, 32);
        p.expect("ta", 0, 0, 6, 68);
        p.expect("tb", 6, 0, 2, 32);
        p.expect("tc", 6, 32, 2, 36);
        p.expect("ax", 3, 24, 0, 20);
        p.expect("bx", 7, 1, 0, 30);
        p.expect("cx", 7, 37, 0, 30);
        p.expect("r2", 0, 32, 8, 36);
    }
    {   // rowspan_top
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta rowspan=2 style='vertical-align:top'><div id=ax style='height:20px'></div></td><td id=tb><div id=bx style='height:30px'></div></td></tr><tr id=r2><td id=tc><div id=cx style='height:30px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 68);
        p.expect("r", 0, 0, 8, 32);
        p.expect("ta", 0, 0, 6, 68);
        p.expect("tb", 6, 0, 2, 32);
        p.expect("tc", 6, 32, 2, 36);
        p.expect("ax", 3, 3, 0, 20);
        p.expect("bx", 7, 1, 0, 30);
        p.expect("cx", 7, 37, 0, 30);
        p.expect("r2", 0, 32, 8, 36);
    }
    {   // rowspan_bottom
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta rowspan=2 style='vertical-align:bottom'><div id=ax style='height:20px'></div></td><td id=tb><div id=bx style='height:30px'></div></td></tr><tr id=r2><td id=tc><div id=cx style='height:30px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 68);
        p.expect("r", 0, 0, 8, 32);
        p.expect("ta", 0, 0, 6, 68);
        p.expect("tb", 6, 0, 2, 32);
        p.expect("tc", 6, 32, 2, 36);
        p.expect("ax", 3, 45, 0, 20);
        p.expect("bx", 7, 1, 0, 30);
        p.expect("cx", 7, 37, 0, 30);
        p.expect("r2", 0, 32, 8, 36);
    }
    {   // rowspan_baseline
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta rowspan=2 style='vertical-align:baseline'><div id=ax style='height:20px'></div></td><td id=tb><div id=bx style='height:30px'></div></td></tr><tr id=r2><td id=tc><div id=cx style='height:30px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 68);
        p.expect("r", 0, 0, 8, 32);
        p.expect("ta", 0, 0, 6, 68);
        p.expect("tb", 6, 0, 2, 32);
        p.expect("tc", 6, 32, 2, 36);
        p.expect("ax", 3, 3, 0, 20);
        p.expect("bx", 7, 1, 0, 30);
        p.expect("cx", 7, 37, 0, 30);
        p.expect("r2", 0, 32, 8, 36);
    }
    {   // rowspan_grows_rows
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta rowspan=2><div id=ax style='height:100px'></div></td><td id=tb><div id=bx style='height:20px'></div></td></tr><tr id=r2><td id=tc><div id=cx style='height:30px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 106);
        p.expect("r", 0, 0, 8, 40.2031);
        p.expect("ta", 0, 0, 6, 106);
        p.expect("tb", 6, 0, 2, 40.2031);
        p.expect("tc", 6, 40.2031, 2, 65.7969);
        p.expect("ax", 3, 3, 0, 100);
        p.expect("bx", 7, 10.0938, 0, 20);
        p.expect("cx", 7, 60.0938, 0, 30);
        p.expect("r2", 0, 40.2031, 8, 65.7969);
    }
    {   // abspos_only_middle
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta><div id=ax style='position:absolute;width:5px;height:5px'></div></td><td id=tb><div id=bx style='height:40px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 42);
        p.expect("r", 0, 0, 8, 42);
        p.expect("ta", 0, 0, 6, 42);
        p.expect("tb", 6, 0, 2, 42);
        p.expect("ax", 3, 21, 5, 5);
        p.expect("bx", 7, 1, 0, 40);
    }
    {   // abspos_inflow_middle
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta style='position:relative'><div id=ax style='height:10px'></div><div id=cx style='position:absolute;top:0;left:0;width:5px;height:5px'></div></td><td id=tb><div id=bx style='height:40px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 42);
        p.expect("r", 0, 0, 8, 42);
        p.expect("ta", 0, 0, 6, 42);
        p.expect("tb", 6, 0, 2, 42);
        p.expect("ax", 3, 16, 0, 10);
        p.expect("bx", 7, 1, 0, 40);
        p.expect("cx", 0, 0, 5, 5);
    }
    {   // abspos_static_bottom
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta style='vertical-align:bottom'><div id=ax style='height:10px'></div><div id=cx style='position:absolute;width:5px;height:5px'></div></td><td id=tb><div id=bx style='height:40px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 42);
        p.expect("r", 0, 0, 8, 42);
        p.expect("ta", 0, 0, 6, 42);
        p.expect("tb", 6, 0, 2, 42);
        p.expect("ax", 3, 29, 0, 10);
        p.expect("bx", 7, 1, 0, 40);
        p.expect("cx", 3, 39, 5, 5);
    }
    {   // overflow_auto_middle
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta style='overflow:auto'><div id=ax style='height:20px'></div></td><td id=tb><div id=bx style='height:40px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 42);
        p.expect("r", 0, 0, 8, 42);
        p.expect("ta", 0, 0, 6, 42);
        p.expect("tb", 6, 0, 2, 42);
        p.expect("ax", 3, 11, 0, 20);
        p.expect("bx", 7, 1, 0, 40);
    }
    {   // nested_table_resets
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta style='vertical-align:top'><table id=t2><tr id=r3><td id=t2a><div id=ax style='height:10px'></div></td><td id=t2b><div id=cx style='height:30px'></div></td></tr></table></td><td id=tb><div id=bx style='height:60px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 12, 62);
        p.expect("r", 0, 0, 12, 62);
        p.expect("ta", 0, 0, 10, 62);
        p.expect("tb", 10, 0, 2, 62);
        p.expect("ax", 4, 14, 0, 10);
        p.expect("bx", 11, 1, 0, 60);
        p.expect("cx", 6, 4, 0, 30);
        p.expect("t2", 3, 3, 4, 32);
        p.expect("t2a", 3, 3, 2, 32);
        p.expect("t2b", 5, 3, 2, 32);
        p.expect("r3", 3, 3, 4, 32);
    }
    {   // deferred_same
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta><div id=ax style='height:20px'></div></td><td id=tb><div id=bx style='height:40px'></div></td><td id=tc rowspan=2><div id=cx style='height:10px'></div></td></tr><tr id=r2><td id=t4><div id=ex style='height:10px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 54);
        p.expect("r", 0, 0, 10, 42);
        p.expect("ta", 0, 0, 6, 42);
        p.expect("tb", 6, 0, 2, 42);
        p.expect("tc", 8, 0, 2, 54);
        p.expect("ax", 3, 11, 0, 20);
        p.expect("bx", 7, 1, 0, 40);
        p.expect("cx", 9, 24, 0, 10);
        p.expect("r2", 0, 42, 10, 12);
        p.expect("t4", 0, 42, 6, 12);
        p.expect("ex", 1, 43, 4, 10);
    }
    {   // mixed_baseline_middle
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta style='vertical-align:baseline;padding-top:12px'><div id=ax style='height:20px'></div></td><td id=tb><div id=bx style='height:10px'></div></td><td id=tc style='vertical-align:baseline'><div id=cx style='height:40px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 48);
        p.expect("r", 0, 0, 10, 48);
        p.expect("ta", 0, 0, 6, 48);
        p.expect("tb", 6, 0, 2, 48);
        p.expect("tc", 8, 0, 2, 48);
        p.expect("ax", 3, 25, 0, 20);
        p.expect("bx", 7, 19, 0, 10);
        p.expect("cx", 9, 5, 0, 40);
    }
    {   // padding_border_middle
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta style='padding:4px 2px 6px;border:2px solid black'><div id=ax style='height:10px'></div></td><td id=tb><div id=bx style='height:60px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 10, 62);
        p.expect("r", 0, 0, 10, 62);
        p.expect("ta", 0, 0, 8, 62);
        p.expect("tb", 8, 0, 2, 62);
        p.expect("ax", 4, 25, 0, 10);
        p.expect("bx", 9, 1, 0, 60);
    }
    {   // odd_free_space
        Page p(R"HTML(<table id=t ><tr id=r><td id=ta><div id=ax style='height:21px'></div></td><td id=tb><div id=bx style='height:40px'></div></td></tr></table>)HTML",
               R"HTML(*{margin:0;box-sizing:border-box}body{margin:0}table{border-spacing:0}#ta{padding:3px}#tc{padding-top:5px})HTML");
        p.expect("t", 0, 0, 8, 42);
        p.expect("r", 0, 0, 8, 42);
        p.expect("ta", 0, 0, 6, 42);
        p.expect("tb", 6, 0, 2, 42);
        p.expect("ax", 3, 10.5, 0, 21);
        p.expect("bx", 7, 1, 0, 40);
    }
    {   // text baseline, row growth ascent 29 + descent 33 = 62 (hand derived: a H 43 baseline 10, b H 33 baseline 29; a shifts by 19)
        Page p(R"HTML(<table id=t><tr id=r><td id=ta style='vertical-align:baseline;padding-bottom:30px'><div id=ax>x</div></td><td id=tb style='vertical-align:baseline;padding-top:20px'><div id=bx>y</div></td></tr></table>)HTML",
               "*{margin:0;line-height:12px}body{margin:0}table{border-spacing:0}");
        yh(p, "r", 0, 62); yh(p, "ta", 0, 62); yh(p, "ax", 20, 12); yh(p, "tb", 0, 62); yh(p, "bx", 20, 12);
    }
    {   // a div-only baseline cell feeds the ascent with its content edge (Blink g1: row 47 with Arial; here 40+2 vs 45)
        Page p(R"HTML(<table id=t><tr id=r><td id=ta style='vertical-align:baseline'><div id=ax style='height:40px'></div></td><td id=tb style='vertical-align:baseline'><div id=bx>b</div></td></tr></table>)HTML",
               "*{margin:0;line-height:12px}body{margin:0}table{border-spacing:0}");
        yh(p, "r", 0, 45); yh(p, "ax", 1, 40); yh(p, "bx", 32, 12);
    }
    if (table_test::failures) { std::fprintf(stderr, "%d failures\n", table_test::failures); return 1; }
    std::puts("table-valign OK");
    return 0;
}