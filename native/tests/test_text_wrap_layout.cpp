// P0-06b phase 1: soft-wrap opportunities inside words (hyphens, `?`, em dash, ellipsis, ZWSP, CJK, ...) in inline layout.
// Every expected line comes from headless Chrome 159 rendering the same row with aethersyn-lb-400.ttf at 10px/12px
// (tests/data/text_wrap_rows.tsv, produced by the P0-06b harness). Each row runs through every inline breaker that can
// see it: the legacy per-token loop (white-space as given), the hanging resolver (ASCII rows, `white-space:pre-wrap` twin,
// recorded separately in Chrome) and the height probe (the same row inside a flex item with an auto height: the
// container height must equal the placed height). A second table checks the host call sequence of text WITHOUT
// opportunities (zero extra measure calls) and the pieces' geometry (text-align, item boundaries).
#include "text_break_test_support.h"

using namespace tbt;

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }

static std::string unescape(const std::string& in) {
    std::string out;
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] != '\\' || i + 1 >= in.size()) { out += in[i]; continue; }
        const char c = in[++i];
        if (c == '\\') out += '\\';
        else if (c == 'n') out += '\n';
        else if (c == 'u' || c == 'U') {
            const size_t digits = c == 'u' ? 4 : 8;
            out += u8({uint32_t(std::stoul(in.substr(i + 1, digits), nullptr, 16))});
            i += digits;
        } else out += c;
    }
    return out;
}
static std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t begin = 0;
    for (;;) {
        const size_t end = s.find(sep, begin);
        out.push_back(s.substr(begin, end == std::string::npos ? std::string::npos : end - begin));
        if (end == std::string::npos) break;
        begin = end + 1;
    }
    return out;
}
static std::string trimmed(std::string s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\n')) s.pop_back();
    return s;
}
static std::string html_escape_text(const std::string& s) { return s; }

struct row_s { std::string name, variant, css, html; float width; std::vector<std::string> lines; };

static std::vector<row_s> load() {
    std::vector<row_s> rows;
    FILE* file = std::fopen(AETHER_LB_TEST_DATA "/text_wrap_rows.tsv", "rb");
    REQUIRE(file);
    std::string data;
    char buffer[4096];
    for (size_t n; (n = std::fread(buffer, 1, sizeof buffer, file)) > 0;) data.append(buffer, n);
    std::fclose(file);
    for (const auto& line : split(data, '\n')) {
        if (line.empty() || line[0] == '#') continue;
        const auto cols = split(line, '\t');
        REQUIRE(cols.size() == 6);
        row_s r{cols[0], cols[1], unescape(cols[2]), unescape(cols[3]), std::stof(cols[4]), {}};
        for (const auto& l : split(cols[5], '|')) r.lines.push_back(unescape(l));
        rows.push_back(std::move(r));
    }
    return rows;
}
static float line_width(const std::string& text) { return text_width(text); }

static void check_lines(const row_s& r, const std::string& label, fixture& f, const char* id) {
    const std::string name = r.name + "/" + r.variant + "/" + std::to_string(int(r.width)) + "/" + label;
    expect(f.status == AETHER_OK, name + ": layout status");
    if (f.status != AETHER_OK) return;
    const auto got = f.lines(id, true);
    expect(got.size() == r.lines.size(), name + ": line count " + std::to_string(got.size()) + " != " + std::to_string(r.lines.size()));
    for (size_t i = 0; i < std::min(got.size(), r.lines.size()); ++i) {
        const std::string text = trimmed(got[i].text), want = trimmed(r.lines[i]);
        expect(text == want, name + ": line " + std::to_string(i) + " '" + text + "' != '" + want + "'");
        expect(near(got[i].y, 12.f * float(i)), name + ": line " + std::to_string(i) + " y " + std::to_string(got[i].y));
        float x = 0.f;
        if (r.css.find("text-align:center") != std::string::npos) x = (r.width - line_width(want)) / 2.f;
        if (r.css.find("text-align:right") != std::string::npos) x = r.width - line_width(want);
        expect(near(got[i].x, x), name + ": line " + std::to_string(i) + " x " + std::to_string(got[i].x) + " != " + std::to_string(x));
    }
}

static void rows_table() {
    int count = 0;
    for (const auto& r : load()) {
        const std::string css = "#p{width:" + std::to_string(int(r.width)) + "px;" + r.css + "}";
        {   // placed through the breaker the row selects
            fixture f(css, "<div id=p>" + r.html + "</div>");
            check_lines(r, "block", f, "p");
            if (f.status == AETHER_OK) expect(near(f.rect("p").height, 12.f * float(r.lines.size())), r.name + ": block height");
        }
        {   // the height probe: a flex item with an auto height inside an auto height container
            fixture f("#f{display:flex;align-items:flex-start;width:" + std::to_string(int(r.width)) + "px}#p{flex:none;width:" +
                          std::to_string(int(r.width)) + "px;" + r.css + "}",
                      "<div id=f><div id=p>" + r.html + "</div></div>");
            check_lines(r, "flex", f, "p");
            if (f.status == AETHER_OK) {
                expect(near(f.rect("f").height, 12.f * float(r.lines.size())), r.name + "/" + r.variant + ": flex container height (probe) " + std::to_string(f.rect("f").height));
                expect(near(f.rect("p").height, 12.f * float(r.lines.size())), r.name + ": flex item height");
            }
        }
        ++count;
    }
    REQUIRE(count >= 100);
}

// Text without an opportunity must not pay anything: the host sees the same calls as before the change.
static void zero_regression() {
    host_log().clear();
    host_logging() = true;
    {
        fixture f("#p{width:30px}", "<div id=p>" + rep("A", 20) + " BB CCC a.b,c;d:e&f=g%h#i_j@k /usr/local/bin a!b</div>");
        REQUIRE(f.status == AETHER_OK);
    }
    host_logging() = false;
    // no atom (a substring that is neither a whole token nor a space) is ever measured
    for (const auto& s : host_log()) {
        const bool token = s == " " || s == "BB" || s == "CCC" || s == "a.b,c;d:e&f=g%h#i_j@k" || s == "/usr/local/bin" || s == "a!b" || s == rep("A", 20);
        if (!token) std::fprintf(stderr, "unexpected measure '%s'\n", s.c_str());
        expect(token, "text without opportunities: only whole tokens are measured");
    }
}

// Atoms are measured once per layout (cross-pass memo): an overflowing hyphenated word costs one call per atom.
static void atom_memo() {
    host_log().clear();
    host_logging() = true;
    {
        fixture f("#f{display:flex;align-items:flex-start;width:35px}#p{flex:none;width:35px}", "<div id=f><div id=p>foo-bar-baz</div></div>");
        REQUIRE(f.status == AETHER_OK);
        const auto lines = f.lines("p");
        REQUIRE(lines.size() == 2 && lines[0].text == "foo-" && lines[1].text == "bar-baz");
    }
    host_logging() = false;
    // `bar-` and `baz` are only ever atoms (never a placed piece): once each for placement AND the height probe together.
    int bar = 0, baz = 0;
    if (std::getenv("TB_DEBUG")) for (const auto& call : host_log()) std::fprintf(stderr, "  call '%s'\n", call.c_str());
    for (const auto& call : host_log()) { if (call == "bar-") ++bar; if (call == "baz") ++baz; }
    expect(bar == 1 && baz == 1, "each atom is measured once per layout (cross-pass memo): bar- " + std::to_string(bar) + ", baz " + std::to_string(baz));
}

// The last piece of an atom broken by clusters and the atoms after it on the same line are ONE text box (Chrome has one run).
static void emergency_remainder_is_one_box() {
    fixture f("#p{width:30px;overflow-wrap:break-word}", "<div id=p>aa-bbbbbbbbbbbb-cc</div>");
    REQUIRE(f.status == AETHER_OK);
    const auto fr = f.fragments("p");
    REQUIRE(fr.size() == 4);
    expect(fr[0].text == "aa-" && fr[1].text == "bbbbbb" && fr[2].text == "bbbbbb" && fr[3].text == "-cc", "emergency split pieces: " + fr[3].text);
    expect(near(fr[3].w, 15.f) && near(fr[3].x, fr[0].x) && near(fr[3].y, 36.f), "the `-cc` box is one box at the start of the last line");
}

int main() {
    lb_advances() = true;
    rows_table();
    zero_regression();
    emergency_remainder_is_one_box();
    atom_memo();
    if (failures) { std::fprintf(stderr, "%d failures\n", failures); return 1; }
    std::puts("text wrap layout tests passed");
    return 0;
}
