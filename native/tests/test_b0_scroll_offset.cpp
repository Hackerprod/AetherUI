// Ciclo 18: contenedores de scroll con offset > 0 por la API publica B0
// (aether_b0_source_create_v4). Espejo de test_b0_scale.cpp (patron
// create_v3_checked -> aqui create_v4_checked: opciones v2 + create_v4
// + render + destroy; devuelve el status y opcionalmente el diagnostico)
// con los ayudantes page() de test_b0_scroll.cpp y expect_pixel /
// count_nontransparent de ese mismo fichero. Las filas BO (§2.5) usan la
// API PUBLICA create_v4 (patron BC), no la sesion directa; los pixeles
// son BGRA byte-exactos (1 LSB es defecto, no tolerancia). Los conteos y
// anclas se fijan en §4.0e del plan (regla ±1px / STOP): los marcados
// §4.0e son MEDIDOS, no derivados. Total: 9 filas BO (H1-H3 + V1 +
// G1-G5). Viewport: 200x100, escala 1 (quarters 4).
#ifdef NDEBUG
#error Assertions required
#endif
#include <aether/aether.h>
#include <aether/aether_b0_source.h>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
static std::vector<unsigned char> read_file(const char* path) {
    std::ifstream f(path, std::ios::binary);
    assert(f);
    return {std::istreambuf_iterator<char>(f), {}};
}
static std::string page(const std::string& body) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 scroll offset</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}
static void expect_pixel(const std::vector<uint8_t>& pixels, int x, int y, uint8_t b, uint8_t g,
                         uint8_t r, uint8_t a) {
    const auto* p = pixels.data() + (std::size_t(y) * 200 + std::size_t(x)) * 4;
    if (!(p[0] == b && p[1] == g && p[2] == r && p[3] == a))
        std::fprintf(stderr, "pixel %d,%d got %u,%u,%u,%u expected %u,%u,%u,%u\n", x, y, p[0], p[1],
                     p[2], p[3], b, g, r, a);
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
static void expect_count(const std::vector<uint8_t>& pixels, int x0, int y0, int x1, int y1,
                         int expected) {
    const int n = count_nontransparent(pixels, x0, y0, x1, y1);
    if (n != expected)
        std::fprintf(stderr, "count (%d,%d)-(%d,%d): got %d expected %d\n", x0, y0, x1, y1, n, expected);
    assert(n == expected);
}
static aether_scroll_container_offset_t sc(uint32_t ord, double x, double y) {
    aether_scroll_container_offset_t o{};
    o.container_ordinal = ord;
    o.x = x;
    o.y = y;
    return o;
}
/* Ciclo 18: crea con create_v4, renderiza, copia el frame y destruye.
   Devuelve el status de create (o de render/copy si create fue OK) y
   deja el diagnostico y los pixeles. */
struct V4Attempt {
    std::vector<uint8_t> pixels;
    aether_b0_source_diagnostic_v1 diag{};
};
static aether_status_t render_v4(const std::string& html, const std::vector<unsigned char>& regular,
                                 const std::vector<unsigned char>& bold,
                                 const aether_scroll_container_offset_t* scrolls, size_t n,
                                 V4Attempt* out) {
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
    const aether_status_t st = aether_b0_source_create_v4(200, 100, html.data(), html.size(), &o, 4,
                                                         scrolls, n, &session, &d);
    if (out) out->diag = d;
    if (st != AETHER_OK) return st;
    const aether_status_t rst = aether_b0_source_render(session, &d);
    if (out) out->diag = d;
    if (rst != AETHER_OK) {
        assert(aether_b0_source_destroy(session) == AETHER_OK);
        return rst;
    }
    aether_b0_source_frame_info_v1 info{};
    info.struct_size = sizeof(info);
    info.version = 1;
    assert(aether_b0_source_copy_frame(session, &info, nullptr, 0) == AETHER_OK);
    assert(info.width == 200 && info.height == 100 && info.sequence == 1);
    if (out) out->pixels.resize(info.byte_count);
    assert(aether_b0_source_copy_frame(session, &info, out->pixels.data(), out->pixels.size()) ==
           AETHER_OK);
    assert(aether_b0_source_destroy(session) == AETHER_OK);
    return AETHER_OK;
}
/* Ciclo 18: patron create_v3_checked de test_b0_scale.cpp, con create_v4:
   crea + render + destroy; devuelve el status y opcionalmente el
   diagnostico. Para los exitos se usa render_v4 (que ademas copia). */
static aether_status_t create_v4_checked(const std::string& html,
                                         const std::vector<unsigned char>& regular,
                                         const std::vector<unsigned char>& bold,
                                         const aether_scroll_container_offset_t* scrolls, size_t n,
                                         aether_b0_source_diagnostic_v1* diag_out) {
    V4Attempt a;
    const aether_status_t st = render_v4(html, regular, bold, scrolls, n, &a);
    if (diag_out) *diag_out = a.diag;
    return st;
}
static void expect_b0_error(const std::string& html, const std::vector<unsigned char>& regular,
                            const std::vector<unsigned char>& bold,
                            const aether_scroll_container_offset_t* scrolls, size_t n,
                            aether_status_t status, uint32_t stage, uint32_t reason,
                            const char* label) {
    aether_b0_source_diagnostic_v1 d{};
    const aether_status_t st = create_v4_checked(html, regular, bold, scrolls, n, &d);
    if (st != status || d.status != status || d.stage != stage || d.reason != reason)
        std::fprintf(stderr, "%s: got status %d triple (%d,%u,%u) expected (%d,%u,%u)\n", label,
                     (int)st, (int)d.status, d.stage, d.reason, (int)status, stage, reason);
    assert(st == status);
    assert(d.status == status);
    assert(d.stage == stage);
    assert(d.reason == reason);
}
static const char* kFhBlueBody =
    "<div style=\"width:60px;height:40px;overflow-x:scroll;\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px;\">"
    "<div style=\"width:20px;height:40px;margin-left:100px;background-color:#0000ff\"></div>"
    "</div></div>";
static const char* kFhGreenBody =
    "<div style=\"width:60px;height:40px;overflow-x:scroll;\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px;\">"
    "<div style=\"width:20px;height:40px;margin-left:125px;background-color:#00ff00\"></div>"
    "</div></div>";
static const char* kFvBody =
    "<div style=\"width:100px;height:40px;overflow-y:scroll;\">"
    "<p style=\"background-color:#ff0000;\">ab</p>"
    "<p style=\"background-color:#ff0000;\">ab</p>"
    "<p style=\"background-color:#ff0000;\">ab</p></div>";

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    const std::string fh_blue = page(kFhBlueBody);
    const std::string fh_green = page(kFhGreenBody);
    const std::string fv = page(kFvBody);
    // BO-H1: F-B0 (F-H azul), (0,50,0). Espejo B0 de SO-H1. Anclas §4.0e.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 50, 0)};
        V4Attempt a;
        assert(render_v4(fh_blue, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 2400);
        expect_pixel(a.pixels, 24, 36, 70, 70, 185, 255);
        expect_pixel(a.pixels, 50, 10, 255, 0, 0, 255);
        expect_pixel(a.pixels, 59, 10, 255, 0, 0, 255);
    }
    // BO-H2: F-B0 (F-H azul), (0,70,0). Espejo B0 de SO-H2. Anclas §4.0e:
    // thumb exacto 19..29 (30..42 es thumb SOBRE azul: (185,70,70,255)).
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 70, 0)};
        V4Attempt a;
        assert(render_v4(fh_blue, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 2400);
        expect_pixel(a.pixels, 24, 36, 70, 70, 185, 255);
        expect_pixel(a.pixels, 30, 36, 185, 70, 70, 255);
        expect_pixel(a.pixels, 30, 10, 255, 0, 0, 255);
        expect_pixel(a.pixels, 49, 10, 255, 0, 0, 255);
    }
    // BO-H3: F-B0 (F-H verde), (0,140,0). Espejo B0 de SO-H3. Anclas §4.0e
    // Rev 3 (D1, DERIVADO, espejo de R-H3): fixture margin-left:125px
    // (las anclas medidas con 180 — thumb 37..39, verde 40..59 — quedan
    // SUPERSEDED); thumb 36..60, verde ventana 0..5, total 2400.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 140, 0)};
        V4Attempt a;
        assert(render_v4(fh_green, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 2400);
        expect_pixel(a.pixels, 48, 36, 70, 70, 185, 255);
        expect_pixel(a.pixels, 35, 36, 0, 0, 255, 255);
        expect_pixel(a.pixels, 2, 10, 0, 255, 0, 255);
        expect_pixel(a.pixels, 4, 10, 0, 255, 0, 255);
        expect_pixel(a.pixels, 5, 10, 0, 0, 255, 255);
        expect_pixel(a.pixels, 10, 10, 0, 0, 255, 255);
    }
    // BO-V1: F-B0 (F-V), (0,0,16). Espejo B0 de SO-V1. Anclas §4.0e.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 16)};
        V4Attempt a;
        assert(render_v4(fv, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 4000);
        expect_pixel(a.pixels, 96, 20, 70, 70, 185, 255);
        expect_pixel(a.pixels, 50, 30, 0, 0, 255, 255);
    }
    // BO-G1: (0,141,0) -> triple (-14,7,7).
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 141, 0)};
        expect_b0_error(fh_blue, regular, bold, v, 1, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT,
                        AETHER_B0_REASON_INVARIANT, "BO-G1 over range");
    }
    // BO-G2: (0,-1,0) -> triple (-14,7,7).
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, -1, 0)};
        expect_b0_error(fh_blue, regular, bold, v, 1, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT,
                        AETHER_B0_REASON_INVARIANT, "BO-G2 negativo");
    }
    // BO-G3: (0,NaN,0) -> triple (-14,7,7).
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, NAN, 0)};
        expect_b0_error(fh_blue, regular, bold, v, 1, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT,
                        AETHER_B0_REASON_INVARIANT, "BO-G3 NaN");
    }
    // BO-G4: ordinal 1 inexistente -> triple (-14,7,7).
    {
        const aether_scroll_container_offset_t v[1] = {sc(1, 0, 0)};
        expect_b0_error(fh_blue, regular, bold, v, 1, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT,
                        AETHER_B0_REASON_INVARIANT, "BO-G4 ordinal");
    }
    // BO-G5: ordinal 0 dos veces -> triple (-6,7,7).
    {
        const aether_scroll_container_offset_t v[2] = {sc(0, 50, 0), sc(0, 70, 0)};
        expect_b0_error(fh_blue, regular, bold, v, 2, AETHER_ERROR_INVALID_ARGUMENT,
                        AETHER_B0_STAGE_TRANSPORT, AETHER_B0_REASON_INVARIANT, "BO-G5 duplicado");
    }
    std::fprintf(stderr, "b0-scroll-offset: 9 filas BO PASS\n");
    return 0;
}
