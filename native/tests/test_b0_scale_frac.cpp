// Ciclo 17: escalas fraccionarias 1.25/1.5 en la sesion B0 (§3.2 del plan).
// Espejo de test_b0_scale.cpp (B0SourceSession directa (C++), render con
// render_a8 + masks(), render_session_attempt_vp para los exitos y
// expect_b0_error para los triples de create). Pixeles BGRA. Uso: test
// [DejaVuSans.ttf] [DejaVuSans-Bold.ttf]. Conteos y anclas MEDIDOS con el
// metodo del gemelo por cobertura (§0.4 del plan). BF-8: el -11 de
// create_v3(4096,4096,page,6) es EN CREATE (m1 de B), no en render:
// triple (-11, INPUT, LIMIT). BF-3: el bbox del texto se mide en la banda
// bajo el div y se compara con el oraculo 1x desplazado por el alto
// fisico del div (62.5 a 1.25, 75 a 1.5), ±2px por borde.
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
           "<title>b0 scale frac</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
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
static void expect_pixel_tol(const std::vector<uint8_t>& pixels, int width, int x, int y, uint8_t b, uint8_t g,
                             uint8_t r, uint8_t a, int tol) {
    const auto* p = pixels.data() + (std::size_t(y) * std::size_t(width) + std::size_t(x)) * 4;
    const int db = std::abs((int)p[0] - (int)b), dg = std::abs((int)p[1] - (int)g),
              dr = std::abs((int)p[2] - (int)r), da = std::abs((int)p[3] - (int)a);
    if (!(db <= tol && dg <= tol && dr <= tol && da <= tol))
        std::fprintf(stderr, "pixel_tol %d,%d got %u,%u,%u,%u expected %u,%u,%u,%u tol %d\n", x, y, p[0], p[1],
                     p[2], p[3], b, g, r, a, tol);
    assert(db <= tol && dg <= tol && dr <= tol && da <= tol);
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
static double alpha_sum(const std::vector<uint8_t>& pixels, int width, int x0, int y0, int x1, int y1) {
    double sum = 0;
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * std::size_t(width) + std::size_t(x)) * 4;
            sum += (double)p[3] / 255.0;
        }
    return sum;
}
static void expect_alpha_sum(const std::vector<uint8_t>& pixels, int width, int x0, int y0, int x1, int y1,
                             double expected, double tol, const char* label) {
    const double got = alpha_sum(pixels, width, x0, y0, x1, y1);
    double d = got - expected;
    if (d < 0) d = -d;
    if (!(d < tol))
        std::fprintf(stderr, "alpha_sum %s: got %f expected %f tol %f\n", label, got, expected, tol);
    assert(d < tol);
}
static int count_color(const std::vector<uint8_t>& pixels, int width, uint8_t b, uint8_t g, uint8_t r,
                       uint8_t a) {
    int n = 0;
    for (std::size_t i = 0; i + 3 < pixels.size(); i += 4)
        if (pixels[i] == b && pixels[i + 1] == g && pixels[i + 2] == r && pixels[i + 3] == a) ++n;
    (void)width;
    return n;
}
static void text_bbox_band(const std::vector<uint8_t>& pixels, int width, int y0, int y1, int& x0, int& y0o,
                           int& x1, int& y1o) {
    int lo_x = width, lo_y = y1, hi_x = -1, hi_y = -1;
    for (int y = y0; y < y1; ++y)
        for (int x = 0; x < width; ++x) {
            const auto* p = pixels.data() + (std::size_t(y) * std::size_t(width) + std::size_t(x)) * 4;
            if (p[3] != 0) {
                if (x < lo_x) lo_x = x;
                if (x > hi_x) hi_x = x;
                if (y < lo_y) lo_y = y;
                if (y > hi_y) hi_y = y;
            }
        }
    x0 = lo_x;
    y0o = lo_y;
    x1 = hi_x;
    y1o = hi_y;
}
static void expect_text_bbox_band(const std::vector<uint8_t>& pixels, int width, int y0, int y1, int ex0,
                                  int ey0, int ex1, int ey1, int tol, const char* label) {
    int ax0, ay0, ax1, ay1;
    text_bbox_band(pixels, width, y0, y1, ax0, ay0, ax1, ay1);
    const int dx0 = std::abs(ax0 - ex0), dy0 = std::abs(ay0 - ey0), dx1 = std::abs(ax1 - ex1),
              dy1 = std::abs(ay1 - ey1);
    if (!(dx0 <= tol && dy0 <= tol && dx1 <= tol && dy1 <= tol))
        std::fprintf(stderr, "text_bbox %s: got (%d..%d,%d..%d) expected (%d..%d,%d..%d) tol %d\n", label, ax0,
                     ax1, ay0, ay1, ex0, ex1, ey0, ey1, tol);
    assert(dx0 <= tol && dy0 <= tol && dx1 <= tol && dy1 <= tol);
}

// Ciclo 21: bbox del marco completo a partir de text_bbox_band (la altura
// se deriva del vector de pixeles), y comparacion cerca entre dos marcos
// de distinto tamano (gemelos BF-14/15/16/18).
static void bbox_full(const std::vector<uint8_t>& pixels, int width, int& x0, int& y0, int& x1, int& y1) {
    const int height = static_cast<int>(pixels.size() / (static_cast<size_t>(width) * 4));
    text_bbox_band(pixels, width, 0, height, x0, y0, x1, y1);
}
static void expect_bbox_near_full(const std::vector<uint8_t>& a, int aw, const std::vector<uint8_t>& b, int bw,
                                  int tol, const char* label) {
    int ax0, ay0, ax1, ay1, bx0, by0, bx1, by1;
    bbox_full(a, aw, ax0, ay0, ax1, ay1);
    bbox_full(b, bw, bx0, by0, bx1, by1);
    const int dx0 = std::abs(ax0 - bx0), dy0 = std::abs(ay0 - by0), dx1 = std::abs(ax1 - bx1),
              dy1 = std::abs(ay1 - by1);
    if (!(dx0 <= tol && dy0 <= tol && dx1 <= tol && dy1 <= tol))
        std::fprintf(stderr, "bbox_near %s: got (%d..%d,%d..%d) twin (%d..%d,%d..%d) tol %d\n", label, ax0, ax1,
                     ay0, ay1, bx0, bx1, by0, by1, tol);
    assert(dx0 <= tol && dy0 <= tol && dx1 <= tol && dy1 <= tol);
}
struct RenderAttempt {
    std::vector<uint8_t> pixels;
    uint64_t sequence = 0;
    uint64_t work = 0;
    s::Status status = s::Status::ok;
};
static RenderAttempt render_session_attempt_vp(B0SourceSession& session, Viewport vp) {
    const auto& frame = session.prepare();
    FrameStore store;
    assert(store.resize({vp.width, vp.height, vp.dpi}) == FrameStatus::ok);
    auto result = s::render_a8(store, frame, session.masks(), nullptr);
    RenderAttempt out;
    out.status = result.status;
    out.work = result.pixel_budget;
    if (result.status == s::Status::ok) {
        std::optional<Frame> f;
        assert(store.copy_confirmed(f) == FrameStatus::ok && f);
        out.pixels = f->pixels;
        out.sequence = f->sequence;
    }
    return out;
}
// Ciclo 21: renderiza una pagina y devuelve sus pixeles (filas gemelas BF-14/15/16/18).
static std::vector<uint8_t> render_b0_pixels(const std::string& html, const std::vector<unsigned char>& regular,
                                             const std::vector<unsigned char>& bold, Viewport vp) {
    B0SourceSession session(html, regular, bold, vp);
    auto out = render_session_attempt_vp(session, vp);
    assert(out.status == s::Status::ok);
    assert(out.sequence == 1);
    return out.pixels;
}

// Ciclo 21: renderiza una pagina y exige la suma de alfa del marco completo.
static void expect_b0_alpha(const std::string& html, const std::vector<unsigned char>& regular,
                            const std::vector<unsigned char>& bold, Viewport vp, double expected) {
    B0SourceSession session(html, regular, bold, vp);
    auto out = render_session_attempt_vp(session, vp);
    assert(out.status == s::Status::ok);
    assert(out.sequence == 1);
    expect_alpha_sum(out.pixels, vp.width, 0, 0, vp.width, vp.height, expected, 1.0, "BF alpha");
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
    // BF-1 (create_v3 publico): create_v3(200,100,page,5) + render + copy
    // -> rc=0, frame 250x125, sequence 1; create_v3(200,100,page,6) ->
    // frame 300x150, sequence 1.
    for (uint32_t q : {5u, 6u}) {
        const int pw = q == 5 ? 250 : 300, ph = q == 5 ? 125 : 150;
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
        assert(aether_b0_source_create_v3(200, 100, div_hi.data(), div_hi.size(), &o, q, &session, &d) ==
               AETHER_OK);
        assert(d.status == AETHER_OK);
        assert(aether_b0_source_render(session, &d) == AETHER_OK);
        aether_b0_source_frame_info_v1 info{};
        info.struct_size = sizeof(info);
        info.version = 1;
        assert(aether_b0_source_copy_frame(session, &info, nullptr, 0) == AETHER_OK);
        if (info.width != pw || info.height != ph || info.sequence != 1)
            std::fprintf(stderr, "BF-1 q=%u: frame %dx%d seq %llu\n", q, info.width, info.height,
                         (unsigned long long)info.sequence);
        assert(info.width == pw && info.height == ph && info.sequence == 1);
        assert(aether_b0_source_destroy(session) == AETHER_OK);
    }
    // BF-2 (guardia quarters publica): create_v3(200,100,page,3) ->
    // -6, INPUT, ARGUMENT (la guardia movida desde el 5 de BC-2, T3).
    {
        aether_b0_source_diagnostic_v1 d{};
        assert(create_v3_checked(div_hi, regular, bold, 200, 100, 3, &d) == AETHER_ERROR_INVALID_ARGUMENT);
        assert(d.status == AETHER_ERROR_INVALID_ARGUMENT);
        assert(d.stage == AETHER_B0_STAGE_INPUT);
        assert(d.reason == AETHER_B0_REASON_ARGUMENT);
    }
    // BF-3 (gemelo B0): sesion Viewport{250,125,1.25}, div 100x50 rojo +
    // <p>Hi</p> 16px/24px -> rc=0; rojo puro en la region del div 7750
    // (125x62 filas completas; la fila 62 al 50% no es rojo puro); texto
    // bbox ±2px vs el oraculo B0 a 1x desplazado por el alto fisico del
    // div (20px/lh30 (1..18,6..21) + 62.5 -> (1..18,68..83); 24px/lh36
    // (2..22,8..26) + 75 -> (2..22,83..101)). A 1.5: rojo puro 11250.
    {
        B0SourceSession session(div_hi, regular, bold, Viewport{250, 125, 1.25});
        auto out = render_session_attempt_vp(session, Viewport{250, 125, 1.25});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        const int red = count_color(out.pixels, 250, 0, 0, 255, 255);
        if (red != 7750) std::fprintf(stderr, "BF-3 rojo 1.25: got %d expected 7750\n", red);
        assert(red == 7750);
        expect_text_bbox_band(out.pixels, 250, 63, 125, 1, 68, 18, 83, 2, "BF-3 texto 1.25");
    }
    {
        B0SourceSession session(div_hi, regular, bold, Viewport{300, 150, 1.5});
        auto out = render_session_attempt_vp(session, Viewport{300, 150, 1.5});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        const int red = count_color(out.pixels, 300, 0, 0, 255, 255);
        if (red != 11250) std::fprintf(stderr, "BF-3 rojo 1.5: got %d expected 11250\n", red);
        assert(red == 11250);
        expect_text_bbox_band(out.pixels, 300, 76, 150, 2, 83, 22, 101, 2, "BF-3 texto 1.5");
    }
    // BF-4 (scroll B0, por reglas §0.5): sesion Viewport{250,125,1.25},
    // pagina S-1 (B0) -> rc=0, total 3750, thumb interior
    // px(12,46)=(70,70,185,255), px(24,42) rojo; a 1.5
    // (Viewport{300,150,1.5}): total 5400, px(13,56) thumb, px(30,52)
    // rojo. (Mismas anclas que SF-15; el chrome es el mismo codigo.)
    {
        B0SourceSession session(page(scroll60("overflow-x:scroll")), regular, bold, Viewport{250, 125, 1.25});
        auto out = render_session_attempt_vp(session, Viewport{250, 125, 1.25});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 250, 0, 0, 250, 125, 3750);
        expect_pixel(out.pixels, 250, 12, 46, 70, 70, 185, 255);
        expect_pixel(out.pixels, 250, 24, 42, 0, 0, 255, 255);
    }
    {
        B0SourceSession session(page(scroll60("overflow-x:scroll")), regular, bold, Viewport{300, 150, 1.5});
        auto out = render_session_attempt_vp(session, Viewport{300, 150, 1.5});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_count(out.pixels, 300, 0, 0, 300, 150, 5400);
        expect_pixel(out.pixels, 300, 13, 56, 70, 70, 185, 255);
        expect_pixel(out.pixels, 300, 30, 52, 0, 0, 255, 255);
    }
    // BF-5 (img B0): sesion Viewport{250,125,1.25}, <img src="red1.png"
    // style="width:100px;height:40px"> con set_image_registry ->
    // rc=0, rojo 6250; a 1.5: rojo 9000.
    {
        B0SourceSession session(page("<img src=\"red1.png\" style=\"width:100px;height:40px\">"), regular,
                                bold, Viewport{250, 125, 1.25});
        session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
        auto out = render_session_attempt_vp(session, Viewport{250, 125, 1.25});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        const int red = count_color(out.pixels, 250, 0, 0, 255, 255);
        if (red != 6250) std::fprintf(stderr, "BF-5 rojo 1.25: got %d expected 6250\n", red);
        assert(red == 6250);
    }
    {
        B0SourceSession session(page("<img src=\"red1.png\" style=\"width:100px;height:40px\">"), regular,
                                bold, Viewport{300, 150, 1.5});
        session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
        auto out = render_session_attempt_vp(session, Viewport{300, 150, 1.5});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        const int red = count_color(out.pixels, 300, 0, 0, 255, 255);
        if (red != 9000) std::fprintf(stderr, "BF-5 rojo 1.5: got %d expected 9000\n", red);
        assert(red == 9000);
    }
    // BF-6 (gradiente B0 100x100): sesion Viewport{250,125,1.25}, div
    // 100x100 con linear-gradient(in srgb 90deg, red, blue) -> rc=0,
    // total por cobertura |suma-15625|<2.0; pixeles de borde como SF-7
    // (px(0,0)=(1,0,254,255) ±2, px(124,62)=(254,0,1,255) ±2). A 1.5:
    // |suma-22500|<2.0.
    {
        B0SourceSession session(page("<div style=\"background-image:linear-gradient(in srgb 90deg, red, "
                                     "blue);width:100px;height:100px;\"></div>"),
                                regular, bold, Viewport{250, 125, 1.25});
        auto out = render_session_attempt_vp(session, Viewport{250, 125, 1.25});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_alpha_sum(out.pixels, 250, 0, 0, 250, 125, 15625.0, 2.0, "BF-6 1.25");
        expect_pixel_tol(out.pixels, 250, 0, 0, 1, 0, 254, 255, 2);
        expect_pixel_tol(out.pixels, 250, 124, 62, 254, 0, 1, 255, 2);
    }
    {
        B0SourceSession session(page("<div style=\"background-image:linear-gradient(in srgb 90deg, red, "
                                     "blue);width:100px;height:100px;\"></div>"),
                                regular, bold, Viewport{300, 150, 1.5});
        auto out = render_session_attempt_vp(session, Viewport{300, 150, 1.5});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_alpha_sum(out.pixels, 300, 0, 0, 300, 150, 22500.0, 2.0, "BF-6 1.5");
        expect_pixel_tol(out.pixels, 300, 0, 0, 1, 0, 254, 255, 2);
        expect_pixel_tol(out.pixels, 300, 149, 75, 254, 0, 1, 255, 2);
    }
    // BF-7 (radio, discriminante): sesion Viewport{250,125,1.25}, div
    // 100x50 con border-radius:19px CSS -> rc=0; radio fisico 24
    // (R-radii pinnea el comando preparado); total por cobertura
    // |suma-7318.1|<2.0 (rect 7812.5 − 4x123.6 de corte de esquina);
    // px(0,0) transparente, px(24,0) opaco. A 1.5
    // (Viewport{300,150,1.5}): radio 29, |suma-10528.1|<2.0
    // (11250 − 4x180.5); px(0,0) transparente, px(29,0) opaco. La
    // alternativa floor (23/28) daria 7358.4/10577.0 — fuera de la
    // tolerancia: la cobertura TAMBIEN discrimina.
    {
        B0SourceSession session(page("<div style=\"background-color:#ff0000;width:100px;height:50px;"
                                     "border-radius:19px;\"></div>"),
                                regular, bold, Viewport{250, 125, 1.25});
        auto out = render_session_attempt_vp(session, Viewport{250, 125, 1.25});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_alpha_sum(out.pixels, 250, 0, 0, 250, 125, 7318.1, 2.0, "BF-7 1.25");
        const auto* p00 = out.pixels.data();
        if (p00[3] != 0) std::fprintf(stderr, "BF-7 px(0,0) 1.25: alfa %u expected 0\n", p00[3]);
        assert(p00[3] == 0);
        expect_pixel(out.pixels, 250, 24, 0, 0, 0, 255, 255);
    }
    {
        B0SourceSession session(page("<div style=\"background-color:#ff0000;width:100px;height:50px;"
                                     "border-radius:19px;\"></div>"),
                                regular, bold, Viewport{300, 150, 1.5});
        auto out = render_session_attempt_vp(session, Viewport{300, 150, 1.5});
        assert(out.status == s::Status::ok);
        assert(out.sequence == 1);
        expect_alpha_sum(out.pixels, 300, 0, 0, 300, 150, 10528.1, 2.0, "BF-7 1.5");
        const auto* p00 = out.pixels.data();
        if (p00[3] != 0) std::fprintf(stderr, "BF-7 px(0,0) 1.5: alfa %u expected 0\n", p00[3]);
        assert(p00[3] == 0);
        expect_pixel(out.pixels, 300, 29, 0, 0, 0, 255, 255);
    }
    // BF-8 (tope fisico B0; m1 de B: el -11 es EN CREATE, no en render):
    // create_v3(4096,4096,page,6) -> -11, INPUT, LIMIT (fisico
    // 6144x6144x4 = 151 MB > 64 MiB); create_v3(2048,2048,page,6) ->
    // create ok (3072x3072x4 = 37.7 MB) + render rc=0.
    {
        aether_b0_source_diagnostic_v1 d{};
        assert(create_v3_checked(div_hi, regular, bold, 4096, 4096, 6, &d) == AETHER_ERROR_LIMIT_EXCEEDED);
        assert(d.status == AETHER_ERROR_LIMIT_EXCEEDED);
        assert(d.stage == AETHER_B0_STAGE_INPUT);
        assert(d.reason == AETHER_B0_REASON_LIMIT);
    }
    {
        assert(create_v3_checked(div_hi, regular, bold, 2048, 2048, 6, nullptr) == AETHER_OK);
    }
    // BF-9 (guardia transform:scale B0): sesion Viewport{250,125,1.25},
    // pagina con transform:scale(2) -> create -10. Triple (-10, CSS,
    // CSS_LOSS) (puerta 1, b0_source_session.cpp:350; a 1.5 identico).
    expect_b0_error(page("<div style=\"background-color:#ff0000;width:100px;height:50px;"
                         "transform:scale(2);\"></div>"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS,
                    AETHER_B0_REASON_CSS_LOSS, Viewport{250, 125, 1.25});
    expect_b0_error(page("<div style=\"background-color:#ff0000;width:100px;height:50px;"
                         "transform:scale(2);\"></div>"),
                    regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS,
                    AETHER_B0_REASON_CSS_LOSS, Viewport{300, 150, 1.5});
    // BF-10 (guardia dpi en sesion; M2f): sesion Viewport{200,100,1.75} ->
    // prepare() lanza B0SourceError (-10, INPUT, UNSUPPORTED) (M2f:
    // 1.75 no pertenece a {1,1.25,1.5,2}); sesion Viewport{250,125,1.25}
    // con la pagina de BC-3 -> rc=0 (la fila movida desde BC-7, T3).
    expect_b0_error(page(scroll60("overflow-x:scroll")), regular, bold, AETHER_ERROR_UNSUPPORTED,
                    AETHER_B0_STAGE_INPUT, AETHER_B0_REASON_UNSUPPORTED, Viewport{200, 100, 1.75});
    {
        B0SourceSession session(div_hi, regular, bold, Viewport{250, 125, 1.25});
        auto out = render_session_attempt_vp(session, Viewport{250, 125, 1.25});
        assert(out.status == s::Status::ok);
        assert(out.pixels.size() == std::size_t(250) * 125 * 4);
    }

    // BF-11 (ciclo 21): div rojo width:1rem;height:1rem -> alpha_sum 400.0 (1.25) / 576.0 (1.5).
    expect_b0_alpha(page("<div style=\"background-color:#ff0000;width:1rem;height:1rem;\"></div>"), regular, bold, Viewport{250, 125, 1.25}, 400.0);
    expect_b0_alpha(page("<div style=\"background-color:#ff0000;width:1rem;height:1rem;\"></div>"), regular, bold, Viewport{300, 150, 1.5}, 576.0);
    // BF-12 (ciclo 21): div rojo width:0.1rem;height:0.1rem -> alpha_sum 4.0 (1.25). D-DECIMAL(b) admitido.
    expect_b0_alpha(page("<div style=\"background-color:#ff0000;width:0.1rem;height:0.1rem;\"></div>"), regular, bold, Viewport{250, 125, 1.25}, 4.0);
    // BF-13 (guardia): mismo fixture que BF-12 -> (-10,4,3) a 1.5 (2.4 fisico no entero).
    expect_b0_error(page("<div style=\"background-color:#ff0000;width:0.1rem;height:0.1rem;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{300, 150, 1.5});
    // BF-14 (divergencia, B0 ADMITE): <p style="font-size:0.6rem;">Hi</p> -> OK a 1.25 (gemelo
    // fs:12px/lh:30px) y a 1.5 (gemelo fs:14px/lh:36px), banda de texto tol 2.
    // La superficie lo rechaza (SF-20): divergencia documentada del plan §0.2 (C4).
    {
        const auto test = render_b0_pixels(page("<p style=\"font-size:0.6rem;\">Hi</p>"), regular, bold, Viewport{250, 125, 1.25});
        const auto twin = render_b0_pixels(page("<p style=\"font-size:12px;line-height:30px;\">Hi</p>"), regular, bold, Viewport{200, 100, 1});
        expect_bbox_near_full(test, 250, twin, 200, 2, "BF-14 1.25");
    }
    {
        const auto test = render_b0_pixels(page("<p style=\"font-size:0.6rem;\">Hi</p>"), regular, bold, Viewport{300, 150, 1.5});
        const auto twin = render_b0_pixels(page("<p style=\"font-size:14px;line-height:36px;\">Hi</p>"), regular, bold, Viewport{200, 100, 1});
        expect_bbox_near_full(test, 300, twin, 200, 2, "BF-14 1.5");
    }
    // BF-15 (ciclo 21): <p style="font-size:1rem;">Hi</p> -> gemelo fs:20px/lh:30px (1.25)
    // y fs:24px/lh:36px (1.5), banda de texto tol 2.
    {
        const auto test = render_b0_pixels(page("<p style=\"font-size:1rem;\">Hi</p>"), regular, bold, Viewport{250, 125, 1.25});
        const auto twin = render_b0_pixels(page("<p style=\"font-size:20px;line-height:30px;\">Hi</p>"), regular, bold, Viewport{200, 100, 1});
        expect_bbox_near_full(test, 250, twin, 200, 2, "BF-15 1.25");
    }
    {
        const auto test = render_b0_pixels(page("<p style=\"font-size:1rem;\">Hi</p>"), regular, bold, Viewport{300, 150, 1.5});
        const auto twin = render_b0_pixels(page("<p style=\"font-size:24px;line-height:36px;\">Hi</p>"), regular, bold, Viewport{200, 100, 1});
        expect_bbox_near_full(test, 300, twin, 200, 2, "BF-15 1.5");
    }
    // BF-16 (ciclo 21): <p style="font-size:0.5rem;">Hi</p> -> gemelo fs:10px/lh:30px (1.25)
    // y fs:12px/lh:36px (1.5), banda de texto tol 2.
    {
        const auto test = render_b0_pixels(page("<p style=\"font-size:0.5rem;\">Hi</p>"), regular, bold, Viewport{250, 125, 1.25});
        const auto twin = render_b0_pixels(page("<p style=\"font-size:10px;line-height:30px;\">Hi</p>"), regular, bold, Viewport{200, 100, 1});
        expect_bbox_near_full(test, 250, twin, 200, 2, "BF-16 1.25");
    }
    {
        const auto test = render_b0_pixels(page("<p style=\"font-size:0.5rem;\">Hi</p>"), regular, bold, Viewport{300, 150, 1.5});
        const auto twin = render_b0_pixels(page("<p style=\"font-size:12px;line-height:36px;\">Hi</p>"), regular, bold, Viewport{200, 100, 1});
        expect_bbox_near_full(test, 300, twin, 200, 2, "BF-16 1.5");
    }
    // BF-17 (guardia, M5): div rojo 100x50 border-width:0.1rem solido negro -> (-10,4,3) a 1.5.
    expect_b0_error(page("<div style=\"background-color:#ff0000;width:100px;height:50px;border-width:0.1rem;border-style:solid;border-color:#000000;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{300, 150, 1.5});
    // BF-18 (divergencia, B0 ADMITE): <p style="font-size:8px;line-height:0.6rem;">Hi</p> -> OK
    // a 1.25 (gemelo fs:10px/lh:12px) y a 1.5 (gemelo fs:12px/lh:14px), banda de texto tol 2.
    // La superficie lo rechaza (SF-24): divergencia documentada.
    // (D1 Rev 4: el gemelo lleva el font-size FISICO (10/12), no el CSS (8);
    // con fs:8px el gemelo difiere dx1=4 > tol 2 a 1.5.)
    {
        const auto test = render_b0_pixels(page("<p style=\"font-size:8px;line-height:0.6rem;\">Hi</p>"), regular, bold, Viewport{250, 125, 1.25});
        const auto twin = render_b0_pixels(page("<p style=\"font-size:10px;line-height:12px;\">Hi</p>"), regular, bold, Viewport{200, 100, 1});
        expect_bbox_near_full(test, 250, twin, 200, 2, "BF-18 1.25");
    }
    {
        const auto test = render_b0_pixels(page("<p style=\"font-size:8px;line-height:0.6rem;\">Hi</p>"), regular, bold, Viewport{300, 150, 1.5});
        const auto twin = render_b0_pixels(page("<p style=\"font-size:12px;line-height:14px;\">Hi</p>"), regular, bold, Viewport{200, 100, 1});
        expect_bbox_near_full(test, 300, twin, 200, 2, "BF-18 1.5");
    }
    std::cout << "b0 scale frac BF-1-BF-18 PASS\n";
    return 0;
}
