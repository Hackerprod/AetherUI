// Ciclo 23: italicas (font-style: italic / oblique / normal) en la sesion
// B0 (§2.4-§2.6 del plan Rev 3). Espejo de test_b0_span.cpp
// (B0SourceSession directa (C++), render con render_a8 + masks(),
// render_session_attempt para los exitos y expect_b0_error para los
// triples de create) + test_b0_scale.cpp (render_session_attempt_vp para
// q8/q5) + test_b0_scroll_offset.cpp (render_v4/create_v4_checked para
// IB-SC1, API publica create_v4). Las guardias (-14,5,7) no aparecen en
// este ciclo: ninguna fila IB-G rechaza en la admision B2.
// Pixeles BGRA, byte-exacto (1 LSB es defecto, no tolerancia). Uso:
// test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf]. Viewport: 200x100; texto
// "ab" 16px DejaVu Sans #202020. Conteos y anclas MEDIDOS con el metodo
// del gemelo (§0.4 del plan). Total: 24 filas IB (10 exito + 1 escala 2 +
// 1 escala 1.25 + 1 scroll + 11 guardias). Las filas de exito pinnean
// ademas top-row-left y base-row-left EXACTOS (helper top_base_edges,
// misma logica que row_edges de probe-plan23.cpp).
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
           "<title>b0 text</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}
/* Ciclo 23: variante de page() con la etiqueta <body> propia (IB-6c: la
   italica se declara en <body> y se hereda a <p>). Misma logica que
   page_b0_attr de probe-c23.cpp. */
static std::string page_attr(const std::string& body_open, const std::string& body) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 text</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head>" +
           body_open + body + "</body></html>";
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
/* Ciclo 23 (§2.7): borde izquierdo de tinta de la fila superior (y=y0) y
   de la fila inferior (y=y1). EXACTOS (sin la tolerancia ±2 de
   expect_bbox, que se tragaría un SHIFT16=2). Misma lógica que row_edges
   de probe-plan23.cpp. */
static void top_base_edges(const std::vector<uint8_t>& pixels, int w, int h, int& top_left, int& base_left) {
    int y0 = -1, y1 = -1;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * (std::size_t)w + std::size_t(x)) * 4;
            if (p[3] != 0) { if (y0 < 0) y0 = y; y1 = y; }
        }
    assert(y0 >= 0);
    top_left = -1;
    for (int x = 0; x < w; ++x) {
        const auto* p = pixels.data() + (std::size_t(y0) * (std::size_t)w + std::size_t(x)) * 4;
        if (p[3] != 0) { top_left = x; break; }
    }
    base_left = -1;
    for (int x = 0; x < w; ++x) {
        const auto* p = pixels.data() + (std::size_t(y1) * (std::size_t)w + std::size_t(x)) * 4;
        if (p[3] != 0) { base_left = x; break; }
    }
    assert(top_left >= 0 && base_left >= 0);
}
static void expect_top_base(const std::vector<uint8_t>& pixels, int w, int h, int top, int base) {
    int tl = -1, bl = -1;
    top_base_edges(pixels, w, h, tl, bl);
    if (tl != top || bl != base) {
        std::fprintf(stderr, "top/base: got top=%d base=%d expected top=%d base=%d\n", tl, bl, top, base);
        assert(false);
    }
}
/* Ciclo 23: clusters de tinta de la fila superior (runs separados por
   >=1 px vacio). Para IB-3: el cluster central es la `d` del run `cd`;
   para IB-4: el cluster central del mixto va 2 px a la izquierda del
   gemelo todo-italico. Misma lógica que top_clusters_px de
   probe-c23.cpp. */
static void expect_top_clusters(const std::vector<uint8_t>& pixels, int w, int h,
                                int c0a, int c0b, int c1a, int c1b, int c2a, int c2b) {
    int y0 = -1;
    for (int y = 0; y < h && y0 < 0; ++y)
        for (int x = 0; x < w; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * (std::size_t)w + std::size_t(x)) * 4;
            if (p[3] != 0) { y0 = y; break; }
        }
    assert(y0 >= 0);
    int got[3][2] = {{-1, -1}, {-1, -1}, {-1, -1}};
    int n = 0, start = -1;
    for (int x = 0; x <= w; ++x) {
        const bool ink = x < w && pixels[(std::size_t(y0) * (std::size_t)w + std::size_t(x)) * 4 + 3] != 0;
        if (ink && start < 0) start = x;
        if (!ink && start >= 0) { if (n < 3) { got[n][0] = start; got[n][1] = x - 1; } ++n; start = -1; }
    }
    if (n != 3 || got[0][0] != c0a || got[0][1] != c0b || got[1][0] != c1a || got[1][1] != c1b ||
        got[2][0] != c2a || got[2][1] != c2b) {
        std::fprintf(stderr, "clusters: got n=%d [(%d,%d),(%d,%d),(%d,%d)] expected [(%d,%d),(%d,%d),(%d,%d)]\n",
                     n, got[0][0], got[0][1], got[1][0], got[1][1], got[2][0], got[2][1],
                     c0a, c0b, c1a, c1b, c2a, c2b);
        assert(false);
    }
}
/* Ciclo 22: total + rojo + bbox de una fila de exito en una sola llamada. */
static void row(const std::string& html, const std::vector<unsigned char>& regular,
                const std::vector<unsigned char>& bold, Viewport vp,
                int total, int red, int x0, int y0, int x1, int y1, int top, int base) {
    B0SourceSession session(html, regular, bold, vp);
    auto out = render_session_attempt_vp(session, vp);
    assert(out.status == s::Status::ok);
    assert(out.sequence == 1);
    expect_count(out.pixels, out.w, 0, 0, out.w, out.h, total);
    expect_red(out.pixels, out.w, 0, 0, out.w, out.h, red);
    expect_bbox(out.pixels, out.w, out.h, x0, y0, x1, y1);
    expect_top_base(out.pixels, out.w, out.h, top, base);
}
/* Ciclo 23: frame byte-identico entre dos fixtures (IB-5/IB-7/IB-G8). */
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

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    // IB-1..IB-10 (§2.4, q4; gemelos de §0.5, MEDIDOS en §4.0e).
    // Control B0: <p>abcd</p> total 254 bbox (0..37,5..17) top 11 base 1.
    row(page("<p style=\"font-style:italic;\">abcd</p>"), regular, bold, Viewport{200, 100, 1}, 259, 0, 1, 5, 39, 17, 13, 1);
    row(page("<p style=\"font-style:italic;\">H</p>"), regular, bold, Viewport{200, 100, 1}, 80, 0, 1, 5, 12, 17, 3, 1);
    {
        auto out = render_direct(page("<p>ab<span style=\"font-style:italic;\">cd</span>ef</p>"), regular, bold, Viewport{200, 100, 1});
        assert(out.status == s::Status::ok);
        expect_count(out.pixels, out.w, 0, 0, out.w, out.h, 361);
        expect_red(out.pixels, out.w, 0, 0, out.w, out.h, 0);
        expect_bbox(out.pixels, out.w, out.h, 0, 5, 54, 17);
        expect_top_clusters(out.pixels, out.w, out.h, 11, 12, 38, 39, 51, 54);
    }
    {
        auto out = render_direct(page("<p style=\"font-style:italic;\">ab<span style=\"font-style:normal;\">cd</span>ef</p>"), regular, bold, Viewport{200, 100, 1});
        assert(out.status == s::Status::ok);
        expect_count(out.pixels, out.w, 0, 0, out.w, out.h, 366);
        expect_red(out.pixels, out.w, 0, 0, out.w, out.h, 0);
        expect_bbox(out.pixels, out.w, out.h, 1, 5, 57, 17);
        expect_top_clusters(out.pixels, out.w, out.h, 13, 15, 36, 37, 53, 57);
    }
    identical(page("<p style=\"font-style:italic;\">abcd</p>"), page("<p style=\"font-style:oblique;\">abcd</p>"), regular, bold, Viewport{200, 100, 1}, 259);
    row(page("<h1 style=\"font-style:italic;\">abcd</h1>"), regular, bold, Viewport{200, 100, 1}, 259, 0, 1, 5, 39, 17, 13, 1);
    row(page("<div style=\"font-style:italic;\">abcd</div>"), regular, bold, Viewport{200, 100, 1}, 259, 0, 1, 5, 39, 17, 13, 1);
    row(page_attr("<body style=\"font-style:italic;\">", "<p>abcd</p>"), regular, bold, Viewport{200, 100, 1}, 259, 0, 1, 5, 39, 17, 13, 1);
    identical(page("<p>abcd</p>"), page("<p style=\"font-style:normal;\">abcd</p>"), regular, bold, Viewport{200, 100, 1}, 254);
    row(page("<p style=\"font-style:italic;font-weight:700;\">abcd</p>"), regular, bold, Viewport{200, 100, 1}, 356, 0, 1, 5, 44, 17, 14, 1);
    row(page("<p style=\"font-style:italic;color:#ff0000;\">abcd</p>"), regular, bold, Viewport{200, 100, 1}, 259, 17, 1, 5, 39, 17, 13, 1);
    row(page("<p style=\"font-style:italic;font-size:20px;\">abcd</p>"), regular, bold, Viewport{200, 100, 1}, 366, 0, 1, 3, 49, 19, 17, 3);
    // IB-S2 (§2.5, escala 2, Viewport fisico 400x200; D2: top = control q8 + 5, total 798).
    row(page("<p style=\"font-style:italic;\">abcd</p>"), regular, bold, Viewport{400, 200, 2}, 798, 0, 2, 10, 79, 35, 27, 5);
    // IB-S125 (§2.5, escala 1.25, Viewport fisico 250x125; SHIFT125 = 3).
    row(page("<p style=\"font-style:italic;\">abcd</p>"), regular, bold, Viewport{250, 125, 1.25}, 366, 0, 1, 6, 49, 22, 17, 3);
    // IB-SC1 (§2.5, scroll; forma BP-SC1, span italico fs:40px/lh:40px;
    // totales MEDIDOS en R-SC1: 1532/1529; offset 37 -> (-14,7,7)).
    {
        const std::string html = page("<div style=\"overflow-y:scroll;height:100px;\">"
                                      "<p>aa</p><p>bb</p>"
                                      "<p>cc<span style=\"font-size:40px;line-height:40px;font-style:italic;\">dd</span>ee</p>"
                                      "<p>dd</p><p>ee</p></div>");
        const aether_scroll_container_offset_t v0[1] = {sc(0, 0, 0)};
        const aether_scroll_container_offset_t v36[1] = {sc(0, 0, 36)};
        const aether_scroll_container_offset_t v37[1] = {sc(0, 0, 37)};
        V4Attempt a;
        assert(render_v4(html, regular, bold, v0, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 200, 0, 0, 200, 100, 1532);
        expect_pixel(a.pixels, 200, 196, 50, 70, 70, 70, 140);
        expect_pixel(a.pixels, 200, 194, 0, 22, 22, 22, 44);
        assert(render_v4(html, regular, bold, v36, 1, &a) == AETHER_OK);
        expect_count(a.pixels, 200, 0, 0, 200, 100, 1529);
        expect_pixel(a.pixels, 200, 196, 50, 70, 70, 70, 140);
        expect_pixel(a.pixels, 200, 196, 0, 0, 0, 0, 0);
        expect_b0_error_v4(html, regular, bold, v37, 1, AETHER_ERROR_INTERNAL, AETHER_B0_STAGE_TRANSPORT,
                           AETHER_B0_REASON_INVARIANT, "IB-SC1 offset 37");
    }
    // IB-G1..IB-G11 (§2.6, guardias; triples del plan, VERIFICADOS en
    // §4.0e con la sonda del intento 2).
    expect_b0_error(page("<p style=\"font-style:garbage;\">abcd</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 3, 4);
    expect_b0_error(page("<p style=\"letter-spacing:1px;\">abcd</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 3, 4);
    expect_b0_error(page("<p style=\"font-style:oblique 10deg;\">abcd</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 3, 4);
    expect_b0_error(page("<p style=\"font-style:italic;font-size:20px;line-height:16px;\">abcd</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 4, 3);
    expect_b0_error(page("<p style=\"font-style:italic;font-size:49px;\">abcd</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 3, 4);
    {
        auto out = render_direct(page("<p>ab<span style=\"font-style:italic;\"></span>cd</p>"), regular, bold, Viewport{200, 100, 1});
        assert(out.status == s::Status::ok);
        expect_count(out.pixels, out.w, 0, 0, out.w, out.h, 254);
    }
    identical(page("<p style=\"font-style:italic;\">abcdef</p>"), page("<p><span style=\"font-style:italic;\">ab<span style=\"font-style:italic;\">cd</span>ef</span></p>"), regular, bold, Viewport{200, 100, 1}, 372);
    expect_b0_error(page("<p style=\"font-style:italic;\">\xef\xac\x81</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 2, 3);
    expect_b0_error(page("<p style=\"font-style:italic;\">\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 2, 3);
    expect_b0_error(page("<p>ab<span style=\"font-style:italic;\">\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82</span></p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, 5, 3);
    row(page("<p style=\"font-style:italic;\">g</p>"), regular, bold, Viewport{200, 100, 1}, 82, 0, 1, 8, 10, 20, 4, 1);
    std::fprintf(stderr, "b0-text: 24 filas IB PASS\n");
    return 0;
}
