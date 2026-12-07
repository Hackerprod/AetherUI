// P0-06: the html_ltr / b2 bridge cannot measure substrings, so a page that carries word-break or overflow-wrap
// (also inherited from body) is rejected deterministically instead of being silently laid out as `normal`, and a
// control page without the properties is still accepted. Today the rejection is made by the bridge's admission /
// CSS-subset gate (INPUT stage, like any property outside its whitelist); the explicit sidecar refusals added next
// to direction/writing-mode in b0_source_session.cpp, session_validation.h and native_text_transaction.h are the
// second line of defence for a style that reaches them through another route (they cannot be reached from the CSS
// subset, so they have no direct test here).
#include <aether/aether_b0_source.h>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

static std::vector<uint8_t> read(const char* path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) { std::fprintf(stderr, "cannot read %s\n", path); std::abort(); }
    return {std::istreambuf_iterator<char>(file), {}};
}
static int failures = 0;
static aether_b0_source_diagnostic_v1 last{};
static aether_status_t create(const std::string& style, const std::string& body, const aether_b0_source_options_v1& options) {
    const std::string html = "<html><head><style>body{white-space:normal}" + style + "</style></head><body>" + body + "</body></html>";
    aether_b0_source_t session = nullptr;
    aether_b0_source_diagnostic_v1 diagnostic{};
    diagnostic.struct_size = sizeof diagnostic; diagnostic.version = 1;
    const auto status = aether_b0_source_create(320, 240, html.data(), html.size(), &options, &session, &diagnostic);
    if (status == AETHER_OK) aether_b0_source_destroy(session);
    last = diagnostic;
    return status;
}
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }

int main(int argc, char** argv) {
    if (argc != 3) { std::fprintf(stderr, "usage: regular.ttf bold.ttf\n"); return 2; }
    auto regular = read(argv[1]), bold = read(argv[2]);
    aether_b0_source_options_v1 options{};
    options.struct_size = sizeof options; options.version = 1;
    options.regular_font = regular.data(); options.regular_font_size = regular.size();
    options.bold_font = bold.data(); options.bold_font_size = bold.size();
    const std::string body = "<p>same words</p><p>another paragraph</p>";
    const auto control = create("p{margin-bottom:8px}", body, options);
    expect(control == AETHER_OK, "control page is accepted (status " + std::to_string(control) + ")");
    if (control != AETHER_OK) return 1;   // nothing below is meaningful without an accepted control
    for (const char* declaration : {"overflow-wrap:break-word", "overflow-wrap:anywhere", "word-wrap:break-word",
                                    "word-break:break-all", "word-break:keep-all", "word-break:break-word",
                                    "text-overflow:ellipsis"}) {   // P0-07: the bridge cannot cut text or add an ellipsis box either
        const auto on_body = create(std::string("body{") + declaration + "}", body, options);
        expect(on_body != AETHER_OK, std::string("body{") + declaration + "} is rejected (status " + std::to_string(on_body) + ")");
        const auto on_paragraph = create(std::string("p{") + declaration + "}", body, options);
        expect(on_paragraph != AETHER_OK, std::string("p{") + declaration + "} is rejected (status " + std::to_string(on_paragraph) + ")");
        // deterministic: the same page is rejected with the same status and diagnostic every time, the control still passes
        const auto first = last;
        expect(create(std::string("p{") + declaration + "}", body, options) == on_paragraph &&
               last.stage == first.stage && last.reason == first.reason, std::string(declaration) + ": same status twice");
        expect(create("p{margin-bottom:8px}", body, options) == AETHER_OK, "control after a rejection");
    }
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("PASS text break bridge rejection");
    return 0;
}
