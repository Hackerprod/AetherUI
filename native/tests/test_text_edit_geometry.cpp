// TEXT-EDIT P1: caret geometry rules (text_edit_geometry.h) against numbers measured in headless Chrome 159 (DPR 1, Arial 20px):
//  * caret column of "He" in an input: prefix 25.56 -> painted at content x + 25, 22 px tall (ascent 18 + descent 4) at y 14 in a 30 px box
//  * the typing / walking-left series of a 36 character value in a 90 px content box: scrollLeft after every step (work/TEXT-EDIT/p1/scroll2.mjs)
#include "../src/editing/text_edit_geometry.h"

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace aether::editing;

static int failures = 0;
static void expect(bool ok, const std::string& what) { if (!ok) { std::fprintf(stderr, "FAIL %s\n", what.c_str()); ++failures; } }
static void expect_near(float got, float want, const std::string& what) { expect(std::fabs(got - want) < 0.001f, what + ": " + std::to_string(got) + " != " + std::to_string(want)); }

// Prefix widths of "abcdefghijklmnopqrstuvwxyz0123456789" in Arial 20px (Chrome getBoundingClientRect().width of a pre span).
static const float kPrefix[37] = {0.f, 11.125f, 22.25f, 32.25f, 43.375f, 54.5f, 60.0625f, 71.171875f, 82.296875f, 86.75f, 91.1875f, 101.1875f, 105.625f, 122.296875f, 133.421875f, 144.53125f, 155.65625f, 166.78125f, 173.4375f, 183.4375f, 189.f, 200.125f, 210.125f, 224.5625f, 234.5625f, 244.5625f, 254.5625f, 265.6875f, 276.8125f, 287.9375f, 299.0625f, 310.1875f, 321.3125f, 332.421875f, 343.546875f, 354.671875f, 365.796875f};
// scrollLeft after typing the n-th character (n = 1..36) in a 100px-wide input with 0 4px padding and 1px border (content 90).
static const int kTypedScroll[36] = {0,0,0,0,0,0,0,0,0,1,11,15,32,43,54,65,76,83,93,99,110,120,134,144,154,164,175,186,197,209,220,231,242,253,264,275};
// scrollLeft after ArrowLeft from the end, to caret n = 35..0.
static const int kLeftScroll[36] = {275,275,275,275,275,275,275,275,265,254,244,234,224,210,200,189,183,173,166,155,144,133,122,105,101,91,86,82,71,60,54,43,32,22,11,0};

static caret_line_result line_for(float text_width, float prefix, float container = 90.f, caret_text_align align = caret_text_align::start) {
    caret_line_input in;
    in.container_width = container; in.text_width = text_width; in.prefix_x = prefix; in.text_align = align; in.caret_width = 1.f; in.device_scale = 1.f;
    return compute_caret_in_line(in);
}

static void caret_columns() {
    // caret1.html: input 200x30 at (10,10), border 1, padding 0 4px, Arial 20px "Hello", caret after "He": red column x = 40 = 15 + 25.
    expect_near(line_for(52.2f, 25.56f, 190.f).caret_left, 25.f, "caret after He");
    expect_near(line_for(52.2f, 0.f, 190.f).caret_left, 0.f, "caret at the start (round(-0.5 clamped to 0))");
    // Caret at the end of an overflowing line: floor(text width) in Chrome 159 (scrollLeft = floor(prefix) - clientWidth, see the series below).
    expect_near(line_for(365.796875f, 365.796875f).caret_left, 365.f, "end of an overflowing line");
    expect_near(line_for(189.f, 189.f).caret_left, 189.f, "end of a line whose width is an integer (typed 20 characters)");
    // Caret at the end of a fitting line: round(52.2 - 0.5) = 52.
    expect_near(line_for(52.2f, 52.2f, 190.f).caret_left, 52.f, "end of a fitting line");
    // text-align: center / right place the line box (caret_rect.cc:236-262).
    expect_near(line_for(40.f, 0.f, 100.f, caret_text_align::center).caret_left, 30.f, "centred empty-ish line start: (100-40)/2 = 30");
    expect_near(line_for(40.f, 40.f, 100.f, caret_text_align::right).caret_left, 99.f, "right aligned end: 60 + 40 - 0.5 -> clamp 99");
    expect_near(line_for(0.f, 0.f, 100.f, caret_text_align::center).caret_left, 50.f, "empty centred line: caret at the middle (round(49.5) = 50)");
    // DPR 2: the rounding grid is the device pixel.
    caret_line_input in; in.container_width = 100; in.text_width = 30; in.prefix_x = 10.3f; in.caret_width = 1.f; in.device_scale = 2.f;
    expect_near(compute_caret_in_line(in).caret_left, 10.f, "DPR 2: round((10.3-0.5)*2)/2 = 10");
    expect_near(bar_caret_width(1.f), 1.f, "BarCaretWidth DPR 1");
    expect_near(bar_caret_width(2.f), 1.f, "BarCaretWidth DPR 2 is 1 CSS px (2 device px)");
    expect_near(bar_caret_width(0.5f), 2.f, "BarCaretWidth DPR 0.5: one device pixel = 2 CSS px");
}

static void vertical() {
    // Chrome 159: Arial 20px (ascent 18, descent 4), input box 30, content box y=11 h=28 -> caret y 14..36 (22 px).
    const auto v = compute_caret_vertical(11.f, 28.f, 18.f, 4.f, 1.f);
    expect_near(v.top, 14.f, "caret top in a 28px content box");
    expect_near(v.height, 22.f, "caret height = ascent + descent");
    // Auto height input: line height 23 (gap 1): leading floor(0.5) = 0.
    const auto a = compute_caret_vertical(11.f, 23.f, 18.f, 4.f, 1.f);
    expect_near(a.top, 11.f, "caret top in a 23px line");
    expect_near(a.height, 22.f, "caret height again");
}

static void scrolling() {
    float scroll = 0.f;
    const float cw = 90.f;
    for (int n = 1; n <= 36; ++n) {
        const float text = kPrefix[n];
        const auto line = line_for(text, text);
        scroll = reveal_scroll_offset(line.caret_left, 1.f, scroll, cw + 1.f, std::ceil(text) - cw);
        expect_near(scroll, static_cast<float>(kTypedScroll[n - 1]), "typed " + std::to_string(n) + " characters");
    }
    for (int n = 35; n >= 0; --n) {
        const auto line = line_for(kPrefix[36], kPrefix[n]);
        scroll = reveal_scroll_offset(line.caret_left, 1.f, scroll, cw + 1.f, std::ceil(kPrefix[36]) - cw);
        expect_near(scroll, static_cast<float>(kLeftScroll[35 - n]), "walked left to " + std::to_string(n));
    }
    // After Backspace the scrollable width shrinks and the scroll clamps (Chrome: 36 -> 35 characters leaves scrollLeft 265).
    const auto line = line_for(kPrefix[35], kPrefix[35]);
    expect_near(reveal_scroll_offset(line.caret_left, 1.f, 275.f, cw + 1.f, std::ceil(kPrefix[35]) - cw), 265.f, "clamped after deleting");
    // "abcdefghi'" is 90.56 wide: the caret at x = 90 still fits (Chrome: scrollLeft stays 0), 96.125 scrolls by 6.
    expect_near(reveal_scroll_offset(line_for(90.5625f, 90.5625f).caret_left, 1.f, 0.f, cw + 1.f, 1.f), 0.f, "caret at the content edge fits");
    expect_near(reveal_scroll_offset(line_for(96.125f, 96.125f).caret_left, 1.f, 0.f, cw + 1.f, 7.f), 6.f, "6 px past");
}

static void hit_test() {
    // Per-unit widths: a=10 b=20 c=30 d=40 (cell widths), text "abcd" with boundaries 0,10,30,60,100.
    const std::u16string value = u"abcd";
    const float xs[5] = {0, 10, 30, 60, 100};
    auto bx = [&](std::size_t o) { return xs[o]; };
    expect(caret_offset_for_hit_test(value, -5.f, bx) == 0 && caret_offset_for_hit_test(value, 0.f, bx) == 0, "left of the text");
    expect(caret_offset_for_hit_test(value, 100.f, bx) == 4 && caret_offset_for_hit_test(value, 500.f, bx) == 4, "right of the text");
    expect(caret_offset_for_hit_test(value, 4.9f, bx) == 0 && caret_offset_for_hit_test(value, 5.f, bx) == 0 && caret_offset_for_hit_test(value, 5.1f, bx) == 1,
           "the exact middle of a cell goes left (shape_result.cc:798)");
    expect(caret_offset_for_hit_test(value, 20.f, bx) == 1 && caret_offset_for_hit_test(value, 20.1f, bx) == 2, "cell b middle 20");
    expect(caret_offset_for_hit_test(value, 45.f, bx) == 2 && caret_offset_for_hit_test(value, 45.1f, bx) == 3, "cell c middle 45");
    expect(caret_offset_for_hit_test(value, 80.f, bx) == 3 && caret_offset_for_hit_test(value, 80.1f, bx) == 4, "cell d middle 80");
    // Grapheme cells: an emoji pair is one cell, never split; "e" + combining mark is one cell.
    const std::u16string em{u'a', char16_t(0xD83D), char16_t(0xDE00), u'b'};
    const float ex[5] = {0, 10, 10, 30, 40};   // offsets 0..4 (offset 2 is mid-pair and never asked)
    auto ebx = [&](std::size_t o) { return ex[o]; };
    expect(caret_offset_for_hit_test(em, 19.f, ebx) == 1 && caret_offset_for_hit_test(em, 21.f, ebx) == 3, "an astral character is one cell");
    expect(caret_offset_for_hit_test(std::u16string{}, 10.f, [](std::size_t) { return 0.f; }) == 0, "empty value");
    // O(log n) measurer calls for a long value.
    std::u16string longv(2000, u'x');
    int calls = 0;
    const auto offset = caret_offset_for_hit_test(longv, 4321.f, [&](std::size_t o) { ++calls; return 10.f * static_cast<float>(o); });
    expect(offset == 432 && calls < 40, "binary search: " + std::to_string(calls) + " calls, offset " + std::to_string(offset));
}

int main() {
    caret_columns();
    vertical();
    scrolling();
    hit_test();
    if (failures) { std::fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    std::puts("text_edit_geometry OK");
    return 0;
}
