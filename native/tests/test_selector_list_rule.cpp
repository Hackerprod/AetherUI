// SEL-02: style-rule preludes follow Chrome's non-forgiving selector list.
// Every expectation below is a Chrome 159 measurement (headless, author stylesheet):
// "invalid" = sheet.cssRules.length 0 (the whole rule is dropped, `.a` does not apply);
// "valid" = cssRules.length 1 and `.a` applies (an unsupported branch never matches but
// its siblings stay). Private compiler/parser test; all checks stay active under NDEBUG.
#include "style_runtime_types.h"
#include "style_property_registry_internal.h"
#include "h5_parser_profile.h"
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>

static style_property_registry_s registry;
style_property_registry_s* style_property_registry_get_global() { return &registry; }
namespace {
int checks = 0, failures = 0;
void require(bool ok, const std::string& label) {
    ++checks;
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s\n", label.c_str()); }
}

// Number of rules published for `<prelude>{width:1px}`.
size_t published(const std::string& prelude) {
    std::vector<compiled_rule_s> rules;
    int32_t next = 100;
    require(style_source_compile((prelude + "{width:1px}").c_str(), 701, 1, rules, next, nullptr, nullptr) == AETHER_OK,
            "compile status " + prelude);
    require(static_cast<size_t>(next - 100) == rules.size(), "rule id counter " + prelude);
    return rules.size();
}
bool prelude_valid(const std::string& prelude, size_t* kept = nullptr) {
    std::vector<compiled_selector_s> out;
    bool discarded = false;
    const bool ok = selector_parse_rule_prelude(prelude.c_str(), out, &discarded);
    if (kept) *kept = out.size();
    require(ok || out.empty(), "invalid prelude publishes nothing " + prelude);
    return ok;
}

// Chrome: whole rule invalid.
void invalid(const std::string& prelude) {
    require(!prelude_valid(prelude), "invalid prelude " + prelude);
    require(published(prelude) == 0, "invalid prelude publishes 0 rules " + prelude);
}
// Chrome: rule valid, `.a` (the first branch) applies, the other branch(es) never match.
void valid_keeps_a(const std::string& prelude, size_t rules = 1) {
    size_t kept = 0;
    require(prelude_valid(prelude, &kept), "valid prelude " + prelude);
    require(kept == rules, "kept branches " + prelude);
    { const size_t got = published(prelude); if (got != rules) std::fprintf(stderr, "got %zu want %zu\n", got, rules); require(got == rules, "published rules " + prelude); }
}
}

int main() {
    registry.register_property("width",false,0,"0",
        [](const char* source,std::string& value) { value = source; return true; },
        [](aether_computed_style_t*,const std::string&) {});
    registry.seal();
    // --- Chrome-invalid anywhere in the list: whole rule dropped (was: `.a` survived) ---
    for (const char* bad : {
             "::-moz-placeholder", ":-ms-input-placeholder", "::-moz-selection", "::-ms-clear",
             "::-moz-range-thumb", "::-moz-focus-inner", ":-moz-focusring", ":-moz-any(.x)",
             ":unknown", "::unknown", "::-webkit-foo(x)", ":not(:unknown)", ":has(:unknown)",
             ":not(::before)", ":not(::placeholder)", ":has(::before)", ":has(::placeholder)",
             ":not(:focus-visible,:unknown)", ":matches(.x)", ":any(.x)",
             "::placeholder:hover", "::marker:hover", "::selection:not(.x)", "::first-line:hover",
             "::before::after", "::before.x", "::before .x", "::before[x]", "::before#i",
             "::before:hover", "::before:first-child", "::after:hover", "::before:not(.x)",
             "::-webkit-foo:first-child", "::-webkit-foo .x", "::file-selector-button:first-child",
             ":focus-visible::-moz-x",
             // names Chrome rejects (must NOT be added to the ignorable tables)
             ":heading", ":has-slotted", ":first", ":closed", ":local-link", ":blank", ":target-within",
             ":current(.x)", "::mark", "::cue-region", "::-moz-anything", ":-webkit-autofill-strong-password",
             // view transition groups need an argument
             "::view-transition-group", "::view-transition-image-pair", "::view-transition-old",
             "::view-transition-new"})
        invalid(std::string(".a,.b") + bad);
    for (const char* bad : {".a,", ",.a", ".a,,.b", ".a,.b[", ".a,.b)", ".a,[x=", ".a,.b:is("})
        require(!prelude_valid(bad), std::string("malformed list invalid ") + bad);
    invalid(".a,");
    invalid(",.a");
    invalid(".a,,.b");

    // --- Chrome-valid, engine-unsupported: branch dropped, `.a` kept ---
    for (const char* ok : {
             "::placeholder", "::selection", "::file-selector-button", "::marker", "::-webkit-details-marker",
             "::-webkit-foo", "::-WEBKIT-foo", "::-webkit-input-placeholder",
             "::-webkit-scrollbar-thumb:hover", "::-webkit-scrollbar:hover", "::-webkit-scrollbar:vertical:hover", "::-webkit-foo:hover:active",
             "::file-selector-button:hover", "::first-line", ":first-line", "::backdrop", "::cue", "::cue(x)",
             "::part(x)", "::slotted(x)", "::highlight(x)", "::view-transition", "::view-transition-group(*)",
             "::view-transition-image-pair(x)", "::view-transition-old(x)", "::view-transition-new(x)",
             "::target-text", "::spelling-error", "::grammar-error", "::column", "::scroll-button(up)",
             ":focus-visible", ":placeholder-shown", ":nth-last-child(1)", ":nth-of-type(1)",
             ":nth-last-of-type(1)", ":last-of-type", ":only-of-type", ":nth-child(2 of .x)",
             ":has(> .x)", ":has(+ .x)", ":has(~ .x)", ":link", ":visited", ":any-link", ":target",
             ":required", ":default", ":indeterminate", ":lang(en)", ":dir(rtl)", ":host", ":host(.x)",
             ":scope", ":-webkit-autofill", ":-webkit-any(.x)", ":-webkit-drag", ":volume-locked",
             ":xr-overlay", ":target-current", ":active-view-transition", ":-webkit-full-screen-ancestor",
             ":-webkit-full-page-media", ":current", ":fullscreen", ":modal", ":popover-open",
             ":hover::-webkit-foo",
             // SEL-02 C1: ignorable constructs inside :not()/:has() make the BRANCH ignorable
             ":not(:focus-visible)", ":not(:nth-last-child(1))", ":not(:has(> .x))", ":not(:link)",
             ":not(:placeholder-shown)", ":has(:focus-visible)", ":has(:link)",
             ":not(.x,:focus-visible)", ":not(:-webkit-autofill)", ":focus:not(:focus-visible)"})
        valid_keeps_a(std::string(".a,.b") + ok);
    // SCROLL-GUTTER: ::-webkit-scrollbar (exactly that name) is a real pseudo-element kind now (it was Chrome-valid but dropped
    // before); the qualified :vertical / :horizontal forms are kept too (Blink applies them when a plain rule matches),
    // every other pseudo-class after it, and every other ::-webkit-scrollbar-* part, keep the old ignorable behaviour.
    // Changed assertion: "::-webkit-scrollbar" and "::-webkit-scrollbar:horizontal" left the ignorable list above.
    valid_keeps_a(".a,.b::-webkit-scrollbar", 2);
    valid_keeps_a(".a,*::-webkit-scrollbar", 2);
    valid_keeps_a(".a,div.pane::-webkit-scrollbar", 2);
    valid_keeps_a(".a,.b::-webkit-scrollbar:vertical", 2);
    valid_keeps_a(".a,.b::-webkit-scrollbar:horizontal", 2);
    valid_keeps_a(".a::-webkit-scrollbar:horizontal,.b::-webkit-scrollbar", 2);
    valid_keeps_a(".a,.b::-webkit-scrollbar-thumb");
    valid_keeps_a(".a,.b::-webkit-scrollbar-track");
    valid_keeps_a(".a,.b::-webkit-scrollbar-corner:hover");
    valid_keeps_a(".a,.b:is(::-webkit-scrollbar)", 2); // :is() recovers locally to an empty list
    invalid(".a,.b::-webkit-scrollbar::before");
    invalid(".a,.b::-webkit-scrollbar .x");
    {
        std::vector<compiled_selector_s> out;
        require(selector_parse_rule_prelude(".a::-webkit-scrollbar,.b::-webkit-scrollbar:vertical,.c::-webkit-scrollbar:horizontal", out), "scrollbar list parses");
        require(out.size() == 3, "three scrollbar branches kept");
        require(out[0].pseudo_element == aether_pseudo_element_t::webkit_scrollbar && out[0].pseudo_qualifier == 0, "plain");
        require(out[1].pseudo_element == aether_pseudo_element_t::webkit_scrollbar && out[1].pseudo_qualifier == 1, ":vertical");
        require(out[2].pseudo_element == aether_pseudo_element_t::webkit_scrollbar && out[2].pseudo_qualifier == 2, ":horizontal");
        // specificity: the pseudo-element counts as a type, the qualifier as a pseudo-class (Blink: (0,1,1) for :vertical)
        require(out[0].specificity.class_count == 1 && out[0].specificity.type_count == 1, "plain specificity (0,1,1) with .a");
        require(out[1].specificity.class_count == 2 && out[1].specificity.type_count == 1, ":vertical specificity (0,2,1) with .b");
    }
    // Legacy single-colon :before/:after are real (supported) pseudo-elements, not ignorable.
    valid_keeps_a(".a,.b:before", 2);
    valid_keeps_a(".a,.b:after", 2);

    // --- unchanged forgiving nesting ---
    valid_keeps_a(":is(.a,.b:unknown)");
    valid_keeps_a(":is(.a,.b::-moz-x)");
    valid_keeps_a(":where(.a,.b:unknown)");
    valid_keeps_a(".a,.b:is(:unknown)", 2);
    valid_keeps_a(".a,.b:is(::placeholder)", 2);
    valid_keeps_a(".a,.b:where(::placeholder)", 2);
    valid_keeps_a(":is(.a,:focus-visible)");
    valid_keeps_a(".a,.b:not(:is(:focus-visible))", 2); // :is recovers locally to an empty list

    // --- counts of mixed lists ---
    valid_keeps_a(".a,.b::placeholder,.c", 2);
    valid_keeps_a(".a,.b::-webkit-scrollbar-thumb:hover,.c,.d:focus-visible", 2);
    require(published("input::placeholder,textarea::placeholder") == 0, "all-ignorable list publishes nothing");
    require(prelude_valid("input::placeholder,textarea::placeholder"), "all-ignorable list is valid");
    // Tailwind v4 preflight prelude, siblings survive.
    valid_keeps_a("*,::after,::before,::backdrop,::file-selector-button", 3);
    valid_keeps_a("*,::before,::after", 3);
    valid_keeps_a(".x:before,.y:after", 2);
    require(!prelude_valid(".b:focus-visible::-moz-x,.a"), "focus-visible then moz element invalid");

    // legacy elements generate the same pseudo-element selectors as the double-colon form
    {
        std::vector<compiled_selector_s> out;
        require(selector_parse_rule_prelude(".x:before,.y:after,.z::before", out), "legacy list parses");
        require(out.size() == 3 && out[0].pseudo_element == aether_pseudo_element_t::before &&
                out[1].pseudo_element == aether_pseudo_element_t::after &&
                out[2].pseudo_element == aether_pseudo_element_t::before, "legacy pseudo-element kinds");
        require(out[0].specificity.compare_to(out[2].specificity) == 0, "legacy specificity equals double colon");
    }

    // --- API contracts: the flag cannot leak out of the rule-prelude API ---
    {
        compiled_selector_s one;
        require(!selector_parse(".a::placeholder", one), "selector_parse stays strict for ::placeholder");
        require(!selector_parse(".a:focus-visible", one), "selector_parse stays strict for :focus-visible");
        std::vector<compiled_selector_s> out;
        bool discarded = false;
        require(selector_parse_list(".a,.b::-moz-x", out, &discarded) && out.size() == 1 && discarded,
                "selector_parse_list keeps its forgiving contract");
        out.clear();
        require(selector_parse_list(".a,.b::placeholder", out, &discarded) && out.size() == 1 && discarded,
                "forgiving list still drops ::placeholder branch");
        out.clear();
        require(!selector_parse_list_strict_profile(".a:focus-visible", out), "strict profile unchanged");
        require(!selector_parse_list_strict_profile(".a::placeholder", out), "strict profile unchanged (element)");
    }

    // --- case insensitivity of names ---
    valid_keeps_a(".a,.b::PLACEHOLDER");
    valid_keeps_a(".a,.b:FOCUS-VISIBLE");
    invalid(".a,.b::-MOZ-placeholder");

    std::printf("selector-list-rule: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
