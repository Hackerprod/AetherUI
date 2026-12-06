// P0-02: CSS Color 4 modern colour syntax through the public parser.
// Expected values for hsl/rgb are 8-bit Chrome measurements
// (work/P0-02/validation_evidence/chrome_out.txt); the engine keeps floats, so
// they are compared with a 1/255 tolerance. No assert(): runs in release builds.
#include <aether/aether.h>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace {
unsigned checks = 0, failures = 0;
void check(bool condition, const std::string& message) {
    ++checks;
    if (!condition) { ++failures; std::fprintf(stderr, "FAIL: %s\n", message.c_str()); }
}
bool same(float a, float b) { return std::bit_cast<uint32_t>(a) == std::bit_cast<uint32_t>(b); }
constexpr float tol = 1.0f / 255.0f + 1e-6f;
bool near(float a, float b) { return std::isfinite(a) && std::fabs(a - b) <= tol; }

// Exact float comparison (same float operations as the legacy parser).
void exact(const std::string& input, aether_color_rgba e) {
    aether_color_rgba a{7, 8, 9, 10};
    const bool ok = aether_color_rgba_try_parse(input.c_str(), &a);
    check(ok, input + " accepted");
    check(same(a.r, e.r) && same(a.g, e.g) && same(a.b, e.b) && same(a.a, e.a), input + " exact output");
}
// 8-bit expectation, 1/255 tolerance.
void near8(const std::string& input, int r, int g, int b, float alpha = 1.0f) {
    aether_color_rgba a{7, 8, 9, 10};
    const bool ok = aether_color_rgba_try_parse(input.c_str(), &a);
    check(ok, input + " accepted");
    check(near(a.r, r / 255.f) && near(a.g, g / 255.f) && near(a.b, b / 255.f) && near(a.a, alpha),
          input + " near output (" + std::to_string(a.r * 255) + "," + std::to_string(a.g * 255) + "," +
          std::to_string(a.b * 255) + "," + std::to_string(a.a) + ")");
}
void bad(const std::string& input) {
    aether_color_rgba a{7, 8, 9, 10};
    check(!aether_color_rgba_try_parse(input.c_str(), &a), input + " rejected");
    check(a.r == 0 && a.g == 0 && a.b == 0 && a.a == 0, input + " output zeroed");
}
}

int main() {
    // Roadmap numbers.
    exact("rgb(59 130 246)", {59 / 255.f, 130 / 255.f, 246 / 255.f, 1});
    exact("rgb(59 130 246/1)", {59 / 255.f, 130 / 255.f, 246 / 255.f, 1});
    exact("rgb(59 130 246 / 1)", {59 / 255.f, 130 / 255.f, 246 / 255.f, 1});
    exact("rgb(59 130 246/.5)", {59 / 255.f, 130 / 255.f, 246 / 255.f, .5f});
    exact("rgb(10 10 10 / 50%)", {10 / 255.f, 10 / 255.f, 10 / 255.f, .5f});
    exact("rgb(34 34 34/1)", {34 / 255.f, 34 / 255.f, 34 / 255.f, 1});
    {   // modern rgb and legacy rgba with the same numbers are bit-identical
        aether_color_rgba m{}, l{};
        check(aether_color_rgba_try_parse("rgb(10 10 10 / 50%)", &m) && aether_color_rgba_try_parse("rgba(10,10,10,50%)", &l) &&
              same(m.r, l.r) && same(m.g, l.g) && same(m.b, l.b) && same(m.a, l.a), "modern == legacy bits");
    }
    for (const char* s : {"hsla(0,0%,4%,.6)", "hsl(0 0% 4% / .6)", "hsl(0 0% 4% / 60%)", "hsl(0,0%,4%,.6)"}) {
        aether_color_rgba a{};
        check(aether_color_rgba_try_parse(s, &a), std::string(s) + " accepted");
        check(a.r >= 9 / 255.f && a.r <= 11 / 255.f && std::fabs(a.r - 10.2f / 255) < 1e-4f && a.r == a.g && a.g == a.b &&
              std::fabs(a.a - .6f) <= tol, std::string(s) + " roadmap values");
    }

    // Chrome-measured hsl.
    near8("hsl(120 100% 50%)", 0, 255, 0);
    near8("hsl(0,0%,4%)", 10, 10, 10);
    near8("hsl(210 40% 98%)", 248, 250, 252);
    near8("hsl(222.2 47.4% 11.2%)", 15, 23, 42);
    near8("hsl(0 0% 100% / 5%)", 255, 255, 255, .05f);
    near8("hsl(0,0%,100%,.05)", 255, 255, 255, .05f);
    near8("hsla(120 100% 50%)", 0, 255, 0);
    near8("hsla(120,100%,50%)", 0, 255, 0);
    near8("hsl(120,100%,50%,.5)", 0, 255, 0, .5f);
    near8("HSL(120DEG 100% 50%)", 0, 255, 0);
    near8("hsl(120deg,100%,50%)", 0, 255, 0);
    // Hue units and wrap.
    near8("hsl(0.5turn 100% 50%)", 0, 255, 255);
    near8("hsl(200grad 100% 50%)", 0, 255, 255);
    near8("hsl(3.14159rad 100% 50%)", 0, 255, 255);
    near8("hsl(-120 100% 50%)", 0, 0, 255);
    near8("hsl(480 100% 50%)", 0, 255, 0);
    near8("hsl(360 100% 50%)", 255, 0, 0);
    near8("hsl(1e1 100% 50%)", 255, 43, 0);
    near8("hsl(-0.25turn 100% 50%)", 128, 0, 255);
    {
        aether_color_rgba a{};
        check(aether_color_rgba_try_parse("hsl(1e38turn 100% 50%)", &a) && std::isfinite(a.r) && std::isfinite(a.g) &&
              std::isfinite(a.b) && a.r >= 0 && a.r <= 1 && a.g >= 0 && a.g <= 1 && a.b >= 0 && a.b <= 1,
              "huge turn hue stays finite");
        check(aether_color_rgba_try_parse("hsl(3e38grad 100% 50%)", &a) && std::isfinite(a.g), "huge grad hue stays finite");
    }
    // Clamps and unitless modern S/L.
    near8("hsl(120 150% 50%)", 0, 255, 0);
    near8("hsl(120 -10% 50%)", 128, 128, 128);
    near8("hsl(120 100% 150%)", 255, 255, 255);
    near8("hsl(120 100 50)", 0, 255, 0);
    near8("hsl(120 100 50%)", 0, 255, 0);
    // none.
    near8("hsl(none 100% 50%)", 255, 0, 0);
    near8("hsl(120 none 50%)", 128, 128, 128);
    near8("hsl(120 100% none)", 0, 0, 0);
    near8("rgb(none none none)", 0, 0, 0);
    near8("rgb(none 0 0)", 0, 0, 0);
    near8("rgb(0 0 0 / none)", 0, 0, 0, 0);

    // Modern rgb.
    near8("rgb(10% 20% 30%)", 26, 51, 77);
    near8("rgb(10 20% 30)", 10, 51, 30);
    near8("rgb(50% 50 0)", 128, 50, 0);
    near8("rgb(300 -5 127.5)", 255, 0, 128);
    near8("rgb(1 2 3 / 150%)", 1, 2, 3, 1);
    near8("rgb(1 2 3 / -1)", 1, 2, 3, 0);
    near8("rgb(0 0 0 / 50.5%)", 0, 0, 0, .505f);
    near8("RGB(1 2 3)", 1, 2, 3);
    near8("Rgb(1 2 3)", 1, 2, 3);
    near8("rgb( 1  2  3 )", 1, 2, 3);
    near8("rgb(1 2 3/ .5)", 1, 2, 3, .5f);
    near8("rgb(1 2 3 /.5)", 1, 2, 3, .5f);
    near8("rgb(1e1 0 0)", 10, 0, 0);
    near8("rgb(.5 0 0)", 1, 0, 0);
    near8("rgba(1 2 3 / .5)", 1, 2, 3, .5f);
    near8("rgb(1/**/2 3)", 1, 2, 3);
    near8("rgb(1 2 3 /*x*/ / .5)", 1, 2, 3, .5f);
    near8("rgb(+1 -0 3)", 1, 0, 3);
    exact("rgb(0 0 255 / 4%/**/)", {0, 0, 1, .04f});

    // hex / keyword regression.
    exact("#abc", {170 / 255.f, 187 / 255.f, 204 / 255.f, 1});
    exact("#abcd", {170 / 255.f, 187 / 255.f, 204 / 255.f, 221 / 255.f});
    exact("#aabbccdd", {170 / 255.f, 187 / 255.f, 204 / 255.f, 221 / 255.f});
    exact("#ABCDEF", {171 / 255.f, 205 / 255.f, 239 / 255.f, 1});
    for (const char* s : {"#abcde", "#ggg", "#"}) bad(s);
    exact("transparent", {0, 0, 0, 0});
    exact("TRANSPARENT", {0, 0, 0, 0});

    // Invalid.
    for (const char* s : {
        "rgb(1 2 3 /)", "rgb(1 2 3 / )", "rgb(1 2 3 4)", "rgb(1 2)", "rgb(1, 2, 3 / .5)", "rgb(1 2, 3)", "rgb(1, 2 3)",
        "rgb(1 2 3 / .5 .5)", "rgb(1 2 3 / / .5)", "rgb(/ .5)", "rgb(1 2 3/)", "rgb(10, 20%, 30)", "rgb(none, 0, 0)",
        "rgb(1,2,3,none)", "rgb(1 2 3px)", "rgb(1deg 2 3)", "rgb(1 2 3 / 1deg)", "rgb(calc(1) 2 3)",
        "rgb(1 2 3 / var(--x))", "rgb(var(--x) 2 3)", "rgb(10/**/% 20% 30%)", "rgb(10 % 20% 30%)", "rgb(1 2 3/*x*/.5)",
        "rgb (1 2 3)", "rgb(/ 1 2 3)", "rgb(1 / 2 3 4)", "rgb(1 2 / 3)", "rgb()", "rgb( )",
        "rgb('1' 2 3)", "rgb(1 2 3 / 'a')", "rgb(red 2 3)", "rgb(0x10 2 3)", "rgb(1e 2 3)", "rgb(nan 0 0)",
        "rgb(1 2 3) junk", "rgb(1 2 3) ", "rgb(1 2 3", "rgb(1 2 3))", "rgb(1 2 3/*)", "rgb(1 2 [3)", "rgba(1 2 3 / .5 junk)",
        "rgb(1 2 3 / 1 2)", "rgb(1 2 3 / none none)", "rgb(1 2 3 / 1%%)", "rgb(1 2 3 / 1px)",
        "hsl(120px 1% 1%)", "hsl(120, 100, 50)", "hsl(120, 100%, 50)", "hsl(120, 100%)", "hsl(120 100%)",
        "hsl(120 100% 50% /)", "hsl(120, 100%, 50% / .5)", "hsl(1deg 2deg 3%)", "hsl()", "hsl(1e999 0% 0%)",
        "rgb(1e999 0 0)", "hsl(nan 0% 0%)", "hsl(0 0% 0% 0 0)", "hsla(1,2%,3%,.5,.6)", "hsl(120,100%,50%,none)",
        "hsl(none,100%,50%)", "hsl(120, 100%, 50%,)", "hsl(,100%,50%)", "hsl(120,,100%,50%)", "hsl(10% 20% 30%)",
        "hsl(120 100% 50%) junk", "hsl(120 100% 50%", "hsl(120 100% 50%))", "hsl(oops)", "hsl(120 100% 50% / 1deg)",
        "hsl(1 DEG 100% 50%)", "hsl(1foo 100% 50%)", "hsl(1 2% 3% 0.5)", "hsla()", "hsl (120 100% 50%)"})
        bad(s);

    // Format limit: 127 bytes valid, 128 invalid (mirrors test_rgb_tokens).
    exact("rgb(59 130 246/.5)" + std::string(0, ' '), {59 / 255.f, 130 / 255.f, 246 / 255.f, .5f});
    exact("rgb(" + std::string(117, ' ') + "0 0 0)", {0, 0, 0, 1});
    bad("rgb(" + std::string(118, ' ') + "0 0 0)");

    aether_color_rgba untouched{7, 8, 9, 10};
    check(!aether_color_rgba_try_parse(nullptr, &untouched) && untouched.r == 7, "null input");
    check(!aether_color_rgba_try_parse("rgb(1 2 3)", nullptr), "null output");
    std::printf("color_modern: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
