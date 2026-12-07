// P0-06: min-content / shrink-to-fit sizing with overflow-wrap, word-wrap and word-break. Numbers measured in
// headless Chrome 159 (synthetic font, A=6 B=5 C=4 space=3): container 40px, text A x10 = 60px. Only `anywhere`,
// `word-break:break-all` and `word-break:break-word` lower the min-content size to the widest cluster;
// `overflow-wrap:break-word` never does (it only breaks when the word does not fit). Every row runs on the
// alphanumeric path (source-unit resolver) and on a legacy twin (a trailing punctuation word, 5 px wide, appended).
#include "text_break_test_support.h"

using namespace tbt;

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }
static void check(float actual, float expected, const std::string& what, float tol = .1f) {
    expect(near(actual, expected, tol), what + ": " + std::to_string(actual) + " != " + std::to_string(expected));
}
static std::string A(int n) { return rep("A", n); }

static const char* kPolicies[] = {"", "overflow-wrap:break-word", "overflow-wrap:anywhere", "word-break:break-all",
                                  "word-break:break-word", "word-wrap:break-word", "word-break:keep-all"};
// min-content breaks (anywhere / break-all / word-break:break-word)
static bool reduces(const std::string& policy) {
    return policy == "overflow-wrap:anywhere" || policy == "word-break:break-all" || policy == "word-break:break-word";
}

struct variant { const char* name; std::string tail; };   // tail: appended to the text (legacy path)
static const variant kVariants[] = {{"source", ""}, {"legacy", " ."}};

static void inline_layouts() {
    for (const auto& v : kVariants) {
        const float tail_width = v.tail.empty() ? 0.f : 8.f;   // space + '.'
        for (const char* p : kPolicies) {
            const std::string policy = p, who = std::string(v.name) + "/" + (p[0] ? p : "normal") + ": ";
            const bool breaks = reduces(policy);
            const std::string text = A(10) + v.tail;
            const float full = 60.f + tail_width;
            {   // width:min-content, text-align start
                fixture f("#p{width:min-content;" + policy + "}", "<div id=p>" + text + "</div>");
                expect(f.status == AETHER_OK, who + "min-content status");
                const auto r = f.rect("p");
                if (v.tail.empty()) {
                    check(r.width, breaks ? 6.f : 60.f, who + "width:min-content");
                    check(r.height, breaks ? 120.f : 12.f, who + "width:min-content height");
                } else {   // the widest word is `A`x10 (60) or the 5px dot; with a breaking policy the widest cluster is A (6)
                    check(r.width, breaks ? 6.f : 60.f, who + "width:min-content");
                    check(r.height, breaks ? 132.f : 24.f, who + "width:min-content height");
                }
            }
            {   // shrink-to-fit inline-block in a 40px parent
                fixture f("#c{width:40px}#p{display:inline-block;" + policy + "}", "<div id=c><div id=p>" + A(10) + v.tail + "</div></div>");
                expect(f.status == AETHER_OK, who + "inline-block status");
                const auto r = f.rect("p");
                check(r.width, breaks ? 40.f : 60.f, who + "inline-block width");
                if (v.tail.empty()) check(r.height, breaks ? 24.f : 12.f, who + "inline-block height");
            }
            {   // width:fit-content
                fixture f("#c{width:40px}#p{width:fit-content;" + policy + "}", "<div id=c><div id=p>" + A(10) + v.tail + "</div></div>");
                expect(f.status == AETHER_OK, who + "fit-content status");
                const auto r = f.rect("p");
                check(r.width, breaks ? 40.f : 60.f, who + "fit-content width");
                if (v.tail.empty()) check(r.height, breaks ? 24.f : 12.f, who + "fit-content height");
            }
            (void)full;
        }
    }
}

static void flex_layouts() {
    for (const auto& v : kVariants) {
        for (const char* p : kPolicies) {
            const std::string policy = p, who = std::string(v.name) + "/" + (p[0] ? p : "normal") + ": ";
            const bool breaks = reduces(policy);
            const std::string text = A(10) + v.tail;
            if (v.tail.empty()) {
                {   // flex row 40px: item (min-width:auto) + 5x5 sibling; the item overflows unless its min-content breaks
                    fixture f("#p{display:flex;width:40px;" + policy + "}#a{display:block}#s{width:5px;height:5px}",
                              "<div id=p><div id=a>" + text + "</div><div id=s></div></div>");
                    expect(f.status == AETHER_OK, who + "flex status");
                    const auto a = f.rect("a"), s = f.rect("s"), c = f.rect("p");
                    check(a.width, breaks ? 36.92f : 60.f, who + "flex item width");
                    check(s.x - c.x, breaks ? 36.92f : 60.f, who + "flex sibling x");
                    check(s.width, breaks ? 3.08f : 0.f, who + "flex sibling width");
                    check(c.height, breaks ? 24.f : 12.f, who + "flex container height");
                }
                {   // min-width:0 + break-word: the flex item shrinks and breaks (every breaking policy)
                    fixture f("#p{display:flex;width:40px;" + policy + "}#a{display:block;min-width:0}#s{width:5px;height:5px}",
                              "<div id=p><div id=a>" + text + "</div><div id=s></div></div>");
                    const auto a = f.rect("a"), c = f.rect("p");
                    const bool shrinks = breaks || policy == "overflow-wrap:break-word" || policy == "word-wrap:break-word";
                    check(a.width, 36.92f, who + "min-width:0 item width");   // always shrinks; only the text height differs
                    check(c.height, shrinks ? 24.f : 12.f, who + "min-width:0 container height");
                }
                // Known gap, NOT part of P0-06 and not asserted: a column flex item with align-items:flex-start is
                // sized to its max-content width and never clamped to the container (plain words too: `AA BB CC DD`
                // in a 40px column gives 49, Chrome 40). Chrome gives 40 x 24 here for the breaking policies.
                {   // anonymous flex item (a bare text run in a flex container) inherits the policy
                    fixture f("#p{display:flex;width:40px;" + policy + "}", "<div id=p>" + text + "<div id=s style='width:5px;height:5px'></div></div>");
                    const auto c = f.rect("p");
                    check(c.height, breaks ? 24.f : 12.f, who + "anonymous flex item container height");
                }
            } else {
                // legacy twin: the same flex row, the item text `A10 .` (min-content = widest word)
                fixture f("#p{display:flex;width:40px;" + policy + "}#a{display:block}#s{width:5px;height:5px}",
                          "<div id=p><div id=a>" + text + "</div><div id=s></div></div>");
                expect(f.status == AETHER_OK, who + "flex status");
                const auto a = f.rect("a");
                // normal / break-word / keep-all: the item keeps min-content 60 (A10) and overflows; breaking policies shrink
                // the extra word enlarges the flex base size (68): shrink = 68/73 of the 33px overflow -> 37.26
                check(a.width, breaks ? 37.26f : 60.f, who + "legacy flex item width", .2f);
            }
        }
    }
}

static void grid_table_and_preserved() {
    for (const auto& v : kVariants) {
        const bool plain = v.tail.empty();
        for (const char* p : kPolicies) {
            const std::string policy = p, who = std::string(v.name) + "/" + (p[0] ? p : "normal") + ": ";
            const bool breaks = reduces(policy);
            if (plain) {
                {   // grid 1fr 1fr in 100px: the first track blows out unless min-content breaks
                    fixture f("#p{display:grid;grid-template-columns:1fr 1fr;width:100px;" + policy + "}",
                              "<div id=p><div id=a>" + A(10) + "</div><div id=b>B</div></div>");
                    expect(f.status == AETHER_OK, who + "grid status");
                    const auto a = f.rect("a"), b = f.rect("b"), c = f.rect("p");
                    check(a.width, breaks ? 50.f : 60.f, who + "grid col 1");
                    check(b.width, breaks ? 50.f : 40.f, who + "grid col 2");
                    check(c.height, breaks ? 24.f : 12.f, who + "grid height");
                }
                {   // table width:40px, auto layout
                    fixture f("#t{display:table;width:40px;" + policy + "}#r{display:table-row}#d{display:table-cell}",
                              "<div id=t><div id=r><div id=d>" + A(10) + "</div></div></div>");
                    expect(f.status == AETHER_OK, who + "table status");
                    const auto t = f.rect("t");
                    // The engine's table layout does not floor a table at its min-content (Chrome: 60 for the
                    // non-breaking policies; P1-10 table phase 2 territory), so only the breaking policies,
                    // where the cell really wraps inside 40px, are asserted. Table layout is untouched by P0-06.
                    if (breaks) {
                        check(t.width, 40.f, who + "table width");
                        check(t.height, 24.f, who + "table height");
                    }
                }
                {   // `AA BBBBBB CCCCCCCCCC` as min-content: the widest word, or the widest cluster
                    fixture f("#p{width:min-content;" + policy + "}", "<div id=p>AA BBBBBB CCCCCCCCCC</div>");
                    const auto r = f.rect("p");
                    check(r.width, breaks ? 6.f : 40.f, who + "words min-content width");
                    check(r.height, breaks ? 216.f : 36.f, who + "words min-content height");
                }
                {   // max-content is unaffected: `AA BBBBBB CC` in fit-content/200px
                    fixture f("#c{width:200px}#p{width:fit-content;" + policy + "}", "<div id=c><div id=p>AA BBBBBB CC</div></div>");
                    check(f.rect("p").width, 56.f, who + "max-content unaffected");
                }
                {   // nowrap: no opportunities at all
                    fixture f("#p{width:min-content;white-space:nowrap;" + policy + "}", "<div id=p>AA BBB</div>");
                    check(f.rect("p").width, 30.f, who + "nowrap min-content");
                }
                {   // pre-wrap: break-word does not reduce, anywhere does (flex row 40px, min-width:auto)
                    fixture f("#p{display:flex;width:40px;white-space:pre-wrap;" + policy + "}#a{display:block}#s{width:5px;height:5px}",
                              "<div id=p><div id=a>" + A(10) + "</div><div id=s></div></div>");
                    check(f.rect("a").width, breaks ? 36.92f : 60.f, who + "pre-wrap flex item width");
                }
                {   // position:absolute, auto width in a 200px parent: max-content (the policy never matters)
                    fixture f("#c{position:relative;width:200px;height:50px}#p{position:absolute;" + policy + "}",
                              "<div id=c><div id=p>AAAA BBBBBB</div></div>");
                    check(f.rect("p").width, 24.f + 3.f + 30.f, who + "absolute max-content");
                }
                {   // inheritance: the policy on the parent, the child shrink-to-fit inline-block with width:50px
                    fixture f("#c{" + policy + "}#p{display:inline-block;width:50px}", "<div id=c><div id=p>" + A(10) + "</div></div>");
                    check(f.rect("p").height, (breaks || policy == "overflow-wrap:break-word" || policy == "word-wrap:break-word") ? 24.f : 12.f, who + "inherited by an inline-block");
                }
            } else {
                // legacy twin of min-content: widest word is A10 (60) unless the policy breaks it (then the widest cluster 6,
                // the dot being 5)
                fixture f("#p{width:min-content;" + policy + "}", "<div id=p>" + A(10) + v.tail + "</div>");
                check(f.rect("p").width, breaks ? 6.f : 60.f, who + "legacy min-content");
                fixture g("#p{width:min-content;" + policy + "}", "<div id=p>AA BBBBBB CCCCCCCCCC .</div>");
                check(g.rect("p").width, breaks ? 6.f : 40.f, who + "legacy words min-content");
            }
        }
    }
}

int main() {
    inline_layouts();
    flex_layouts();
    grid_table_and_preserved();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("PASS text break intrinsic");
    return 0;
}
