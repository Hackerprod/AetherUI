// FONT-SRC-PARSE: @font-face src descriptor parsing is a port of Blink's ConsumeFontFaceSrc
// (at_rule_descriptor_parser.cc:85-91, 93-262; css_parsing_utils.cc:6353-6369, 6716-6775).
// A bad entry is skipped up to the next top-level comma, the descriptor survives while any entry does.
// Every expected list below was measured in headless Chrome 159: each value was put in a
// @font-face{font-family:T;src:<value>} rule and the surviving entries read back from
// cssRules[0].style.getPropertyValue("src") (an empty string means Chrome dropped the rule's src).
// Survivor notation: "url[|format]" or "L:<local name>".
#include "../src/style_runtime/font_face_table.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {
struct Case { const char* value; std::vector<std::string> survivors; };

std::string describe(const std::vector<aether::fontface::src_s>& srcs) {
    std::string out;
    for (const auto& s : srcs) {
        out += "[";
        out += s.kind == 1 ? "L:" + s.value : s.value + (s.format.empty() ? "" : "|" + s.format);
        out += "]";
    }
    return out;
}
} // namespace

int main() {
    const std::vector<Case> cases = {
        {"url(a.ttf), foo, url(b.ttf)", {"a.ttf", "b.ttf"}},
        {"foo, bar", {}},
        {"url(a.ttf),", {"a.ttf"}},
        {",url(a.ttf)", {"a.ttf"}},
        {"url(a.eot) format(\"embedded-opentype\"), url(b.ttf)", {"b.ttf"}},
        {"url(a.eot) format(\"embedded-opentype\")", {}},
        {"url(a.svg) format(svg), url(b.ttf) format(truetype)", {"b.ttf|truetype"}},
        {"url(a.woff2) format(\"woff3\"), url(b.ttf)", {"b.ttf"}},
        {"url(a.ttf) format(woff-variations), url(b.ttf)", {"b.ttf"}},
        {"url(a.ttf) format(\"woff-variations\")", {"a.ttf|woff-variations"}},
        {"url(a.ttf) format(\"TrueType\")", {"a.ttf|truetype"}},
        {"url(a.ttf) format(truetype) tech(variations)", {"a.ttf|truetype"}},
        {"url(a.ttf) tech(color-SVG), url(b.ttf)", {"b.ttf"}},
        {"url(a.ttf) tech(features-graphite), url(b.ttf)", {"b.ttf"}},
        {"url(a.ttf) tech(variations, palettes)", {"a.ttf"}},
        {"url(a.ttf) tech(variations,), url(b.ttf)", {"b.ttf"}},
        {"url(a.ttf) tech(), url(b.ttf)", {"b.ttf"}},
        {"url(a.ttf) tech(incremental), url(b.ttf)", {"b.ttf"}},
        {"url(a.ttf) tech(avar2), url(b.ttf)", {"b.ttf"}},
        {"url(a.ttf) tech(variations) format(truetype), url(b.ttf)", {"b.ttf"}},
        {"url(a.ttf) format(truetype) format(truetype), url(b.ttf)", {"b.ttf"}},
        {"local(Arial), url(a.ttf)", {"L:Arial", "a.ttf"}},
        {"local(Arial Narrow)", {"L:Arial Narrow"}},
        {"local(\"x\" y), url(a.ttf)", {"a.ttf"}},
        {"local(inherit), url(a.ttf)", {"a.ttf"}},
        {"local(), url(a.ttf)", {"a.ttf"}},
        {"local(Arial) format(truetype), url(a.ttf)", {"a.ttf"}},
        {"local(Arial, Foo), url(a.ttf)", {"a.ttf"}},
        {"url(a.ttf) junk, url(b.ttf)", {"b.ttf"}},
        {"url(a.ttf) url(b.ttf), url(c.ttf)", {"c.ttf"}},
        {"foo(1, 2), url(a.ttf)", {"a.ttf"}},
        {"url(a.ttf) format(), url(b.ttf)", {"b.ttf"}},
        {"url(a.ttf) format(truetype woff), url(b.ttf)", {"b.ttf"}},
        {"url(a.woff2) format(woff2), url(b.ttf) format(opentype-variations)", {"a.woff2|woff2"}},
        {"url(a.ttf) tech(color-COLRv1, features-aat)", {"a.ttf"}},
        {"url(a.ttf) FORMAT(TRUETYPE) TECH(VARIATIONS)", {"a.ttf|truetype"}},
        {"local(Default), url(a.ttf)", {"a.ttf"}},
        {"local(\"\"), url(a.ttf)", {"L:", "a.ttf"}},
    };
    int failed = 0;
    for (const auto& c : cases) {
        std::vector<aether::fontface::src_s> srcs;
        const bool ok = aether::fontface::parse_src_descriptor(c.value, srcs);
        std::string want;
        for (const auto& s : c.survivors) want += "[" + s + "]";
        const std::string got = ok ? describe(srcs) : std::string();
        if (got != want || ok != !c.survivors.empty()) {
            ++failed;
            std::printf("FAIL src:%s\n  want %s\n  got  %s\n", c.value, want.c_str(), got.c_str());
        }
    }
    // Whole-rule behaviour: a rule keeps its face while one entry survives and is dropped when none does.
    if (!aether::fontface::parse_font_face("font-family:A;src:url(a.ttf), foo, bar(), url(b.ttf) format(svg)")) {
        ++failed; std::printf("FAIL rule with surviving entry dropped\n");
    }
    if (aether::fontface::parse_font_face("font-family:A;src:foo, url(a.eot) format(\"embedded-opentype\"), local(inherit)")) {
        ++failed; std::printf("FAIL rule without surviving entry kept\n");
    }
    // Unsupported-by-host but Blink-valid entries stay in the list (flag only).
    std::vector<aether::fontface::src_s> srcs;
    aether::fontface::parse_src_descriptor("url(a.woff2) format(woff2), url(b.ttf) format(truetype)", srcs);
    if (srcs.size() != 2 || srcs[0].supported || !srcs[1].supported) { ++failed; std::printf("FAIL supported flags\n"); }
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("all %d cases ok\n", static_cast<int>(cases.size()));
    return failed ? 1 : 0;
}
