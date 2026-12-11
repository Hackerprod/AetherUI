// Ciclo 15: contenedores de scroll vertical, offset 0, + `height` px en
// cajas de bloque no-raiz, en la sesion B0 (§3.2 del plan). Espejo de
// test_b0_scroll.cpp (B0SourceSession directa (C++), render con
// render_a8 + masks(), render_session_attempt para los exitos y
// expect_b0_error para los triples de create).
// Pixeles BGRA, byte-exacto (1 LSB es defecto, no tolerancia). El doble
// blend de B-V9 pinnea el valor MEDIDO (102,102,153,255) exacto
// (§4.0e R1, desviacion D1; el derivado era (102,102,154,255)). Uso:
// test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf]. Viewport: 200x100.
// Conteos y anclas MEDIDOS con el metodo del gemelo (§0.4 del plan).
// Las guardias no leen pixeles (el frame persiste tras un render
// fallido). B-V9/B-V11 pinnean los anclas de S-V9/S-V11; px(96,12) de
// B-V9 pinnea el valor MEDIDO (102,102,153,255) (desviacion D1).
// Ninguna fila debe dar -10/3/4 ni -14 post-cambio, salvo B-V17
// (-10/3/4, previsto, Q6) (§3.2).
#ifdef NDEBUG
#error Assertions required
#endif
#include "../src/rendering/html_ltr/b0_source_session.h"
#include "../src/rendering/software/software_renderer.h"
#include <aether/aether.h>
#include <aether/aether_b0_source.h>
#include <cassert>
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
           "<title>b0 scroll vertical</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}
static std::string page_body_style(const std::string& body_style, const std::string& body) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 scroll vertical</title><style>"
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
           "<title>b0 scroll vertical</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}
static const char* kParasV =
    "<p style=\"background-color:#ff0000;\">ab</p>"
    "<p style=\"background-color:#ff0000;\">ab</p>"
    "<p style=\"background-color:#ff0000;\">ab</p>";
static std::string scroll100v(const std::string& style) {
    return "<div style=\"width:100px;" + style + ";\">" + kParasV + "</div>";
}
static void expect_pixel(const std::vector<uint8_t>& pixels, int x, int y, uint8_t b, uint8_t g, uint8_t r,
                         uint8_t a) {
    const auto* p = pixels.data() + (std::size_t(y) * 200 + std::size_t(x)) * 4;
    assert(p[0] == b && p[1] == g && p[2] == r && p[3] == a);
}
// P0-01a (Cambio 10): conteo de no-transparentes del marco completo
// (espejo de expect_count/expect_b0_pixels de test_b0_scale.cpp).
static int count_nontransparent(const std::vector<uint8_t>& pixels, int width, int x0, int y0, int x1, int y1) {
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * std::size_t(width) + std::size_t(x)) * 4;
            if (p[3] != 0) ++n;
        }
    return n;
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
// P0-01a (Cambio 10): exige el total de pixeles no transparentes del
// marco completo (espejo de expect_b0_pixels de test_b0_scale.cpp).
static void expect_b0_pixels(const std::string& html, const std::vector<unsigned char>& regular,
                             const std::vector<unsigned char>& bold, int expected) {
    B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
    auto out = render_session_attempt(session);
    assert(out.status == s::Status::ok);
    assert(out.sequence == 1);
    const int n = count_nontransparent(out.pixels, 200, 0, 0, 200, 100);
    if (n != expected) std::fprintf(stderr, "count B-V: got %d expected %d\n", n, expected);
    assert(n == expected);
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

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    // B-V1: height:40px + overflow-y:scroll -> rc=0; px(96,12)=W2v;
    // px(95,30)=rojo (sin track).
    {
        B0SourceSession session(page(scroll100v("height:40px;overflow-y:scroll")), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 96, 12, 70, 70, 185, 255);
        expect_pixel(out.pixels, 95, 30, 0, 0, 255, 255);
    }
    // B-V2: height:40px + overflow-y:auto -> rc=0; igual que B-V1.
    {
        B0SourceSession session(page(scroll100v("height:40px;overflow-y:auto")), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 96, 12, 70, 70, 185, 255);
        expect_pixel(out.pixels, 95, 30, 0, 0, 255, 255);
    }
    // B-V3: height:40px + overflow-y:hidden -> rc=0; px(96,12)=rojo
    // (sin chrome).
    {
        B0SourceSession session(page(scroll100v("height:40px;overflow-y:hidden")), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 96, 12, 0, 0, 255, 255);
    }
    // B-V4: height:40px + overflow-y:clip -> rc=0; igual que B-V3.
    {
        B0SourceSession session(page(scroll100v("height:40px;overflow-y:clip")), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 96, 12, 0, 0, 255, 255);
    }
    // B-V5: height:40px sola -> rc=0; px(50,50)=rojo (pinta mas alla).
    {
        B0SourceSession session(page(scroll100v("height:40px")), regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 50, 50, 0, 0, 255, 255);
    }
    // B-V6: height:40px + overflow:visible -> rc=0; igual que B-V5.
    {
        B0SourceSession session(page(scroll100v("height:40px;overflow:visible")), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 50, 50, 0, 0, 255, 255);
    }
    // B-V7: height:40px + overflow-y:scroll, fondo rojo, 1 parrafo
    // (cabe) -> rc=0; thumb de track entero sobre rojo (W2v en y=12
    // y en y=30).
    {
        const std::string html = page(
            "<div style=\"width:100px;height:40px;overflow-y:scroll;background-color:#ff0000;\">"
            "<p>ab</p></div>");
        B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 96, 12, 70, 70, 185, 255);
        expect_pixel(out.pixels, 96, 30, 70, 70, 185, 255);
    }
    // B-V8: overflow-y:scroll SIN height -> rc=0; el thumb llena el
    // track entero (72px): px(96,60) es thumb.
    {
        B0SourceSession session(page(scroll100v("overflow-y:scroll")), regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 96, 12, 70, 70, 185, 255);
        expect_pixel(out.pixels, 96, 60, 70, 70, 185, 255);
    }
    // B-V9: anidado (igual que S-V9) -> rc=0; px(96,12) doble blend
    // MEDIDO (102,102,153,255) exacto (§4.0e R1, desviacion D1);
    // px(96,30)=solo thumb exterior; px(50,30)=rojo.
    {
        const std::string html = page(
            "<div style=\"width:100px;height:40px;overflow-y:scroll;\"><div "
            "style=\"width:100px;height:40px;overflow-y:scroll;\">" +
            std::string(kParasV) + "</div></div>");
        B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 96, 12, 102, 102, 153, 255);
        expect_pixel(out.pixels, 96, 30, 70, 70, 185, 255);
        expect_pixel(out.pixels, 50, 30, 0, 0, 255, 255);
    }
    // B-V10: controles: boton type="button" "ok" dentro del contenedor
    // con scroll -> rc=0; px(11,5)=(15,15,153,255) [§4.0b ciclo 14];
    // px(96,12)=W2v.
    {
        const std::string html =
            page("<div style=\"width:100px;height:40px;overflow-y:scroll;\"><div "
                 "style=\"background-color:#ff0000;width:100px;padding-top:0px;padding-bottom:16px;\">"
                 "<button type=\"button\">ok</button></div></div>");
        B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 11, 5, 15, 15, 153, 255);
        expect_pixel(out.pixels, 96, 12, 70, 70, 185, 255);
    }
    // B-V11: scroll + texto + translate(0px,0.5px) (igual que S-V11)
    // -> rc=0; px(6,13) y px(8,13)=W4v (fase de mascara en Y);
    // px(96,12)=W2v; px(180,13)=transparente (clip).
    {
        const std::string html = page(
            "<div style=\"width:100px;height:40px;overflow-y:scroll;background-color:#ff0000;\">"
            "<p style=\"transform:translate(0px,0.5px);\">ab ab ab ab ab ab ab ab</p>"
            "<div style=\"background-color:#ff0000;width:100px;padding-top:20px;padding-bottom:20px;\"></div>"
            "</div>");
        B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 6, 13, 21, 21, 105, 255);
        expect_pixel(out.pixels, 8, 13, 11, 11, 176, 255);
        expect_pixel(out.pixels, 96, 12, 70, 70, 185, 255);
        expect_pixel(out.pixels, 180, 13, 0, 0, 0, 0);
    }
    // B-V12 (P0-01a, Cambio 10): height:40px en body -> rc=0, pixels
    // 14400 (Rev 4, D5: expect_b0_pixels cuenta no-transparentes, no
    // rojos); anclas (5,5)/(5,50) azules, (5,95) transparente.
    expect_b0_pixels(page_body_style("height:40px", kParasV), regular, bold, 14400);
    {
        B0SourceSession session(page_body_style("height:40px", kParasV), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        expect_pixel(out.pixels, 5, 5, 0, 0, 255, 255);
        expect_pixel(out.pixels, 5, 50, 0, 0, 255, 255);
        expect_pixel(out.pixels, 5, 95, 0, 0, 0, 0);
    }
    // B-V13 (P0-01a, Cambio 10): height:40px en html -> rc=0, pixels
    // 14400 (igual que B-V12); mismas anclas.
    expect_b0_pixels(page_html_style("height:40px", kParasV), regular, bold, 14400);
    {
        B0SourceSession session(page_html_style("height:40px", kParasV), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        expect_pixel(out.pixels, 5, 5, 0, 0, 255, 255);
        expect_pixel(out.pixels, 5, 50, 0, 0, 255, 255);
        expect_pixel(out.pixels, 5, 95, 0, 0, 0, 0);
    }
    // B-V14 (guardia): input tipado con height:40px dentro del
    // contenedor -> create -10/4/3 (guardia puerta 8; el DOM pasa
    // con type="text", §4.0b C1/C2).
    expect_b0_error(page("<div style=\"width:100px;height:40px;overflow-y:scroll;\">"
                         "<input type=\"text\" value=\"ab\" style=\"height:40px\"></div>"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE,
                    AETHER_B0_REASON_UNSUPPORTED);
    // B-V15 (guardia): height:0px + overflow-y:scroll -> create
    // -10/4/3 (guardia Q6: subset admite, verify_style rechaza por
    // rango).
    expect_b0_error(page(scroll100v("height:0px;overflow-y:scroll")), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED);
    // B-V16 (guardia): height:2049px + overflow-y:scroll -> create
    // -10/4/3 (guardia Q6).
    expect_b0_error(page(scroll100v("height:2049px;overflow-y:scroll")), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED);
    // B-V17 (guardia): height:8193px + overflow-y:scroll -> create
    // -10/3/4 (guardia Q6: el subset rechaza >8192).
    expect_b0_error(page(scroll100v("height:8193px;overflow-y:scroll")), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    // B-V18: overflow:scroll (ambos ejes, igual que S-V18) -> rc=0;
    // px(56,12)=W2v; px(12,36)=W2; px(56,36)=W5v; px(50,36)=rojo
    // (sin track).
    {
        const std::string html = page(
            "<div style=\"width:60px;height:40px;overflow:scroll;\">"
            "<div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div>"
            "<p style=\"background-color:#ff0000;\">ab</p>"
            "<p style=\"background-color:#ff0000;\">ab</p></div>");
        B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 56, 12, 70, 70, 185, 255);
        expect_pixel(out.pixels, 12, 36, 70, 70, 185, 255);
        expect_pixel(out.pixels, 56, 36, 36, 36, 220, 255);
        expect_pixel(out.pixels, 50, 36, 0, 0, 255, 255);
    }
    // B-V19: overflow:scroll clip (igual que S-V19) -> rc=0;
    // px(12,36)=W2; px(56,12)=rojo (sin thumb vertical);
    // px(56,36)=rojo (sin esquina).
    {
        const std::string html = page(
            "<div style=\"width:60px;height:40px;overflow:scroll clip;\">"
            "<div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div>"
            "<p style=\"background-color:#ff0000;\">ab</p>"
            "<p style=\"background-color:#ff0000;\">ab</p></div>");
        B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 12, 36, 70, 70, 185, 255);
        expect_pixel(out.pixels, 56, 12, 0, 0, 255, 255);
        expect_pixel(out.pixels, 56, 36, 0, 0, 255, 255);
    }
    // B-V20: overflow-y:auto SIN height -> rc=0; px(96,12)=rojo (auto
    // sin desborde NO publica chrome).
    {
        B0SourceSession session(page(scroll100v("overflow-y:auto")), regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_pixel(out.pixels, 96, 12, 0, 0, 255, 255);
    }
    std::cout << "b0 scroll vertical B-V1-B-V20 PASS\n";
    return 0;
}
