// TABLES S0: border-collapse / border-spacing parsing, cascade (inherit / initial / unset), inheritance and the
// style-copy contract. Both properties live only in the table_style measure sidecar (the flat ABI struct is untouched);
// this test reads the frozen sidecar of the computed style handle. Unsupported grammar (negative lengths, percentages,
// three values, unknown keywords) is dropped by the cascade and never fails the style copy.
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <aether/aether_contextual_layout.h>
#include "../src/css/computed_style_handle.h"
#include "../src/css/frozen_style.h"
#include "../src/style_runtime/style_diff.h"
#include "../src/style_runtime/style_property_registry_internal.h"
#include <cstdio>
#include <cstdlib>
#include <string>

#define REQUIRE(condition) do { if (!(condition)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); std::abort(); } } while (false)
using namespace aether::style;

namespace {
int failures = 0;
void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }

struct page {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t map{};
    explicit page(const std::string& css, const std::string& html) {
        REQUIRE(aether_doc_create(&doc) == AETHER_OK);
        REQUIRE(aether_doc_parse_html(doc, ("<!doctype html><html><body>" + html + "</body></html>").c_str()) == AETHER_OK);
        aether_style_runtime_options_t options{};
        aether_style_environment_t environment{800, 600, 1, 16, 0, 0, 0};
        REQUIRE(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) == AETHER_OK);
        int64_t sheet;
        REQUIRE(aether_style_runtime_add_stylesheet(runtime, css.c_str(), 0, "tables-s0", &sheet, nullptr) == AETHER_OK);
        aether_style_update_t* updates{};
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        REQUIRE(count >= 0); aether_style_updates_free(updates, count);
        aether_style_revision_t revision{};
        REQUIRE(aether_style_runtime_retain_revision(runtime, &revision) == AETHER_OK);
        REQUIRE(aether_style_revision_create_map(revision, &map) == AETHER_OK);
        aether_style_revision_destroy(revision);
    }
    ~page() { aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc); }
    table_style_s get(const char* id) {
        auto node = aether_doc_get_element_by_id(doc, id);
        REQUIRE(node);
        auto handle = aether_style_map_get(map, node);
        REQUIRE(handle);
        const table_style_s out = handle->measures ? handle->measures->scalars().table_style : table_style_s{};
        aether_computed_style_t flat{};   // the flat copy never fails for a sidecar-only value
        expect(aether_computed_style_copy(handle, &flat) == AETHER_OK, std::string("#") + id + ": aether_computed_style_copy");
        aether_computed_style_handle_destroy(handle);
        return out;
    }
};
void check_layout(page& p, const char* id, int layout) {
    const auto got = p.get(id);
    expect(got.table_layout == layout, std::string("#") + id + ": table-layout got " + std::to_string(got.table_layout) +
        " want " + std::to_string(layout));
}
void check(page& p, const char* id, int collapse, float x, float y) {
    const auto got = p.get(id);
    expect(got.border_collapse == collapse && got.border_spacing_x == x && got.border_spacing_y == y,
        std::string("#") + id + ": got collapse " + std::to_string(got.border_collapse) + " spacing " +
        std::to_string(got.border_spacing_x) + " " + std::to_string(got.border_spacing_y) + " (want " +
        std::to_string(collapse) + " " + std::to_string(x) + " " + std::to_string(y) + ")");
}
} // namespace

int main() {
    {   // border-collapse: keywords (any case), invalid values are dropped (previous cascade value stays)
        page p(R"CSS(
#a{border-collapse:collapse} #b{border-collapse:COLLAPSE} #c{border-collapse:collapse;border-collapse:foo}
#d{border-collapse:collapse;border-collapse:separate} #e{border-collapse:collapse;border-collapse:}
#f{border-collapse:collapse;border-collapse:collapse separate}
/* the preflight line the real pages use: border-color:inherit must not stop the declaration list */
#g{text-indent:0;border-color:inherit;border-collapse:collapse}
)CSS", "<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div><div id=f></div><div id=g></div><div id=h></div>");
        check(p, "a", 1, 0, 0); check(p, "b", 1, 0, 0); check(p, "c", 1, 0, 0); check(p, "d", 0, 0, 0);
        check(p, "e", 1, 0, 0); check(p, "f", 1, 0, 0); check(p, "g", 1, 0, 0); check(p, "h", 0, 0, 0);
    }
    {   // border-spacing: 1 or 2 non-negative lengths; em/rem resolve against the element's own font-size / the root
        page p(R"CSS(
html{font-size:20px}
#a{border-spacing:2px} #b{border-spacing:5px 10px} #c{border-spacing:0} #d{border-spacing:.5em;font-size:10px}
#e{border-spacing:1rem 2rem} #f{border-spacing:calc(1px + 2px) 4px} #g{border-spacing:  3px   6px  }
#h{border-spacing:2px;border-spacing:-1px} #i{border-spacing:2px;border-spacing:5%} #j{border-spacing:2px;border-spacing:1px 2px 3px}
#k{border-spacing:2px;border-spacing:auto} #l{border-spacing:2px;border-spacing:} #m{border-spacing:2px;border-spacing:1px 2%}
#n{font-size:10px;border-spacing:1em} #o{border-spacing:1em;font-size:10px}
)CSS", "<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div><div id=f></div><div id=g></div>"
           "<div id=h></div><div id=i></div><div id=j></div><div id=k></div><div id=l></div><div id=m></div><div id=n></div><div id=o></div>");
        check(p, "a", 0, 2, 2); check(p, "b", 0, 5, 10); check(p, "c", 0, 0, 0); check(p, "d", 0, 5, 5);
        check(p, "e", 0, 20, 40); check(p, "f", 0, 3, 4); check(p, "g", 0, 3, 6);
        check(p, "h", 0, 2, 2); check(p, "i", 0, 2, 2); check(p, "j", 0, 2, 2); check(p, "k", 0, 2, 2);
        check(p, "l", 0, 2, 2); check(p, "m", 0, 2, 2);
        // declaration order does not matter: the element's own final font-size is used (font-size is cascaded first)
        check(p, "n", 0, 10, 10); check(p, "o", 0, 10, 10);
    }
    {   // both properties are INHERITED (a descendant of a non-table box sees them); the computed px value is inherited, not the em
        page p(R"CSS(
#p{border-collapse:collapse;border-spacing:1em 3px;font-size:10px}
#c1{font-size:40px} #c2{border-collapse:separate;border-spacing:4px}
#c3{border-collapse:inherit;border-spacing:inherit} #c4{border-collapse:initial;border-spacing:initial}
#c5{border-collapse:unset;border-spacing:unset}
#q{border-spacing:7px}
#d1{border-collapse:collapse}
)CSS", "<div id=p><div id=c1><div id=g1></div></div><div id=c2><div id=g2></div></div><div id=c3></div><div id=c4></div><div id=c5></div></div>"
           "<div id=q><div id=d1><div id=d2></div></div></div>");
        check(p, "p", 1, 10, 3); check(p, "c1", 1, 10, 3); check(p, "g1", 1, 10, 3);
        check(p, "c2", 0, 4, 4); check(p, "g2", 0, 4, 4);
        check(p, "c3", 1, 10, 3); check(p, "c4", 0, 0, 0); check(p, "c5", 1, 10, 3);
        check(p, "q", 0, 7, 7); check(p, "d1", 1, 7, 7); check(p, "d2", 1, 7, 7);
    }
    {   // TABLES T2: table-layout (auto | fixed) lives in the same sidecar and is NOT inherited
        page p(R"CSS(
#a{table-layout:fixed} #b{table-layout:FIXED} #c{table-layout:fixed;table-layout:foo} #d{table-layout:fixed;table-layout:auto}
#e{table-layout:fixed;table-layout:} #f{table-layout:fixed;table-layout:fixed auto}
#p{table-layout:fixed;border-collapse:collapse}
#i1{table-layout:inherit} #i2{table-layout:initial} #i3{table-layout:unset}
#j{border-collapse:collapse}
)CSS", "<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div><div id=f></div>"
           "<div id=p><div id=c1></div><div id=i1></div><div id=i2></div><div id=i3></div></div><div id=j><div id=j1></div></div>");
        check_layout(p, "a", 1); check_layout(p, "b", 1); check_layout(p, "c", 1); check_layout(p, "d", 0);
        check_layout(p, "e", 1); check_layout(p, "f", 1);
        check_layout(p, "p", 1); check_layout(p, "c1", 0);                // not inherited
        check_layout(p, "i1", 1); check_layout(p, "i2", 0); check_layout(p, "i3", 0);   // inherit takes the parent's value
        check(p, "c1", 1, 0, 0);                                           // the inherited fields still inherit next to it
        check_layout(p, "j", 0); check_layout(p, "j1", 0);
    }
    {   // the style diff sees a change of either property (own + inherited impact, sidecar inventory row `table_style`)
        page a("#x{border-collapse:collapse}", "<div id=x></div>");
        page b("#x{border-spacing:1px}", "<div id=x></div>");
        expect(a.get("x") != b.get("x"), "table_style differs between the two styles");
        page c("#x{table-layout:fixed}", "<div id=x></div>");
        expect(c.get("x") != a.get("x") && !c.get("x").initial(), "table-layout alone changes the sidecar");
    }
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("PASS table style: border-collapse / border-spacing / table-layout parse, cascade, inheritance, css-wide keywords, invalid dropped, style copy");
    return 0;
}
