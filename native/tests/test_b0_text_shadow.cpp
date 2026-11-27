// Ciclo 13: text-shadow (blur == 0) en la sesión B0 (§3.2 del plan).
// Espejo de test_b0_text_translate.cpp (B0SourceSession directa (C++),
// render con render_a8 + masks(), render_session_attempt para los
// rechazos de render y expect_b0_error para los triples de create).
// Píxeles BGRA, byte-exacto (1 LSB es defecto, no tolerancia). Uso:
// test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf]. Viewport: 200x100; texto
// "ab" 16px DejaVu Sans #202020. Cuerpo transparente (Q4). Conteos y anclas
// MEDIDOS con el método del gemelo (§0.4 del plan). Las guardias no leen
// píxeles (el frame persiste tras un render fallido). B-TS25 (span inline)
// lo decide la sonda §4.0b: guardia con el triple MEDIDO -14/5/7
// (TEXT/INVARIANT; desviacion D6, ver fila).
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
           "<title>b0 text shadow</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}
static std::string page_with_style(const std::string& extra_style, const std::string& body) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 text shadow</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}" +
           extra_style +
           "</style></head><body>" +
           body + "</body></html>";
}
static std::string page_html_shadow() {
    // B-TS12: la regla de text-shadow va en la MISMA regla html (no una
    // segunda regla html en cascada).
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 text shadow</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap;text-shadow:2px 2px 0 #ff0000}"
           "body{display:block}"
           "</style></head><body><p>ab</p></body></html>";
}
static std::string input_page() {
    // B-TS22: patrón B-TT10 (input value=ab), con text-shadow en vez de
    // transform.
    return page("<input type=\"text\" value=\"ab\" "
                "style=\"width:100px;text-shadow:2px 2px 0 #ff0000;\">");
}
static std::string button_page() {
    // B-TS23: button con text-shadow. Desviacion D5 (solo test): el
    // <button> SIN type falla en DOM (-10/2/3): verify_dom exige
    // type=="button" (b0_source_session.cpp). Con type="button" la
    // pagina llega a STYLE y da el -10/4/3 predicho (D5 del plan).
    return page("<button type=\"button\" style=\"text-shadow:2px 2px 0 #ff0000;\">ab</button>");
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

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    // Regiones (§3.1/§3.2 del plan): D desplazada (40,28)-(90,60),
    // O origen (0,0)-(40,28), T total (0,0)-(200,100).
    // B-TS1: text-shadow:2px 2px 0 #ff0000, style inline -> 220 px MEDIDO (W1).
    {
        B0SourceSession session(page("<p style=\"text-shadow:2px 2px 0 #ff0000;\">ab</p>"), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 220);
        expect_pixel(out.pixels, 4, 11, 0, 0, 254, 254);
        expect_pixel(out.pixels, 8, 15, 11, 11, 47, 126);
        expect_pixel(out.pixels, 6, 13, 7, 7, 7, 56);
    }
    // B-TS2: text-shadow:-2px -2px 0 #ff0000 -> 210 px MEDIDO (W2).
    {
        B0SourceSession session(page("<p style=\"text-shadow:-2px -2px 0 #ff0000;\">ab</p>"), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 210);
        expect_pixel(out.pixels, 2, 7, 0, 0, 208, 208);
        expect_pixel(out.pixels, 6, 13, 7, 7, 77, 126);
    }
    // B-TS3: text-shadow:2.5px 2px 0 #ff0000 -> 224 px MEDIDO (W3).
    {
        B0SourceSession session(page("<p style=\"text-shadow:2.5px 2px 0 #ff0000;\">ab</p>"), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 224);
        expect_pixel(out.pixels, 20, 18, 0, 0, 148, 148);
        expect_pixel(out.pixels, 4, 11, 0, 0, 216, 216);
    }
    // B-TS4: dos sombras (clase .sh2) -> 265 px MEDIDO (W4).
    {
        B0SourceSession session(page_with_style(".sh2{text-shadow:2px 2px 0 #ff0000, -2px -2px 0 #0000ff}",
                                                "<p class=\"sh2\">ab</p>"),
                                regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 265);
        expect_pixel(out.pixels, 6, 13, 77, 7, 7, 126);
        expect_pixel(out.pixels, 10, 10, 192, 0, 0, 192);
    }
    // B-TS5: currentColor (2px 2px 0 sin color) -> 220 px MEDIDO (W5).
    {
        B0SourceSession session(page_with_style(".sh5{text-shadow:2px 2px 0}",
                                                "<p class=\"sh5\">ab</p>"),
                                regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 220);
        expect_pixel(out.pixels, 20, 18, 5, 5, 5, 37);
        expect_pixel(out.pixels, 4, 11, 32, 32, 32, 254);
    }
    // B-TS6: opacity .5 + sombra -> 220 px MEDIDO (W6).
    {
        B0SourceSession session(page_with_style(".sh6{opacity:.5;text-shadow:2px 2px 0 #ff0000}",
                                                "<p class=\"sh6\">ab</p>"),
                                regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 220);
        expect_pixel(out.pixels, 6, 13, 4, 4, 4, 28);
        expect_pixel(out.pixels, 4, 11, 0, 0, 127, 127);
    }
    // B-TS7: text-shadow:0 0 0 #ff0000 -> 135 px MEDIDO (W7).
    {
        B0SourceSession session(page_with_style(".sh7{text-shadow:0 0 0 #ff0000}",
                                                "<p class=\"sh7\">ab</p>"),
                                regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 135);
        expect_pixel(out.pixels, 6, 13, 7, 7, 51, 100);
        expect_pixel(out.pixels, 18, 16, 5, 5, 37, 69);
    }
    // B-TS8: sombra + div translate(50.5px,30px) -> D 223, O 0 (W8).
    {
        B0SourceSession session(page_with_style(
                                    ".sh8{transform:translate(50.5px,30px)}",
                                    "<div class=\"sh8\"><p style=\"text-shadow:2px 2px 0 #ff0000;\">ab</p></div>"),
                                regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 40, 28, 90, 60, 223);
        expect_count(out.pixels, 0, 0, 40, 28, 0);
        expect_pixel(out.pixels, 57, 42, 32, 32, 32, 253);
        expect_pixel(out.pixels, 59, 44, 0, 0, 253, 253);
    }
    // B-TS9: tres sombras -> 306 px MEDIDO (W9).
    {
        B0SourceSession session(
            page_with_style(".sh9{text-shadow:2px 2px 0 #ff0000, -2px -2px 0 #0000ff, 0px 4px 0 #00ff00}",
                            "<p class=\"sh9\">ab</p>"),
            regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 306);
        expect_pixel(out.pixels, 2, 19, 0, 133, 0, 133);
        expect_pixel(out.pixels, 18, 16, 5, 223, 5, 255);
    }
    // B-TS10: text-shadow:none -> admite y pinta el control, 135 px (Q5).
    {
        B0SourceSession session(page("<p style=\"text-shadow:none;\">ab</p>"), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 135);
        expect_pixel(out.pixels, 6, 13, 7, 7, 7, 56);
    }
    // B-TS11: div con sombra + p dentro (herencia) -> 220 px, anclas de B-TS1.
    {
        B0SourceSession session(page("<div style=\"text-shadow:2px 2px 0 #ff0000;\"><p>ab</p></div>"),
                                regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 220);
        expect_pixel(out.pixels, 4, 11, 0, 0, 254, 254);
        expect_pixel(out.pixels, 8, 15, 11, 11, 47, 126);
        expect_pixel(out.pixels, 6, 13, 7, 7, 7, 56);
    }
    // B-TS12: html{text-shadow:2px 2px 0 #ff0000;} en el <style> + p -> 220 px.
    {
        B0SourceSession session(page_html_shadow(), regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 220);
        expect_pixel(out.pixels, 4, 11, 0, 0, 254, 254);
        expect_pixel(out.pixels, 8, 15, 11, 11, 47, 126);
        expect_pixel(out.pixels, 6, 13, 7, 7, 7, 56);
    }
    // B-TS13 (guardia): blur 4 -> create -10/3/4 (CSS/CSS_LOSS).
    expect_b0_error(page("<p style=\"text-shadow:2px 2px 4px #ff0000;\">ab</p>"), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    // B-TS14 (guardia): blur 64 -> create -10/3/4.
    expect_b0_error(page("<p style=\"text-shadow:2px 2px 64px #ff0000;\">ab</p>"), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    // B-TS15 (guardia): blur 65 -> create -10/3/4.
    expect_b0_error(page("<p style=\"text-shadow:2px 2px 65px #ff0000;\">ab</p>"), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    // B-TS16 (guardia): spread -> create -10/3/4.
    expect_b0_error(page("<p style=\"text-shadow:2px 2px 0 1px #ff0000;\">ab</p>"), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    // B-TS17 (guardia): inset -> create -10/3/4.
    expect_b0_error(page("<p style=\"text-shadow:inset 2px 2px 0 #ff0000;\">ab</p>"), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    // B-TS18 (guardia): offset 9000 -> create -10/3/4.
    expect_b0_error(page("<p style=\"text-shadow:9000px 2px 0 #ff0000;\">ab</p>"), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    // B-TS19 (guardia): offset 50.1px (fuera de rejilla) -> create 0 +
    // render -10/9/3 (RASTER/UNSUPPORTED; el subset acepta, el kernel
    // rechaza por grid()).
    {
        B0SourceSession session(page("<p style=\"text-shadow:50.1px 2px 0 #ff0000;\">ab</p>"), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::unsupported);
    }
    // B-TS20 (guardia): blur 0.5px -> create -10/3/4.
    expect_b0_error(page("<p style=\"text-shadow:2px 2px 0.5px #ff0000;\">ab</p>"), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    // B-TS21 (guardia): rgba() -> create -10/3/4.
    expect_b0_error(page("<p style=\"text-shadow:2px 2px 0 rgba(255,0,0,0.5);\">ab</p>"), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS);
    // B-TS22 (guardia): input con sombra -> create -10/4/3 (STYLE/UNSUPPORTED,
    // prediccion §0.3 D5, medida aqui).
    expect_b0_error(input_page(), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED);
    // B-TS23 (guardia): button con sombra -> create -10/4/3.
    expect_b0_error(button_page(), regular, bold,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED);
    // B-TS24 (guardia): sombra + translate(50.1px,30px) -> create 0 +
    // render -10/9/3 (mecanismo B5p del ciclo 12).
    {
        B0SourceSession session(page("<p style=\"text-shadow:2px 2px 0 #ff0000;transform:translate(50.1px,30px);\">ab</p>"),
                                regular, bold, Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::unsupported);
    }
    // B-TS25 (guardia, sonda §4.0b): span inline con sombra.
    // Desviacion D6 (solo test): el rechazo NO es el -10/3/4 limpio
    // que anticipaba la cabecera de la sonda. El camino inline B2
    // rechaza la sombra en la admision de la fuente
    // (layout_engine.cpp:938, "B2 inline source admission rejected;
    // legacy fallback forbidden"): la sesion C++ lanza
    // std::invalid_argument con ese mensaje, y la API C publica lo
    // traduce a create -14/5/7 (TEXT/INVARIANT, MEDIDO por
    // probe_span_c). Es un rechazo honesto (no perdida silenciosa);
    // D valora si debe ser un -10/3/4 limpio en un ciclo posterior.
    // El control sin sombra (B-SPAN-CTRL) crea y rinde bien.
    {
        bool threw = false;
        try {
            B0SourceSession session(page("<p>ab<span style=\"text-shadow:2px 2px 0 #ff0000;\">cd</span></p>"), regular, bold,
                                    Viewport{200, 100, 1});
            (void)session.prepare();
        } catch (const std::invalid_argument& e) {
            threw = true;
            assert(std::string(e.what()).find("B2 inline source admission rejected") != std::string::npos);
        }
        assert(threw);
        // API C publica: mismo caso -> create -14, stage TEXT, reason INVARIANT.
        aether_b0_source_options_v2 o{};
        o.struct_size = sizeof(o); o.version = 2;
        o.regular_font = regular.data(); o.regular_font_size = regular.size();
        o.bold_font = bold.data(); o.bold_font_size = bold.size();
        aether_b0_source_diagnostic_v1 d{};
        d.struct_size = sizeof(d); d.version = 1;
        aether_b0_source_t bs = nullptr;
        const std::string html = page("<p>ab<span style=\"text-shadow:2px 2px 0 #ff0000;\">cd</span></p>");
        const auto rc = aether_b0_source_create_v2(200, 100, html.c_str(), html.size(), &o, &bs, &d);
        assert(rc == AETHER_ERROR_INTERNAL);
        assert(d.stage == AETHER_B0_STAGE_TEXT);
        assert(d.reason == AETHER_B0_REASON_INVARIANT);
        assert(!bs);
    }
    // B-TS26: text-shadow:-2.5px 2px 0 #ff0000 (offset fraccionario NEGATIVO)
    // -> 217 px MEDIDO (W12).
    {
        B0SourceSession session(page("<p style=\"text-shadow:-2.5px 2px 0 #ff0000;\">ab</p>"), regular, bold,
                                Viewport{200, 100, 1});
        auto out = render_session_attempt(session);
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 0, 0, 200, 100, 217);
        expect_pixel(out.pixels, 4, 11, 0, 0, 192, 192);
        expect_pixel(out.pixels, 6, 13, 7, 7, 7, 56);
    }
    std::cout << "b0 text shadow B-TS1-B-TS26 PASS\n";
    return 0;
}
