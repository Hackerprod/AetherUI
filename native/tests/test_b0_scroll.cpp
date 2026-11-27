// Ciclo 14: contenedores de scroll horizontal, offset 0, en la sesion B0
// (§3.2 del plan). Espejo de test_b0_text_shadow.cpp (B0SourceSession
// directa (C++), render con render_a8 + masks(), render_session_attempt
// para los exitos y expect_b0_error para los triples de create).
// Pixeles BGRA, byte-exacto (1 LSB es defecto, no tolerancia). Uso:
// test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf]. Viewport: 200x100.
// Conteos y anclas MEDIDOS con el metodo del gemelo (§0.4 del plan).
// Ciclo 15 (Cambio 10): B-2/B-5/B-6/B-7/B-8/B-9/B-15 pasan de
// guardias a exitos (los Cambios 1-4 admiten lo que rechazaban).
// Ninguna fila debe dar -10/3/4 ni -14 post-cambio (§3.2).
#ifdef NDEBUG
#error Assertions required
#endif
#include "../src/rendering/html_ltr/b0_source_session.h"
#include "../src/rendering/software/software_renderer.h"
#include <aether/aether.h>
#include <aether/aether_b0_source.h>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
namespace s = aether::rendering::software;
using namespace aether::rendering;
using namespace aether::rendering::html_ltr;

static std::vector<unsigned char> read_file(const char* path) {
    std::ifstream f(path, std::ios::binary);
    assert(f);
    return {std::istreambuf_iterator<char>(f), {}};
}
static std::string page(const std::string& body) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 scroll</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}
static std::string page_body_style(const std::string& body_style, const std::string& body) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 scroll</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body style=\"" +
           body_style + "\">" + body + "</body></html>";
}
static std::string page_html_style(const std::string& html_style, const std::string& body) {
    return "<!doctype html><html lang=\"es\" style=\"" + html_style +
           "\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 scroll</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}
static const char* kRed200 =
    "<div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div>";
static std::string scroll60(const std::string& overflow) {
    return "<div style=\"width:60px;" + overflow + ";\">" + kRed200 + "</div>";
}
static void expect_pixel(const std::vector<uint8_t>& pixels, int x, int y, uint8_t b, uint8_t g, uint8_t r,
                         uint8_t a) {
    const auto* p = pixels.data() + (std::size_t(y) * 200 + std::size_t(x)) * 4;
    assert(p[0] == b && p[1] == g && p[2] == r && p[3] == a);
}
static int count_nontransparent(const std::vector<uint8_t>& pixels, int x0, int y0, int x1, int y1) {
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * 200 + std::size_t(x)) * 4;
            if (p[3] != 0) ++n;
        }
    return n;
}
static void expect_count(const std::vector<uint8_t>& pixels, int x0, int y0, int x1, int y1, int expected) {
    const int n = count_nontransparent(pixels, x0, y0, x1, y1);
    if (n != expected)
        std::fprintf(stderr, "count (%d,%d)-(%d,%d): got %d expected %d\n", x0, y0, x1, y1, n, expected);
    assert(n == expected);
}
struct RenderAttempt {
    std::vector<uint8_t> pixels;
    uint64_t sequence = 0;
    s::Status status = s::Status::ok;
};
static RenderAttempt render_session_attempt(B0SourceSession& session) {
    const auto& frame = session.prepare();
    FrameStore store;
    assert(store.resize({200, 100, 1}) == FrameStatus::ok);
    auto result = s::render_a8(store, frame, session.masks(), nullptr);
    RenderAttempt out;
    out.status = result.status;
    if (result.status == s::Status::ok) {
        std::optional<Frame> f;
        assert(store.copy_confirmed(f) == FrameStatus::ok && f);
        out.pixels = f->pixels;
        out.sequence = f->sequence;
    }
    return out;
}
static void expect_b0_error(const std::string& html, const std::vector<unsigned char>& regular,
                            const std::vector<unsigned char>& bold, aether_status_t status, uint32_t stage,
                            uint32_t reason) {
    B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
    bool thrown = false;
    try {
        (void)session.prepare();
    } catch (const B0SourceError& e) {
        thrown = true;
        assert(e.status == status);
        assert(e.stage == stage);
        assert(e.reason == reason);
    }
    assert(thrown);
}
static void expect_ok(const std::string& html, const std::vector<unsigned char>& regular,
                      const std::vector<unsigned char>& bold) {
    B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
    auto out = render_session_attempt(session);
    assert(out.status == s::Status::ok);
    assert(out.sequence == 1);
}

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    // B-1: overflow-x:scroll -> rc=0.
    expect_ok(page(scroll60("overflow-x:scroll")), regular, bold);
    // B-2 (flip, ciclo 15): overflow:scroll -> rc=0 (computa
    // (scroll,scroll); ambos thumbs + esquina, pinneados en S-2).
    expect_ok(page(scroll60("overflow:scroll")), regular, bold);
    // B-3: overflow-x:auto + desborde -> rc=0.
    expect_ok(page(scroll60("overflow-x:auto")), regular, bold);
    // B-4: overflow-x:hidden -> rc=0.
    expect_ok(page(scroll60("overflow-x:hidden")), regular, bold);
    // B-5 (flip, ciclo 15): overflow:scroll hidden -> rc=0 (computa
    // (scroll,hidden); solo thumb horizontal, pinneado en S-5).
    expect_ok(page(scroll60("overflow:scroll hidden")), regular, bold);
    // B-6 (flip, ciclo 15): overflow-y:scroll -> rc=0 (computa
    // (auto,scroll); igual que B-2).
    expect_ok(page(scroll60("overflow-y:scroll")), regular, bold);
    // B-7 (flip, ciclo 15): overflow-y:hidden -> rc=0 (computa
    // (auto,hidden); igual que B-5).
    expect_ok(page(scroll60("overflow-y:hidden")), regular, bold);
    // B-8 (flip, ciclo 15): height:40px + overflow-y:hidden -> rc=0
    // (la altura y el vertical admitidos; div vacio).
    expect_ok(page("<div style=\"height:40px;overflow-y:hidden;\"></div>"), regular, bold);
    // B-9 (flip, ciclo 15): height:40px + overflow-x:scroll -> rc=0
    // (la altura admitida; div vacio).
    expect_ok(page("<div style=\"height:40px;overflow-x:scroll;\"></div>"), regular, bold);
    // B-10: controles: boton type="button" "ok" dentro del contenedor
    // con scroll -> rc=0; px(11,5)=(15,15,153,255) [§4.0b].
    {
        const std::string html =
            page("<div style=\"width:100px;overflow-x:scroll;\"><div "
                 "style=\"background-color:#ff0000;width:200px;padding-top:0px;padding-bottom:16px;\">"
                 "<button type=\"button\">ok</button></div></div>");
        B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 11, 5, 15, 15, 153, 255);
    }
    // B-11: anidado (igual que S-11) -> rc=0; mismos 5 anclas que S-11
    // (px(12,36) y px(30,36) por §4.0e).
    {
        const std::string html = page(
            "<div style=\"width:100px;overflow-x:scroll;\"><div "
            "style=\"width:60px;overflow-x:scroll;\">" +
            std::string(kRed200) + "</div></div>");
        B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 6, 13, 0, 0, 255, 255);
        expect_pixel(out.pixels, 12, 36, 102, 102, 153, 255);
        expect_pixel(out.pixels, 30, 36, 70, 70, 185, 255);
        expect_pixel(out.pixels, 70, 36, 70, 70, 70, 140);
        expect_pixel(out.pixels, 95, 10, 0, 0, 0, 0);
    }
    // B-12 (guardia): overflow-x:scroll en body -> create -10/4/3 (Q3).
    expect_b0_error(page_body_style("overflow-x:scroll", kRed200), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED);
    // B-13 (guardia): overflow-x:scroll en html -> create -10/4/3
    // (html exige CLIP).
    expect_b0_error(page_html_style("overflow-x:scroll", kRed200), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED);
    // B-14: scroll + texto + translate(0.5px,0px) (igual que S-14) ->
    // rc=0; px(6,13)=(5,5,5,36); px(30,36)=(70,70,185,255);
    // px(50,36)=(0,0,255,255) rojo (sin track) [Rev 3]; region texto (0,0)-(100,24) = 553.
    {
        const std::string html = page(
            "<div style=\"width:100px;overflow-x:scroll;\">"
            "<p style=\"transform:translate(0.5px,0px);\">ab ab ab ab ab ab ab ab</p>"
            "<div style=\"background-color:#ff0000;width:200px;padding-top:8px;padding-bottom:8px;\"></div>"
            "</div>");
        B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 100, 24, 553);
        expect_pixel(out.pixels, 6, 13, 5, 5, 5, 36);
        expect_pixel(out.pixels, 30, 36, 70, 70, 185, 255);
        expect_pixel(out.pixels, 50, 36, 0, 0, 255, 255);
    }
    // B-15 (flip, ciclo 15): height:40px + overflow-y:auto -> rc=0
    // (la altura admitida; div vacio).
    expect_ok(page("<div style=\"height:40px;overflow-y:auto;\"></div>"), regular, bold);
    // B-16: overflow-x:clip -> rc=0.
    expect_ok(page(scroll60("overflow-x:clip")), regular, bold);
    // B-17: overflow:scroll visible -> rc=0.
    expect_ok(page(scroll60("overflow:scroll visible")), regular, bold);
    // B-18: overflow-x:auto sin desborde -> rc=0.
    expect_ok(page("<div style=\"width:60px;overflow-x:auto;\"><div "
                   "style=\"background-color:#ff0000;width:40px;padding-top:20px;padding-bottom:20px;\"></div></div>"),
              regular, bold);
    std::cout << "b0 scroll B-1-B-18 PASS\n";
    return 0;
}
