// Ciclo 19: scroll de raiz por desborde de contenido, por la API publica
// B0 (aether_b0_source_create_v4). Espejo de test_b0_scroll_offset.cpp
// (ciclo 18): patron create_v4_checked (opciones v2 + create_v4 + render
// + destroy; devuelve el status y opcionalmente el diagnostico) con los
// ayudantes page() / expect_pixel / count_nontransparent de
// test_b0_scroll.cpp. Las filas BR (§2.5) usan la API PUBLICA create_v4
// (patron BC), no la sesion directa; los pixeles son BGRA byte-exactos
// (1 LSB es defecto, no tolerancia). Los conteos y anclas se fijan en
// §4.0e del plan (regla ±1px / STOP): los marcados §4.0e son MEDIDOS, no
// derivados. Total: 11 filas BR (V1-V2 + H1 + B1 + T1 + G1-G5 + O1).
// Viewport: 200x100, escala 1 (quarters 4). La raiz es el ordinal 0;
// los anidados se desplazan +1.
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
           "<title>b0 root scroll</title><style>"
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
/* Ciclo 19 (BR-T1): helper de bbox de texto, espejo del text_bbox de
   superficie (misma lista de exclusion: rojo/thumb/azul/verde; cada
   borde se compara con ±2px). El test B0 no tenia hoy ningun helper de
   bbox de texto; se anade aqui como parte del Cambio 6. Devuelve false
   si la region no contiene ningun pixel de texto. */
static bool text_bbox(const std::vector<uint8_t>& pixels, int x0, int y0, int x1, int y1, int* bx0,
                      int* by0, int* bx1, int* by1) {
    int mnx = x1, mny = y1, mxx = x0 - 1, mxy = y0 - 1;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * 200 + std::size_t(x)) * 4;
            if (p[3] == 0) continue;
            if (p[0] == 0 && p[1] == 0 && p[2] == 255) continue;
            if (p[0] == 70 && p[1] == 70 && p[2] == 185) continue;
            if (p[0] == 255 && p[1] == 0 && p[2] == 0) continue;
            if (p[0] == 0 && p[1] == 255 && p[2] == 0) continue;
            if (x < mnx) mnx = x;
            if (x > mxx) mxx = x;
            if (y < mny) mny = y;
            if (y > mxy) mxy = y;
        }
    *bx0 = mnx;
    *by0 = mny;
    *bx1 = mxx;
    *by1 = mxy;
    return mxx >= x0;
}
static void expect_text_bbox(const std::vector<uint8_t>& pixels, int x0, int y0, int x1, int y1,
                             int ex0, int ey0, int ex1, int ey1, const char* label) {
    int bx0, by0, bx1, by1;
    assert(text_bbox(pixels, x0, y0, x1, y1, &bx0, &by0, &bx1, &by1));
    if (std::abs(bx0 - ex0) > 2 || std::abs(by0 - ey0) > 2 || std::abs(bx1 - ex1) > 2 ||
        std::abs(by1 - ey1) > 2)
        std::fprintf(stderr, "text bbox %s: got (%d,%d)-(%d,%d) expected (%d,%d)-(%d,%d) ±2\n", label,
                     bx0, by0, bx1, by1, ex0, ey0, ex1, ey1);
    assert(std::abs(bx0 - ex0) <= 2 && std::abs(by0 - ey0) <= 2 && std::abs(bx1 - ex1) <= 2 &&
           std::abs(by1 - ey1) <= 2);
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
// F-RV (BR-V1/V2): contenido 200 de alto -> rango 100. Marcador azul en
// contenido (0..190, 100..120), ancho 190 para que la columna del thumb
// (x=194..198) quede siempre sobre rojo.
static const char* kFRVBody =
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div>"
    "</div>";
// F-RH (BR-H1): contenido 300 de ancho -> rango 100. Marcador azul en
// contenido (100..120, 0..90), alto 90 para que la fila del thumb
// (y=94..98) quede sobre rojo.
static const char* kFRHBody =
    "<div style=\"background-color:#ff0000;width:300px;height:100px\">"
    "<div style=\"background-color:#0000ff;width:20px;height:90px;margin-left:100px\"></div>"
    "</div>";
// F-RB (BR-B1): contenido 300x200 -> rango (100,100). Banda vertical en
// contenido (100..120, 0..90); banda horizontal en contenido (0..190,
// 90..110).
static const char* kFRBBody =
    "<div style=\"background-color:#ff0000;width:300px;height:200px\">"
    "<div style=\"background-color:#0000ff;width:20px;height:90px;margin-left:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div>"
    "</div>";
// F-RT (BR-T1): espaciador vertical de 100px + <p>ab</p> (line-height 24,
// contenido y~=100..124). El test B0 no tiene gemelo de translate (la
// API B0 no expone translate): solo la bbox absoluta (1,55)-(19,67)
// ±2px, DERIVADA del gemelo de superficie (§0.0 M2) — C la mide en B0
// en §4.0e R-T1b. Sin comparacion de region (eliminada en Rev 2, §0.0
// M2): con offset 0 el texto esta bajo el pliegue (invisible) y con
// offset 50 es visible, asi que las regiones difieren por el propio
// texto. La region de la bbox es (0,0)-(194,100), como en SR-T1:
// excluye la columna del thumb, cuyos blends de esquina redondeada
// (distintos de (70,70,185)) text_bbox los contaria como texto.
// Anti-vacio: la asercion absoluta lleva CHECK de existencia.
static const char* kFRTBody =
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div><p>ab</p></div>";
// F-RO (BR-O1): espaciador 50 + anidado 60x40 overflow-x:scroll (rango
// 140) + bloque rojo 110. Contenido de la raiz: 50+40+110=200 -> rango
// 100. La raiz es el ordinal 0; el anidado, el 1.
static const char* kFROBody =
    "<div style=\"width:200px;height:50px\"></div>"
    "<div style=\"width:60px;height:40px;overflow-x:scroll\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px\">"
    "<div style=\"background-color:#0000ff;width:20px;height:40px;margin-left:100px\"></div>"
    "</div></div>"
    "<div style=\"background-color:#ff0000;width:200px;height:110px\"></div>";
// Pagina corta (BR-G4): sin desborde, la pasada 1 enumera CERO
// contenedores y el ordinal 0 es (-14,7,7).
static const char* kShortBody =
    "<div style=\"background-color:#ff0000;width:200px;height:50px\"></div>";

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    const std::string frv = page(kFRVBody);
    const std::string frh = page(kFRHBody);
    const std::string frb = page(kFRBBody);
    const std::string frt = page(kFRTBody);
    const std::string fro = page(kFROBody);
    const std::string short_page = page(kShortBody);
    // BR-V1: F-RV, (0,0,50). Azul en ventana (0..190, 50..70); thumb
    // 25..75 en x=194..198; total 20000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 50)};
        V4Attempt a;
        assert(render_v4(frv, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 20000);
        expect_pixel(a.pixels, 50, 60, 255, 0, 0, 255);
        expect_pixel(a.pixels, 195, 40, 70, 70, 185, 255);
        expect_pixel(a.pixels, 195, 80, 0, 0, 255, 255);
        expect_pixel(a.pixels, 100, 10, 0, 0, 255, 255);
    }
    // BR-V2: F-RV, (0,0,100) maximo. Azul en ventana (0..190, 0..20);
    // thumb 50..100; total 20000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 100)};
        V4Attempt a;
        assert(render_v4(frv, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 20000);
        expect_pixel(a.pixels, 50, 10, 255, 0, 0, 255);
        expect_pixel(a.pixels, 195, 75, 70, 70, 185, 255);
        expect_pixel(a.pixels, 195, 25, 0, 0, 255, 255);
    }
    // BR-H1: F-RH, (0,50,0). Azul en ventana (50..70, 0..90); thumb
    // horizontal 33.33..166.67 en y=94..98; total 20000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 50, 0)};
        V4Attempt a;
        assert(render_v4(frh, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 20000);
        expect_pixel(a.pixels, 60, 50, 255, 0, 0, 255);
        expect_pixel(a.pixels, 100, 96, 70, 70, 185, 255);
        expect_pixel(a.pixels, 20, 96, 0, 0, 255, 255);
        expect_pixel(a.pixels, 180, 96, 0, 0, 255, 255);
    }
    // BR-B1: F-RB, (0,50,50). Banda vertical en ventana (50..70, 0..40);
    // banda horizontal en ventana (0..190, 40..60). Thumb V 24.23..69.77
    // y thumb H 32.98..161.01 (C12); esquina {194,94,4,4}. Total 20000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 50, 50)};
        V4Attempt a;
        assert(render_v4(frb, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 20000);
        expect_pixel(a.pixels, 60, 20, 255, 0, 0, 255);
        expect_pixel(a.pixels, 100, 50, 255, 0, 0, 255);
        expect_pixel(a.pixels, 195, 45, 70, 70, 185, 255);
        expect_pixel(a.pixels, 195, 80, 0, 0, 255, 255);
        expect_pixel(a.pixels, 100, 96, 70, 70, 185, 255);
        expect_pixel(a.pixels, 20, 96, 0, 0, 255, 255);
        expect_pixel(a.pixels, 180, 96, 0, 0, 255, 255);
        expect_pixel(a.pixels, 196, 96, 36, 36, 220, 255);
        expect_pixel(a.pixels, 10, 10, 0, 0, 255, 255);
    }
    // BR-T1: F-RT, (0,0,50). Bbox del texto (1,55)-(19,67) ±2px (DERIVADA
    // del gemelo de superficie, §0.0 M2 — C la mide en §4.0e R-T1b) +
    // ancla del thumb px(195,50). Sin comparacion de region (Rev 2).
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 50)};
        V4Attempt a;
        assert(render_v4(frt, regular, bold, v, 1, &a) == AETHER_OK);
        expect_text_bbox(a.pixels, 0, 0, 194, 100, 1, 55, 19, 67, "BR-T1 bbox");
        expect_pixel(a.pixels, 195, 50, 70, 70, 185, 255);
    }
    // BR-G1: (0,0,101) fuera de rango -> triple (-14,7,7).
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 101)};
        expect_b0_error(frv, regular, bold, v, 1, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT,
                        AETHER_B0_REASON_INVARIANT, "BR-G1 over range");
    }
    // BR-G2: (0,0,-1) negativo -> triple (-14,7,7).
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, -1)};
        expect_b0_error(frv, regular, bold, v, 1, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT,
                        AETHER_B0_REASON_INVARIANT, "BR-G2 negativo");
    }
    // BR-G3: (0,0,NaN) -> triple (-14,7,7).
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, NAN, 0)};
        expect_b0_error(frv, regular, bold, v, 1, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT,
                        AETHER_B0_REASON_INVARIANT, "BR-G3 NaN");
    }
    // BR-G4: ordinal fuera de rango -> triple (-14,7,7) en los tres
    // casos: pagina alta con ordinal 1 (solo existe la raiz); pagina
    // corta con ordinal 0 (CERO contenedores); F-RO con ordinal 2
    // (solo existen 0 y 1).
    {
        const aether_scroll_container_offset_t v[1] = {sc(1, 0, 0)};
        expect_b0_error(frv, regular, bold, v, 1, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT,
                        AETHER_B0_REASON_INVARIANT, "BR-G4a ordinal 1");
    }
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 0)};
        expect_b0_error(short_page, regular, bold, v, 1, AETHER_ERROR_INTERNAL,
                        AETHER_B0_STAGE_TRANSPORT, AETHER_B0_REASON_INVARIANT, "BR-G4b corta");
    }
    {
        const aether_scroll_container_offset_t v[1] = {sc(2, 0, 0)};
        expect_b0_error(fro, regular, bold, v, 1, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT,
                        AETHER_B0_REASON_INVARIANT, "BR-G4c ordinal 2");
    }
    // BR-G5: duplicado del ordinal 0 -> triple (-6,7,7).
    {
        const aether_scroll_container_offset_t v[2] = {sc(0, 0, 50), sc(0, 0, 25)};
        expect_b0_error(frv, regular, bold, v, 2, AETHER_ERROR_INVALID_ARGUMENT,
                        AETHER_B0_STAGE_TRANSPORT, AETHER_B0_REASON_INVARIANT, "BR-G5 duplicado");
    }
    // BR-O1: F-RO con [(0,0,50),(1,50,0)]. Raiz ordinal 0, anidado 1.
    // Thumb de raiz 25..75 en x=194..198; azul del anidado en ventana
    // (50..60, 0..40); thumb del anidado 12.857..36.857 en y=34..38;
    // bloque rojo final en ventana 40..100. Total MEDIDO en §4.0e R-O1b
    // (probe-c): el frame NO es totalmente opaco (transparente en
    // x 60..200, y 0..40 salvo la columna del thumb de raiz).
    {
        const aether_scroll_container_offset_t v[2] = {sc(0, 0, 50), sc(1, 50, 0)};
        V4Attempt a;
        assert(render_v4(fro, regular, bold, v, 2, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 14460);
        expect_pixel(a.pixels, 195, 50, 70, 70, 185, 255);
        expect_pixel(a.pixels, 55, 20, 255, 0, 0, 255);
        expect_pixel(a.pixels, 25, 37, 70, 70, 185, 255);
        expect_pixel(a.pixels, 100, 70, 0, 0, 255, 255);
    }
    std::fprintf(stderr, "b0-root-scroll: 11 filas BR PASS\n");
    return 0;
}
