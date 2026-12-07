// P0-06b phase 1: a word with a very large number of line-break opportunities degrades under the P0-06 break budget
// (estimates instead of host calls, never an error) and an ordinary long URL costs one host call per atom, once.
#include "text_break_test_support.h"

using namespace tbt;

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }

static std::string atoms(int count, int digits) {
    std::string out;
    char buffer[32];
    for (int i = 0; i < count; ++i) { std::snprintf(buffer, sizeof buffer, "n%0*d-", digits, i); out += buffer; }
    return out;
}
static int single_atom_calls() {
    int n = 0;
    for (const auto& s : host_log()) {
        if (s.size() < 2 || s.back() != '-') continue;
        if (s.find('-') == s.size() - 1) ++n;
    }
    return n;
}

int main() {
    lb_advances() = true;
    {   // 20000 distinct atoms of 6 px * 5 = 30 px at width 100: three atoms per line
        const std::string word = atoms(20000, 5);   // "n00000-" = 7 chars = 35px: two atoms per line
        host_log().clear();
        host_logging() = true;
        fixture f("#p{width:100px}", "<div id=p>" + word + "</div>");
        host_logging() = false;
        expect(f.status == AETHER_OK, "20000 atoms: layout status");
        if (f.status == AETHER_OK) {
            const auto lines = f.lines("p");
            const size_t ideal = 10000;   // two atoms (70px) per 100px line
            expect(lines.size() + 2 >= ideal && lines.size() <= ideal + 2, "20000 atoms: lines " + std::to_string(lines.size()) + " near " + std::to_string(ideal));
            expect(near(f.rect("p").height, 12.f * float(lines.size())), "20000 atoms: height matches the lines");
            // atoms are measured through the shared break budget (8192 calls per pass); the memo keeps the layout call count at one pass
            const int calls = single_atom_calls();
            expect(calls <= 8192, "20000 atoms: single atom host calls " + std::to_string(calls) + " <= 8192");
        }
    }
    {   // 64 atoms: at most one call per atom
        const std::string url = "https://x.y/" + atoms(64, 2);
        host_log().clear();
        host_logging() = true;
        fixture f("#p{width:100px}", "<div id=p>" + url + "</div>");
        host_logging() = false;
        expect(f.status == AETHER_OK, "64 atoms: layout status");
        const int calls = single_atom_calls();
        expect(calls <= 64, "64 atoms: single atom host calls " + std::to_string(calls) + " <= 64");
        if (f.status == AETHER_OK) expect(f.lines("p").size() >= 12, "64 atoms: wrapped over many lines");
    }
    if (failures) { std::fprintf(stderr, "%d failures\n", failures); return 1; }
    std::puts("text wrap budget tests passed");
    return 0;
}
