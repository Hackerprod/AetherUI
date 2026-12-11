// Ciclo 24: text-transform (uppercase / lowercase / none) en la sesion
// B0 (§2.4-§2.6 del plan Rev 3). Espejo de test_b0_text.cpp
// (B0SourceSession directa (C++), render con render_a8 + masks(),
// render_session_attempt para los exitos y expect_b0_error para los
// triples de create) + test_b0_scale.cpp (render_session_attempt_vp para
// q8/q5) + test_b0_scroll_offset.cpp (render_v4/create_v4_checked para
// TB-SC1, API publica create_v4). Pixeles BGRA, byte-exacto (1 LSB es
// defecto, no tolerancia). Uso:
// test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf]. Viewport: 200x100.
// Conteos y anclas MEDIDOS con el metodo del gemelo (§0.4 del plan).
// Total: 27 filas TB (18 exito + 2 escalas + 1 scroll + 6 guardias).
// TB-20: UPPERCASE es exito en B0 (word() minusculiza, §0.4.3, D8).
// TB-SC1: scroll de raiz (ordinal 0), linea de 40 `a`; thumb horizontal
// y=95..96, color (70,70,70,140), medido por escaneo de las filas
// y=95..96 (C11); solo offsets enteros (C10).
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
#include <cstring>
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
           "<title>b0 text-transform</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}
/* Ciclo 23: variante de page() con la etiqueta <body> propia (TB-7: el
   transform se declara en <body> y se hereda a <p>). */
static std::string page_attr(const std::string& body_open, const std::string& body) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 text-transform</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head>" +
           body_open + body + "</body></html>";
}
/* Ciclo 24: variante de page() con la etiqueta <html> propia (TB-8: el
   transform se declara en <html> y se hereda a <p>). */
static std::string page_html(const std::string& html_open, const std::string& body) {
    return "<!doctype html>" + html_open +
           "<head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 text-transform</title><style>"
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
/* Ciclo 23: frame byte-identico entre dos fixtures (TB-17/TB-G8). */
static RenderAttempt render_direct(const std::string& html, const std::vector<unsigned char>& regular,
                                   const std::vector<unsigned char>& bold, Viewport vp) {
    B0SourceSession session(html, regular, bold, vp);
    return render_session_attempt_vp(session, vp);
}
static void identical(const std::string& html_a, const std::string& html_b,
                      const std::vector<unsigned char>& regular, const std::vector<unsigned char>& bold,
                      Viewport vp, int total) {
    auto a = render_direct(html_a, regular, bold, vp);
    auto b = render_direct(html_b, regular, bold, vp);
    assert(a.status == s::Status::ok && b.status == s::Status::ok);
    assert(a.pixels.size() == b.pixels.size());
    assert(std::memcmp(a.pixels.data(), b.pixels.data(), a.pixels.size()) == 0);
    expect_count(b.pixels, b.w, 0, 0, b.w, b.h, total);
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
    o.struct_size = sizeof(o); o.version = 2;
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
/* Ciclo 24 (TB-SC1): banda del thumb horizontal en las filas y=95..96
   (C11): pixeles con el color exacto del thumb (70,70,70,140); la banda
   es el min/max x en ambas filas. */
static void expect_thumb_band(const std::vector<uint8_t>& pixels, int w, int ex0, int ex1) {
    int mnx = w, mxx = -1;
    for (int y = 95; y <= 96; ++y)
        for (int x = 0; x < w; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * (std::size_t)w + std::size_t(x)) * 4;
            if (p[0] == 70 && p[1] == 70 && p[2] == 70 && p[3] == 140) { if (x < mnx) mnx = x; if (x > mxx) mxx = x; }
        }
    if (mnx != ex0 || mxx != ex1) {
        std::fprintf(stderr, "thumb: got x%d..x%d expected x%d..x%d\n", mnx, mxx, ex0, ex1);
        assert(false);
    }
}

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    // TB-1..TB-17 (§2.4, q4; gemelos de §0, MEDIDOS en §4.0e).
    // Control B0: <p>abcd</p> total 254 bbox (0..37,5..17).
    row(page("<p style=\"text-transform:uppercase;\">abcd</p>"), regular, bold, Viewport{200, 100, 1}, 325, 0, 0, 5, 44, 17);
    row(page("<p style=\"text-transform:lowercase;\">ABCD</p>"), regular, bold, Viewport{200, 100, 1}, 254, 0, 0, 5, 37, 17);
    row(page("<p>ab<span style=\"text-transform:uppercase;\">cd</span>ef</p>"), regular, bold, Viewport{200, 100, 1}, 405, 0, 0, 5, 59, 17);
    row(page("<p>AB<span style=\"text-transform:lowercase;\">CD</span>EF</p>"), regular, bold, Viewport{200, 100, 1}, 424, 0, 0, 5, 59, 17);
    row(page("<h1 style=\"text-transform:uppercase;\">abcd</h1>"), regular, bold, Viewport{200, 100, 1}, 325, 0, 0, 5, 44, 17);
    row(page("<div style=\"text-transform:uppercase;\"><p>abcd</p></div>"), regular, bold, Viewport{200, 100, 1}, 325, 0, 0, 5, 44, 17);
    row(page_attr("<body style=\"text-transform:uppercase;\">", "<p>abcd</p>"), regular, bold, Viewport{200, 100, 1}, 325, 0, 0, 5, 44, 17);
    row(page_html("<html lang=\"es\" style=\"text-transform:uppercase;\">", "<p>abcd</p>"), regular, bold, Viewport{200, 100, 1}, 325, 0, 0, 5, 44, 17);
    row(page("<p style=\"font-style:italic;text-transform:uppercase;\">abcd</p>"), regular, bold, Viewport{200, 100, 1}, 320, 0, 0, 5, 45, 17);
    row(page("<p style=\"text-transform:uppercase;font-weight:700;\">abcd</p>"), regular, bold, Viewport{200, 100, 1}, 434, 0, 0, 5, 48, 17);
    row(page("<p style=\"text-transform:uppercase;color:#ff0000;\">abcd</p>"), regular, bold, Viewport{200, 100, 1}, 325, 51, 0, 5, 44, 17);
    row(page("<p style=\"text-transform:uppercase;font-size:20px;\">abcd</p>"), regular, bold, Viewport{200, 100, 1}, 438, 0, 0, 4, 55, 19);
    row(page("<p style=\"text-transform:uppercase;\">caf\xc3\xa9</p>"), regular, bold, Viewport{200, 100, 1}, 279, 0, 0, 4, 40, 17);
    row(page("<input type=\"text\" value=\"abcd\" style=\"text-transform:uppercase;\">"), regular, bold, Viewport{200, 100, 1}, 325, 0, 0, 5, 44, 17);
    row(page("<button type=\"button\" style=\"text-transform:uppercase;\">abcd</button>"), regular, bold, Viewport{200, 100, 1}, 325, 0, 0, 5, 44, 17);
    row(page("<input type=\"text\" placeholder=\"abcd\" style=\"text-transform:uppercase;\">"), regular, bold, Viewport{200, 100, 1}, 325, 0, 0, 5, 44, 17);
    identical(page("<p>abcd</p>"), page("<p style=\"text-transform:none;\">abcd</p>"), regular, bold, Viewport{200, 100, 1}, 254);
    // TB-18/TB-19 (§2.5, escalas 2 y 1.25; frame fisico 400x200 / 250x125).
    row(page("<p style=\"text-transform:uppercase;\">abcd</p>"), regular, bold, Viewport{400, 200, 2}, 996, 0, 0, 11, 88, 35);
    row(page("<p style=\"text-transform:uppercase;\">abcd</p>"), regular, bold, Viewport{250, 125, 1.25}, 438, 0, 0, 7, 55, 22);
    // TB-20 (§2.4, D8: UPPERCASE es exito en B0 por word()).
    row(page("<p style=\"text-transform:UPPERCASE;\">abcd</p>"), regular, bold, Viewport{200, 100, 1}, 325, 0, 0, 5, 44, 17);
    // TB-SC1 (§2.5, scroll de raiz ordinal 0, linea de 40 `a`; totales y
    // thumb MEDIDOS en R-SC1; solo offsets enteros, C10).
    {
        const std::string up = page("<p style=\"text-transform:uppercase;\">aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa</p>");
        const std::string low = page("<p>aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa</p>");
        const aether_scroll_container_offset_t v0[1] = {sc(0, 0, 0)};
        const aether_scroll_container_offset_t v200[1] = {sc(0, 200, 0)};
        const aether_scroll_container_offset_t v300[1] = {sc(0, 300, 0)};
        V4Attempt a;
        assert(render_v4(up, regular, bold, v0, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 200, 0, 0, 200, 100, 1702);
        expect_thumb_band(a.pixels, 200, 1, 90);
        expect_pixel(a.pixels, 200, 50, 95, 70, 70, 70, 140);
        expect_pixel(a.pixels, 200, 150, 95, 0, 0, 0, 0);
        assert(render_v4(up, regular, bold, v200, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 200, 0, 0, 200, 100, 1711);
        expect_thumb_band(a.pixels, 200, 92, 181);
        expect_pixel(a.pixels, 200, 50, 95, 0, 0, 0, 0);
        expect_pixel(a.pixels, 200, 150, 95, 70, 70, 70, 140);
        expect_b0_error_v4(up, regular, bold, v300, 1, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT,
                           AETHER_B0_REASON_INVARIANT, "TB-SC1 offset 300");
        assert(render_v4(low, regular, bold, v0, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 200, 0, 0, 200, 100, 1693);
        expect_thumb_band(a.pixels, 200, 1, 100);
        expect_b0_error_v4(low, regular, bold, v200, 1, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT,
                           AETHER_B0_REASON_INVARIANT, "TB-SC1 low offset 200");
    }
    // TB-G1..TB-G8 (§2.6, guardias).
    expect_b0_error(page("<p style=\"text-transform:full-width;\">abcd</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 3, 4);
    expect_b0_error(page("<p style=\"text-transform:uppercase lowercase;\">abcd</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 3, 4);
    expect_b0_error(page("<p style=\"letter-spacing:1px;\">abcd</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 3, 4);
    expect_b0_error(page("<p style=\"font-style:oblique 10deg;\">abcd</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 3, 4);
    {
        auto out = render_direct(page("<p>ab<span style=\"text-transform:uppercase;\"></span>cd</p>"), regular, bold, Viewport{200, 100, 1});
        assert(out.status == s::Status::ok);
        expect_count(out.pixels, out.w, 0, 0, out.w, out.h, 254);
    }
    identical(page("<p style=\"text-transform:uppercase;\">abcdef</p>"), page("<p style=\"text-transform:uppercase;\">ab<span style=\"text-transform:uppercase;\">cd</span>ef</p>"), regular, bold, Viewport{200, 100, 1}, 456);
    std::fprintf(stderr, "b0-text-transform: 27 filas TB PASS\n");
    return 0;
}
