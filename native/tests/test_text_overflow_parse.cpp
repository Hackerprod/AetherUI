// P0-07: text-overflow parsing, cascade, non-inheritance and the style-copy / diff contracts.
// The value lives only in the measure sidecar (the flat ABI struct is untouched): this test reads the frozen sidecar of
// the computed style handle. Unsupported values (<string>, fade, three keywords, empty) are dropped by the cascade;
// nothing may fail the style copy.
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
        REQUIRE(aether_style_runtime_add_stylesheet(runtime, css.c_str(), 0, "p007", &sheet, nullptr) == AETHER_OK);
        aether_style_update_t* updates{};
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        REQUIRE(count >= 0); aether_style_updates_free(updates, count);
        aether_style_revision_t revision{};
        REQUIRE(aether_style_runtime_retain_revision(runtime, &revision) == AETHER_OK);
        REQUIRE(aether_style_revision_create_map(revision, &map) == AETHER_OK);
        aether_style_revision_destroy(revision);
    }
    ~page() { aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc); }
    int32_t get(const char* id) {
        auto node = aether_doc_get_element_by_id(doc, id);
        REQUIRE(node);
        auto handle = aether_style_map_get(map, node);
        REQUIRE(handle);
        const int32_t out = handle->measures ? handle->measures->scalars().text_overflow : 0;
        aether_computed_style_t flat{};   // the flat copy never fails for a sidecar-only value
        expect(aether_computed_style_copy(handle, &flat) == AETHER_OK, std::string("#") + id + ": aether_computed_style_copy");
        aether_computed_style_handle_destroy(handle);
        return out;
    }
};
void check(page& p, const char* id, int32_t want) {
    const auto got = p.get(id);
    expect(got == want, std::string("#") + id + ": text-overflow " + std::to_string(got) + " (want " + std::to_string(want) + ")");
}
} // namespace

int main() {
    {   // keywords (any case), the end value of two keywords, unsupported values dropped (previous value stays)
        page p(R"CSS(
#a{text-overflow:ellipsis} #b{text-overflow:CLIP} #c{text-overflow:Ellipsis}
#d{text-overflow:clip ellipsis} #e{text-overflow:ellipsis clip} #f{text-overflow:ellipsis ellipsis}
#g{text-overflow:ellipsis;text-overflow:fade}
#h{text-overflow:ellipsis;text-overflow:"…"}
#i{text-overflow:ellipsis;text-overflow:'~~'}
#j{text-overflow:ellipsis;text-overflow:ellipsis ellipsis ellipsis}
#k{text-overflow:ellipsis;text-overflow:foo}
#l{text-overflow:ellipsis;text-overflow:}
#m{text-overflow:ellipsis;text-overflow:ellipsis,clip}
#n{text-overflow:ellipsis;text-overflow:fade(10px)}
#o{text-overflow:clip "x"}
#p{text-overflow:ellipsis;text-overflow:clip foo}
#q{text-overflow:clip;text-overflow:ellipsis}
)CSS", "<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div><div id=f></div><div id=g></div><div id=h></div>"
            "<div id=i></div><div id=j></div><div id=k></div><div id=l></div><div id=m></div><div id=n></div><div id=o></div><div id=p></div><div id=q></div>");
        check(p, "a", 1); check(p, "b", 0); check(p, "c", 1);
        check(p, "d", 1); check(p, "e", 0); check(p, "f", 1);
        check(p, "g", 1); check(p, "h", 1); check(p, "i", 1); check(p, "j", 1); check(p, "k", 1); check(p, "l", 1);
        check(p, "m", 1); check(p, "n", 1); check(p, "o", 0); check(p, "p", 1); check(p, "q", 1);
    }
    {   // !important, inline style="", source order
        page p(R"CSS(
#a{text-overflow:ellipsis !important} #a{text-overflow:clip}
#b{text-overflow:clip}
#c{text-overflow:clip} #c{text-overflow:ellipsis}
)CSS", "<div id=a></div><div id=b style='text-overflow:ellipsis'></div><div id=c></div>");
        check(p, "a", 1); check(p, "b", 1); check(p, "c", 1);
    }
    {   // NOT inherited: children of an ellipsis container are clip; explicit inherit copies; initial / unset are clip
        page p(R"CSS(
#a{text-overflow:ellipsis}
#c{text-overflow:inherit} #d{text-overflow:initial} #e{text-overflow:unset} #f{text-overflow:revert-layer}
)CSS", "<div id=r></div><div id=a><div id=b><div id=g></div></div><div id=c></div><div id=d></div><div id=e></div><div id=f></div></div>");
        check(p, "r", 0); check(p, "a", 1); check(p, "b", 0); check(p, "g", 0);
        check(p, "c", 1); check(p, "d", 0); check(p, "e", 0); check(p, "f", 0);
    }
    {   // the style copy and the frozen read agree on the registry decisions
        style_property_registry_init();
        const auto* registry = style_property_registry_get_global();
        expect(registry->by_name.count("text-overflow") == 1, "registered property");
        expect(!registry->by_name.at("text-overflow")->inherited, "text-overflow does not inherit");
        expect(style_dependency_index("text-overflow") < style_dependency_catalog.size(), "catalog row text-overflow");
    }
    {   // diff: a change of the value is a layout+paint+hit-test sidecar change (mask 7), classification not inherited
        expect(StyleSidecarPolicy<StyleSidecar::text_overflow>::impact == 7 && !StyleSidecarPolicy<StyleSidecar::text_overflow>::inherited,
               "text_overflow policy");
    }
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("PASS text overflow parse");
    return 0;
}
