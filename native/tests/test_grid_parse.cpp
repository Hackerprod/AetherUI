// P0-04: CSS grid parsing and the style sidecar (ABI 0.44). Drives the public C ABI like a host (style runtime -> style
// map -> computed style copy) and reads the grid sidecar through the frozen measures. Every unsupported grammar must be
// DROPPED at parse time (the earlier valid declaration survives, nothing fails). Checks stay active under NDEBUG.
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>

#include "../src/css/computed_style_handle.h"
#include "../src/css/grid_style.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

using namespace aether::css;

namespace {
int failures = 0, checks = 0;
std::string active = "setup";
void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s: %s\n", active.c_str(), what.c_str()); }
}
void require(bool ok, const char* what) {
    if (!ok) { std::fprintf(stderr, "FAIL infrastructure %s: %s\n", active.c_str(), what); std::exit(2); }
}

struct Page {
    aether_doc_t doc = nullptr; aether_style_runtime_t runtime = nullptr; aether_style_map_t map = nullptr;
    int copy_failures = 0;
    Page(const std::string& css, const std::string& html = "<body><div id='p'><div id='a'></div><div id='b'></div></div></body>") {
        require(aether_doc_create(&doc) == AETHER_OK, "doc");
        require(aether_doc_parse_html(doc, html.c_str()) == AETHER_OK, "parse");
        aether_style_runtime_options_t options{};
        aether_style_environment_t env{640, 480, 1, 16, 0, 0, 0};
        require(aether_style_runtime_create(&options, &env, nullptr, nullptr, &runtime) == AETHER_OK, "runtime");
        const std::string sheet = "html,body,div{display:block;}" + css;
        int64_t id = 0;
        require(aether_style_runtime_add_stylesheet(runtime, sheet.c_str(), 0, "grid.css", &id, nullptr) == AETHER_OK, "sheet");
        aether_style_update_t* updates = nullptr;
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        require(count >= 0, "resolve subtree (a style value must never fail the resolution)");
        aether_style_updates_free(updates, count);
        require(aether_style_runtime_create_resolved_style_map(runtime, doc, &map) == AETHER_OK, "style map");
        for (const char* name : {"p", "a", "b"}) {
            auto* node = aether_doc_get_element_by_id(doc, name);
            auto* handle = node ? aether_style_map_get(map, node) : nullptr;
            if (!handle) { ++copy_failures; continue; }
            aether_computed_style_t flat{};
            if (aether_computed_style_copy(handle, &flat) != AETHER_OK) ++copy_failures; else aether_computed_style_free(&flat);
            aether_computed_style_handle_destroy(handle);
        }
    }
    ~Page() { aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc); }
    // Sidecar of an element (null == every grid property at its initial value).
    grid_style_ref grid(const char* id) const {
        auto* node = aether_doc_get_element_by_id(doc, id);
        auto* handle = node ? aether_style_map_get(map, node) : nullptr;
        require(handle != nullptr, "style handle");
        auto result = handle->measures ? handle->measures->grid() : grid_style_ref{};
        aether_computed_style_handle_destroy(handle);
        return result;
    }
    aether_computed_style_t flat(const char* id) const {
        auto* node = aether_doc_get_element_by_id(doc, id);
        auto* handle = node ? aether_style_map_get(map, node) : nullptr;
        require(handle != nullptr, "style handle");
        aether_computed_style_t out{};
        require(aether_computed_style_copy(handle, &out) == AETHER_OK, "computed style copy");
        aether_computed_style_handle_destroy(handle);
        return out;
    }
};

grid_breadth px(float v) { return {grid_breadth_kind::px, v}; }
grid_breadth pct(float v) { return {grid_breadth_kind::percent, v}; }
grid_breadth fr(float v) { return {grid_breadth_kind::fr, v}; }
grid_breadth autob() { return {grid_breadth_kind::auto_, 0.f}; }
grid_track_size fixed(grid_breadth b) { return {b, b}; }
grid_track_size flexible(float v) { return {autob(), fr(v)}; }

grid_track_list columns_of(const Page& page, const char* id = "a") {
    const auto g = page.grid(id);
    return g ? g->columns : grid_track_list{};
}
size_t track_count(const grid_track_list& list) {
    size_t n = 0;
    for (const auto& g : list.groups) n += (g.repeat == grid_repeat_kind::count ? g.count : 1) * g.tracks.size();
    return n;
}

void abi_and_display() {
    active = "abi/display";
    check(AETHER_DISPLAY_GRID == 16, "AETHER_DISPLAY_GRID == 16");
    check(AETHER_ABI_VERSION_MINOR >= 44, "ABI minor >= 44");
    check(aether_computed_style_size() == sizeof(aether_computed_style_t), "flat struct size unchanged by grid");
    check(Page("#a{display:grid}").flat("a").display == AETHER_DISPLAY_GRID, "display:grid");
    check(Page("#a{display:GRID}").flat("a").display == AETHER_DISPLAY_GRID, "display:GRID is case-insensitive");
    check(Page("#a{display:flex;display:inline-grid}").flat("a").display == AETHER_DISPLAY_FLEX, "inline-grid is dropped, flex survives");
    check(Page("#a{display:flex;display:grid-lanes}").flat("a").display == AETHER_DISPLAY_FLEX, "grid-lanes is dropped");
    check(Page("@supports (display:grid){#a{width:11px}}").flat("a").width.value == 11.f, "@supports (display:grid)");
    check(Page("@supports (grid-template-columns:repeat(2,1fr)){#a{width:12px}}").flat("a").width.value == 12.f, "@supports repeat()");
    check(Page("@supports (grid-template-columns:[a] 1fr){#a{width:13px}}").flat("a").width.value != 13.f, "@supports line names are unsupported");
    check(aether_computed_style_size() == sizeof(aether_computed_style_t), "size");
}

void track_grammar() {
    active = "tracks";
    {   Page p("#a{grid-template-columns:repeat(4,minmax(0,1fr))}");
        const auto list = columns_of(p);
        check(list.groups.size() == 1 && list.groups[0].repeat == grid_repeat_kind::count && list.groups[0].count == 4 &&
              list.groups[0].tracks.size() == 1 && list.groups[0].tracks[0] == grid_track_size{px(0), fr(1)}, "repeat(4,minmax(0,1fr))");
        check(p.grid("b") == nullptr && p.grid("p") == nullptr, "elements without grid properties keep a null sidecar"); }
    {   const auto list = columns_of(Page("#a{grid-template-columns:1.5fr 1fr}"));
        check(list.groups.size() == 1 && list.groups[0].tracks.size() == 2 && list.groups[0].tracks[0] == flexible(1.5f) &&
              list.groups[0].tracks[1] == flexible(1.f), "1.5fr 1fr"); }
    {   const auto list = columns_of(Page("#a{grid-template-columns:repeat(auto-fill,minmax(11rem,1fr))}"));
        check(list.groups.size() == 1 && list.groups[0].repeat == grid_repeat_kind::auto_fill &&
              list.groups[0].tracks[0].min == px(176.f) && list.groups[0].tracks[0].max == fr(1.f), "auto-fill with rem = 176px (rem resolves against the 16px root of the environment, like width)"); }
    {   const auto list = columns_of(Page("#a{grid-template-columns:repeat(auto-fit,minmax(7.5rem,1fr))}"));
        check(list.groups.size() == 1 && list.groups[0].repeat == grid_repeat_kind::auto_fit && list.groups[0].tracks[0].min == px(120.f), "auto-fit 7.5rem = 120px"); }
    {   const auto list = columns_of(Page("#a{grid-template-columns:auto 1fr auto}"));
        check(list.groups.size() == 1 && list.groups[0].tracks.size() == 3 && list.groups[0].tracks[0] == fixed(autob()) &&
              list.groups[0].tracks[1] == flexible(1.f), "auto 1fr auto"); }
    {   const auto list = columns_of(Page("#a{grid-template-columns:minmax(min-content,max-content) 50% 25% 120px}"));
        check(list.groups[0].tracks[0].min.kind == grid_breadth_kind::min_content && list.groups[0].tracks[0].max.kind == grid_breadth_kind::max_content &&
              list.groups[0].tracks[1] == fixed(pct(50.f)) && list.groups[0].tracks[2] == fixed(pct(25.f)) && list.groups[0].tracks[3] == fixed(px(120.f)),
              "minmax(min-content,max-content) 50% 25% 120px"); }
    {   const auto list = columns_of(Page("#a{grid-template-columns:repeat(2,100px 1fr) 30px}"));
        check(list.groups.size() == 2 && list.groups[0].count == 2 && track_count(list) == 5, "repeat(2,100px 1fr) 30px"); }
    check(columns_of(Page("#a{grid-template-columns:none}")).empty(), "none");
    check(columns_of(Page("#p{grid-template-columns:100px}#a{grid-template-columns:inherit}"), "a").groups.size() == 1, "inherit copies the parent's list");
    check(columns_of(Page("#a{grid-template-columns:100px;grid-template-columns:initial}")).empty(), "initial");
    check(columns_of(Page("#a{grid-template-columns:100px;grid-template-columns:unset}")).empty(), "unset (not inherited) = none");
    check(track_count(columns_of(Page("#a{--n:3;grid-template-columns:repeat(var(--n),1fr)}"))) == 3, "var() inside repeat()");
    {   // uppercase and odd spacing normalise
        const auto list = columns_of(Page("#a{grid-template-columns:  REPEAT( 2 ,  1FR  )  }"));
        check(track_count(list) == 2, "case/space insensitive"); }
    {   // dpi: lengths are computed physical px
        const auto list = columns_of(Page("#a{font-size:20px;grid-template-columns:2em 10px}"));
        check(list.groups.size() == 1 && list.groups[0].tracks[0] == fixed(px(40.f)), "em resolves against the element font"); }
    const char* dropped[] = {
        "repeat(0,1fr)", "repeat(1001,1fr)", "[a] 1fr", "1fr [a]", "fit-content(10px)", "repeat(auto-fill,1fr)", "repeat(auto-fill,auto)",
        "repeat(auto-fill,100px) repeat(auto-fit,100px)", "1fr minmax(1fr,2fr)", "-1px", "calc(10px + 1fr)", "calc(10px + 5%)",
        "repeat(2,repeat(2,1fr))", "1fr bogus", "", "   ", "minmax(10px)", "minmax(10px,20px,30px)", "repeat(2)", "repeat(2,)", "repeat(,1fr)",
        "repeat(auto-fill,100px 1fr)", "100px repeat(auto-fill,100px) 1fr", "subgrid", "masonry", "auto-fill", "10", "1e400px", "1e400fr", "-1fr",
        "minmax(1fr,1fr)", "repeat(1.5,1fr)", "repeat(-1,1fr)", "none 1fr", "min(10px,20px)", "clamp(1px,2px,3px)", "repeat(1000,1px 1px)",
        "1fr,2fr", "1fr 2fr)", "(1fr", "100px/200px",
    };
    for (const char* value : dropped) {
        active = std::string("drop grid-template-columns:") + value;
        Page p(std::string("#a{grid-template-columns:100px;grid-template-columns:") + value + "}");
        check(p.copy_failures == 0, "copy OK");
        const auto list = columns_of(p);
        check(list.groups.size() == 1 && list.groups[0].tracks.size() == 1 && list.groups[0].tracks[0] == fixed(px(100.f)), "earlier valid declaration survives");
    }
    active = "tracks";
    check(track_count(columns_of(Page("#a{grid-template-columns:repeat(1000,1px)}"))) == 1000, "1000 repeated tracks accepted");
    check(track_count(columns_of(Page("#a{grid-template-columns:repeat(500,1px 1px)}"))) == 1000, "500x2 accepted");
    {   Page p("#a{grid-template-rows:50px auto;grid-auto-columns:40px 1fr;grid-auto-rows:minmax(20px,auto)}");
        const auto g = p.grid("a");
        check(g && g->rows.groups.size() == 1 && g->auto_columns.size() == 2 && g->auto_columns[0] == fixed(px(40.f)) &&
              g->auto_rows.size() == 1 && g->auto_rows[0] == grid_track_size{px(20.f), autob()}, "grid-template-rows / grid-auto-*"); }
    check(Page("#a{grid-auto-columns:auto}").grid("a") == nullptr, "grid-auto-columns:auto is the initial value (null sidecar)");
    {   Page p("#a{grid-auto-columns:100px;grid-auto-columns:repeat(2,1fr)}");
        const auto g = p.grid("a");
        check(g && g->auto_columns.size() == 1 && g->auto_columns[0] == fixed(px(100.f)), "grid-auto-columns rejects repeat()"); }
}

void placement_grammar() {
    active = "placement";
    struct row { const char* css; grid_line start, end; };
    const row valid[] = {
        {"grid-column:1 / -1", {grid_line_kind::line, 1}, {grid_line_kind::line, -1}},
        {"grid-column:span 2 / span 2", {grid_line_kind::span, 2}, {grid_line_kind::span, 2}},
        {"grid-column:3", {grid_line_kind::line, 3}, {}},
        {"grid-column:-3 / -1", {grid_line_kind::line, -3}, {grid_line_kind::line, -1}},
        {"grid-column:2 / span 2", {grid_line_kind::line, 2}, {grid_line_kind::span, 2}},
        {"grid-column:span", {grid_line_kind::span, 1}, {}},
        {"grid-column:2 span", {grid_line_kind::span, 2}, {}},
        {"grid-column:auto / 4", {}, {grid_line_kind::line, 4}},
        {"grid-column-start:2;grid-column-end:4", {grid_line_kind::line, 2}, {grid_line_kind::line, 4}},
        {"grid-column:SPAN 3", {grid_line_kind::span, 3}, {}},
    };
    for (const auto& r : valid) {
        active = r.css;
        const auto g = Page(std::string("#a{") + r.css + "}").grid("a");
        check(g && g->col_start == r.start && g->col_end == r.end, "column lines");
    }
    {   const auto g = Page("#a{grid-row:2 / 4}").grid("a");
        check(g && g->row_start == grid_line{grid_line_kind::line, 2} && g->row_end == grid_line{grid_line_kind::line, 4}, "grid-row"); }
    const char* invalid[] = {"0", "1 / 0", "span 0", "span -1", "a / b", "1 / 2 / 3", "foo", "span foo", "1.5", "span 2 3", "/", "1 /", "/ 1", "calc(1)", ""};
    for (const char* value : invalid) {
        active = std::string("drop grid-column:") + value;
        Page p(std::string("#a{grid-column:2;grid-column:") + value + "}");
        check(p.copy_failures == 0, "copy OK");
        const auto g = p.grid("a");
        check(g && g->col_start == grid_line{grid_line_kind::line, 2} && g->col_end == grid_line{}, "earlier valid declaration survives");
    }
    active = "placement";
    {   const auto g = Page("#a{grid-column:1000000}").grid("a");
        check(g && g->col_start.value == grid_max_line, "huge line numbers are clamped"); }
    {   const auto g = Page("#a{grid-column:span 100000}").grid("a");
        check(g && g->col_start.kind == grid_line_kind::span && g->col_start.value <= static_cast<int32_t>(grid_max_tracks), "huge spans are clamped"); }
}

void flow_and_alignment() {
    active = "flow/alignment";
    struct flow_row { const char* value; uint8_t flow; };
    const flow_row flows[] = {{"row", 0}, {"column", grid_flow_column}, {"row dense", grid_flow_dense}, {"dense", grid_flow_dense},
                              {"column dense", grid_flow_column | grid_flow_dense}, {"dense column", grid_flow_column | grid_flow_dense}};
    for (const auto& f : flows) {
        active = std::string("grid-auto-flow:") + f.value;
        const auto g = Page(std::string("#a{grid-auto-flow:") + f.value + "}").grid("a");
        check((g ? g->auto_flow : 0) == f.flow, "flow flags");
    }
    for (const char* bad : {"dense dense", "row column", "diagonal", "", "row dense extra", "sparse"}) {
        active = std::string("drop grid-auto-flow:") + bad;
        const auto g = Page(std::string("#a{grid-auto-flow:column;grid-auto-flow:") + bad + "}").grid("a");
        check(g && g->auto_flow == grid_flow_column, "earlier valid declaration survives");
    }
    active = "flow/alignment";
    {   const auto g = Page("#a{justify-items:center;justify-self:end}").grid("a");
        check(g && g->justify_items == grid_align::center && g->justify_self == grid_align::end, "justify-items/self"); }
    for (const char* kw : {"normal", "stretch", "start", "end", "center", "flex-start", "flex-end", "self-start", "self-end", "left", "right", "baseline"}) {
        active = std::string("justify-items:") + kw;
        check(Page(std::string("#a{justify-items:") + kw + "}").copy_failures == 0, "accepted");
    }
    {   const auto g = Page("#a{justify-items:start;justify-items:space-between}").grid("a");
        check(g && g->justify_items == grid_align::start, "space-between is not a justify-items value"); }
    {   const auto g = Page("#a{justify-self:end;justify-self:auto}").grid("a");
        check(!g || g->justify_self == grid_align::auto_, "justify-self:auto"); }
    {   Page p("#a{place-items:center end}");
        const auto g = p.grid("a");
        check(g && g->justify_items == grid_align::end && p.flat("a").align_items == AETHER_ALIGN_CENTER, "place-items: align then justify"); }
    {   Page p("#a{place-items:center}");
        const auto g = p.grid("a");
        check(g && g->justify_items == grid_align::center && p.flat("a").align_items == AETHER_ALIGN_CENTER, "place-items: one value for both"); }
    {   Page p("#a{place-self:end start}");
        const auto g = p.grid("a");
        check(g && g->justify_self == grid_align::start && p.flat("a").align_self == AETHER_ALIGN_SELF_END, "place-self"); }
    {   Page p("#a{place-content:center space-between}");
        const auto g = p.grid("a");
        check(g && g->align_content == grid_align::center && g->justify_content == grid_align::space_between, "place-content"); }
    {   Page p("#a{place-items:center;place-items:left right}");   // left is not an align-* value: dropped whole
        const auto g = p.grid("a");
        check(g && g->justify_items == grid_align::center, "place-items with an invalid component is dropped whole"); }
    {   Page p("#a{grid-gap:5px 7px}");
        check(p.flat("a").gap == 5.f || p.flat("a").gap == 7.f, "grid-gap aliases gap"); }
    {   Page p("#a{grid-row-gap:3px;grid-column-gap:9px}");
        check(p.copy_failures == 0, "grid-row-gap / grid-column-gap accepted"); }
    check(Page("#a{align-items:normal}").flat("a").align_items == AETHER_ALIGN_STRETCH, "align-items:normal");
    check(Page("#a{align-items:self-end}").flat("a").align_items == AETHER_ALIGN_END, "align-items:self-end");
    check(Page("#a{align-self:self-start}").flat("a").align_self == AETHER_ALIGN_SELF_START, "align-self:self-start");
    check(Page("#a{align-self:normal}").flat("a").align_self == AETHER_ALIGN_SELF_STRETCH, "align-self:normal");
}

void content_distribution_shadow() {
    active = "justify-content shadow";
    // Flat flex projection is what it was (except space-around/evenly, see below); the grid sidecar can tell `normal` from an explicit `flex-start`.
    struct row { const char* keyword; int32_t flat; grid_align grid; };
    const row rows[] = {
        {"flex-start", AETHER_JUSTIFY_FLEX_START, grid_align::start}, {"start", AETHER_JUSTIFY_LOGICAL_START, grid_align::start},
        {"end", AETHER_JUSTIFY_LOGICAL_END, grid_align::end}, {"flex-end", AETHER_JUSTIFY_FLEX_END, grid_align::end},
        {"center", AETHER_JUSTIFY_CENTER, grid_align::center}, {"space-between", AETHER_JUSTIFY_SPACE_BETWEEN, grid_align::space_between},
        // P0-05b (ABI 0.45): the flat value of these two moved from CENTER to the real flex keyword; the grid keyword is unchanged.
        {"space-around", AETHER_JUSTIFY_SPACE_AROUND, grid_align::space_around}, {"space-evenly", AETHER_JUSTIFY_SPACE_EVENLY, grid_align::space_evenly},
        {"normal", AETHER_JUSTIFY_FLEX_START, grid_align::normal}, {"stretch", AETHER_JUSTIFY_FLEX_START, grid_align::stretch},
    };
    for (const auto& r : rows) {
        active = std::string("justify-content:") + r.keyword;
        Page p(std::string("#a{justify-content:") + r.keyword + "}");
        const auto g = p.grid("a");
        check(p.flat("a").justify_content == r.flat, "flat flex value unchanged");
        check((g ? g->justify_content : grid_align::normal) == r.grid, "grid keyword");
        if (std::strcmp(r.keyword, "normal") != 0) check(g != nullptr, "explicit value makes the sidecar non-null");
    }
    active = "justify-content shadow";
    check(Page("#a{justify-content:center;justify-content:bogus}").flat("a").justify_content == AETHER_JUSTIFY_CENTER, "invalid value dropped");
    {   Page p("#p{justify-content:space-between}#a{justify-content:inherit}");
        const auto g = p.grid("a");
        check(p.flat("a").justify_content == AETHER_JUSTIFY_SPACE_BETWEEN && g && g->justify_content == grid_align::space_between, "inherit carries flat and grid value"); }
    {   Page p("#a{justify-content:center;justify-content:initial}");
        check(p.flat("a").justify_content == AETHER_JUSTIFY_FLEX_START && p.grid("a") == nullptr, "initial resets to normal"); }
    {   Page p("#a{align-content:space-evenly}");
        const auto g = p.grid("a");
        check(g && g->align_content == grid_align::space_evenly, "align-content is stored"); }
    {   Page p("#p{align-content:end}#a{align-content:inherit}");
        const auto g = p.grid("a");
        check(g && g->align_content == grid_align::end, "align-content:inherit"); }
}

void diff_and_totality() {
    active = "style diff";
    // Every property above (including dropped ones) leaves the computed style copy total.
    const char* all[] = {
        "grid-template-columns:1fr 1fr;grid-template-rows:auto;grid-auto-flow:column dense;grid-auto-columns:10px;grid-auto-rows:2fr",
        "grid-column:1/-1;grid-row:span 2;place-items:center;place-self:end;place-content:center;gap:1px 2px;grid-gap:3px",
        "grid-template-columns:[x] 1fr;grid-template-areas:'a b';grid-area:a;grid-template:auto;grid:auto;subgrid:1;grid-column:foo / bar",
        "display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,120px),1fr));justify-items:safe center;align-items:first baseline",
    };
    for (const char* declarations : all) {
        active = declarations;
        Page p(std::string("#a{") + declarations + "}#b{" + declarations + "}#p{display:grid;" + declarations + "}");
        check(p.copy_failures == 0, "aether_computed_style_copy returns OK for every element");
    }
}

void helper_unit_tests() {
    active = "grid_style.h";
    grid_track_list list;
    const auto len = [](const std::string& t, grid_breadth& out) {
        if (t.size() > 2 && t.substr(t.size() - 2) == "px") { out = {grid_breadth_kind::px, std::strtof(t.c_str(), nullptr)}; return true; }
        if (t.size() > 1 && t.back() == '%') { out = {grid_breadth_kind::percent, std::strtof(t.c_str(), nullptr)}; return true; }
        return false;
    };
    check(grid_parse_track_list("100px repeat(auto-fill, minmax(50px, 1fr))", len, true, list) == true, "minmax(fixed, flex) is a <fixed-size>");
    check(grid_parse_track_list("auto repeat(auto-fill, 50px)", len, true, list) == false, "auto-fill needs fixed tracks around it too");
    check(grid_parse_track_list("100px repeat(auto-fill, minmax(50px, 1fr)) 20%", len, true, list) == true, "fixed tracks around an auto repeat");
    check(grid_parse_track_list("repeat(auto-fit, minmax(auto, 50px))", len, true, list) == true, "minmax(auto, fixed) is a fixed size");
    check(grid_parse_track_list("repeat(auto-fit, minmax(auto, 1fr))", len, true, list) == false, "minmax(auto,1fr) is not fixed");
    std::vector<grid_track_size> sizes;
    check(grid_parse_auto_tracks("10px 20px", len, sizes) && sizes.size() == 2, "auto tracks");
    check(!grid_parse_auto_tracks("repeat(2,10px)", len, sizes), "no repeat in auto tracks");
    check(grid_style_equal(nullptr, std::make_shared<const grid_style_s>()), "null == all-default value");
    auto changed = std::make_shared<grid_style_s>();
    changed->auto_flow = grid_flow_dense;
    check(!grid_style_equal(nullptr, changed), "different values differ");
    grid_line line;
    check(grid_parse_line("  SPAN  3 ", line) && line.kind == grid_line_kind::span && line.value == 3, "span with odd spacing");
    check(grid_line_text({grid_line_kind::span, 4}) == "span 4" && grid_line_text({grid_line_kind::line, -2}) == "-2", "line text");
}
} // namespace

int main() {
    abi_and_display();
    track_grammar();
    placement_grammar();
    flow_and_alignment();
    content_distribution_shadow();
    diff_and_totality();
    helper_unit_tests();
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
