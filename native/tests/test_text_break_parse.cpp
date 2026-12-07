// P0-06: overflow-wrap / word-wrap / word-break parsing, cascade, inheritance and the style-copy / diff contracts.
// Values live only in the measure sidecar (the flat ABI struct is untouched): this test reads the frozen sidecar of
// the computed style handle. Unsupported values are dropped by the cascade; nothing may fail the style copy.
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

struct values { int32_t word_break, overflow_wrap; };
struct page {
    aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t map{};
    explicit page(const std::string& css, const std::string& html) {
        REQUIRE(aether_doc_create(&doc) == AETHER_OK);
        REQUIRE(aether_doc_parse_html(doc, ("<!doctype html><html><body>" + html + "</body></html>").c_str()) == AETHER_OK);
        aether_style_runtime_options_t options{};
        aether_style_environment_t environment{800, 600, 1, 16, 0, 0, 0};
        REQUIRE(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) == AETHER_OK);
        int64_t sheet;
        REQUIRE(aether_style_runtime_add_stylesheet(runtime, css.c_str(), 0, "p006", &sheet, nullptr) == AETHER_OK);
        aether_style_update_t* updates{};
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        REQUIRE(count >= 0); aether_style_updates_free(updates, count);
        aether_style_revision_t revision{};
        REQUIRE(aether_style_runtime_retain_revision(runtime, &revision) == AETHER_OK);
        REQUIRE(aether_style_revision_create_map(revision, &map) == AETHER_OK);
        aether_style_revision_destroy(revision);
    }
    ~page() { aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc); }
    values get(const char* id, bool check_copy = true) {
        auto node = aether_doc_get_element_by_id(doc, id);
        REQUIRE(node);
        auto handle = aether_style_map_get(map, node);
        REQUIRE(handle);
        values out{0, 0};
        if (handle->measures) { out.word_break = handle->measures->scalars().word_break; out.overflow_wrap = handle->measures->scalars().overflow_wrap; }
        if (check_copy) {   // the flat copy never fails for a sidecar-only value, whatever the combination
            aether_computed_style_t flat{};
            expect(aether_computed_style_copy(handle, &flat) == AETHER_OK, std::string("#") + id + ": aether_computed_style_copy");
        }
        aether_computed_style_handle_destroy(handle);
        return out;
    }
};
void check(page& p, const char* id, int32_t word_break, int32_t overflow_wrap) {
    const auto v = p.get(id);
    expect(v.word_break == word_break && v.overflow_wrap == overflow_wrap,
           std::string("#") + id + ": word-break " + std::to_string(v.word_break) + " (want " + std::to_string(word_break) +
           "), overflow-wrap " + std::to_string(v.overflow_wrap) + " (want " + std::to_string(overflow_wrap) + ")");
}
} // namespace

int main() {
    {   // keywords (any case), invalid values dropped, previous cascade value stays
        page p(R"CSS(
#a{overflow-wrap:BREAK-WORD}  #b{overflow-wrap:Anywhere}
#c{word-break:break-all}      #d{word-break:KEEP-ALL}     #e{word-break:break-word}
#f{overflow-wrap:anywhere;overflow-wrap:foo}
#g{word-break:break-all;word-break:auto-phrase}
#h{word-break:break-all break-all}
#i{word-break:}
#j{overflow-wrap:break-word,anywhere}
#k{overflow-wrap:normal;word-break:normal}
#l{overflow-wrap:break-word;word-break:break-all}
)CSS", "<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div><div id=f></div><div id=g></div><div id=h></div><div id=i></div><div id=j></div><div id=k></div><div id=l></div>");
        check(p, "a", 0, 1); check(p, "b", 0, 2);
        check(p, "c", 1, 0); check(p, "d", 2, 0); check(p, "e", 3, 0);
        check(p, "f", 0, 2); check(p, "g", 1, 0); check(p, "h", 0, 0); check(p, "i", 0, 0); check(p, "j", 0, 0);
        check(p, "k", 0, 0); check(p, "l", 1, 1);
    }
    {   // word-wrap is the exact alias of overflow-wrap: both directions, later declaration wins, same dropping rules
        page p(R"CSS(
#a{word-wrap:break-word}
#b{word-wrap:break-word;overflow-wrap:normal}
#c{overflow-wrap:normal;word-wrap:anywhere}
#d{overflow-wrap:anywhere;word-wrap:foo}
#e{word-wrap:anywhere;word-wrap:}
#f{word-wrap:BREAK-WORD}
)CSS", "<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div><div id=f></div>");
        check(p, "a", 0, 1); check(p, "b", 0, 0); check(p, "c", 0, 2); check(p, "d", 0, 2); check(p, "e", 0, 2); check(p, "f", 0, 1);
    }
    {   // !important, inline style="", and the css-wide keywords (also through the word-wrap alias)
        page p(R"CSS(
#a{overflow-wrap:break-word !important} #a{overflow-wrap:normal}
#b{word-break:keep-all}
.set{word-break:break-all;overflow-wrap:anywhere}
#c{word-break:initial} #d{word-break:inherit;overflow-wrap:initial} #e{word-break:unset;overflow-wrap:unset}
#f{word-wrap:initial} #g{word-wrap:inherit} #h{word-wrap:unset} #i{word-wrap:revert-layer}
)CSS", "<div id=a></div><div id=b style='word-break:break-all;overflow-wrap:anywhere'></div>"
            "<div class=set><div id=c></div><div id=d></div><div id=e></div><div id=f></div><div id=g></div><div id=h></div><div id=i></div></div>");
        check(p, "a", 0, 1);
        check(p, "b", 1, 2);   // inline style wins over the sheet
        check(p, "c", 0, 2); check(p, "d", 1, 0); check(p, "e", 1, 2);
        check(p, "f", 1, 0); check(p, "g", 1, 2); check(p, "h", 1, 2);
    }
    {   // inheritance through levels, nothing to inherit at the root
        page p(R"CSS(
#a{word-break:break-all;overflow-wrap:break-word} #c{overflow-wrap:anywhere}
)CSS", "<div id=r></div><div id=a><div id=b><div id=c><div id=d></div></div></div></div>");
        check(p, "r", 0, 0); check(p, "a", 1, 1); check(p, "b", 1, 1); check(p, "c", 1, 2); check(p, "d", 1, 2);
    }
    {   // the style copy and the frozen read agree whatever the combination (every value pair)
        std::string css, html;
        int index = 0;
        for (const char* wb : {"normal", "break-all", "keep-all", "break-word"})
            for (const char* ow : {"normal", "break-word", "anywhere"}) {
                css += "#n" + std::to_string(index) + "{word-break:" + wb + ";overflow-wrap:" + ow + "}";
                html += "<div id=n" + std::to_string(index) + "></div>";
                ++index;
            }
        page p(css, html);
        index = 0;
        for (int wb = 0; wb < 4; ++wb)
            for (int ow = 0; ow < 3; ++ow) check(p, ("n" + std::to_string(index++)).c_str(), wb, ow);
    }
    {   // registry decisions (validation C2): two catalog rows, word-wrap is a shorthand and has no row
        style_property_registry_init();
        const auto* registry = style_property_registry_get_global();
        expect(style_dependency_index("overflow-wrap") < style_dependency_catalog.size(), "catalog row overflow-wrap");
        expect(style_dependency_index("word-break") < style_dependency_catalog.size(), "catalog row word-break");
        expect(style_dependency_index("word-wrap") == style_dependency_catalog.size(), "no catalog row for the word-wrap alias");
        expect(registry->by_name.count("overflow-wrap") == 1 && registry->by_name.count("word-break") == 1, "registered properties");
        expect(registry->by_name.count("word-wrap") == 0 && registry->shorthands.count("word-wrap") == 1, "word-wrap is a shorthand alias");
        const auto& def = *registry->by_name.at("overflow-wrap");
        expect(def.inherited, "overflow-wrap inherits");
        expect(registry->by_name.at("word-break")->inherited, "word-break inherits");
    }
    {   // diff: a change of either value is a layout-impact sidecar change (mask 81), classification inherited
        expect(StyleSidecarPolicy<StyleSidecar::word_break>::impact == 81 && StyleSidecarPolicy<StyleSidecar::word_break>::inherited, "word_break policy");
        expect(StyleSidecarPolicy<StyleSidecar::overflow_wrap>::impact == 81 && StyleSidecarPolicy<StyleSidecar::overflow_wrap>::inherited, "overflow_wrap policy");
    }
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("PASS text break parse");
    return 0;
}
