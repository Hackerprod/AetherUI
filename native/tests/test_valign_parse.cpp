// V1a: vertical-align parsing, cascade (inherit / initial / unset), non-inheritance, UA sub/sup rows and the style-copy
// contract. The property lives only in the valign_style measure sidecar (the flat ABI struct is untouched); this test reads
// the frozen sidecar of the computed style handle. Unsupported grammar is dropped by the cascade and never fails the copy.
#include <aether/aether.h>
#include <aether/aether_contextual_style.h>
#include <aether/aether_contextual_layout.h>
#include "../src/css/computed_style_handle.h"
#include "../src/css/frozen_style.h"
#include "../src/style_runtime/style_diff.h"
#include "../src/style_runtime/style_property_registry_internal.h"
#include <cmath>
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
    explicit page(const std::string& css, const std::string& html, float dpi = 1, bool ua = false) {
        REQUIRE(aether_doc_create(&doc) == AETHER_OK);
        REQUIRE(aether_doc_parse_html(doc, ("<!doctype html><html><body>" + html + "</body></html>").c_str()) == AETHER_OK);
        aether_style_runtime_options_t options{};
        aether_style_environment_t environment{800, 600, dpi, 16, 0, 0, 0};
        REQUIRE(aether_style_runtime_create(&options, &environment, nullptr, nullptr, &runtime) == AETHER_OK);
        int64_t sheet;
        if (ua) REQUIRE(aether_style_runtime_add_stylesheet(runtime, aether_style_runtime_defaults_css(), 0, "ua", &sheet, nullptr) == AETHER_OK);
        REQUIRE(aether_style_runtime_add_stylesheet(runtime, css.c_str(), 0, "v1a", &sheet, nullptr) == AETHER_OK);
        aether_style_update_t* updates{};
        const int count = aether_style_runtime_resolve_subtree(runtime, aether_doc_get_document_element(doc), &updates);
        REQUIRE(count >= 0); aether_style_updates_free(updates, count);
        aether_style_revision_t revision{};
        REQUIRE(aether_style_runtime_retain_revision(runtime, &revision) == AETHER_OK);
        REQUIRE(aether_style_revision_create_map(revision, &map) == AETHER_OK);
        aether_style_revision_destroy(revision);
    }
    ~page() { aether_style_map_destroy(map); aether_style_runtime_destroy(runtime); aether_doc_destroy(doc); }
    valign_style_s get(const char* id) {
        auto node = aether_doc_get_element_by_id(doc, id);
        REQUIRE(node);
        auto handle = aether_style_map_get(map, node);
        REQUIRE(handle);
        const valign_style_s out = handle->measures ? handle->measures->scalars().valign_style : valign_style_s{};
        aether_computed_style_t flat{};   // the flat copy never fails for a sidecar-only value
        expect(aether_computed_style_copy(handle, &flat) == AETHER_OK, std::string("#") + id + ": aether_computed_style_copy");
        aether_computed_style_handle_destroy(handle);
        return out;
    }
};
void check(page& p, const char* id, int kind, float value = 0.f) {
    const auto got = p.get(id);
    expect(got.kind == kind && std::fabs(got.value - value) < 1e-5f,
        std::string("#") + id + ": got kind " + std::to_string(got.kind) + " value " + std::to_string(got.value) +
        " (want " + std::to_string(kind) + " " + std::to_string(value) + ")");
}
} // namespace

int main() {
    {   // keywords (any case) and the initial value
        page p(R"CSS(
#a{vertical-align:baseline} #b{vertical-align:SUB} #c{vertical-align:super} #d{vertical-align:text-top}
#e{vertical-align:text-bottom} #f{vertical-align:Middle} #g{vertical-align:top} #h{vertical-align:bottom}
#i{vertical-align:  middle  }
)CSS", "<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div><div id=f></div><div id=g></div>"
           "<div id=h></div><div id=i></div><div id=j></div>");
        check(p, "a", VALIGN_BASELINE); check(p, "b", VALIGN_SUB); check(p, "c", VALIGN_SUPER); check(p, "d", VALIGN_TEXT_TOP);
        check(p, "e", VALIGN_TEXT_BOTTOM); check(p, "f", VALIGN_MIDDLE); check(p, "g", VALIGN_TOP); check(p, "h", VALIGN_BOTTOM);
        check(p, "i", VALIGN_MIDDLE); check(p, "j", VALIGN_BASELINE);
        expect(p.get("j").initial(), "the initial value is baseline");
        expect(p.get("b").active() && p.get("c").active() && p.get("d").active() && p.get("e").active() && p.get("f").active(),
               "sub/super/text-top/text-bottom/middle are active");
        expect(!p.get("a").active() && !p.get("g").active() && !p.get("h").active(), "baseline/top/bottom are not active in V1a");
    }
    {   // lengths (px/em/rem), percentages (stored in percent units; layout takes the element's own line-height), calc() without a percentage
        page p(R"CSS(
html{font-size:20px}
#a{vertical-align:10px} #b{vertical-align:-5px} #c{vertical-align:2em;font-size:20px} #d{vertical-align:.5rem}
#e{vertical-align:50%} #f{vertical-align:-30%} #g{vertical-align:0} #h{vertical-align:calc(2px + 3px)}
#i{vertical-align:-.125em;font-size:20px} #j{vertical-align:0px} #k{vertical-align:0%} #l{vertical-align:200%}
#m{vertical-align:1em;font-size:10px} #n{font-size:10px;vertical-align:1em}
)CSS", "<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div><div id=f></div><div id=g></div>"
           "<div id=h></div><div id=i></div><div id=j></div><div id=k></div><div id=l></div><div id=m></div><div id=n></div>");
        check(p, "a", VALIGN_LENGTH, 10); check(p, "b", VALIGN_LENGTH, -5); check(p, "c", VALIGN_LENGTH, 40);
        check(p, "d", VALIGN_LENGTH, 10); check(p, "e", VALIGN_PERCENT, 50.f); check(p, "f", VALIGN_PERCENT, -30.f);
        check(p, "g", VALIGN_LENGTH, 0); check(p, "h", VALIGN_LENGTH, 5); check(p, "i", VALIGN_LENGTH, -2.5f);
        check(p, "j", VALIGN_LENGTH, 0); check(p, "k", VALIGN_PERCENT, 0); check(p, "l", VALIGN_PERCENT, 200.f);
        check(p, "m", VALIGN_LENGTH, 10); check(p, "n", VALIGN_LENGTH, 10);   // em = the element's own final font-size
        expect(!p.get("g").active() && !p.get("j").active() && !p.get("k").active(), "a zero length / percentage is baseline");
        expect(p.get("a").active() && p.get("e").active(), "a non-zero length / percentage is active");
    }
    {   // dpi scale applies to px lengths (DPI-01), not to percentages
        page p("#a{vertical-align:10px} #b{vertical-align:50%}", "<div id=a></div><div id=b></div>", 2);
        check(p, "a", VALIGN_LENGTH, 20); check(p, "b", VALIGN_PERCENT, 50.f);
    }
    {   // dropped declarations: the previous cascade value stays (LAY-01 rule), the style copy never fails
        page p(R"CSS(
#a{vertical-align:super;vertical-align:calc(50% + 2px)} #b{vertical-align:super;vertical-align:baseline-middle}
#c{vertical-align:super;vertical-align:center} #d{vertical-align:super;vertical-align:10}
#e{vertical-align:super;vertical-align:} #f{vertical-align:super;vertical-align:top bottom}
#g{vertical-align:super;vertical-align:first} #h{vertical-align:super;vertical-align:1px 2px}
#i{vertical-align:super;vertical-align:foo} #j{vertical-align:super;vertical-align:auto}
)CSS", "<div id=a></div><div id=b></div><div id=c></div><div id=d></div><div id=e></div><div id=f></div><div id=g></div>"
           "<div id=h></div><div id=i></div><div id=j></div>");
        for (const char* id : {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j"}) check(p, id, VALIGN_SUPER);
    }
    {   // inherit / initial / unset; the property is NOT inherited
        page p(R"CSS(
#p{vertical-align:super} #c1{} #c2{vertical-align:inherit} #c3{vertical-align:initial} #c4{vertical-align:unset}
#q{vertical-align:12px} #q1{vertical-align:inherit}
#r{vertical-align:40%} #r1{vertical-align:inherit}
)CSS", "<div id=p><div id=c1><div id=g1></div></div><div id=c2></div><div id=c3></div><div id=c4></div></div>"
           "<div id=q><div id=q1></div></div><div id=r><div id=r1></div></div>");
        check(p, "p", VALIGN_SUPER); check(p, "c1", VALIGN_BASELINE); check(p, "g1", VALIGN_BASELINE);
        check(p, "c2", VALIGN_SUPER); check(p, "c3", VALIGN_BASELINE); check(p, "c4", VALIGN_BASELINE);
        check(p, "q1", VALIGN_LENGTH, 12); check(p, "r1", VALIGN_PERCENT, 40.f);   // inherit takes the parent's computed value
    }
    {   // UA rules (Blink html.css:1773-1780); an author rule wins; other elements stay baseline
        page p("#o{vertical-align:middle}", "<p>H<sub id=a>2</sub>O E=mc<sup id=b>2</sup><sub id=o>x</sub><i id=c>i</i><small id=d>s</small></p>", 1, true);
        check(p, "a", VALIGN_SUB); check(p, "b", VALIGN_SUPER); check(p, "o", VALIGN_MIDDLE);
        check(p, "c", VALIGN_BASELINE); check(p, "d", VALIGN_BASELINE);
    }
    {   // the style diff sees a change (sidecar inventory row `valign_style`)
        page a("#x{vertical-align:middle}", "<div id=x></div>");
        page b("#x{vertical-align:2px}", "<div id=x></div>");
        page c("#x{vertical-align:2px}", "<div id=x></div>");
        expect(a.get("x") != b.get("x") && b.get("x") == c.get("x"), "valign_style differs between the styles");
    }
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("PASS vertical-align: keywords, lengths, percentages, calc, dpi, dropped values, css-wide keywords, non-inheritance, UA sub/sup, style copy");
    return 0;
}
