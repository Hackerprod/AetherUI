// Ciclo 26, Cambio 0 (D-loc): diagnostico con el hook de testing.
// Vuelca las cajas reales de la sesion y la lista de pintado de caso3,
// S3, caso7 y el literal "ab cd ef" en superficie y en B0, para pinnear
// el sitio exacto del recorte del espacio tras span (sub-defecto (2)
// de D1 del ciclo 25). El volcado NO aserta nada sobre el arreglo:
// solo registra geometria. Las aserciones del arreglo van en el Cambio 3.
// Precedente: test_b2_margin_geometry.cpp (mismos hooks, mismos
// call-sites, misma estrofa CMake con aether_b2_semantics_core).
// Uso: aether_dloc26_test [DejaVuSans.ttf] [DejaVuSans-Bold.ttf] [salida.log]
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <aether/aether.h>
#include <aether/aether_b0_source.h>
#include "../src/rendering/html_ltr/b2_session_provenance.h"
#include "../src/rendering/html_ltr/session.h"
#include "../src/rendering/native_paint_list.h"
#include "../src/layout/layout_internal.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

static FILE* g_out = nullptr;
static const char* g_route = "?";
static const char* g_label = "?";
static size_t g_b2_inspect_calls = 0, g_b2_result_calls = 0;

static void dump_box(const aether_layout_box_s* b, int depth) {
  if (!b) return;
  if (b->kind == LAYOUT_BOX_TEXT) {
    const auto& run = b->native_text.run;
    std::fprintf(g_out,
                 "  LAYOUT depth=%d text=[%s] len=%zu box=(%.3f,%.3f,%.3f,%.3f)"
                 " run_source=[%s] run_width=%.3f glyphs=%zu baseline=%.3f\n",
                 depth, b->text.c_str(), b->text.size(), b->content_box.x,
                 b->content_box.y, b->content_box.width, b->content_box.height,
                 run ? run->source.c_str() : "<null>",
                 run ? run->metrics.width : -1.0f,
                 run ? run->glyphs.size() : 0, b->native_text.baseline);
  }
  for (const auto* c : b->children) dump_box(c, depth + 1);
}

namespace aether::rendering::html_ltr::testing {
void stage(Stage) {}
void b2_result_inspect(B2InlineResult&) { ++g_b2_result_calls; }
void b2_inspect(aether::layout::b2::Ledger&) { ++g_b2_inspect_calls; }
void inspect(aether_layout_result_s* layout, aether::rendering::NativePaintList* paint) {
  std::fprintf(g_out, "== %s %s call=%s ==\n", g_route, g_label,
               paint ? "paint" : "layout");
  if (!layout) {
    std::fprintf(g_out, "  layout=null\n");
    return;
  }
  if (!paint) {
    dump_box(layout->root, 0);
    return;
  }
  for (const auto& e : paint->text_runs) {
    const auto& run = e.placement.run;
    std::fprintf(g_out,
                 "  TEXT_RUN cmd=%zu run_source=[%s] run_width=%.3f glyphs=%zu"
                 " baseline=%.3f\n",
                 e.command_index, run ? run->source.c_str() : "<null>",
                 run ? run->metrics.width : -1.0f,
                 run ? run->glyphs.size() : 0, e.placement.baseline);
  }
  aether_display_list_t list = aether::rendering::NativeListAccess::list(*paint);
  const int32_t n = aether_display_list_get_count(list);
  std::fprintf(g_out, "  DRAW_TEXT commands: count=%d\n", (int)n);
  for (int32_t i = 0; i < n; ++i) {
    aether_paint_command_t cmd{};
    if (aether_display_list_get_command(list, i, &cmd) != AETHER_OK) continue;
    if (cmd.tag != AETHER_PAINT_DRAW_TEXT) continue;
    std::fprintf(g_out, "  DRAW_TEXT #%d text=[%s] rect=(%.3f,%.3f,%.3f,%.3f)\n",
                 (int)i, cmd.data.draw_text.text ? cmd.data.draw_text.text : "<null>",
                 cmd.data.draw_text.rect.x, cmd.data.draw_text.rect.y,
                 cmd.data.draw_text.rect.width, cmd.data.draw_text.rect.height);
  }
}
}  // namespace aether::rendering::html_ltr::testing

static std::vector<unsigned char> read_file(const char* path) {
  FILE* f = std::fopen(path, "rb");
  assert(f);
  assert(std::fseek(f, 0, SEEK_END) == 0);
  const long n = std::ftell(f);
  assert(n > 0);
  assert(std::fseek(f, 0, SEEK_SET) == 0);
  std::vector<unsigned char> bytes((size_t)n);
  assert(std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size());
  assert(std::fclose(f) == 0);
  return bytes;
}

static int frame_total(const uint8_t* pixels, size_t byte_count, size_t stride, int w, int h) {
  int n = 0;
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const uint8_t* p = pixels + (size_t)y * stride + (size_t)x * 4;
      if (p[3] != 0) ++n;
    }
  (void)byte_count;
  return n;
}

static std::string b0_page(const std::string& body) {
  return "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
         "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
         "<title>dloc26</title><style>"
         "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
         "color:#202020;white-space:nowrap}"
         "body{display:block}"
         "</style></head><body>" +
         body + "</body></html>";
}

struct Fixture {
  const char* label;
  const char* body;
};

static const Fixture kFixtures[] = {
    {"caso3", "<p>ab<span>cd</span> ef</p>"},
    {"S3", "<p>ab <span>cd</span> ef gh</p>"},
    {"caso7", "<p>ab<span>cd</span> ef gh</p>"},
    {"literal", "<p>ab cd ef</p>"},
};

int main(int argc, char** argv) {
  assert(argc == 4);
  const auto regular = read_file(argv[1]);
  const auto bold = read_file(argv[2]);
  g_out = std::fopen(argv[3], "w");
  assert(g_out);
  std::fprintf(g_out, "DLOC26 build: surface 200x100 profile 1, B0 200x100 v4 nowrap\n");

  // Superficie, API publica.
  aether_html_ltr_options o{};
  o.struct_size = sizeof(o);
  o.profile = AETHER_HTML_LTR_PROFILE_1;
  o.regular_font = regular.data();
  o.regular_font_size = regular.size();
  o.bold_font = bold.data();
  o.bold_font_size = bold.size();
  aether_surface_t s = nullptr;
  assert(aether_surface_create(200, 100, &s) == AETHER_OK);
  for (const auto& fx : kFixtures) {
    const std::string html = std::string("<html><body>") + fx.body + "</body></html>";
    g_route = "S";
    g_label = fx.label;
    const aether_status_t rc =
        aether_surface_render_html_ltr(s, html.c_str(), html.size(), &o);
    std::fprintf(g_out, "-- %s %s rc=%d\n", g_route, g_label, (int)rc);
    if (rc == AETHER_OK) {
      aether_surface_frame_info info{};
      info.struct_size = sizeof(info);
      assert(aether_surface_copy_frame(s, &info, nullptr, 0) == AETHER_OK);
      std::vector<uint8_t> pixels(info.byte_count);
      assert(aether_surface_copy_frame(s, &info, pixels.data(), pixels.size()) ==
             AETHER_OK);
      std::fprintf(g_out, "  frame total=%d bbox-excl w=%llu h=%llu\n",
                   frame_total(pixels.data(), pixels.size(), (size_t)info.stride,
                               (int)info.width, (int)info.height),
                   (unsigned long long)info.width, (unsigned long long)info.height);
    }
  }

  // B0, API publica create_v4.
  for (const auto& fx : kFixtures) {
    const std::string html = b0_page(fx.body);
    g_route = "B0";
    g_label = fx.label;
    aether_b0_source_options_v2 bo{};
    bo.struct_size = sizeof(bo);
    bo.version = 2;
    bo.regular_font = regular.data();
    bo.regular_font_size = regular.size();
    bo.bold_font = bold.data();
    bo.bold_font_size = bold.size();
    aether_b0_source_diagnostic_v1 d{};
    d.struct_size = sizeof(d);
    d.version = 1;
    aether_b0_source_t session = nullptr;
    const aether_status_t st = aether_b0_source_create_v4(
        200, 100, html.data(), html.size(), &bo, 4, nullptr, 0, &session, &d);
    std::fprintf(g_out, "-- %s %s create_rc=%d diag=(%d,%u,%u)\n", g_route, g_label,
                 (int)st, (int)d.status, d.stage, d.reason);
    if (st == AETHER_OK) {
      const aether_status_t rst = aether_b0_source_render(session, &d);
      std::fprintf(g_out, "  render_rc=%d diag=(%d,%u,%u)\n", (int)rst, (int)d.status,
                   d.stage, d.reason);
      if (rst == AETHER_OK) {
        aether_b0_source_frame_info_v1 info{};
        info.struct_size = sizeof(info);
        info.version = 1;
        assert(aether_b0_source_copy_frame(session, &info, nullptr, 0) == AETHER_OK);
        std::vector<uint8_t> pixels(info.byte_count);
        assert(aether_b0_source_copy_frame(session, &info, pixels.data(),
                                           pixels.size()) == AETHER_OK);
        std::fprintf(g_out, "  frame total=%d w=%llu h=%llu\n",
                     frame_total(pixels.data(), pixels.size(), (size_t)info.width * 4,
                                 (int)info.width, (int)info.height),
                     (unsigned long long)info.width, (unsigned long long)info.height);
      }
      assert(aether_b0_source_destroy(session) == AETHER_OK);
    }
  }
  std::fprintf(g_out, "b2_inspect calls=%zu b2_result_inspect calls=%zu\n",
               g_b2_inspect_calls, g_b2_result_calls);
  std::fprintf(g_out, "DLOC26 DONE\n");
  std::fclose(g_out);
  return 0;
}
