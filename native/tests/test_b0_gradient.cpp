// Ciclo 06: gradientes lineales g1 en la sesión B0 (§4.2 del plan).
// Espejo de G1–G8 del ciclo 03, con la sesión B0SourceSession directa (C++),
// render con render_a8 + masks() (patrón aether_b0_source.cpp y
// test_b0_background_image.cpp). Sin fixtures de imagen: los gradientes son
// procedurales. Píxeles BGRA, byte-exacto (1 LSB es defecto, no tolerancia).
// Uso: test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf]. Viewport: 200x100;
// div .box en (0,0,100,40) salvo B5/B10.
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
static std::string page(const std::string& box_css) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>bg gradient</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           ".box{display:block;" +
           box_css +
           "}</style></head><body><div class=\"box\"></div></body></html>";
}
static std::string body_page(const std::string& body_css, const std::string& box_css) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>bg gradient body</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block;" +
           body_css +
           "}"
           ".box{display:block;" +
           box_css +
           "}</style></head><body><div class=\"box\"></div></body></html>";
}
struct Rendered {
    std::vector<uint8_t> pixels;
    uint64_t sequence = 0;
};
static Rendered render_session(B0SourceSession& session) {
    const auto& frame = session.prepare();
    FrameStore store;
    assert(store.resize({200, 100, 1}) == FrameStatus::ok);
    auto result = s::render_a8(store, frame, session.masks(), nullptr);
    assert(result.status == s::Status::ok);
    std::optional<Frame> f;
    assert(store.copy_confirmed(f) == FrameStatus::ok && f);
    return {f->pixels, f->sequence};
}
static void expect_pixel(const std::vector<uint8_t>& pixels, int x, int y, uint8_t b, uint8_t g, uint8_t r,
                         uint8_t a) {
    const auto* p = pixels.data() + (std::size_t(y) * 200 + std::size_t(x)) * 4;
    assert(p[0] == b && p[1] == g && p[2] == r && p[3] == a);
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

    // B1: 90deg, 2 paradas, no-repeat -> píxeles de S-G1.
    {
        B0SourceSession session(page("width:100px;padding-top:20px;padding-bottom:20px;background-image:linear-gradient(in srgb 90deg, red, blue);background-repeat:no-repeat"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 0, 0, 1, 0, 254, 255);
        expect_pixel(rendered.pixels, 50, 20, 129, 0, 126, 255);
        expect_pixel(rendered.pixels, 99, 39, 254, 0, 1, 255);
        expect_pixel(rendered.pixels, 0, 39, 1, 0, 254, 255);
        expect_pixel(rendered.pixels, 150, 50, 0, 0, 0, 0);
    }
    // B2: 3 paradas, verde al 50.3% (cruza la columna x=50). `green` CSS es
    // #008000, no lima (§2.3). (50,20) es píxel de borde: valor de sonda.
    {
        B0SourceSession session(page("width:100px;padding-top:20px;padding-bottom:20px;background-image:linear-gradient(in srgb 90deg, red, green 50.3%, blue)"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 25, 20, 0, 65, 126, 255);
        expect_pixel(rendered.pixels, 75, 20, 129, 63, 0, 255);
        expect_pixel(rendered.pixels, 50, 20, 1, 127, 0, 255);
        expect_pixel(rendered.pixels, 0, 0, 0, 1, 252, 255);
        expect_pixel(rendered.pixels, 99, 39, 252, 1, 0, 255);
    }
    // B3: sin dirección (vertical por defecto).
    {
        B0SourceSession session(page("width:100px;padding-top:20px;padding-bottom:20px;background-image:linear-gradient(in srgb, red, blue)"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 50, 0, 3, 0, 252, 255);
        expect_pixel(rendered.pixels, 50, 20, 131, 0, 124, 255);
        expect_pixel(rendered.pixels, 50, 39, 252, 0, 3, 255);
        expect_pixel(rendered.pixels, 0, 20, 131, 0, 124, 255);
    }
    // B4: 37deg (trampa cardinal: se admite, ciclo 03 G8).
    {
        B0SourceSession session(page("width:100px;padding-top:20px;padding-bottom:20px;background-image:linear-gradient(in srgb 37deg, red, blue)"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 0, 0, 88, 0, 167, 255);
        expect_pixel(rendered.pixels, 50, 20, 127, 0, 128, 255);
        expect_pixel(rendered.pixels, 99, 39, 167, 0, 88, 255);
        expect_pixel(rendered.pixels, 99, 0, 253, 0, 2, 255);
        expect_pixel(rendered.pixels, 0, 39, 2, 0, 253, 255);
    }
    // B5: gradiente en body -> propagación al canvas (200x100).
    {
        B0SourceSession session(body_page("background-image:linear-gradient(in srgb 90deg, red, blue)",
                                          "width:100px;padding-top:20px;padding-bottom:20px"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 0, 0, 1, 0, 254, 255);
        expect_pixel(rendered.pixels, 100, 50, 128, 0, 127, 255);
        expect_pixel(rendered.pixels, 199, 99, 254, 0, 1, 255);
    }
    // B6: gradiente + size cover + repeat -> mismos píxeles que B1
    // (1 baldosa, §2.2).
    {
        B0SourceSession session(page("width:100px;padding-top:20px;padding-bottom:20px;background-image:linear-gradient(in srgb 90deg, red, blue);background-size:cover;background-repeat:repeat"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 0, 0, 1, 0, 254, 255);
        expect_pixel(rendered.pixels, 50, 20, 129, 0, 126, 255);
        expect_pixel(rendered.pixels, 99, 39, 254, 0, 1, 255);
    }
    // B7: gradiente + size 200px (explícito) -> STYLE / UNSUPPORTED (regla
    // de tamaño, Cambio 2c; espejo del Cambio 3 del ciclo 03).
    expect_b0_error(page("width:100px;padding-top:20px;padding-bottom:20px;background-image:linear-gradient(in srgb 90deg, red, blue);background-size:200px"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED);
    // B7b: gradiente + size 0.001px -> STYLE / UNSUPPORTED. Fila
    // condicionada a la sonda §4.0: el compilador genérico acepta 0.001px
    // (sonda probe_b7b_premise: imagen + 0.001px -> PREPARATION, no
    // CSS_LOSS), así que el rechazo viene de la regla de tamaño, no del
    // compilador. 0.001px es el caso que discrimina el modo de fallo.
    expect_b0_error(page("width:100px;padding-top:20px;padding-bottom:20px;background-image:linear-gradient(in srgb 90deg, red, blue);background-size:0.001px"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED);
    // B8: gradiente + border-radius 8px -> STYLE / UNSUPPORTED (espejo de
    // B4 del test de imagen, Cambio 2b).
    expect_b0_error(page("width:100px;padding-top:20px;padding-bottom:20px;border-radius:8px;background-image:linear-gradient(in srgb 90deg, red, blue)"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED);
    // B9: 9 sub-casos, cada uno su propia sesión, todos gradiente
    // malformado o no-g1 -> CSS / CSS_LOSS (puerta 1, b0_subset=false).
    const std::string grad = "background-image:linear-gradient(in srgb 90deg, red, blue);";
    const std::string box = "width:100px;padding-top:20px;padding-bottom:20px;";
    expect_b0_error(page(box + "background-image:linear-gradient(90deg, red, blue)"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    expect_b0_error(page(box + "background-image:linear-gradient(to top right, red, blue)"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    expect_b0_error(page(box + "background-image:linear-gradient(in srgb 90deg, red)"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    expect_b0_error(page(box + "background-image:linear-gradient(in srgb 90deg, red 10000px, blue)"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    expect_b0_error(page(box + "background-image:linear-gradient(in srgb 90deg, red 2em, blue)"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    {
        // 65 paradas (g1 admite <=64): construidas por programa.
        std::string many = "background-image:linear-gradient(in srgb 90deg";
        for (int i = 0; i < 65; ++i) many += ", red " + std::to_string(i) + "%";
        many += ");";
        expect_b0_error(page(box + many),
                        regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    }
    expect_b0_error(page(box + "background:linear-gradient(in srgb 90deg, red, blue)"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    expect_b0_error(page(box + grad + "background-repeat:repeat repeat-x"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    expect_b0_error(page(box + grad + "background-size:200px 200px"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    // B10: .box vacío sin padding (100x0) + gradiente -> rc=0, transparente
    // (Cambio 6 del ciclo 03: el validate salta la capa de área cero).
    {
        B0SourceSession session(page("width:100px;background-image:linear-gradient(in srgb 90deg, red, blue)"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 0, 0, 0, 0, 0, 0);
    }
    // B11: gradiente + position 100px + no-repeat -> la baldosa queda fuera
    // del área: validate lanza -> INTERNAL / TRANSPORT / INVARIANT
    // (mecanismo verificado en superficie, S-G12: rc=-14; límite
    // documentado, compartido con superficie, no defecto de este ciclo).
    expect_b0_error(page(box + grad + "background-position:100px;background-repeat:no-repeat"),
                    regular, bold, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT, AETHER_B0_REASON_INVARIANT);
    std::cout << "b0 gradient B1-B11 PASS\n";
    return 0;
}
