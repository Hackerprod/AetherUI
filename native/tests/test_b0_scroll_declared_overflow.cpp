// Ciclo 20: `overflow` declarado en body/html, por la API publica B0
// (aether_b0_source_create_v4). Espejo de test_b0_root_scroll.cpp
// (ciclo 19): patron create_v4_checked (opciones v2 + create_v4 + render
// + destroy; devuelve el status y opcionalmente el diagnostico) con los
// ayudantes page() / expect_pixel / count_nontransparent / text_bbox /
// expect_text_bbox de test_b0_scroll.cpp. Viewport: 200x100, escala 1
// (quarters 4). La raiz es el ordinal 0. Las filas BO-D* (§2.4) usan la
// API PUBLICA create_v4 (patron BC), no la sesion directa; los pixeles
// son BGRA byte-exactos (1 LSB es defecto, no tolerancia). Los conteos
// y anclas se fijan en §4.0e del plan (regla ±1px / STOP): los marcados
// §4.0e son MEDIDOS, no derivados. Total: 19 filas BO-D (V1-V2 + H1 +
// B1 + T1 + VS-VS2 + DSHORT + M1 + N2 + VIS + ORD + DG0-DG3 + DST1-DST2
// + DS1). Helpers nuevos en este archivo (espejo de
// test_b0_scroll.cpp): page_body_style / page_html_style (estilo en
// linea en <body> / <html>) y page_style_block (CSS en el bloque
// <style> de page(), para BO-DG2/BO-DG3/BO-DST1/BO-DST2).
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
           "<title>b0 declared overflow</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}
static std::string page_body_style(const std::string& body_style, const std::string& body) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 declared overflow</title><style>"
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
           "<title>b0 declared overflow</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}
static std::string page_style_block(const std::string& extra_css, const std::string& body) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 declared overflow</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}" +
           extra_css + "</style></head><body>" + body + "</body></html>";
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
   borde se compara con ±2px). Devuelve false si la region no contiene
   ningun pixel de texto. */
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
/* Ciclo 20 (BO-DS1): variante de render_v4 con quarters explicitos para
   escala 2 (quarters 8 -> frame 400x200). Mismo mecanismo que las filas
   BC de escala del ciclo 16 (create_v3 con quarters 8). */
static aether_status_t render_v4_q(const std::string& html, const std::vector<unsigned char>& regular,
                                   const std::vector<unsigned char>& bold,
                                   const aether_scroll_container_offset_t* scrolls, size_t n,
                                   uint32_t quarters, V4Attempt* out) {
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
    const aether_status_t st = aether_b0_source_create_v4(200, 100, html.data(), html.size(), &o,
                                                         quarters, scrolls, n, &session, &d);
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
    assert(info.width == 200 * quarters / 4 && info.height == 100 * quarters / 4 &&
           info.sequence == 1);
    if (out) out->pixels.resize(info.byte_count);
    assert(aether_b0_source_copy_frame(session, &info, out->pixels.data(), out->pixels.size()) ==
           AETHER_OK);
    assert(aether_b0_source_destroy(session) == AETHER_OK);
    return AETHER_OK;
}
static void expect_pixel_w(const std::vector<uint8_t>& pixels, int w, int x, int y, uint8_t b,
                           uint8_t g, uint8_t r, uint8_t a) {
    const auto* p = pixels.data() + (std::size_t(y) * (size_t)w + std::size_t(x)) * 4;
    if (!(p[0] == b && p[1] == g && p[2] == r && p[3] == a))
        std::fprintf(stderr, "pixel %d,%d got %u,%u,%u,%u expected %u,%u,%u,%u\n", x, y, p[0], p[1],
                     p[2], p[3], b, g, r, a);
    assert(p[0] == b && p[1] == g && p[2] == r && p[3] == a);
}
static int count_nontransparent_w(const std::vector<uint8_t>& pixels, int w, int x0, int y0, int x1,
                                  int y1) {
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * (size_t)w + std::size_t(x)) * 4;
            if (p[3] != 0) ++n;
        }
    return n;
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
// F-RV (BO-DV1/V2, BO-DVS/VS2, BO-DVIS, BO-DS1, BO-DG*, BO-DST*):
// contenido 200 de alto -> rango 100. Marcador azul en contenido
// (0..190, 100..120), ancho 190 para que la columna del thumb
// (x=194..198) quede siempre sobre rojo.
static const char* kFRVBody =
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div>"
    "</div>";
// F-RH (BO-DH1): contenido 300 de ancho -> rango 100. Marcador azul en
// contenido (100..120, 0..90), alto 90 para que la fila del thumb
// (y=94..98) quede sobre rojo.
static const char* kFRHBody =
    "<div style=\"background-color:#ff0000;width:300px;height:100px\">"
    "<div style=\"background-color:#0000ff;width:20px;height:90px;margin-left:100px\"></div>"
    "</div>";
// F-RB (BO-DB1, BO-DM1): contenido 300x200 -> rango (100,100). Banda
// vertical en contenido (100..120, 0..90); banda horizontal en contenido
// (0..190, 90..110).
static const char* kFRBBody =
    "<div style=\"background-color:#ff0000;width:300px;height:200px\">"
    "<div style=\"background-color:#0000ff;width:20px;height:90px;margin-left:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div>"
    "</div>";
// F-RT (BO-DT1): espaciador vertical de 100px + <p>ab</p> (line-height 24,
// contenido y~=100..124). Bbox del texto (1,55)-(19,67) ±2px (R-TEXT).
static const char* kFRTBody =
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div><p>ab</p></div>";
// F-DSHORT (BO-DSHORT): contenido 40, rango 0.
static const char* kFDSHORTBody =
    "<div style=\"background-color:#ff0000;width:200px;height:40px\"></div>";
// F-DN2 (BO-DN2): F-RV + `overflow:scroll hidden` en body.
static const char* kFDN2Body =
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div>"
    "</div>";
// F-DORD (BO-DORD): raiz rango 0; anidado rango 100.
static const char* kFDORDBody =
    "<div style=\"width:100px;height:100px;overflow-y:scroll\">"
    "<div style=\"width:100px;height:200px;background-color:#ff0000\"></div>"
    "</div>";

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    const std::string frv = page_body_style("overflow-y:scroll", kFRVBody);
    const std::string frv_plain = page(kFRVBody);
    const std::string frh = page_body_style("overflow-x:scroll", kFRHBody);
    const std::string frb = page_body_style("overflow:scroll", kFRBBody);
    const std::string frt = page_body_style("overflow-y:scroll", kFRTBody);
    const std::string fshort = page_body_style("overflow-y:scroll", kFDSHORTBody);
    const std::string fdm1 = page_body_style("overflow-x:hidden;overflow-y:scroll", kFRBBody);
    const std::string fdn2 = page_body_style("overflow:scroll hidden", kFDN2Body);
    const std::string fvs = page_html_style("overflow-y:scroll", kFRVBody);
    const std::string fvis = page_html_style("overflow:visible", kFRVBody);
    const std::string ford = page_body_style("overflow-y:scroll", kFDORDBody);
    // BO-DV1: body y-scroll, alto, offset 0. px(196,25) thumb;
    // px(196,75) rojo. total 20000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 0)};
        V4Attempt a;
        assert(render_v4(frv, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 20000);
        expect_pixel(a.pixels, 196, 25, 70, 70, 185, 255);
        expect_pixel(a.pixels, 196, 75, 0, 0, 255, 255);
    }
    // BO-DV2: body y-scroll, alto, offset 50. px(196,50) thumb;
    // px(100,60) azul. total 20000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 50)};
        V4Attempt a;
        assert(render_v4(frv, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 20000);
        expect_pixel(a.pixels, 196, 50, 70, 70, 185, 255);
        expect_pixel(a.pixels, 100, 60, 255, 0, 0, 255);
    }
    // BO-DH1: body x-scroll, ancho, offset 0. px(50,96) thumb;
    // px(110,50) azul. total 20000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 0)};
        V4Attempt a;
        assert(render_v4(frh, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 20000);
        expect_pixel(a.pixels, 50, 96, 70, 70, 185, 255);
        expect_pixel(a.pixels, 110, 50, 255, 0, 0, 255);
    }
    // BO-DB1: body scroll, 300x200, offset (0,0). px(196,20) thumb;
    // px(60,96) = (185,70,70,255) thumb sobre azul (Rev 3, D1: la fila
    // y=96 cruza la banda azul horizontal de F-DB); px(196,96) corner
    // (36,36,220,255) (R-CORNER). total 20000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 0)};
        V4Attempt a;
        assert(render_v4(frb, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 20000);
        expect_pixel(a.pixels, 196, 20, 70, 70, 185, 255);
        expect_pixel(a.pixels, 60, 96, 185, 70, 70, 255);
        expect_pixel(a.pixels, 196, 96, 36, 36, 220, 255);
    }
    // BO-DT1: body y-scroll, texto, offset 50. Bbox del texto
    // (1,55)-(19,67) ±2px (R-TEXT). px(196,50) thumb.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 50)};
        V4Attempt a;
        assert(render_v4(frt, regular, bold, v, 1, &a) == AETHER_OK);
        expect_text_bbox(a.pixels, 0, 0, 194, 100, 1, 55, 19, 67, "BO-DT1 bbox");
        expect_pixel(a.pixels, 196, 50, 70, 70, 185, 255);
    }
    // BO-DVS: html y-scroll, alto, offset 0. px(196,25) thumb;
    // px(196,75) rojo. total 20000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 0)};
        V4Attempt a;
        assert(render_v4(fvs, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 20000);
        expect_pixel(a.pixels, 196, 25, 70, 70, 185, 255);
        expect_pixel(a.pixels, 196, 75, 0, 0, 255, 255);
    }
    // BO-DVS2: html y-scroll, alto, offset 50. px(196,50) thumb;
    // px(100,60) azul. total 20000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 50)};
        V4Attempt a;
        assert(render_v4(fvs, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 20000);
        expect_pixel(a.pixels, 196, 50, 70, 70, 185, 255);
        expect_pixel(a.pixels, 100, 60, 255, 0, 0, 255);
    }
    // BO-DSHORT: body y-scroll, corto, offset 0. Fila D-CHROME-CLIP en
    // B0. px(196,50) thumb; px(196,96) thumb; px(100,20) rojo;
    // px(100,50) transparente. total 8240.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 0)};
        V4Attempt a;
        assert(render_v4(fshort, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 8240);
        expect_pixel(a.pixels, 196, 50, 70, 70, 70, 140);
        expect_pixel(a.pixels, 196, 96, 70, 70, 70, 140);
        expect_pixel(a.pixels, 100, 20, 0, 0, 255, 255);
        expect_pixel(a.pixels, 100, 50, 0, 0, 0, 0);
    }
    // BO-DM1: body x-hidden y-scroll, 300x200, offset 0. Solo vertical:
    // px(196,25) thumb; px(100,96) azul (Rev 3, D1: la fila y=96 cruza
    // la banda azul de F-DB). total 20000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 0)};
        V4Attempt a;
        assert(render_v4(fdm1, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 20000);
        expect_pixel(a.pixels, 196, 25, 70, 70, 185, 255);
        expect_pixel(a.pixels, 100, 96, 255, 0, 0, 255);
    }
    // BO-DN2: body scroll hidden, 200x200, offset 0. Solo horizontal
    // forzado: px(100,96) thumb; px(196,50) rojo. total 20000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 0)};
        V4Attempt a;
        assert(render_v4(fdn2, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 20000);
        expect_pixel(a.pixels, 100, 96, 70, 70, 185, 255);
        expect_pixel(a.pixels, 196, 50, 0, 0, 255, 255);
    }
    // BO-DVIS: html visible, alto. Frame identico al control sin
    // declarar (D14): thumb 0..50, px(196,25) thumb; px(196,75) rojo.
    // total 20000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 0)};
        V4Attempt a;
        assert(render_v4(fvis, regular, bold, v, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 20000);
        expect_pixel(a.pixels, 196, 25, 70, 70, 185, 255);
        expect_pixel(a.pixels, 196, 75, 0, 0, 255, 255);
        V4Attempt b;
        assert(render_v4(frv_plain, regular, bold, v, 1, &b) == AETHER_OK);
        assert(a.pixels == b.pixels);
    }
    // BO-DORD: body y-scroll corto + anidado, offset raiz 0 + anidado 50.
    // px(196,50) thumb raiz; px(96,50) thumb anidado; px(50,50) rojo.
    // total 10400.
    {
        const aether_scroll_container_offset_t v[2] = {sc(0, 0, 0), sc(1, 0, 50)};
        V4Attempt a;
        assert(render_v4(ford, regular, bold, v, 2, &a) == AETHER_OK);
        expect_count(a.pixels, 0, 0, 200, 100, 10400);
        expect_pixel(a.pixels, 196, 50, 70, 70, 70, 140);
        expect_pixel(a.pixels, 96, 50, 70, 70, 185, 255);
        expect_pixel(a.pixels, 50, 50, 0, 0, 255, 255);
    }
    // BO-DG0: body `overflow:clip`, alto -> create -10/4/3.
    expect_b0_error(page_body_style("overflow:clip", kFRVBody), regular, bold, nullptr, 0,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE,
                    AETHER_B0_REASON_UNSUPPORTED, "BO-DG0 body clip");
    // BO-DG1: html `overflow:clip`, alto -> create -10/4/3.
    expect_b0_error(page_html_style("overflow:clip", kFRVBody), regular, bold, nullptr, 0,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE,
                    AETHER_B0_REASON_UNSUPPORTED, "BO-DG1 html clip");
    // BO-DG2: `<style>body{overflow:clip}</style>`, alto -> create
    // -10/3/3 (Cambio 2(d), selector standalone, stage CSS).
    expect_b0_error(page_style_block("body{overflow:clip}", kFRVBody), regular, bold, nullptr, 0,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_UNSUPPORTED,
                    "BO-DG2 body clip <style>");
    // BO-DG3: `<style>html{overflow:clip}</style>`, alto -> create
    // -10/3/3.
    expect_b0_error(page_style_block("html{overflow:clip}", kFRVBody), regular, bold, nullptr, 0,
                    AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_UNSUPPORTED,
                    "BO-DG3 html clip <style>");
    // BO-DST1: `<style>body{overflow:scroll}</style>`, alto, offset 0 ->
    // create+render rc=0. px(196,25) thumb (el vehiculo `<style>`
    // tambien admite scroll).
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 0)};
        V4Attempt a;
        assert(render_v4(page_style_block("body{overflow:scroll}", kFRVBody), regular, bold, v, 1,
                         &a) == AETHER_OK);
        expect_pixel(a.pixels, 196, 25, 70, 70, 185, 255);
    }
    // BO-DST2: `<style>/* body{overflow:clip} */</style>`, alto ->
    // create+render rc=0. px(196,50) rojo (el comentario no dispara el
    // guarda).
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 0)};
        V4Attempt a;
        assert(render_v4(page_style_block("/* body{overflow:clip} */", kFRVBody), regular, bold,
                         v, 1, &a) == AETHER_OK);
        expect_pixel(a.pixels, 196, 50, 0, 0, 255, 255);
    }
    // BO-DS1: body y-scroll, alto, escala 2, offset 0. Fisico 400x200.
    // px(396,50) thumb; px(396,150) rojo. total 80000.
    {
        const aether_scroll_container_offset_t v[1] = {sc(0, 0, 0)};
        V4Attempt a;
        assert(render_v4_q(frv, regular, bold, v, 1, 8, &a) == AETHER_OK);
        assert(count_nontransparent_w(a.pixels, 400, 0, 0, 400, 200) == 80000);
        expect_pixel_w(a.pixels, 400, 396, 50, 70, 70, 185, 255);
        expect_pixel_w(a.pixels, 400, 396, 150, 0, 0, 255, 255);
    }
    std::fprintf(stderr, "b0-declared-overflow: 19 filas BO-D PASS\n");
    return 0;
}
