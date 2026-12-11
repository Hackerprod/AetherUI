// Ciclo 11: texto + translate fraccionario en la sesión B0 (§3.2 del plan).
// Espejo de B-T1–B-T13 del ciclo 10, con la sesión B0SourceSession directa
// (C++), render con render_a8 + masks() (patrón test_b0_translate.cpp).
// Píxeles BGRA, byte-exacto (1 LSB es defecto, no tolerancia). Uso:
// test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf]. Viewport: 200x100; texto
// "ab" 16px DejaVu Sans #202020. Cuerpo transparente (Q4). Conteos y anclas
// MEDIDOS con la sonda de padding fraccionario (§0.4 del plan). Ciclo 17
// Rev 2 (T4): B-TT10/B-TT11 ya no son guardias de rechazo (K2, decision
// (a)): renderizan y leen pixeles como B-TT1. Las guardias puras que
// quedan son B-TT12/B-TT13 (usan render_session_attempt y no leen
// pixeles; el frame persiste tras un render fallido).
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
           "<title>b0 text translate</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}
static std::string nested_page() {
    return page("<div style=\"display:block;transform:translate(10.5px,10px);\">"
                "<p style=\"transform:translate(20.25px,10px);\">ab</p></div>");
}
static std::string input_page() {
    // B-TT10: patrón B8 de la sonda del planificador (input value=ab).
    return page("<input type=\"text\" value=\"ab\" "
                "style=\"width:100px;transform:translate(50.5px,30px);\">");
}
static std::string gradient_page() {
    // B-TT11: mismo div de gradiente g1 que B-T12 del ciclo 10, con
    // translate fraccionario en vez de entero.
    return page("<div style=\"display:block;width:100px;padding-top:20px;padding-bottom:20px;"
                "background-image:linear-gradient(in srgb 90deg, red, blue);"
                "background-repeat:no-repeat;transform:translate(50.5px,30px);\"></div>");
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

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    // Regiones (§3.1/§3.2 del plan): D desplazada (40,28)-(90,60),
    // O origen (0,0)-(40,28), T total (0,0)-(200,100).
    // B-TT1: translate(50.5px,30px) -> texto en (50.5,30), 138 px MEDIDO.
    {
        B0SourceSession session(page("<p style=\"transform:translate(50.5px,30px);\">ab</p>"), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 40, 28, 90, 60, 138);
        expect_count(out.pixels, 0, 0, 40, 28, 0);
        expect_pixel(out.pixels, 57, 42, 32, 32, 32, 253);
    }
    // B-TT2: translate(50.25px,30px) -> 132 px MEDIDO.
    {
        B0SourceSession session(page("<p style=\"transform:translate(50.25px,30px);\">ab</p>"), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 40, 28, 90, 60, 132);
        expect_count(out.pixels, 0, 0, 40, 28, 0);
        expect_pixel(out.pixels, 57, 42, 32, 32, 32, 254);
    }
    // B-TT3: translate(0.5px,0px) solo-X -> 138 px de texto + 800 px de
    // thumb horizontal de raíz (ciclo 19, D2: rango de raíz 0.5px) = 938.
    {
        B0SourceSession session(page("<p style=\"transform:translate(0.5px,0px);\">ab</p>"), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 938);
        expect_pixel(out.pixels, 7, 12, 32, 32, 32, 253);
        expect_pixel(out.pixels, 100, 95, 70, 70, 70, 140);
    }
    // B-TT4: translate(50px,30.5px) solo-Y -> 136 px MEDIDO.
    {
        B0SourceSession session(page("<p style=\"transform:translate(50px,30.5px);\">ab</p>"), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 40, 28, 90, 60, 136);
        expect_count(out.pixels, 0, 0, 40, 28, 0);
        expect_pixel(out.pixels, 57, 42, 32, 32, 32, 255);
    }
    // B-TT5: anidadas div (10.5,10) + p (20.25,10) = total (30.75,20) ->
    // 131 px MEDIDO. El texto queda en x 30.75..50.75, y 25..37.
    {
        B0SourceSession session(nested_page(), regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 30, 20, 55, 40, 131);
        expect_count(out.pixels, 0, 0, 25, 24, 0);
        expect_pixel(out.pixels, 37, 32, 32, 32, 32, 252);
    }
    // B-TT6: translate(-0.5px,0px) negativo -> 138 px MEDIDO (derivado de
    // las máscaras medidas de P1, §0.4 del plan; la `b` cae en x=10..18).
    {
        B0SourceSession session(page("<p style=\"transform:translate(-0.5px,0px);\">ab</p>"), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 138);
        expect_pixel(out.pixels, 6, 12, 32, 32, 32, 253);
    }
    // B-TT7: opacity .5 + translate(50.5px,30px) -> 138 px MEDIDO;
    // ancla (57,42) = (16,16,16,127) MEDIDO (alfa 253 x 0.5 = 126.5 -> 127).
    {
        B0SourceSession session(page("<p style=\"opacity:.5;transform:translate(50.5px,30px);\">ab</p>"),
                                regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 40, 28, 90, 60, 138);
        expect_count(out.pixels, 0, 0, 40, 28, 0);
        expect_pixel(out.pixels, 57, 42, 16, 16, 16, 127);
    }
    // B-TT8: box-shadow + translate(50.5px,30px) -> ancla MEDIDO, sin
    // conteos (la sombra añade píxeles y su halo llega al origen).
    {
        B0SourceSession session(
            page("<p style=\"box-shadow:4px 4px 8px #000000;transform:translate(50.5px,30px);\">ab</p>"),
            regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 57, 42, 32, 32, 32, 253);
    }
    // B-TT9: dos <p> con 50.5 y 50.25 -> 270 = 138+132 MEDIDO, sin solape
    // (p1 y 35..47, p2 y 59..71; line-height 24 explícito) + 640 px de
    // thumb horizontal de raíz (ciclo 19, D2: translate +50.5px de los
    // dos <p>, rango 50.5) = 910.
    {
        B0SourceSession session(page("<p style=\"transform:translate(50.5px,30px);\">ab</p>"
                                     "<p style=\"transform:translate(50.25px,30px);\">ab</p>"),
                                regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 910);
        expect_count(out.pixels, 0, 0, 40, 52, 0);
        expect_pixel(out.pixels, 80, 95, 70, 70, 70, 140);
    }
    // B-TT10 (ciclo 17, Rev 2): input value=ab + translate(50.5px,30px) -> el
    // clip del control ya no rechaza (K2, decision (a)): renderiza el texto
    // "ab" (138 px MEDIDO, mismo ancla que B-TT1; la caja del control no
    // aporta pixeles no-transparentes en esta pagina).
    {
        B0SourceSession session(input_page(), regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 40, 28, 90, 60, 138);
        expect_count(out.pixels, 0, 0, 40, 28, 0);
        expect_pixel(out.pixels, 57, 42, 32, 32, 32, 253);
    }
    // B-TT11 (ciclo 17, Rev 2): gradiente g1 + translate(50.5px,30px) -> el
    // clip del fondo ya no rechaza (K2, decision (a)): renderiza el gradiente
    // (4040 px MEDIDO = 101x40; anclas MEDIDAS, byte-exacto como B-T12).
    // La nota PREDICTO de Rev 1 queda cerrada: B0 prepara el gradiente
    // igual que superficie (mismos 4040 px y mismos anclas, byte a byte).
    {
        B0SourceSession session(gradient_page(), regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 4040);
        expect_pixel(out.pixels, 51, 50, 3, 0, 252, 255);
        expect_pixel(out.pixels, 100, 50, 128, 0, 127, 255);
        expect_pixel(out.pixels, 149, 50, 252, 0, 3, 255);
        expect_pixel(out.pixels, 50, 50, 0, 0, 127, 128);
        expect_pixel(out.pixels, 150, 50, 127, 0, 0, 128);
    }
    // B-TT12 (guardia): translate(50.1px,30px) no múltiplo de 1/64 ->
    // grid() rechaza (B4 medido: -10/9/3).
    {
        B0SourceSession session(page("<p style=\"transform:translate(50.1px,30px);\">ab</p>"), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::unsupported);
    }
    // B-TT13 (guardia): padding-left:100px + translate(65437px,0px) (B6) ->
    // create ok + render unsupported. Caza la forma ingenua (Q2): con
    // raster_phase(current+dx_q) el create lanzaría LIMIT_EXCEEDED.
    {
        B0SourceSession session(
            page("<p style=\"padding-left:100px;transform:translate(65437px,0px);\">ab</p>"), regular, bold,
            Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::unsupported);
    }
    // B-TT14 (no-regresión): transform:none -> texto entero en origen,
    // 135 px, ancla 255 (A0 medido).
    {
        B0SourceSession session(page("<p style=\"transform:none;\">ab</p>"), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 135);
        expect_pixel(out.pixels, 7, 12, 32, 32, 32, 255);
    }
    std::cout << "b0 text translate B-TT1-B-TT14 PASS\n";
    return 0;
}
