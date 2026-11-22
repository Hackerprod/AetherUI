// Ciclo 09: box-shadow en la sesión B0 (§4.2 del plan).
// Espejo de G1–G8 del ciclo 04, con la sesión B0SourceSession directa (C++),
// render con render_a8 + masks() (patrón test_b0_gradient.cpp y
// test_b0_opacity.cpp). Sin fixtures de imagen: las sombras son
// procedurales. Píxeles BGRA, byte-exacto (1 LSB es defecto, no tolerancia).
// Uso: test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf]. Viewport: 200x100;
// div .box en (0,0,100,40) salvo B-S8/B-S11/B-S13. Cuerpo transparente (Q4).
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
           "<title>b0 box-shadow</title><style>"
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
           "<title>b0 box-shadow body</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block;" +
           body_css +
           "}"
           ".box{display:block;" +
           box_css +
           "}</style></head><body><div class=\"box\"></div></body></html>";
}
static std::string input_page() {
    // Patrón de test_b0_opacity.cpp:74-83, SIN el background-color:#ffffff
    // del body (Q4: cuerpo transparente).
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 box-shadow input</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body><input type=\"text\" style=\"width:100px;padding-top:20px;padding-bottom:20px;background-color:#ff0000;box-shadow:4px 4px 8px #000000\"></body></html>";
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

    // B-S1: ancla T0 (sonda del planificador): div rojo 100x40, sombra 4/4/8.
    {
        B0SourceSession session(page(box + "box-shadow:4px 4px 8px #000000"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 50, 20, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 140);
        expect_pixel(rendered.pixels, 104, 20, 0, 0, 0, 115);
        expect_pixel(rendered.pixels, 108, 20, 0, 0, 0, 33);
        expect_pixel(rendered.pixels, 112, 20, 0, 0, 0, 4);
        expect_pixel(rendered.pixels, 150, 50, 0, 0, 0, 0);
    }
    // B-S2: blur 0, bordes duros. (50,43)/(50,44) DERIVADOS de S-S2 del
    // scout (cuerpo blanco: (50,43) negro, (50,44) blanco) -> transparente:
    // (50,43) opaco, (50,44) transparente. C los verifica por ejecución.
    {
        B0SourceSession session(page(box + "box-shadow:4px 4px 0 #000000"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 50, 20, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 255);
        expect_pixel(rendered.pixels, 104, 20, 0, 0, 0, 0);
        expect_pixel(rendered.pixels, 50, 43, 0, 0, 0, 255);
        expect_pixel(rendered.pixels, 50, 44, 0, 0, 0, 0);
    }
    // B-S3: spread 2 (T1).
    {
        B0SourceSession session(page(box + "box-shadow:4px 4px 0 2px #000000"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 105, 20, 0, 0, 0, 255);
        expect_pixel(rendered.pixels, 106, 20, 0, 0, 0, 0);
        expect_pixel(rendered.pixels, 50, 45, 0, 0, 0, 255);
        expect_pixel(rendered.pixels, 50, 46, 0, 0, 0, 0);
    }
    // B-S4: dos sombras, orden de pintado (T7a/T7b). La primera de la lista
    // se pinta primero: roja encima deja R=4 en (108,20); negra encima
    // deja negro puro.
    {
        B0SourceSession session(page(box + "box-shadow:0 0 8px #ff0000, 12px 0 0 #000000"), regular,
                                bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 108, 20, 0, 0, 4, 255);
        expect_pixel(rendered.pixels, 110, 20, 0, 0, 1, 255);
        expect_pixel(rendered.pixels, 112, 20, 0, 0, 0, 0);
    }
    {
        B0SourceSession session(page(box + "box-shadow:12px 0 0 #000000, 0 0 8px #ff0000"), regular,
                                bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 108, 20, 0, 0, 0, 255);
        expect_pixel(rendered.pixels, 110, 20, 0, 0, 0, 255);
        expect_pixel(rendered.pixels, 112, 20, 0, 0, 0, 0);
    }
    // B-S5: sin color -> currentColor #202020 (T8), no negro.
    {
        B0SourceSession session(page(box + "color:#202020;box-shadow:4px 4px 0"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 103, 20, 32, 32, 32, 255);
    }
    // B-S6: alfa 0.5 sobre transparente -> (0,0,0,128) (T9).
    {
        B0SourceSession session(page(box + "box-shadow:4px 4px 0 #00000080"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 128);
    }
    // B-S7: `none` -> frame byte-idéntico al control sin sombra
    // (patrón B-O4 del ciclo 08).
    {
        B0SourceSession no_shadow(page(box), regular, bold, Viewport{200, 100, 1});
        auto a = render_session(no_shadow);
        B0SourceSession none(page(box + "box-shadow:none"), regular, bold, Viewport{200, 100, 1});
        auto b = render_session(none);
        assert(a.pixels == b.pixels);
        expect_pixel(b.pixels, 50, 20, 0, 0, 255, 255);
        expect_pixel(b.pixels, 103, 20, 0, 0, 0, 0);
    }
    // B-S8: input con sombra. (103,20) DERIVADO de B-S1 (misma geometría
    // de caja); (5,5) DERIVADO del patrón B-O8. C los verifica por ejecución.
    {
        B0SourceSession session(input_page(), regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 140);
        expect_pixel(rendered.pixels, 5, 5, 0, 0, 255, 255);
    }
    // B-S9: border-radius 8px + sombra -> STYLE / UNSUPPORTED (regla de
    // radio 0, Cambio 2a). Sin la regla el observable sería create rc=0 +
    // render -10/9/3 (§4.0a), NO -14/8/7.
    expect_b0_error(page(box + "border-radius:8px;box-shadow:4px 4px 8px #000000"), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED);
    // B-S10: 11 admitidos + 16 rechazados (espejo de G8 del ciclo 04).
    {
        const std::string admitted[11] = {
            "box-shadow:none",
            "box-shadow:4px 4px 8px #000000",
            "box-shadow:4px 4px 0 2px #000000",
            "box-shadow:0 0 0 #000",
            "box-shadow:4px 4px 1px #000000",
            "box-shadow:4px 4px 64px #000000",
            "box-shadow:8192px 0 0 #000000",
            "box-shadow:4.5px 4px 0 #000000",
            "box-shadow:4px 4px 8px red",
            "box-shadow:4px 4px 8px transparent",
            "box-shadow:4px 4px 8px #000",
        };
        for (int k = 0; k < 11; ++k) {
            B0SourceSession session(page(box + admitted[k]), regular, bold, Viewport{200, 100, 1});
            auto rendered = render_session(session);
            assert(rendered.sequence == 1);
            switch (k) {
                case 0: expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 0); break;
                case 1: expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 140); break;
                case 2: expect_pixel(rendered.pixels, 105, 20, 0, 0, 0, 255); break;
                case 3: expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 0); break;
                case 4:
                    expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 205);
                    expect_pixel(rendered.pixels, 104, 20, 0, 0, 0, 50);
                    break;
                case 5:
                    expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 60);
                    expect_pixel(rendered.pixels, 108, 20, 0, 0, 0, 53);
                    expect_pixel(rendered.pixels, 150, 50, 0, 0, 0, 6);
                    break;
                case 6:
                    expect_pixel(rendered.pixels, 50, 20, 0, 0, 255, 255);
                    expect_pixel(rendered.pixels, 150, 50, 0, 0, 0, 0);
                    break;
                case 7:
                    expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 255);
                    expect_pixel(rendered.pixels, 104, 20, 0, 0, 0, 128);
                    break;
                case 8: expect_pixel(rendered.pixels, 103, 20, 0, 0, 140, 140); break;
                case 9: expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 0); break;
                case 10: expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 140); break;
            }
        }
        const std::string rejected[16] = {
            "box-shadow:inset 4px 4px 8px #000000",
            "box-shadow:4px #000000",
            "box-shadow:4px 4px 8px 2px 1px #000000",
            "box-shadow:4 4 8 #000000",
            "box-shadow:4px 4px 0.5px #000000",
            "box-shadow:4px 4px 65px #000000",
            "box-shadow:8193px 4px 8px #000000",
            "box-shadow:4px 4px 8px 8193px #000000",
            "box-shadow:4px 4px -1px #000000",
            "box-shadow:4px 4px 8px #gggggg",
            "box-shadow:4px 4px 8px red blue",
            "box-shadow:4px 4px 0 #000000, inset 4px 4px 0 #000000",
            "box-shadow:4px 4px 8px rgb(0,0,0)",
            "box-shadow:",
            "background:4px 4px 8px #000000",
            "box-shadow:4em 4px 8px #000000",
        };
        for (int k = 0; k < 16; ++k) {
            expect_b0_error(page(box + rejected[k]), regular, bold, AETHER_ERROR_UNSUPPORTED,
                            AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
        }
    }
    // B-S11: .box vacío sin padding ni ancho + sombra -> rc=0,
    // transparente (T11).
    {
        B0SourceSession session(page("box-shadow:4px 4px 8px #000000"), regular, bold,
                                Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 0, 0, 0, 0, 0, 0);
    }
    // B-S12: gradiente + sombra (Q5, T12).
    {
        B0SourceSession session(page("width:100px;padding-top:20px;padding-bottom:20px;background-image:linear-gradient(in srgb 90deg, red, blue);background-repeat:no-repeat;box-shadow:4px 4px 8px #000000"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 50, 20, 129, 0, 126, 255);
        expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 140);
        expect_pixel(rendered.pixels, 104, 20, 0, 0, 0, 115);
        expect_pixel(rendered.pixels, 150, 50, 0, 0, 0, 0);
    }
    // B-S13: sombra en <body> (T13, DERIVADO de superficie; C lo verifica
    // por ejecución en B0). Si el builder la rechazase, es desviación a
    // reportar con el mecanismo exacto (§1.5), no un fallo a "arreglar"
    // quitando el caso.
    {
        B0SourceSession session(body_page("box-shadow:4px 4px 8px #000000",
                                          "width:100px;padding-top:20px;padding-bottom:20px;background-color:#ff0000"),
                                regular, bold, Viewport{200, 100, 1});
        auto rendered = render_session(session);
        assert(rendered.sequence == 1);
        expect_pixel(rendered.pixels, 50, 20, 0, 0, 255, 255);
        expect_pixel(rendered.pixels, 103, 20, 0, 0, 0, 0);
        expect_pixel(rendered.pixels, 150, 45, 0, 0, 0, 90);
        expect_pixel(rendered.pixels, 150, 50, 0, 0, 0, 13);
    }
    std::cout << "b0 box-shadow B-S1-B-S13 PASS\n";
    return 0;
}
