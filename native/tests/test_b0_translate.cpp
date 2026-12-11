// Ciclo 10: translate en la sesión B0 (§4.2 del plan).
// Espejo de G1–G8 del ciclo 05, con la sesión B0SourceSession directa (C++),
// render con render_a8 + masks() (patrón test_b0_box_shadow.cpp y
// test_b0_opacity.cpp). Píxeles BGRA, byte-exacto (1 LSB es defecto, no
// tolerancia). Uso: test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf]. Viewport:
// 200x100; div .box en (0,0,100,40) salvo B-T5/B-T8/B-T9. Cuerpo
// transparente (Q4). La fila B-T13.13 usa los bytes embebidos de
// background_image_fixtures.h (patrón test_b0_background_image.cpp:46-51);
// sin PNG en disco.
#ifdef NDEBUG
#error Assertions required
#endif
#include "background_image_fixtures.h"
#include "../src/rendering/html_ltr/b0_source_session.h"
#include "../src/rendering/html_ltr/image_registry.h"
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
           "<title>b0 translate</title><style>"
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
           "<title>b0 translate body</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block;" +
           body_css +
           "}"
           ".box{display:block;" +
           box_css +
           "}</style></head><body><div class=\"box\"></div></body></html>";
}
static std::string html_page(const std::string& html_css, const std::string& box_css) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 translate html</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap;" +
           html_css +
           "}"
           "body{display:block}"
           ".box{display:block;" +
           box_css +
           "}</style></head><body><div class=\"box\"></div></body></html>";
}
static std::string nested_page() {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 translate nested</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           ".outer{display:block;background-color:#ff0000;width:100px;padding-top:20px;padding-bottom:20px;transform:translate(10px,10px);}"
           ".inner{display:block;background-color:#0000ff;width:50px;padding-top:10px;padding-bottom:10px;transform:translate(20px,10px);}"
           "</style></head><body><div class=\"outer\"><div class=\"inner\"></div></div></body></html>";
}
static std::string input_page() {
    // Patrón de test_b0_opacity.cpp:74-83, SIN el background-color:#ffffff
    // del body (Q4: cuerpo transparente). Sin atributo `value`: el input
    // pinta solo su caja (m4 de la Rev 2 del plan).
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 translate input</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body><input type=\"text\" style=\"width:100px;padding-top:20px;padding-bottom:20px;background-color:#ff0000;transform:translate(50px,30px)\"></body></html>";
}
static std::shared_ptr<const ImageRegistry> registry_with(const char* name, const unsigned char* bytes,
                                                          std::size_t n) {
    auto registry = std::make_shared<ImageRegistry>();
    assert(registry->add(name, bytes, n) == AETHER_OK);
    return registry;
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
    const std::string box = "width:100px;padding-top:20px;padding-bottom:20px;background-color:#ff0000;";

    // B-T1: ancla T1 (sonda del planificador): div rojo 100x40,
    // translate(50px,30px) -> (50,30,150,70).
    {
        B0SourceSession session(page(box + "transform:translate(50px,30px)"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 60, 40, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 10, 10, 0, 0, 0, 0);
        expect_pixel(rendered.pixels, 149, 69, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 150, 70, 0, 0, 0, 0);
    }
    // B-T2: translate(-20px,-10px) -> caja recortada (0,0,80,30).
    {
        B0SourceSession session(page(box + "transform:translate(-20px,-10px)"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 0, 0, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 79, 29, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 80, 30, 0, 0, 0, 0);
    }
    // B-T3: translateX(100px).
    {
        B0SourceSession session(page(box + "transform:translateX(100px)"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 100, 20, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 199, 39, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 99, 20, 0, 0, 0, 0);
    }
    // B-T4: translateY(50px).
    {
        B0SourceSession session(page(box + "transform:translateY(50px)"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 50, 50, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 50, 89, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 50, 90, 0, 0, 0, 0);
    }
    // B-T5: anidadas (outer (10,10) + inner (20,10), composición por suma;
    // presupuesto T5 = 47.000, §2.3 del plan). Geometría: outer rojo 100x40
    // con padding 20; inner en la content-box (0,20)-(50,40), total
    // (30,40)-(80,60): (35,45) azul, (15,35) rojo (fuera del inner).
    // Desviación D1: el §2.6 del plan prescribía el outer sin fondo ni
    // tamaño ni padding, con lo que (35,45) y (15,35) daban transparente;
    // C pone el outer de la página T5 de la sonda (única verdad de terreno
    // medida, failures=0) para que B-T5 mida lo mismo que T5.
    {
        B0SourceSession session(nested_page(), regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 35, 45, 255, 0, 0, 255);
        expect_pixel(rendered.pixels, 15, 35, 0, 0, 255, 255);
    }
    // B-T6: translateZ(0) -> identidad.
    {
        B0SourceSession session(page(box + "transform:translateZ(0)"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 50, 20, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 150, 50, 0, 0, 0, 0);
    }
    // B-T7: translate(50.5px,30px) sin texto -> rc=0 (el -14 de máscara
    // solo muerde si el texto renderizaría, §1.4 del plan).
    {
        B0SourceSession session(page(box + "transform:translate(50.5px,30px)"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 60, 40, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 10, 10, 0, 0, 0, 0);
    }
    // B-T8: input con translate. Geometría pura, sin texto: la input_page
    // no lleva atributo `value` (m4 de la Rev 2); el input pinta solo su
    // caja 100x40 en (0,0) trasladada (50,30). C los verifica por ejecución.
    {
        B0SourceSession session(input_page(), regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 149, 69, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 60, 69, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 5, 5, 0, 0, 0, 0);
    }
    // B-T9: transform en <body> (píxeles de S-T8) -> rc=0.
    {
        B0SourceSession session(body_page("transform:translate(50px,30px)",
                                          "width:100px;padding-top:20px;padding-bottom:20px;background-color:#ff0000"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 60, 40, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 10, 10, 0, 0, 0, 0);
    }
    // B-T10: transform en <html> -> STYLE / UNSUPPORTED (regla del Cambio 2).
    expect_b0_error(html_page("transform:translate(50px,30px)",
                              "width:100px;padding-top:20px;padding-bottom:20px;background-color:#ff0000"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE,
                    AETHER_B0_REASON_UNSUPPORTED);
    // B-T11: translate(40000px,0px) translate(40000px,0px) -> TRANSPORT /
    // INVARIANT (ciclo 19, D3: acumulado 80000 > 65536, pero el chequeo
    // de rango de raíz de `build_scroll` dispara primero (-14,
    // TRANSPORT, INVARIANT)).
    expect_b0_error(page(box + "transform:translate(40000px,0px) translate(40000px,0px)"), regular, bold,
                    AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT, AETHER_B0_REASON_INVARIANT);
    // B-T12: gradiente g1 + translate(50px,30px) (§2.3 del plan).
    {
        B0SourceSession session(page("width:100px;padding-top:20px;padding-bottom:20px;background-image:linear-gradient(in srgb 90deg, red, blue);background-repeat:no-repeat;transform:translate(50px,30px)"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 100, 50, 129, 0, 126, 255);
        expect_pixel(rendered.pixels, 60, 40, 27, 0, 228, 255);
    }
    // B-T13: 13 admitidos + 16 rechazados (espejo de B-S10 del ciclo 09).
    {
        const std::string admitted[13] = {
            "transform:none",
            "transform:translate(50px,30px)",
            "transform:translateX(50px)",
            "transform:translateY(30px)",
            "transform:translateZ(0)",
            "transform:translate(0)",
            "transform:translate(0,0)",
            "transform:TRANSLATE(50PX,30PX)",
            "transform:translate(10px,10px) translate(20px,10px)",
            "transform:translate(65436px,0px)",
            "transform:translate(65033px,0px)",
            "opacity:.5;transform:translate(50px,30px)",
            "transform:translate(50px,30px)",
        };
        for (int k = 0; k < 13; ++k) {
            if (k == 12) {
                // Fila 13: background-image + translate (m5 de la Rev 2).
                // Página SIN background-color (el único rojo es el de la
                // imagen); la sesión registra red1 con los bytes embebidos
                // de background_image_fixtures.h. Píxeles MEDIDOS por A en
                // superficie (sonda build-probe-rev2/probe_rev2.c).
                B0SourceSession session(page("width:100px;padding-top:20px;padding-bottom:20px;background-image:url('red1.png');background-repeat:repeat;transform:translate(50px,30px)"),
                                        regular, bold, Viewport{200, 100, 1});
                session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
                auto rendered = render_session(session);
                assert(rendered.sequence == 1);
                expect_pixel(rendered.pixels, 60, 40, 0, 0, 255, 255);
                expect_pixel(rendered.pixels, 10, 10, 0, 0, 0, 0);
                expect_pixel(rendered.pixels, 149, 69, 0, 0, 255, 255);
                expect_pixel(rendered.pixels, 150, 70, 0, 0, 0, 0);
                continue;
            }
            B0SourceSession session(page(box + admitted[k]), regular, bold, Viewport{200, 100, 1});
            auto rendered = render_session(session);
            assert(rendered.sequence == 1);
            switch (k) {
                case 0: {
                    // `none` -> frame byte-idéntico al control sin transform
                    // (patrón B-S7 del ciclo 09).
                    B0SourceSession no_transform(page(box), regular, bold, Viewport{200, 100, 1});
                    auto control = render_session(no_transform);
                    assert(rendered.pixels == control.pixels);
                    expect_pixel(rendered.pixels, 50, 20, 0, 0, 255, 255);
                    expect_pixel(rendered.pixels, 150, 50, 0, 0, 0, 0);
                    break;
                }
                case 1: expect_pixel(rendered.pixels, 60, 40, 0, 0, 255, 255); break;
                case 2: expect_pixel(rendered.pixels, 100, 20, 0, 0, 255, 255); break;
                case 3:
                    expect_pixel(rendered.pixels, 50, 40, 0, 0, 255, 255);
                    expect_pixel(rendered.pixels, 50, 20, 0, 0, 0, 0);
                    break;
                case 4: expect_pixel(rendered.pixels, 50, 20, 0, 0, 255, 255); break;
                case 5: expect_pixel(rendered.pixels, 50, 20, 0, 0, 255, 255); break;
                case 6: expect_pixel(rendered.pixels, 50, 20, 0, 0, 255, 255); break;
                case 7: expect_pixel(rendered.pixels, 60, 40, 0, 0, 255, 255); break;
                case 8:
                    expect_pixel(rendered.pixels, 40, 30, 0, 0, 255, 255);
                    expect_pixel(rendered.pixels, 10, 10, 0, 0, 0, 0);
                    break;
                case 9: expect_pixel(rendered.pixels, 10, 10, 0, 0, 0, 0); break;
                case 10: expect_pixel(rendered.pixels, 10, 10, 0, 0, 0, 0); break;
                case 11:
                    // DERIVADO (R5 del plan): rojo #ff0000 con opacity .5
                    // sobre transparente: R=round(255x0.5)=128, A=128.
                    // C lo verifica por ejecución.
                    expect_pixel(rendered.pixels, 60, 40, 0, 0, 128, 128);
                    break;
            }
        }
        const std::string rejected[16] = {
            "transform:scale(2)",
            "transform:rotate(45deg)",
            "transform:skewX(10deg)",
            "transform:matrix(1,0,0,1,0,0)",
            "transform:translateZ(1px)",
            "transform:translate(65537px,0px)",
            "transform:translate(50em,30px)",
            "transform:translate(50%,30px)",
            "transform:translate(50px,30px,10px)",
            "transform:translate()",
            "transform:translate (50px,30px)",
            "transform:translate(calc(50px),30px)",
            "transform:translate(50px 30px)",
            "transform:none translate(50px)",
            "transform:translate(50px,30px) none",
            "transform:translate(50px,30px) scale(2)",
        };
        for (int k = 0; k < 16; ++k) {
            expect_b0_error(page(box + rejected[k]), regular, bold, AETHER_ERROR_UNSUPPORTED,
                            AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
        }
    }
    std::cout << "b0 translate B-T1-B-T13 PASS\n";
    return 0;
}
