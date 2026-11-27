// Ciclo 12: <img> (primera rebanada: width/height explícitos) en la sesión B0
// (§3.2 del plan). Patrón test_b0_background_image.cpp (helper b0_page con
// bloque <style>) + test_b0_text_translate.cpp (render_session_attempt).
// Píxeles BGRA, byte-exacto. Uso: test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf].
// Viewport: 200x100. Los valores rgbw2 y dos-imgs se transfieren desde
// superficie (§0.4 del plan: mismo payload prep::Image, mismo render_a8);
// el resto es MEDIDO por las sondas de A (B1p/B3q/B4p/B5p/B6p, K2/K3/K5).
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
static std::string b0_page(const std::string& extra_style, const std::string& body) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 img</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}" +
           extra_style +
           "</style></head><body>" + body + "</body></html>";
}
static std::shared_ptr<const ImageRegistry> registry_with(const char* name, const unsigned char* bytes,
                                                          std::size_t n) {
    auto registry = std::make_shared<ImageRegistry>();
    assert(registry->add(name, bytes, n) == AETHER_OK);
    return registry;
}
static std::shared_ptr<const ImageRegistry> registry_both() {
    auto registry = std::make_shared<ImageRegistry>();
    assert(registry->add("red1.png", kRed1Png, sizeof(kRed1Png)) == AETHER_OK);
    assert(registry->add("rgbw2.png", kRgbw2Png, sizeof(kRgbw2Png)) == AETHER_OK);
    return registry;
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
// Fila de rechazo en create(): pinnea el triple exacto (status/stage/reason);
// command_index >= 0 pinnea además el índice del comando en el diagnóstico.
static void expect_create_error(const std::string& html, const std::vector<unsigned char>& regular,
                                const std::vector<unsigned char>& bold,
                                const std::shared_ptr<const ImageRegistry>& registry, aether_status_t status,
                                uint32_t stage, uint32_t reason, int command_index = -1) {
    B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
    if (registry) session.set_image_registry(registry);
    bool thrown = false;
    try {
        (void)session.prepare();
    } catch (const B0SourceError& e) {
        thrown = true;
        assert(e.status == status);
        assert(e.stage == stage);
        assert(e.reason == reason);
        if (command_index >= 0) assert(e.command_index == static_cast<uint64_t>(command_index));
    }
    assert(thrown);
}

static const uint8_t kSvgBytes[] = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"1\" height=\"1\"></svg>";

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    const std::string pic = ".pic{display:block;width:100px;height:40px}";
    // B-I1: red1, style inline.
    {
        B0SourceSession session(b0_page("", "<img src=\"red1.png\" style=\"width:100px;height:40px\">"), regular,
                                bold, Viewport{200, 100, 1});
        session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 4000);
        expect_pixel(out.pixels, 0, 0, 0, 0, 255, 255);
        expect_pixel(out.pixels, 99, 39, 0, 0, 255, 255);
    }
    // B-I2: rgbw2, clase .pic (transferencia §0.4 del plan).
    {
        B0SourceSession session(b0_page(pic, "<img src=\"rgbw2.png\" class=\"pic\">"), regular, bold,
                                Viewport{200, 100, 1});
        session.set_image_registry(registry_with("rgbw2.png", kRgbw2Png, sizeof(kRgbw2Png)));
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        expect_count(out.pixels, 0, 0, 200, 100, 4000);
        expect_pixel(out.pixels, 0, 0, 0, 0, 255, 255);
        expect_pixel(out.pixels, 99, 0, 0, 255, 0, 255);
        expect_pixel(out.pixels, 0, 39, 255, 0, 0, 255);
        expect_pixel(out.pixels, 99, 39, 255, 255, 255, 255);
        expect_pixel(out.pixels, 50, 20, 134, 130, 128, 255);
    }
    // B-I3: padding anidado (B3q del plan): outer con padding-top/left 10px.
    {
        B0SourceSession session(
            b0_page(".outer{display:block;padding-top:10px;padding-left:10px}" + pic,
                    "<div class=\"outer\"><img src=\"red1.png\" class=\"pic\"></div>"),
            regular, bold, Viewport{200, 100, 1});
        session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        expect_count(out.pixels, 0, 0, 200, 100, 4000);
        expect_count(out.pixels, 10, 10, 110, 50, 4000);
        expect_pixel(out.pixels, 0, 0, 0, 0, 0, 0);
        expect_pixel(out.pixels, 99, 0, 0, 0, 0, 0);
    }
    // B-I4: translate entero (50,30).
    {
        B0SourceSession session(
            b0_page(".pic{display:block;width:100px;height:40px;transform:translate(50px,30px)}",
                    "<img src=\"red1.png\" class=\"pic\">"),
            regular, bold, Viewport{200, 100, 1});
        session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        expect_count(out.pixels, 0, 0, 200, 100, 4000);
        expect_pixel(out.pixels, 50, 30, 0, 0, 255, 255);
        expect_pixel(out.pixels, 0, 0, 0, 0, 0, 0);
    }
    // B-I5: translate fraccionario (50.5,30) — FLIP a rc=0 (K2 del plan).
    {
        B0SourceSession session(
            b0_page(".pic{display:block;width:100px;height:40px;transform:translate(50.5px,30px)}",
                    "<img src=\"red1.png\" class=\"pic\">"),
            regular, bold, Viewport{200, 100, 1});
        session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        expect_count(out.pixels, 0, 0, 200, 100, 4040);
        expect_pixel(out.pixels, 50, 30, 0, 0, 128, 128);
        expect_pixel(out.pixels, 51, 30, 0, 0, 255, 255);
        expect_pixel(out.pixels, 150, 69, 0, 0, 128, 128);
    }
    // B-I6: translate fraccionario (50.5,30.5) — FLIP a rc=0 (K5 del plan).
    {
        B0SourceSession session(
            b0_page(".pic{display:block;width:100px;height:40px;transform:translate(50.5px,30.5px)}",
                    "<img src=\"red1.png\" class=\"pic\">"),
            regular, bold, Viewport{200, 100, 1});
        session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        expect_count(out.pixels, 0, 0, 200, 100, 4141);
        expect_pixel(out.pixels, 50, 30, 0, 0, 64, 64);
        expect_pixel(out.pixels, 51, 30, 0, 0, 128, 128);
    }
    // B-I7: opacity .5.
    {
        B0SourceSession session(b0_page(".pic{display:block;width:100px;height:40px;opacity:.5}",
                                        "<img src=\"red1.png\" class=\"pic\">"),
                                regular, bold, Viewport{200, 100, 1});
        session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        expect_pixel(out.pixels, 0, 0, 0, 0, 128, 128);
    }
    // B-I8: dos imgs (red1 + rgbw2, transferencia §0.4 del plan).
    {
        B0SourceSession session(b0_page(pic, "<img src=\"red1.png\" class=\"pic\"><img src=\"rgbw2.png\" "
                                             "class=\"pic\">"),
                                regular, bold, Viewport{200, 100, 1});
        session.set_image_registry(registry_both());
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        expect_count(out.pixels, 0, 0, 200, 100, 8000);
        expect_pixel(out.pixels, 0, 0, 0, 0, 255, 255);
        expect_pixel(out.pixels, 0, 40, 0, 0, 255, 255);
        expect_pixel(out.pixels, 99, 79, 255, 255, 255, 255);
    }
    // B-I9: sin tamaño -> STYLE/UNSUPPORTED.
    expect_create_error(b0_page("", "<img src=\"red1.png\">"), regular, bold,
                        registry_with("red1.png", kRed1Png, sizeof(kRed1Png)), AETHER_ERROR_UNSUPPORTED,
                        AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED);
    // B-I10: atributos HTML de tamaño -> DOM/UNSUPPORTED.
    expect_create_error(b0_page("", "<img src=\"red1.png\" width=\"100\" height=\"40\">"), regular, bold,
                        registry_with("red1.png", kRed1Png, sizeof(kRed1Png)), AETHER_ERROR_UNSUPPORTED,
                        AETHER_B0_STAGE_DOM, AETHER_B0_REASON_UNSUPPORTED);
    // B-I11: srcset -> DOM/UNSUPPORTED.
    expect_create_error(b0_page("", "<img src=\"red1.png\" srcset=\"red1.png 1x\">"), regular, bold,
                        registry_with("red1.png", kRed1Png, sizeof(kRed1Png)), AETHER_ERROR_UNSUPPORTED,
                        AETHER_B0_STAGE_DOM, AETHER_B0_REASON_UNSUPPORTED);
    // B-I12: src no registrado -> PREPARATION/UNSUPPORTED, command_index==3
    // (MEDIDO §4.0c, D1: el plan predecía 2 con 5 comandos, pero la lista real
    // es de 7 — body, div e img emiten chunk, style_node_id es secuencial por
    // documento y >0 para todo elemento — e IMAGE cae en índice 3).
    expect_create_error(
        b0_page("", "<div><img src=\"missing.png\" style=\"width:100px;height:40px\"></div>"), regular, bold,
        registry_with("red1.png", kRed1Png, sizeof(kRed1Png)), AETHER_ERROR_UNSUPPORTED,
        AETHER_B0_STAGE_PREPARATION, AETHER_B0_REASON_UNSUPPORTED, 3);
    // B-I13: bytes SVG -> PARSE_FAILED (assert directo al registro).
    {
        auto registry = std::make_shared<ImageRegistry>();
        assert(registry->add("x.svg", kSvgBytes, sizeof(kSvgBytes) - 1) == AETHER_ERROR_PARSE_FAILED);
    }
    // B-I14: img en <p> -> DOM/UNSUPPORTED.
    expect_create_error(b0_page("", "<p><img src=\"red1.png\" style=\"width:100px;height:40px\"></p>"), regular,
                        bold, registry_with("red1.png", kRed1Png, sizeof(kRed1Png)), AETHER_ERROR_UNSUPPORTED,
                        AETHER_B0_STAGE_DOM, AETHER_B0_REASON_UNSUPPORTED);
    // B-I15: <img ... /> autocierre -> renderiza (parser tolerante, §0.2 C5).
    {
        B0SourceSession session(b0_page("", "<img src=\"red1.png\" style=\"width:100px;height:40px\" />"), regular,
                                bold, Viewport{200, 100, 1});
        session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        expect_count(out.pixels, 0, 0, 200, 100, 4000);
        expect_pixel(out.pixels, 0, 0, 0, 0, 255, 255);
        expect_pixel(out.pixels, 99, 39, 0, 0, 255, 255);
    }
    // B-I16: <img ...></img> explícito -> renderiza (parser tolerante, §0.2 C5).
    {
        B0SourceSession session(b0_page("", "<img src=\"red1.png\" style=\"width:100px;height:40px\"></img>"),
                                regular, bold, Viewport{200, 100, 1});
        session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        expect_count(out.pixels, 0, 0, 200, 100, 4000);
        expect_pixel(out.pixels, 0, 0, 0, 0, 255, 255);
        expect_pixel(out.pixels, 99, 39, 0, 0, 255, 255);
    }
    // B-I17: .pic{height:9000px} fuera de tope 8192 -> CSS/CSS_LOSS.
    expect_create_error(
        b0_page(".pic{display:block;width:100px;height:9000px}", "<img src=\"red1.png\" class=\"pic\">"), regular,
        bold, registry_with("red1.png", kRed1Png, sizeof(kRed1Png)), AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS,
        AETHER_B0_REASON_CSS_LOSS);
    std::cout << "b0 img B-I1-B-I17 PASS\n";
    return 0;
}
