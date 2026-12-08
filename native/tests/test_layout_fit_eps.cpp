// LAYOUT-FIT-EPS: soft-wrap fit decisions follow Chrome's LayoutUnit rule. Chrome (LayoutNG, headless 159, DPR 1)
// breaks a line when the text width ceiled to 1/64 px exceeds the available width floored to 1/64 px by MORE than one
// unit (1/64): a container (or a shrink-to-fit box, a flex chip, a button, a break-word run, a hyphen atom, ...)
// whose width is S - 1/64 still holds the text of width S, S - 3/128 wraps. Flex-wrap line breaking has NO such slack
// (wraps for any d < 0). Every expected number below was measured in Chrome with the synthetic font aethersyn-400.ttf
// (see work/LAYOUT-FIT-EPS/proposal.md section 3); the test host's advances equal the font's (A=6 B=5 C=4 space=3 at 10px).
#include "text_break_test_support.h"
#include "../src/layout/inline_line_resolver.h"
#include <cstring>
#include <limits>

using namespace tbt;

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }
static std::string num(double v) { char b[64]; std::snprintf(b, sizeof b, "%.9g", v); return b; }

// d in 1/128 px: -6 -4 -3 -2 -1 0 +1 +2 (and -1/256 as 'h')
static const int K[] = {-6, -4, -3, -2, -1, 0, 1, 2};
static const int N = 8;
struct fit_case { const char* text; const char* css; double S; const char* kind; };
// Chrome: 2 lines for d <= -3/128, 1 line from -2/128 (= -1/64) up.
static const int CHROME_LINES[N] = {2, 2, 2, 1, 1, 1, 1, 1};

static std::string width_px(double v) { char b[48]; std::snprintf(b, sizeof b, "%.8f", v); return b; }

static void pure_limit() {
    using aether_fit = float (*)(float);
    const aether_fit lim = &line_fit_limit;
    // grid, 1/64 slack, noise
    expect(std::fabs(lim(100.f) - 100.015625f) < 3e-4f, "limit(100) = 100 + 1/64: " + num(lim(100.f)));
    expect(lim(100.f) >= 100.015625f, "limit(100) never below 100 + 1/64");
    expect(std::fabs(lim(100.f - 1.f / 128.f) - 100.f + 1.f / 64.f - 1.f / 64.f) < 3e-4f + 1.f / 128.f, "limit(100 - 1/128) floors to the grid");
    expect(lim(99.9921875f) < 100.f + 1.f / 64.f, "limit(100 - 1/128) is below 100 + 1/64 (Chrome: floor(W) + 1/64 = 100)");
    expect(lim(99.9921875f) >= 100.f, "limit(100 - 1/128) >= 100");
    expect(lim(100.f + 1.f / 128.f) < 100.03125f, "limit(100 + 1/128) < 100 + 2/64");
    expect(std::isinf(lim(std::numeric_limits<float>::infinity())), "infinite stays infinite");
    expect(lim(0.f) > 0.f && lim(0.f) < 0.02f, "limit(0) = 1/64 + noise");
    // one float ulp below / above the width never matters
    for (float w : {27.25f, 41.6f, 99.99f, 375.f, 1234.5f}) {
        expect(w - std::nextafterf(w, 0.f) < lim(w) - w, "ulp noise absorbed at " + num(w));
        expect(lim(std::nextafterf(w, 0.f)) >= lim(w) - 2e-4f, "monotone at " + num(w));
    }
}

static int lines_of(const std::string& css, const std::string& body, const char* id) {
    fixture f(css, body);
    REQUIRE(f.status == AETHER_OK);
    return static_cast<int>(f.lines(id).size());
}

// Rows: container width = S + k/128, S = the Chrome width of the nowrap text (ceiled to 1/64).
static void boundary() {
    const fit_case cases[] = {
        {"A BAB CA", "font-size:10px;letter-spacing:.45px", 41.609375, "T=41.6"},
        {"CAB BCA", "font-size:11.25px;letter-spacing:.525px", 40.8125, "T=40.8125 (dyadic)"},
        {"A BAB", "font-size:10px;letter-spacing:.4px", 27.0, "T=27 exactly"},
        {"AB CA", "font-size:10px;letter-spacing:.45px", 26.25, "T=26.25"},
    };
    for (const auto& c : cases) {
        for (int i = 0; i < N; ++i) {
            const double W = c.S + K[i] / 128.0;
            const std::string tag = std::string(c.text) + " " + c.css + " d=" + num(K[i]) + "/128";
            // (1) block with explicit width
            expect(lines_of(std::string("#p{") + c.css + ";width:" + width_px(W) + "px}", std::string("<div id=p>") + c.text + "</div>", "p") == CHROME_LINES[i], "block " + tag);
            // (2) shrink-to-fit inline-block with padding 16 inside a box of width W + 32
            expect(lines_of(std::string("#w{width:") + width_px(W + 32) + "px}#p{display:inline-block;padding:0 16px;" + c.css + "}",
                            std::string("<div id=w><span id=p>") + c.text + "</span></div>", "p") == CHROME_LINES[i], "inline-block " + tag);
            // (3) flex chip: blockified flex item of a row flex container, padding + border
            expect(lines_of(std::string("#w{display:flex;width:") + width_px(W + 34) + "px}#p{padding:0 16px;border:1px solid #000;" + c.css + "}",
                            std::string("<div id=w><span id=p>") + c.text + "</span></div>", "p") == CHROME_LINES[i], "flex chip " + tag);
        }
    }
}

// break-word / hyphen atoms: the same 1/64 slack (Chrome 159: AAAAAB ls .45 S=37.703125; AAB-AB S=35.703125)
static void split_rows() {
    for (int i = 0; i < N; ++i) {
        const double W1 = 37.703125 + K[i] / 128.0, W2 = 35.703125 + K[i] / 128.0;
        expect(lines_of("#p{font-size:10px;letter-spacing:.45px;overflow-wrap:break-word;width:" + width_px(W1) + "px}", "<div id=p>AAAAAB</div>", "p") == CHROME_LINES[i],
               "overflow-wrap:break-word d=" + num(K[i]));
        expect(lines_of("#p{font-size:10px;letter-spacing:.45px;word-break:break-all;width:" + width_px(W1) + "px}", "<div id=p>AAAAAB</div>", "p") == CHROME_LINES[i],
               "word-break:break-all d=" + num(K[i]));
        expect(lines_of("#p{font-size:10px;letter-spacing:.45px;width:" + width_px(W2) + "px}", "<div id=p>AAB-AB</div>", "p") == CHROME_LINES[i],
               "hyphen atom d=" + num(K[i]));
    }
}

// Two atomic inline-blocks on one line: 'AB CA' (29.25) + 'BA CB' (28.125) at 11.25px ls .45 -> wrap iff d <= -3/128;
// the same two items as flex-wrap items wrap for ANY d < 0 (no slack, unchanged).
static void atomics_and_flex_wrap() {
    const std::string css = "font-size:11.25px;letter-spacing:.45px;white-space:nowrap";
    for (int i = 0; i < N; ++i) {
        const double W = 57.375 + K[i] / 128.0;
        fixture f("#w{width:" + width_px(W) + "px}.c{display:inline-block;" + css + "}",
                  "<div id=w><span id=a class=c>AB CA</span><span id=b class=c>BA CB</span></div>");
        REQUIRE(f.status == AETHER_OK);
        const bool wrapped = f.rect("b").y > f.rect("a").y + .5f;
        expect(wrapped == (CHROME_LINES[i] == 2), "inline-blocks d=" + num(K[i]) + " wrapped=" + (wrapped ? "1" : "0"));
        fixture g("#w{display:flex;flex-wrap:wrap;width:" + width_px(W) + "px}.c{" + css + "}",
                  "<div id=w><span id=a class=c>AB CA</span><span id=b class=c>BA CB</span></div>");
        REQUIRE(g.status == AETHER_OK);
        const bool fwrapped = g.rect("b").y > g.rect("a").y + .5f;
        expect(fwrapped == (K[i] < 0), "flex-wrap (no slack) d=" + num(K[i]) + " wrapped=" + (fwrapped ? "1" : "0"));
    }
}

// The reported defect: a shrink-to-fit box is exactly as wide as its text, the float round trip lands one ulp below
// and the word wrapped. 450 combinations (42 of them wrapped before the fix) must stay on one line.
static void noise_sweep() {
    const char* texts[] = {"A BAB", "AB CA", "BA AB", "CAB BCA", "A BAB CA"};
    const char* sizes[] = {"10px", "10.3px", "11.25px", "11.7px", "12.1px", "13px"};
    const char* spacings[] = {"0.4px", "0.45px", "0.525px", "0.1em", "0.05em"};
    const char* pads[] = {"0 16px", "0 12px", "0 10px"};
    int wrapped = 0, total = 0;
    for (auto t : texts) for (auto s : sizes) for (auto l : spacings) for (auto p : pads) {
        ++total;
        const std::string css = std::string("#p{display:inline-block;font-size:") + s + ";letter-spacing:" + l + ";padding:" + p + "}";
        if (lines_of(css, std::string("<div id=w><span id=p>") + t + "</span></div>", "p") != 1) {
            ++wrapped;
            expect(false, std::string("shrink-to-fit chip wrapped: ") + t + " fs=" + s + " ls=" + l + " pad=" + p);
        }
    }
    expect(total == 450, "sweep size");
    (void)wrapped;
}


// Negative / NaN / infinite available widths: the limit follows the width (nothing wraps differently, the first fragment of a line is forced).
static void pure_limit_edges() {
    expect(line_fit_limit(-5.f) < 0.f, "limit(-5) stays negative: " + num(line_fit_limit(-5.f)));
    expect(line_fit_limit(-1e30f) < 0.f, "limit(-1e30) stays negative");
    expect(std::isnan(line_fit_limit(std::numeric_limits<float>::quiet_NaN())), "NaN stays NaN");
    expect(std::isinf(line_fit_limit(-std::numeric_limits<float>::infinity())) && line_fit_limit(-std::numeric_limits<float>::infinity()) < 0.f, "-inf stays -inf");
    expect(!(1e9f <= std::numeric_limits<float>::quiet_NaN()), "NaN never fits");
}

// text-overflow:ellipsis shares the slack: AetherSyn 'A' x16 at 10px = 96 wide; a box of 96 - 1/64 shows the whole text, 96 - 3/128 truncates.
static void ellipsis_rows() {
    for (int i = 0; i < N; ++i) {
        const double W = 96.0 + K[i] / 128.0;
        fixture f("#p{font-size:10px;width:" + width_px(W) + "px;overflow:hidden;white-space:nowrap;text-overflow:ellipsis}", "<div id=p>" + rep("A", 16) + "</div>");
        REQUIRE(f.status == AETHER_OK);
        aether_display_list_builder_t builder{}; aether_display_list_t list{};
        REQUIRE(aether_display_list_builder_create(nullptr, nullptr, &builder) == AETHER_OK);
        REQUIRE(aether_display_list_build(builder, f.layout, nullptr, &list) == AETHER_OK);
        bool ellipsis = false;
        for (int c = 0; c < aether_display_list_get_count(list); ++c) {
            aether_paint_command_t command{};
            REQUIRE(aether_display_list_get_command(list, c, &command) == AETHER_OK);
            if (command.tag == AETHER_PAINT_DRAW_TEXT && std::string(command.data.draw_text.text) == "…") ellipsis = true;
            aether_paint_command_free(&command);
        }
        aether_display_list_destroy(list); aether_display_list_builder_destroy(builder);
        expect(ellipsis == (CHROME_LINES[i] == 2), "ellipsis d=" + num(K[i]) + "/128 drawn=" + (ellipsis ? "1" : "0"));
    }
}

// pre-wrap with trailing hanging spaces: the text still fits at S - 1/64 (Chrome: same slack, spaces hang).
static void pre_wrap_row() {
    for (int i = 0; i < N; ++i) {
        const double W = 40.8125 + K[i] / 128.0;
        expect(lines_of("#p{white-space:pre-wrap;font-size:11.25px;letter-spacing:.525px;width:" + width_px(W) + "px}", "<div id=p>CAB BCA   </div>", "p") == CHROME_LINES[i],
               "pre-wrap hanging spaces d=" + num(K[i]));
    }
}

int main() {
    pure_limit_edges();
    ellipsis_rows();
    pre_wrap_row();
    pure_limit();
    boundary();
    split_rows();
    atomics_and_flex_wrap();
    noise_sweep();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("ok");
    return 0;
}
