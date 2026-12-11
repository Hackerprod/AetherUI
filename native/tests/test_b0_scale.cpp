// Ciclo 16: escala entera 2 en la sesion B0 (§3.2 del plan). Espejo de
// test_b0_scroll.cpp (B0SourceSession directa (C++), render con render_a8
// + masks(), render_session_attempt_vp para los exitos y expect_b0_error
// para los triples de create). Pixeles BGRA, byte-exacto (1 LSB es
// defecto, no tolerancia). Uso: test [DejaVuSans.ttf]
// [DejaVuSans-Bold.ttf]. Conteos y anclas MEDIDOS con el metodo del
// gemelo (§0.4 del plan). BC-3: bbox medida en §4.0e R-texto (regla ±1
// por borde). BC-8: triple medido en §4.0e R-trans: (-10, CSS,
// CSS_LOSS) por la puerta 1 (:350), no (-10, STYLE, UNSUPPORTED).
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
           "<title>b0 scale</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}

// Ciclo 21: variante con reglas extra tras las reglas UA (el plan §2.3 usa
// reglas <style> para html{font-size:...}, body{...} e img{...}; a igualdad
// de especificidad la regla posterior gana, como en P-B7).
static std::string page_style(const std::string& body, const std::string& extra) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 scale</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}" + extra +
           "</style></head><body>" + body + "</body></html>";
}
static const char* kRed200 =
    "<div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div>";
static std::string scroll60(const std::string& overflow) {
    return "<div style=\"width:60px;" + overflow + ";\">" + kRed200 + "</div>";
}
static std::shared_ptr<const ImageRegistry> registry_with(const char* name, const unsigned char* bytes,
                                                          size_t size) {
    auto registry = std::make_shared<ImageRegistry>();
    assert(registry->add(name, bytes, size) == AETHER_OK);
    return registry;
}
static void expect_pixel(const std::vector<uint8_t>& pixels, int width, int x, int y, uint8_t b, uint8_t g,
                         uint8_t r, uint8_t a) {
    const auto* p = pixels.data() + (std::size_t(y) * std::size_t(width) + std::size_t(x)) * 4;
    if (!(p[0] == b && p[1] == g && p[2] == r && p[3] == a))
        std::fprintf(stderr, "pixel %d,%d got %u,%u,%u,%u expected %u,%u,%u,%u\n", x, y, p[0], p[1], p[2], p[3],
                     b, g, r, a);
    assert(p[0] == b && p[1] == g && p[2] == r && p[3] == a);
}
static int count_nontransparent(const std::vector<uint8_t>& pixels, int width, int x0, int y0, int x1, int y1) {
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * std::size_t(width) + std::size_t(x)) * 4;
            if (p[3] != 0) ++n;
        }
    return n;
}
static void expect_count(const std::vector<uint8_t>& pixels, int width, int x0, int y0, int x1, int y1,
                         int expected) {
    const int n = count_nontransparent(pixels, width, x0, y0, x1, y1);
    if (n != expected)
        std::fprintf(stderr, "count (%d,%d)-(%d,%d): got %d expected %d\n", x0, y0, x1, y1, n, expected);
    assert(n == expected);
}
static int count_color(const std::vector<uint8_t>& pixels, int width, uint8_t b, uint8_t g, uint8_t r,
                       uint8_t a) {
    int n = 0;
    for (std::size_t i = 0; i + 3 < pixels.size(); i += 4)
        if (pixels[i] == b && pixels[i + 1] == g && pixels[i + 2] == r && pixels[i + 3] == a) ++n;
    (void)width;
    return n;
}
struct RenderAttempt {
    std::vector<uint8_t> pixels;
    uint64_t sequence = 0;
    s::Status status = s::Status::ok;
};
static RenderAttempt render_session_attempt_vp(B0SourceSession& session, Viewport vp) {
    const auto& frame = session.prepare();
    FrameStore store;
    assert(store.resize({vp.width, vp.height, vp.dpi}) == FrameStatus::ok);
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
// Ciclo 21: renderiza una pagina y exige el total de pixeles no transparentes
// del marco completo (espejo de expect_count de la ruta superficie).
static void expect_b0_pixels(const std::string& html, const std::vector<unsigned char>& regular,
                             const std::vector<unsigned char>& bold, Viewport vp, int expected) {
    B0SourceSession session(html, regular, bold, vp);
    auto out = render_session_attempt_vp(session, vp);
    assert(out.status == s::Status::ok);
    assert(out.sequence == 1);
    expect_count(out.pixels, vp.width, 0, 0, vp.width, vp.height, expected);
}

// Ciclo 21: como expect_b0_error pero con registro de imagen (BC-24: el
// <img> con src="red1.png" debe fallar en verify_style, no por falta de imagen).
// El registro es el mismo patron que BC-5 (registry_with + kRed1Png); la
// excepcion es B0SourceError, como en expect_b0_error y test_b0_img.cpp.
static void expect_b0_error_img(const std::string& html, const std::vector<unsigned char>& regular,
                                const std::vector<unsigned char>& bold, aether_status_t status,
                                uint32_t stage, uint32_t reason, Viewport vp) {
    B0SourceSession session(html, regular, bold, vp);
    session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
    try {
        (void)session.prepare();
    } catch (const B0SourceError& e) {
        assert(e.status == status && e.stage == stage && e.reason == reason);
        return;
    }
    assert(false && "expected B0SourceError");
}
static void expect_b0_error(const std::string& html, const std::vector<unsigned char>& regular,
                            const std::vector<unsigned char>& bold, aether_status_t status, uint32_t stage,
                            uint32_t reason, Viewport vp) {
    B0SourceSession session(html, regular, bold, vp);
    bool thrown = false;
    try {
        (void)session.prepare();
    } catch (const B0SourceError& e) {
        thrown = true;
        if (e.status != status || e.stage != stage || e.reason != reason)
            std::fprintf(stderr, "triple: got (%d,%u,%u) expected (%d,%u,%u)\n", e.status, e.stage, e.reason,
                         status, stage, reason);
        assert(e.status == status);
        assert(e.stage == stage);
        assert(e.reason == reason);
    }
    assert(thrown);
}
static aether_status_t create_v3_checked(const std::string& html, const std::vector<unsigned char>& regular,
                                         const std::vector<unsigned char>& bold, int w, int h,
                                         uint32_t quarters, aether_b0_source_diagnostic_v1* diag_out) {
    aether_b0_source_options_v2 o{};
    o.struct_size = sizeof(o);
    o.version = 2;
    o.regular_font = regular.data();
    o.regular_font_size = regular.size();
    o.bold_font = bold.data();
    o.bold_font_size = bold.size();
    aether_b0_source_diagnostic_v1 d{};
    d.struct_size = sizeof(d);
    d.version = 1;
    aether_b0_source_t session = nullptr;
    const aether_status_t st =
        aether_b0_source_create_v3(w, h, html.data(), html.size(), &o, quarters, &session, &d);
    if (diag_out) *diag_out = d;
    if (st == AETHER_OK) {
        assert(aether_b0_source_render(session, &d) == AETHER_OK);
        assert(aether_b0_source_destroy(session) == AETHER_OK);
    }
    return st;
}

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    const std::string div_hi =
        page("<div style=\"background-color:#ff0000;width:100px;height:50px;\"></div><p>Hi</p>");
    // BC-1 (create_v3 publico): create_v3(200,100,page,8) + render + copy
    // -> rc=0, frame 400x200, sequence 1.
    {
        aether_b0_source_options_v2 o{};
        o.struct_size = sizeof(o);
        o.version = 2;
        o.regular_font = regular.data();
        o.regular_font_size = regular.size();
        o.bold_font = bold.data();
        o.bold_font_size = bold.size();
        aether_b0_source_diagnostic_v1 d{};
        d.struct_size = sizeof(d);
        d.version = 1;
        aether_b0_source_t session = nullptr;
        assert(aether_b0_source_create_v3(200, 100, div_hi.data(), div_hi.size(), &o, 8, &session, &d) ==
               AETHER_OK);
        assert(d.status == AETHER_OK);
        assert(aether_b0_source_render(session, &d) == AETHER_OK);
        aether_b0_source_frame_info_v1 info{};
        info.struct_size = sizeof(info);
        info.version = 1;
        assert(aether_b0_source_copy_frame(session, &info, nullptr, 0) == AETHER_OK);
        assert(info.width == 400 && info.height == 200 && info.sequence == 1);
        std::vector<uint8_t> pixels(info.byte_count);
        assert(aether_b0_source_copy_frame(session, &info, pixels.data(), pixels.size()) == AETHER_OK);
        assert(aether_b0_source_destroy(session) == AETHER_OK);
        expect_count(pixels, 400, 0, 0, 400, 200, 20302);
    }
    // BC-2 (guardia quarters publica; T3 del ciclo 17):
    // create_v3(200,100,page,3) -> -6, INPUT, ARGUMENT (la guardia de
    // create_v3; 5/6 son validos desde el ciclo 17).
    {
        aether_b0_source_diagnostic_v1 d{};
        assert(create_v3_checked(div_hi, regular, bold, 200, 100, 3, &d) == AETHER_ERROR_INVALID_ARGUMENT);
        assert(d.status == AETHER_ERROR_INVALID_ARGUMENT);
        assert(d.stage == AETHER_B0_STAGE_INPUT);
        assert(d.reason == AETHER_B0_REASON_ARGUMENT);
    }
    // BC-3 (gemelo B0): sesion Viewport{400,200,2}, div 100x50 rojo +
    // <p>Hi</p> 16px/24px -> rc=0, total 20302, bbox del texto
    // (3..29,110..135) (§4.0e R-texto; si difiere mas de ±1 por borde,
    // STOP).
    {
        B0SourceSession session(div_hi, regular, bold, Viewport{400, 200, 2});
        auto out = render_session_attempt_vp(session, Viewport{400, 200, 2});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 400, 0, 0, 400, 200, 20302);
        // El bbox del texto excluye el div (y=0..99): se mide en la
        // banda y=100..199 (el div ocupa 100 fisicos arriba).
        int lo_x = 400, lo_y = 200, hi_x = -1, hi_y = -1;
        for (int y = 100; y < 200; ++y)
            for (int x = 0; x < 400; ++x) {
                const auto* p = out.pixels.data() + (std::size_t(y) * 400 + std::size_t(x)) * 4;
                if (p[3] != 0) {
                    if (x < lo_x) lo_x = x;
                    if (x > hi_x) hi_x = x;
                    if (y < lo_y) lo_y = y;
                    if (y > hi_y) hi_y = y;
                }
            }
        if (lo_x != 3 || lo_y != 110 || hi_x != 29 || hi_y != 135)
            std::fprintf(stderr, "BC-3 bbox texto: got (%d..%d,%d..%d) expected (3..29,110..135)\n", lo_x,
                         hi_x, lo_y, hi_y);
        assert(lo_x == 3 && lo_y == 110 && hi_x == 29 && hi_y == 135);
    }
    // BC-4 (scroll B0, por reglas): sesion Viewport{400,200,2}, pagina
    // S-1 (B0) -> rc=0, total 9600, thumb interior px(18,75)=
    // (70,70,185,255), px(24,72) rojo (mismas anclas que SC-3).
    {
        B0SourceSession session(page(scroll60("overflow-x:scroll")), regular, bold, Viewport{400, 200, 2});
        auto out = render_session_attempt_vp(session, Viewport{400, 200, 2});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 400, 0, 0, 400, 200, 9600);
        expect_pixel(out.pixels, 400, 18, 75, 70, 70, 185, 255);
        expect_pixel(out.pixels, 400, 24, 72, 0, 0, 255, 255);
    }
    // BC-5 (img B0): sesion Viewport{400,200,2}, <img src="red1.png"
    // style="width:100px;height:40px"> con set_image_registry ->
    // rc=0, rojo 16000.
    {
        B0SourceSession session(page("<img src=\"red1.png\" style=\"width:100px;height:40px\">"), regular,
                                bold, Viewport{400, 200, 2});
        session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
        auto out = render_session_attempt_vp(session, Viewport{400, 200, 2});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        const int red = count_color(out.pixels, 400, 0, 0, 255, 255);
        if (red != 16000) std::fprintf(stderr, "BC-5 rojo: got %d expected 16000\n", red);
        assert(red == 16000);
    }
    // BC-6 (gradiente B0 1024 CSS): sesion Viewport{2048,2048,2}, div
    // 1024x1024 con linear-gradient(in srgb 90deg, red, blue) -> rc=0,
    // total 4194304 (B0 no tiene tope 2048; el fisico 2048x2048 es
    // 16 MiB).
    {
        B0SourceSession session(page("<div style=\"background-image:linear-gradient(in srgb 90deg, red, "
                                     "blue);width:1024px;height:1024px;\"></div>"),
                                regular, bold, Viewport{2048, 2048, 2});
        auto out = render_session_attempt_vp(session, Viewport{2048, 2048, 2});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        // El frame fisico es 2048x2048 (16 MiB, plan §3.2: "el fisico
        // 2048x2048 es 16 MiB"): el ancho es 2048, no 4096. La version
        // anterior contaba con ancho 4096 y leia 4x fuera del vector
        // (segfault en expect_count).
        assert(out.pixels.size() == std::size_t(2048) * 2048 * 4);
        expect_count(out.pixels, 2048, 0, 0, 2048, 2048, 4194304);
    }
    // BC-7 (guardia dpi en sesion; T3 del ciclo 17): sesion
    // Viewport{250,125,1.25} con la pagina de BC-3 -> rc=0 (render
    // directo de div_hi en Viewport{250,125,1.25}, pixels.size() ==
    // 250*125*4); sesion Viewport{200,100,1.75} -> -10, INPUT,
    // UNSUPPORTED (el dpi 1.75 queda fuera de {1,1.25,1.5,2}; la fila
    // con 1.25 valido se mueve a BF-10 del test de escalas
    // fraccionarias).
    {
        B0SourceSession session(div_hi, regular, bold, Viewport{250, 125, 1.25});
        auto out = render_session_attempt_vp(session, Viewport{250, 125, 1.25});
        assert(out.status == s::Status::ok);
        assert(out.pixels.size() == std::size_t(250) * 125 * 4);
    }
    expect_b0_error(page(scroll60("overflow-x:scroll")), regular, bold, AETHER_ERROR_UNSUPPORTED,
                    AETHER_B0_STAGE_INPUT, AETHER_B0_REASON_UNSUPPORTED, Viewport{200, 100, 1.75});
    // BC-8 (guardia transform:scale B0): sesion Viewport{400,200,2},
    // pagina con transform:scale(2) -> create -10. Triple MEDIDO
    // (-10, CSS, CSS_LOSS): el rechazo llega en la fase CSS por la
    // puerta 1 (b0_source_stylesheets_accepted, :350), antes del gate
    // de verify_style :294-295 que el plan predecia (STYLE,
    // UNSUPPORTED). El plan §4.0e R-trans ordena pinnear el medido;
    // la fila de rc=-10 no cambia.
    expect_b0_error(page("<div style=\"background-color:#ff0000;width:100px;height:50px;"
                         "transform:scale(2);\"></div>"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS,
                    AETHER_B0_REASON_CSS_LOSS, Viewport{400, 200, 2});

    // BC-9 (ciclo 21): <p style="font-size:1rem;">Hi</p> -> OK pixels=112 (q4) / 302 (q8).
    expect_b0_pixels(page("<p style=\"font-size:1rem;\">Hi</p>"), regular, bold, Viewport{200, 100, 1}, 112);
    expect_b0_pixels(page("<p style=\"font-size:1rem;\">Hi</p>"), regular, bold, Viewport{400, 200, 2}, 302);
    // BC-10 (ciclo 21): <p style="font-size:2em;line-height:2em;">Hi</p> -> OK pixels=302 (q4 solo).
    expect_b0_pixels(page("<p style=\"font-size:2em;line-height:2em;\">Hi</p>"), regular, bold, Viewport{200, 100, 1}, 302);
    // BC-11 (ciclo 21): html{font-size:20px} + <p style="font-size:1rem;">Hi</p> -> 148/496.
    expect_b0_pixels(page_style("<p style=\"font-size:1rem;\">Hi</p>", "html{font-size:20px}"), regular, bold, Viewport{200, 100, 1}, 148);
    expect_b0_pixels(page_style("<p style=\"font-size:1rem;\">Hi</p>", "html{font-size:20px}"), regular, bold, Viewport{400, 200, 2}, 496);
    // BC-12 (ciclo 21): div rojo width:1rem;height:50px -> 800/3200.
    expect_b0_pixels(page("<div style=\"background-color:#ff0000;width:1rem;height:50px;\"></div>"), regular, bold, Viewport{200, 100, 1}, 800);
    expect_b0_pixels(page("<div style=\"background-color:#ff0000;width:1rem;height:50px;\"></div>"), regular, bold, Viewport{400, 200, 2}, 3200);
    // BC-13 (ciclo 21): div rojo width:100px;height:2rem -> 3200/12800.
    expect_b0_pixels(page("<div style=\"background-color:#ff0000;width:100px;height:2rem;\"></div>"), regular, bold, Viewport{200, 100, 1}, 3200);
    expect_b0_pixels(page("<div style=\"background-color:#ff0000;width:100px;height:2rem;\"></div>"), regular, bold, Viewport{400, 200, 2}, 12800);
    // BC-14 (ciclo 21): dos divs rojos — primero 100x20, segundo 100x50 margin-top:1rem -> 7000/28000.
    // (D2 Rev 4: mismo fixture que SC-19; el hueco de 16px es observable tambien en B0.)
    expect_b0_pixels(page("<div style=\"background-color:#ff0000;width:100px;height:20px;\"></div><div style=\"background-color:#ff0000;width:100px;height:50px;margin-top:1rem;\"></div>"), regular, bold, Viewport{200, 100, 1}, 7000);
    expect_b0_pixels(page("<div style=\"background-color:#ff0000;width:100px;height:20px;\"></div><div style=\"background-color:#ff0000;width:100px;height:50px;margin-top:1rem;\"></div>"), regular, bold, Viewport{400, 200, 2}, 28000);
    // BC-15 (ciclo 21): div rojo 100x50 padding-left:1em;font-size:20px -> 6000/24000.
    expect_b0_pixels(page("<div style=\"background-color:#ff0000;width:100px;height:50px;padding-left:1em;font-size:20px;\"></div>"), regular, bold, Viewport{200, 100, 1}, 6000);
    expect_b0_pixels(page("<div style=\"background-color:#ff0000;width:100px;height:50px;padding-left:1em;font-size:20px;\"></div>"), regular, bold, Viewport{400, 200, 2}, 24000);
    // BC-16 (ciclo 21): <p style="font-size:16px;line-height:2em;">Hi</p> -> 112/302; sub-caso 2rem mismo total.
    expect_b0_pixels(page("<p style=\"font-size:16px;line-height:2em;\">Hi</p>"), regular, bold, Viewport{200, 100, 1}, 112);
    expect_b0_pixels(page("<p style=\"font-size:16px;line-height:2em;\">Hi</p>"), regular, bold, Viewport{400, 200, 2}, 302);
    expect_b0_pixels(page("<p style=\"font-size:16px;line-height:2rem;\">Hi</p>"), regular, bold, Viewport{200, 100, 1}, 112);
    expect_b0_pixels(page("<p style=\"font-size:16px;line-height:2rem;\">Hi</p>"), regular, bold, Viewport{400, 200, 2}, 302);
    // BC-17 (ciclo 21): div rojo 100x50 border-width:1rem solido negro -> 10824/43296.
    expect_b0_pixels(page("<div style=\"background-color:#ff0000;width:100px;height:50px;border-width:1rem;border-style:solid;border-color:#000000;\"></div>"), regular, bold, Viewport{200, 100, 1}, 10824);
    expect_b0_pixels(page("<div style=\"background-color:#ff0000;width:100px;height:50px;border-width:1rem;border-style:solid;border-color:#000000;\"></div>"), regular, bold, Viewport{400, 200, 2}, 43296);
    // BC-18 (ciclo 21): <p style="font-size:1REM;">Hi</p> -> 112/302. D-CASE.
    expect_b0_pixels(page("<p style=\"font-size:1REM;\">Hi</p>"), regular, bold, Viewport{200, 100, 1}, 112);
    expect_b0_pixels(page("<p style=\"font-size:1REM;\">Hi</p>"), regular, bold, Viewport{400, 200, 2}, 302);
    // BC-19 (ciclo 21): html{font-size:1.25rem} + div rojo width:1rem -> 1000/4000. D-ROOT.
    expect_b0_pixels(page_style("<div style=\"background-color:#ff0000;width:1rem;height:50px;\"></div>", "html{font-size:1.25rem}"), regular, bold, Viewport{200, 100, 1}, 1000);
    expect_b0_pixels(page_style("<div style=\"background-color:#ff0000;width:1rem;height:50px;\"></div>", "html{font-size:1.25rem}"), regular, bold, Viewport{400, 200, 2}, 4000);
    // BC-20 (ciclo 21): body{font-size:1.5em;line-height:1.5em} + p{font-size:1.5em;line-height:1.5em} -> 418 (q4 solo).
    expect_b0_pixels(page_style("<p style=\"font-size:1.5em;line-height:1.5em;\">Hi</p>", "body{font-size:1.5em;line-height:1.5em}"), regular, bold, Viewport{200, 100, 1}, 418);
    // BC-21 (ciclo 21, orden, par): (a) lh:2em;fs:20px y (b) fs:20px;lh:2em -> ambos OK 148/496.
    // En B0 no hay bbox que pinnear: el runtime resuelve en el orden correcto aguas abajo (plan §2.3).
    expect_b0_pixels(page("<p style=\"line-height:2em;font-size:20px;\">Hi</p>"), regular, bold, Viewport{200, 100, 1}, 148);
    expect_b0_pixels(page("<p style=\"line-height:2em;font-size:20px;\">Hi</p>"), regular, bold, Viewport{400, 200, 2}, 496);
    expect_b0_pixels(page("<p style=\"font-size:20px;line-height:2em;\">Hi</p>"), regular, bold, Viewport{200, 100, 1}, 148);
    expect_b0_pixels(page("<p style=\"font-size:20px;line-height:2em;\">Hi</p>"), regular, bold, Viewport{400, 200, 2}, 496);
    // BC-22 (guardia): <p style="font-size:0.1rem;">Hi</p> -> (-10,4,3) q4 y q8.
    expect_b0_error(page("<p style=\"font-size:0.1rem;\">Hi</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{200, 100, 1});
    expect_b0_error(page("<p style=\"font-size:0.1rem;\">Hi</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{400, 200, 2});
    // BC-23 (P0-01a, Cambio 10): div width:calc(1rem) -> rc=0, pixels
    // 800 q4 y 3200 q8; el Cambio 7 resuelve el calc a PX.
    expect_b0_pixels(page("<div style=\"background-color:#ff0000;width:calc(1rem);height:50px;\"></div>"), regular, bold, Viewport{200, 100, 1}, 800);
    expect_b0_pixels(page("<div style=\"background-color:#ff0000;width:calc(1rem);height:50px;\"></div>"), regular, bold, Viewport{400, 200, 2}, 3200);
    // BC-24 (guardia, D-IMG): (a) <img src="red1.png" style="width:1rem;height:40px"> y (b) vehiculo
    // <style> img{width:1rem;height:40px} -> (-10,4,3) q4 y q8 (Cambio 4(d)). src obligatorio:
    // sin src la etapa 2 da (-10,2,3) antes de la puerta 1 (D3-6).
    expect_b0_error_img(page("<img src=\"red1.png\" style=\"width:1rem;height:40px\">"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{200, 100, 1});
    expect_b0_error_img(page("<img src=\"red1.png\" style=\"width:1rem;height:40px\">"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{400, 200, 2});
    expect_b0_error_img(page_style("<img src=\"red1.png\">", "img{width:1rem;height:40px}"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{200, 100, 1});
    expect_b0_error_img(page_style("<img src=\"red1.png\">", "img{width:1rem;height:40px}"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{400, 200, 2});
    // BC-25 (guardia): div border-radius:1rem -> (-10,3,4) q4 y q8.
    expect_b0_error(page("<div style=\"background-color:#ff0000;width:100px;height:50px;border-radius:1rem;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS, Viewport{200, 100, 1});
    expect_b0_error(page("<div style=\"background-color:#ff0000;width:100px;height:50px;border-radius:1rem;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS, Viewport{400, 200, 2});
    // BC-26 (guardia): <p style="font-size:4rem;">Hi</p> -> (-10,4,3) q4 y q8.
    expect_b0_error(page("<p style=\"font-size:4rem;\">Hi</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{200, 100, 1});
    expect_b0_error(page("<p style=\"font-size:4rem;\">Hi</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{400, 200, 2});
    // BC-27 (guardia): div height:3000rem -> (-10,4,3) q4 y q8.
    expect_b0_error(page("<div style=\"background-color:#ff0000;width:100px;height:3000rem;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{200, 100, 1});
    expect_b0_error(page("<div style=\"background-color:#ff0000;width:100px;height:3000rem;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{400, 200, 2});
    // BC-28 (guardia): <p style="font-size:0rem;">Hi</p> -> (-10,4,3); <p style="font-size:-1rem;">Hi</p> -> (-10,3,4).
    expect_b0_error(page("<p style=\"font-size:0rem;\">Hi</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{200, 100, 1});
    expect_b0_error(page("<p style=\"font-size:0rem;\">Hi</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{400, 200, 2});
    expect_b0_error(page("<p style=\"font-size:-1rem;\">Hi</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS, Viewport{200, 100, 1});
    expect_b0_error(page("<p style=\"font-size:-1rem;\">Hi</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS, Viewport{400, 200, 2});
    // BC-29 (guardia, M1): <p style="font-size:2rem;line-height:2rem;">Hi</p> -> 302 (q4); (-14,5,7) a q8.
    expect_b0_pixels(page("<p style=\"font-size:2rem;line-height:2rem;\">Hi</p>"), regular, bold, Viewport{200, 100, 1}, 302);
    expect_b0_error(page("<p style=\"font-size:2rem;line-height:2rem;\">Hi</p>"), regular, bold, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TEXT, AETHER_B0_REASON_INVARIANT, Viewport{400, 200, 2});
    // BC-30 (guardia, n11): <p style="font-size:1e1rem;">Hi</p> -> (-10,3,4) q4 y q8.
    expect_b0_error(page("<p style=\"font-size:1e1rem;\">Hi</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS, Viewport{200, 100, 1});
    expect_b0_error(page("<p style=\"font-size:1e1rem;\">Hi</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS, Viewport{400, 200, 2});
    std::cout << "b0 scale BC-1-BC-30 PASS\n";
    return 0;
}
