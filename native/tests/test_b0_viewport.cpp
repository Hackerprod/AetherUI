// P0-01a: unidades de altura de viewport (dvh/svh/lvh + vh/vw en sesion/B0
// + height en body/html + calc() en width/height) en la sesion B0.
// Espejo de test_b0_text.cpp (B0SourceSession directa, render con render_a8
// + masks(), render_session_attempt_vp para los exitos y expect_b0_error
// para los triples de create) + test_b0_scale.cpp (page_style,
// expect_b0_pixels, expect_b0_error_img) + test_b0_root_scroll.cpp
// (create_v4 con offsets para VA-B1, API publica). Pixeles BGRA,
// byte-exacto. Uso: test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf].
// Viewport: 1280x720 CSS (q4/q8) y 800x600 (VA-B7). Conteos y anclas
// MEDIDOS (§4.0e del plan, probe-c4.cpp). Total: 10 filas VA-B + escalas
// (q8/q5/q6 en VA-B1/B2/B3/B4/B5/B6, q8 800x600 en VA-B7) + 8+6 guardias.
// VA-B6 a q5 es guardia (-10,4,3) por D1c.
// CONVENCION Viewport (sesion directa): Viewport{w,h,dpi} es el marco
// FISICO w x h; el viewport CSS es w/dpi x h/dpi (test_b0_scale.cpp
// BC-6: "el frame fisico es 2048x2048... el ancho es 2048, no 4096";
// BC-7: pixels.size() == 250*125*4; test_b0_text.cpp:351/353). Para la
// pagina CSS 1280x720, q8 es Viewport{2560,1440,2}, q6 {1920,1080,1.5f}
// y q5 {1600,900,1.25f}; VA-B7 q8 (CSS 800x600) es {1600,1200,2}.
// VA-B1 usa render_v4 (API publica: vw/vh CSS + quarters), no la
// sesion directa.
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
           "<title>b0 viewport</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}"
           "</style></head><body>" +
           body + "</body></html>";
}
static std::string page_style(const std::string& body, const std::string& extra) {
    return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
           "<title>b0 viewport</title><style>"
           "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
           "color:#202020;white-space:nowrap}"
           "body{display:block}" + extra +
           "</style></head><body>" + body + "</body></html>";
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
static void expect_b0_pixels(const std::string& html, const std::vector<unsigned char>& regular,
                             const std::vector<unsigned char>& bold, Viewport vp, int expected) {
    B0SourceSession session(html, regular, bold, vp);
    auto out = render_session_attempt_vp(session, vp);
    assert(out.status == s::Status::ok);
    assert(out.sequence == 1);
    expect_count(out.pixels, vp.width, 0, 0, vp.width, vp.height, expected);
}
static void twin_b0_pixels(const std::string& a, const std::string& b,
                           const std::vector<unsigned char>& regular,
                           const std::vector<unsigned char>& bold, Viewport vp, int expected) {
    B0SourceSession sa(a, regular, bold, vp);
    auto oa = render_session_attempt_vp(sa, vp);
    assert(oa.status == s::Status::ok);
    B0SourceSession sb(b, regular, bold, vp);
    auto ob = render_session_attempt_vp(sb, vp);
    assert(ob.status == s::Status::ok);
    expect_count(oa.pixels, vp.width, 0, 0, vp.width, vp.height, expected);
    expect_count(ob.pixels, vp.width, 0, 0, vp.width, vp.height, expected);
    assert(oa.pixels == ob.pixels);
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
        assert(e.status == status && e.stage == stage && e.reason == reason);
    }
    assert(thrown);
}
static void expect_b0_error_img(const std::string& html, const std::vector<unsigned char>& regular,
                                const std::vector<unsigned char>& bold, aether_status_t status,
                                uint32_t stage, uint32_t reason, Viewport vp) {
    B0SourceSession session(html, regular, bold, vp);
    session.set_image_registry(registry_with("red1.png", kRed1Png, sizeof(kRed1Png)));
    bool thrown = false;
    try {
        (void)session.prepare();
    } catch (const B0SourceError& e) {
        thrown = true;
        if (e.status != status || e.stage != stage || e.reason != reason)
            std::fprintf(stderr, "triple: got (%d,%u,%u) expected (%d,%u,%u)\n", e.status, e.stage, e.reason,
                         status, stage, reason);
        assert(e.status == status && e.stage == stage && e.reason == reason);
    }
    assert(thrown);
}
/* Ciclo 18/19: crea con create_v4 (API publica), renderiza, copia el frame
   y destruye. Parametrizado por viewport CSS y quarters. */
struct V4Attempt {
    std::vector<uint8_t> pixels;
    int w = 0, h = 0;
    aether_b0_source_diagnostic_v1 diag{};
};
static aether_scroll_container_offset_t sc(uint32_t ord, double x, double y) {
    aether_scroll_container_offset_t o{};
    o.container_ordinal = ord;
    o.x = x;
    o.y = y;
    return o;
}
static aether_status_t render_v4(int vw, int vh, uint32_t quarters, const std::string& html,
                                 const std::vector<unsigned char>& regular,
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
    const aether_status_t st = aether_b0_source_create_v4(vw, vh, html.data(), html.size(), &o, quarters,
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
    assert(info.width == vw * (int)quarters / 4 && info.height == vh * (int)quarters / 4 && info.sequence == 1);
    if (out) {
        out->w = (int)info.width;
        out->h = (int)info.height;
        out->pixels.resize(info.byte_count);
    }
    assert(aether_b0_source_copy_frame(session, &info, out->pixels.data(), out->pixels.size()) ==
           AETHER_OK);
    assert(aether_b0_source_destroy(session) == AETHER_OK);
    return AETHER_OK;
}

int main(int argc, char** argv) {
    assert(argc == 3);
    const auto regular = read_file(argv[1]);
    const auto bold = read_file(argv[2]);
    const std::string red = "background-color:#ff0000;";
    /* VA-B1 (L1, scroll de raiz; offsets 0/200; thumb MEDIDO en §4.0e:
     * off0 y=1..517, off200 y=145..661, x=1274..1277 en ambas rutas). */
    {
        const std::string dvh = page_style("<div style=\"" + red + "width:200px;height:1000px;\"></div>", "body{height:100dvh}");
        const std::string px = page_style("<div style=\"" + red + "width:200px;height:1000px;\"></div>", "body{height:720px}");
        const aether_scroll_container_offset_t v0[1] = {sc(0, 0, 0)};
        const aether_scroll_container_offset_t v200[1] = {sc(0, 0, 200)};
        V4Attempt a, b;
        assert(render_v4(1280, 720, 4, dvh, regular, bold, v0, 1, &a) == AETHER_OK);
        expect_count(a.pixels, a.w, 0, 0, a.w, a.h, 146076);
        expect_pixel(a.pixels, a.w, 1275, 300, 70, 70, 70, 140);
        expect_pixel(a.pixels, a.w, 1275, 600, 0, 0, 0, 0);
        assert(render_v4(1280, 720, 4, px, regular, bold, v0, 1, &b) == AETHER_OK);
        expect_count(b.pixels, b.w, 0, 0, b.w, b.h, 146076);
        assert(a.pixels == b.pixels);
        assert(render_v4(1280, 720, 4, dvh, regular, bold, v200, 1, &a) == AETHER_OK);
        expect_count(a.pixels, a.w, 0, 0, a.w, a.h, 146076);
        expect_pixel(a.pixels, a.w, 1275, 400, 70, 70, 70, 140);
        expect_pixel(a.pixels, a.w, 1275, 100, 0, 0, 0, 0);
        assert(render_v4(1280, 720, 4, px, regular, bold, v200, 1, &b) == AETHER_OK);
        expect_count(b.pixels, b.w, 0, 0, b.w, b.h, 146076);
        assert(a.pixels == b.pixels);
        /* Rev 5: los totales a q8/q5/q6 NO son el rojo (576000/225000/
         * 324000): expect_count cuenta NO-transparentes = rojo + thumb.
         * El thumb a escala fraccionaria NO se deriva por geometria
         * (§0.0f); totales MEDIDOS en R-SCROLL-B0/R-D9(f) de
         * probe-c4.cpp: q8 580148 (576000 + 4148), q5 227592
         * (225000 + 2592), q6 327112 (324000 + 3112), gemelos dvh/px
         * byte-identicos a cada escala. */
        assert(render_v4(1280, 720, 8, dvh, regular, bold, v0, 1, &a) == AETHER_OK);
        expect_count(a.pixels, a.w, 0, 0, a.w, a.h, 580148);
        assert(render_v4(1280, 720, 5, dvh, regular, bold, v0, 1, &a) == AETHER_OK);
        expect_count(a.pixels, a.w, 0, 0, a.w, a.h, 227592);
        assert(render_v4(1280, 720, 6, dvh, regular, bold, v0, 1, &a) == AETHER_OK);
        expect_count(a.pixels, a.w, 0, 0, a.w, a.h, 327112);
    }
    /* VA-B2 (§2.2, escala 1 + q8/q6/q5). */
    expect_b0_pixels(page("<div style=\"" + red + "height:55dvh;width:200px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 79200);
    expect_b0_pixels(page("<div style=\"" + red + "height:55dvh;width:200px;\"></div>"), regular, bold, Viewport{2560, 1440, 2}, 316800);
    expect_b0_pixels(page("<div style=\"" + red + "height:55dvh;width:200px;\"></div>"), regular, bold, Viewport{1920, 1080, 1.5f}, 178200);
    expect_b0_pixels(page("<div style=\"" + red + "height:55dvh;width:200px;\"></div>"), regular, bold, Viewport{1600, 900, 1.25f}, 123750);
    /* VA-B3 (L4: svh/lvh/vh == 720px; los tres frames byte-identicos). */
    expect_b0_pixels(page("<div style=\"" + red + "height:100svh;width:200px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 144000);
    expect_b0_pixels(page("<div style=\"" + red + "height:100lvh;width:200px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 144000);
    expect_b0_pixels(page("<div style=\"" + red + "height:100vh;width:200px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 144000);
    twin_b0_pixels(page("<div style=\"" + red + "height:100svh;width:200px;\"></div>"),
                   page("<div style=\"" + red + "height:100lvh;width:200px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 144000);
    twin_b0_pixels(page("<div style=\"" + red + "height:100lvh;width:200px;\"></div>"),
                   page("<div style=\"" + red + "height:100vh;width:200px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 144000);
    expect_b0_pixels(page("<div style=\"" + red + "height:100dvh;width:200px;\"></div>"), regular, bold, Viewport{2560, 1440, 2}, 576000);
    expect_b0_pixels(page("<div style=\"" + red + "height:100dvh;width:200px;\"></div>"), regular, bold, Viewport{1920, 1080, 1.5f}, 324000);
    expect_b0_pixels(page("<div style=\"" + red + "height:100dvh;width:200px;\"></div>"), regular, bold, Viewport{1600, 900, 1.25f}, 225000);
    /* VA-B4 (§2.2, escala 1 + q8/q6/q5). */
    expect_b0_pixels(page("<div style=\"" + red + "width:50vw;height:100px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 64000);
    expect_b0_pixels(page("<div style=\"" + red + "height:50vh;width:200px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 72000);
    expect_b0_pixels(page("<div style=\"" + red + "width:50vw;height:100px;\"></div>"), regular, bold, Viewport{2560, 1440, 2}, 256000);
    expect_b0_pixels(page("<div style=\"" + red + "width:50vw;height:100px;\"></div>"), regular, bold, Viewport{1920, 1080, 1.5f}, 144000);
    expect_b0_pixels(page("<div style=\"" + red + "width:50vw;height:100px;\"></div>"), regular, bold, Viewport{1600, 900, 1.25f}, 100000);
    expect_b0_pixels(page("<div style=\"" + red + "height:50vh;width:200px;\"></div>"), regular, bold, Viewport{2560, 1440, 2}, 288000);
    expect_b0_pixels(page("<div style=\"" + red + "height:50vh;width:200px;\"></div>"), regular, bold, Viewport{1920, 1080, 1.5f}, 162000);
    expect_b0_pixels(page("<div style=\"" + red + "height:50vh;width:200px;\"></div>"), regular, bold, Viewport{1600, 900, 1.25f}, 112500);
    /* VA-B5 (§2.2, calc con dvh; gemelo calc-vh byte-identico). */
    expect_b0_pixels(page("<div style=\"" + red + "height:calc(100dvh - 21rem);width:200px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 76800);
    twin_b0_pixels(page("<div style=\"" + red + "height:calc(100dvh - 21rem);width:200px;\"></div>"),
                   page("<div style=\"" + red + "height:calc(100vh - 21rem);width:200px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 76800);
    expect_b0_pixels(page("<div style=\"" + red + "height:calc(100dvh - 21rem);width:200px;\"></div>"), regular, bold, Viewport{2560, 1440, 2}, 307200);
    expect_b0_pixels(page("<div style=\"" + red + "height:calc(100dvh - 21rem);width:200px;\"></div>"), regular, bold, Viewport{1920, 1080, 1.5f}, 172800);
    expect_b0_pixels(page("<div style=\"" + red + "height:calc(100dvh - 21rem);width:200px;\"></div>"), regular, bold, Viewport{1600, 900, 1.25f}, 120000);
    /* VA-B6 (§2.2, calc con vh; gemelo px; q8/q6; q5 es GUARDIA (-10,4,3) por D1c). */
    expect_b0_pixels(page("<div style=\"" + red + "height:calc(100vh - 50px);width:200px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 134000);
    twin_b0_pixels(page("<div style=\"" + red + "height:calc(100vh - 50px);width:200px;\"></div>"),
                   page("<div style=\"" + red + "height:670px;width:200px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 134000);
    expect_b0_pixels(page("<div style=\"" + red + "height:calc(100vh - 50px);width:200px;\"></div>"), regular, bold, Viewport{2560, 1440, 2}, 536000);
    expect_b0_pixels(page("<div style=\"" + red + "height:calc(100vh - 50px);width:200px;\"></div>"), regular, bold, Viewport{1920, 1080, 1.5f}, 301500);
    expect_b0_error(page("<div style=\"" + red + "height:calc(100vh - 50px);width:200px;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{1600, 900, 1.25f});
    /* VA-B7 (L5, resize: 1280x720 y 800x600; q8 solo 800x600). */
    expect_b0_pixels(page("<div style=\"" + red + "height:100dvh;width:200px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 144000);
    expect_b0_pixels(page("<div style=\"" + red + "height:100dvh;width:200px;\"></div>"), regular, bold, Viewport{800, 600, 1}, 120000);
    expect_b0_pixels(page("<div style=\"" + red + "height:100dvh;width:200px;\"></div>"), regular, bold, Viewport{1600, 1200, 2}, 480000);
    /* VA-B10 (caso: 100DVH). */
    expect_b0_pixels(page("<div style=\"" + red + "height:100DVH;width:200px;\"></div>"), regular, bold, Viewport{1280, 720, 1}, 144000);
    /* VA-B8 (guardias, atomico y rango). */
    expect_b0_error_img(page("<img src=\"red1.png\" style=\"width:100dvh;height:40px\">"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{1280, 720, 1});
    expect_b0_error(page("<input type=\"text\" style=\"height:100dvh;\">"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{1280, 720, 1});
    expect_b0_error(page("<button type=\"button\" style=\"height:100dvh;\">ok</button>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{1280, 720, 1});
    expect_b0_error(page("<div style=\"" + red + "width:1200dvh;height:100px;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{1280, 720, 1});
    expect_b0_error(page("<div style=\"" + red + "height:500dvh;width:200px;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{1280, 720, 1});
    expect_b0_error(page("<div style=\"" + red + "height:-10dvh;width:200px;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS, Viewport{1280, 720, 1});
    expect_b0_error(page("<div style=\"" + red + "width:33dvh;height:100px;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{1280, 720, 1});
    expect_b0_error(page("<div style=\"" + red + "height:calc(33dvh);width:200px;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_STYLE, AETHER_B0_REASON_UNSUPPORTED, Viewport{1280, 720, 1});
    /* VA-B9 (guardias, fuera de rebanada). */
    expect_b0_error(page("<div style=\"" + red + "width:calc(50% + 10px);height:100px;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS, Viewport{1280, 720, 1});
    expect_b0_error(page("<div style=\"" + red + "height:calc(100vh-21rem);width:200px;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS, Viewport{1280, 720, 1});
    expect_b0_error(page("<div style=\"" + red + "margin-top:calc(10vh);width:200px;height:100px;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS, Viewport{1280, 720, 1});
    expect_b0_error(page("<p style=\"font-size:10vh;\">Hi</p>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS, Viewport{1280, 720, 1});
    expect_b0_error(page("<div style=\"" + red + "width:50vmin;height:100px;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS, Viewport{1280, 720, 1});
    expect_b0_error(page("<div style=\"" + red + "max-height:100dvh;width:200px;height:100px;\"></div>"), regular, bold, AETHER_ERROR_UNSUPPORTED, AETHER_B0_STAGE_CSS, AETHER_B0_REASON_CSS_LOSS, Viewport{1280, 720, 1});
    std::printf("viewport b0 ok\n");
    return 0;
}
