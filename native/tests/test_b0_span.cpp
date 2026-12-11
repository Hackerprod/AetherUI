// Ciclo 22: span inline con estilo de texto en la sesion B0 (§2.6-§2.8 del
// plan). Espejo de test_b0_text_shadow.cpp (B0SourceSession directa (C++),
// render con render_a8 + masks(), render_session_attempt para los exitos
// y expect_b0_error para los triples de create) + test_b0_scale.cpp
// (render_session_attempt_vp para q8/q5) + test_b0_scroll_offset.cpp
// (render_v4/create_v4_checked para BP-SC1, API publica create_v4).
// Las 5 guardias (-14,5,7) usan expect_b0_error_b2 (patron B-TS25 del
// ciclo 13, D3): la sesion C++ lanza std::invalid_argument en la admision
// B2 y la API C publica lo traduce a create -14/5/7.
// Pixeles BGRA, byte-exacto (1 LSB es defecto, no tolerancia). Uso:
// test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf]. Viewport: 200x100; texto
// "ab" 16px DejaVu Sans #202020. Conteos y anclas MEDIDOS con el metodo
// del gemelo (§0.4 del plan). Total: 41 filas BO (18 exito + 3 escala 2 +
// 4 escala 1.25 + 1 wrapping + 1 scroll + 14 guardias). BP-SC1 usa el
// fixture del plan Rev 2 (ver D1 en c-implementation.md).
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
           "<title>b0 span</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}
struct RenderAttempt {
    std::vector<uint8_t> pixels;
    int w = 0, h = 0;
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
    out.w = (int)vp.width; out.h = (int)vp.height;
    if (result.status == s::Status::ok) {
        std::optional<Frame> f;
        assert(store.copy_confirmed(f) == FrameStatus::ok && f);
        out.pixels = f->pixels;
        out.sequence = f->sequence;
    }
    return out;
}
static void expect_pixel(const std::vector<uint8_t>& pixels, int w, int x, int y, uint8_t b, uint8_t g, uint8_t r,
                         uint8_t a) {
    const auto* p = pixels.data() + (std::size_t(y) * (std::size_t)w + std::size_t(x)) * 4;
    assert(p[0] == b && p[1] == g && p[2] == r && p[3] == a);
}
static int count_nontransparent(const std::vector<uint8_t>& pixels, int w, int x0, int y0, int x1, int y1) {
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * (std::size_t)w + std::size_t(x)) * 4;
            if (p[3] != 0) ++n;
        }
    return n;
}
static void expect_count(const std::vector<uint8_t>& pixels, int w, int x0, int y0, int x1, int y1, int expected) {
    const int n = count_nontransparent(pixels, w, x0, y0, x1, y1);
    if (n != expected)
        std::fprintf(stderr, "count (%d,%d)-(%d,%d): got %d expected %d\n", x0, y0, x1, y1, n, expected);
    assert(n == expected);
}
static int count_red(const std::vector<uint8_t>& pixels, int w, int x0, int y0, int x1, int y1) {
    int n = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * (std::size_t)w + std::size_t(x)) * 4;
            if (p[2] == 255 && p[1] == 0 && p[0] == 0) ++n;
        }
    return n;
}
static void expect_red(const std::vector<uint8_t>& pixels, int w, int x0, int y0, int x1, int y1, int expected) {
    const int n = count_red(pixels, w, x0, y0, x1, y1);
    if (n != expected)
        std::fprintf(stderr, "red (%d,%d)-(%d,%d): got %d expected %d\n", x0, y0, x1, y1, n, expected);
    assert(n == expected);
}
/* Ciclo 22: bbox de los pixeles no transparentes; cada borde ±2px. */
static void expect_bbox(const std::vector<uint8_t>& pixels, int w, int h, int ex0, int ey0, int ex1, int ey1) {
    int mnx = w, mny = h, mxx = -1, mxy = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * (std::size_t)w + std::size_t(x)) * 4;
            if (p[3] == 0) continue;
            if (x < mnx) mnx = x; if (x > mxx) mxx = x;
            if (y < mny) mny = y; if (y > mxy) mxy = y;
        }
    if (std::abs(mnx - ex0) > 2 || std::abs(mny - ey0) > 2 || std::abs(mxx - ex1) > 2 || std::abs(mxy - ey1) > 2) {
        std::fprintf(stderr, "bbox: got (%d,%d)-(%d,%d) expected (%d,%d)-(%d,%d) ±2\n",
                     mnx, mny, mxx, mxy, ex0, ey0, ex1, ey1);
        assert(false);
    }
}
/* Ciclo 22: lo mismo, restringido a una region (BP-W1 por linea). */
static void expect_bbox_region(const std::vector<uint8_t>& pixels, int w, int x0, int y0, int x1, int y1,
                               int ex0, int ey0, int ex1, int ey1) {
    int mnx = x1, mny = y1, mxx = x0 - 1, mxy = y0 - 1;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * (std::size_t)w + std::size_t(x)) * 4;
            if (p[3] == 0) continue;
            if (x < mnx) mnx = x; if (x > mxx) mxx = x;
            if (y < mny) mny = y; if (y > mxy) mxy = y;
        }
    if (std::abs(mnx - ex0) > 2 || std::abs(mny - ey0) > 2 || std::abs(mxx - ex1) > 2 || std::abs(mxy - ey1) > 2) {
        std::fprintf(stderr, "bbox region (%d,%d)-(%d,%d): got (%d,%d)-(%d,%d) expected (%d,%d)-(%d,%d) ±2\n",
                     x0, y0, x1, y1, mnx, mny, mxx, mxy, ex0, ey0, ex1, ey1);
        assert(false);
    }
}
/* Ciclo 22: total + rojo + bbox de una fila de exito en una sola llamada. */
static void row(const std::string& html, const std::vector<unsigned char>& regular,
                const std::vector<unsigned char>& bold, Viewport vp,
                int total, int red, int x0, int y0, int x1, int y1) {
    B0SourceSession session(html, regular, bold, vp);
    auto out = render_session_attempt_vp(session, vp);
    assert(out.status == s::Status::ok);
    assert(out.sequence == 1);
    expect_count(out.pixels, out.w, 0, 0, out.w, out.h, total);
    expect_red(out.pixels, out.w, 0, 0, out.w, out.h, red);
    expect_bbox(out.pixels, out.w, out.h, x0, y0, x1, y1);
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
/* Ciclo 22 (D3): las guardias (-14,5,7) rechazan en la admision de la
   fuente B2 (layout_engine.cpp:960): la sesion C++ lanza
   std::invalid_argument ("B2 inline source admission rejected; legacy
   fallback forbidden") y la API C publica lo traduce a create -14/5/7
   (TEXT/INVARIANT). Patron B-TS25 del ciclo 13: comprobar ambas cosas.
   expect_b0_error no sirve aqui: solo captura B0SourceError. */
static void expect_b0_error_b2(const std::string& html, const std::vector<unsigned char>& regular,
                               const std::vector<unsigned char>& bold) {
    bool threw = false;
    try {
        B0SourceSession session(html, regular, bold, Viewport{200, 100, 1});
        (void)session.prepare();
    } catch (const std::invalid_argument& e) {
        threw = true;
        assert(std::string(e.what()).find("B2 inline source admission rejected") != std::string::npos);
    }
    assert(threw);
    aether_b0_source_options_v2 o{};
    o.struct_size = sizeof(o); o.version = 2;
    o.regular_font = regular.data(); o.regular_font_size = regular.size();
    o.bold_font = bold.data(); o.bold_font_size = bold.size();
    aether_b0_source_diagnostic_v1 d{};
    d.struct_size = sizeof(d); d.version = 1;
    aether_b0_source_t bs = nullptr;
    const aether_status_t rc = aether_b0_source_create_v3(200, 100, html.c_str(), html.size(), &o, 4, &bs, &d);
    assert(rc == AETHER_ERROR_INTERNAL);
    assert(d.stage == AETHER_B0_STAGE_TEXT);
    assert(d.reason == AETHER_B0_REASON_INVARIANT);
    assert(!bs);
}
/* Ciclo 18: crea con create_v4, renderiza, copia el frame y destruye. */
static aether_scroll_container_offset_t sc(uint32_t ord, double x, double y) {
    aether_scroll_container_offset_t o{};
    o.container_ordinal = ord;
    o.x = x;
    o.y = y;
    return o;
}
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
static void expect_b0_error_v4(const std::string& html, const std::vector<unsigned char>& regular,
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

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    // BP-1..BP-18 (§2.6, q4; gemelos de §0.5, MEDIDOS en §4.0e).
    row(page("<p>ab<span>cd</span></p>"), regular, bold, Viewport{200, 100, 1}, 254, 0, 0, 5, 37, 17);
    row(page("<p>ab<span style=\"color:#ff0000;\">cd</span></p>"), regular, bold, Viewport{200, 100, 1}, 254, 9, 0, 5, 37, 17);
    row(page("<p>ab<span style=\"font-size:20px;\">cd</span></p>"), regular, bold, Viewport{200, 100, 1}, 298, 0, 0, 3, 41, 19);
    row(page("<p>ab<span style=\"font-weight:700;\">cd</span></p>"), regular, bold, Viewport{200, 100, 1}, 301, 0, 0, 5, 39, 17);
    row(page("<p>ab<span>cd<span>ef</span>gh</span></p>"), regular, bold, Viewport{200, 100, 1}, 501, 0, 0, 5, 73, 20);
    row(page("<p>ab<span></span>cd</p>"), regular, bold, Viewport{200, 100, 1}, 254, 0, 0, 5, 37, 17);
    row(page("<div>ab<span>cd</span></div>"), regular, bold, Viewport{200, 100, 1}, 254, 0, 0, 5, 37, 17);
    row(page("<h1>ab<span>cd</span></h1>"), regular, bold, Viewport{200, 100, 1}, 254, 0, 0, 5, 37, 17);
    row(page("<p>ab<span style=\"color:#ff0000;font-size:20px;\">cd</span></p>"), regular, bold, Viewport{200, 100, 1}, 298, 28, 0, 3, 41, 19);
    row(page("<p>ab<span style=\"line-height:32px;\">cd</span></p>"), regular, bold, Viewport{200, 100, 1}, 254, 0, 0, 9, 37, 21);
    row(page("<p style=\"font-size:20px;\">ab<span style=\"font-size:2em;line-height:48px;\">cd</span>ef</p>"), regular, bold, Viewport{200, 100, 1}, 873, 0, 1, 7, 92, 38);
    row(page("<p style=\"font-size:20px;line-height:48px;\">ab<span style=\"font-size:2em;\">cd</span>ef</p>"), regular, bold, Viewport{200, 100, 1}, 873, 0, 1, 7, 92, 38);
    row(page("<p>ab<span style=\"font-size:1rem;\">cd</span></p>"), regular, bold, Viewport{200, 100, 1}, 254, 0, 0, 5, 37, 17);
    row(page("<p>ab<span>caf\xc3\xa9</span></p>"), regular, bold, Viewport{200, 100, 1}, 364, 0, 0, 4, 53, 17);
    row(page("<p>ab<span style=\"color:#ff0000;\">cd<span style=\"font-size:20px;\">ef</span>gh</span>ij</p>"), regular, bold, Viewport{200, 100, 1}, 623, 63, 0, 3, 85, 22);
    row(page("<p>ab<strong>cd</strong></p>"), regular, bold, Viewport{200, 100, 1}, 301, 0, 0, 5, 39, 17);
    row(page("<p>ab<a>cd</a></p>"), regular, bold, Viewport{200, 100, 1}, 254, 0, 0, 5, 37, 17);
    row(page("<p>ab<span style=\"background-color:transparent;\">cd</span></p>"), regular, bold, Viewport{200, 100, 1}, 254, 0, 0, 5, 37, 17);
    row(page("<p>ab<span style=\"opacity:1;\">cd</span></p>"), regular, bold, Viewport{200, 100, 1}, 254, 0, 0, 5, 37, 17);
    // BP-S1..BP-S3 (§2.7, escala 2, Viewport fisico 400x200).
    row(page("<p>ab<span>cd</span></p>"), regular, bold, Viewport{400, 200, 2}, 771, 0, 1, 10, 74, 35);
    row(page("<p>ab<span style=\"color:#ff0000;\">cd</span></p>"), regular, bold, Viewport{400, 200, 2}, 771, 127, 1, 10, 74, 35);
    row(page("<p>ab<span style=\"font-size:20px;\">cd</span></p>"), regular, bold, Viewport{400, 200, 2}, 955, 0, 1, 7, 83, 38);
    // BP-F1..BP-F4 (§2.7, escala 1.25, Viewport fisico 250x125).
    row(page("<p>ab<span>cd</span></p>"), regular, bold, Viewport{250, 125, 1.25}, 350, 0, 1, 6, 46, 22);
    row(page("<p>ab<span style=\"color:#ff0000;\">cd</span></p>"), regular, bold, Viewport{250, 125, 1.25}, 350, 27, 1, 6, 46, 22);
    row(page("<p>ab<span style=\"font-size:20px;\">cd</span></p>"), regular, bold, Viewport{250, 125, 1.25}, 425, 0, 1, 4, 52, 24);
    row(page("<p>ab<span style=\"font-size:0.6rem;\">cd</span></p>"), regular, bold, Viewport{250, 125, 1.25}, 265, 0, 1, 6, 38, 22);
    // BP-W1 (§2.7, wrapping; sesion 100x100; bbox por linea en §4.0e R-WRAP).
    {
        B0SourceSession session(page("<p style=\"white-space:normal;\">aa bb cc <span style=\"color:#ff0000;\">dd ee</span> ff gg hh ii jj kk</p>"), regular, bold, Viewport{100, 100, 1});
        auto out = render_session_attempt_vp(session, Viewport{100, 100, 1});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, out.w, 0, 0, out.w, out.h, 1259);
        expect_red(out.pixels, out.w, 0, 0, out.w, out.h, 15);
        expect_bbox(out.pixels, out.w, out.h, 0, 5, 91, 68);
        // R-WRAP (§4.0e): por linea (MEDIDO): linea 1 501/10/(0..91,5..17),
        // linea 2 476/5/(0..85,29..44), linea 3 282/0/(1..46,53..68).
        expect_count(out.pixels, out.w, 0, 0, out.w, 24, 501);
        expect_red(out.pixels, out.w, 0, 0, out.w, 24, 10);
        expect_bbox_region(out.pixels, out.w, 0, 0, out.w, 24, 0, 5, 91, 17);
        expect_count(out.pixels, out.w, 0, 24, out.w, 48, 476);
        expect_red(out.pixels, out.w, 0, 24, out.w, 48, 5);
        expect_bbox_region(out.pixels, out.w, 0, 24, out.w, 48, 0, 29, 85, 44);
        expect_count(out.pixels, out.w, 0, 48, out.w, 72, 282);
        expect_red(out.pixels, out.w, 0, 48, out.w, 72, 0);
        expect_bbox_region(out.pixels, out.w, 0, 48, out.w, 72, 1, 53, 46, 68);
    }
    // BP-SC1 (§2.7, scroll; fixture del plan Rev 3 con line-height:40px
    // en el span, D1; ver c-implementation-2.md).
    // Las anclas del thumb son las MEDIDAS en §4.0e (R-SC1-FIX) con el
    // fixture corregido: banda y1..y72 a offset 0, y27..y98 a offset 36,
    // thumb x=194..197.
    {
        const std::string html = page("<div style=\"overflow-y:scroll;height:100px;\">"
                                      "<p>aa</p><p>bb</p>"
                                      "<p>cc<span style=\"font-size:40px;line-height:40px;\">dd</span>ee</p>"
                                      "<p>dd</p><p>ee</p></div>");
        const aether_scroll_container_offset_t v0[1] = {sc(0, 0, 0)};
        const aether_scroll_container_offset_t v36[1] = {sc(0, 0, 36)};
        const aether_scroll_container_offset_t v37[1] = {sc(0, 0, 37)};
        V4Attempt a;
        assert(render_v4(html, regular, bold, v0, 1, &a) == AETHER_OK);
        expect_pixel(a.pixels, 200, 196, 50, 70, 70, 70, 140);
        expect_pixel(a.pixels, 200, 194, 0, 22, 22, 22, 44);
        assert(render_v4(html, regular, bold, v36, 1, &a) == AETHER_OK);
        expect_pixel(a.pixels, 200, 196, 50, 70, 70, 70, 140);
        expect_pixel(a.pixels, 200, 196, 0, 0, 0, 0, 0);
        expect_b0_error_v4(html, regular, bold, v37, 1, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT,
                           AETHER_B0_REASON_INVARIANT, "BP-SC1 offset 37");
    }
    // BP-G1..BP-G14 (§2.8, guardias; triple diagnostico).
    expect_b0_error(page("<p>ab<span style=\"background-color:#0000ff;\">cd</span></p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 4, 3);
    expect_b0_error_b2(page("<p>ab<span style=\"text-shadow:2px 2px 0 #ff0000;\">cd</span></p>"), regular, bold);
    expect_b0_error(page("<p>ab<span style=\"padding:1px;\">cd</span></p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 3, 4);
    expect_b0_error(page("<p>ab<span style=\"width:10px;\">cd</span></p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 4, 3);
    expect_b0_error(page("<p>ab<span style=\"display:block;\">cd</span></p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 4, 3);
    expect_b0_error(page("<p style=\"white-space:normal;\">ab<span style=\"white-space:nowrap;\">cd</span></p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 4, 3);
    row(page("<p>ab<span style=\"text-transform:uppercase;\">cd</span></p>"), regular, bold, Viewport{200, 100, 1}, 298, 0, 0, 5, 42, 17);
    /* Ciclo 23 (Cambio 9): BP-G (span italic) BORRADA — la italica se admite (IB-3). */
    expect_b0_error_b2(page("<p>ab<span style=\"box-shadow:2px 2px 0 #ff0000;\">cd</span></p>"), regular, bold);
    expect_b0_error_b2(page("<p>ab<span style=\"transform:translate(10px,0);\">cd</span></p>"), regular, bold);
    expect_b0_error_b2(page("<p>ab<span style=\"opacity:0.5;\">cd</span></p>"), regular, bold);
    expect_b0_error(page("<p>ab<span style=\"font-size:0.6rem;\">cd</span></p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 4, 3);
    expect_b0_error(page("<p style=\"font-size:20px;\">ab<span style=\"font-size:2em;\">cd</span>ef</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 4, 3);
    expect_b0_error_b2(page("<p style=\"text-shadow:2px 2px 0 #ff0000;\">ab<span>cd</span>ef</p>"), regular, bold);
    std::fprintf(stderr, "b0-span: 41 filas BP PASS\n");
    return 0;
}
