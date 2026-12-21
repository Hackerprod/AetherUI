#ifdef NDEBUG
#error assertions required
#endif
// Render propio, T6.16: la superficie con GPU recibe el cuadro preparado de la
// ruta general (gen::PreparedSink) y lo resuelve, lo codifica y lo pinta. Esta
// prueba hace ese mismo recorrido sin GPU, con la emulación del pixel shader,
// sobre páginas reales del motor (documento, estilos, layout, lista pública y
// host de texto propio), y lo compara con lo que pinta la CPU del mismo cuadro:
//  1. Páginas de aplicación (tarjetas, formulario, lista con bordes de estilos,
//     recortes con radio, degradados, sombras rectangulares, texto normal y
//     negrita) a escala 1, 1,25, 1,5 y 2: la GPU las acepta todas y queda,
//     como mucho, a 1/255 por canal de la CPU.
//  2. Lo que la GPU aún no pinta (sombra con radio) cae a la CPU con su motivo
//     y el índice de su comando.
//  3. Un receptor que pinta (devuelve true) deja el FrameStore sin cuadro
//     nuevo: la CPU no pinta ese cuadro.
// argv[1] = DejaVuSans.ttf, argv[2] = DejaVuSans-Bold.ttf (fixtures del repo).
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
#include "gpu_pages.h"
#include "../src/rendering/general/general_render.h"
#include "../src/rendering/general/text_host_handle.h"
#include "../src/rendering/gpu/emulator.h"
#include "../src/rendering/gpu/encoder.h"
#include "../src/rendering/gpu/glyph_atlas.h"
#include "../src/rendering/native_frame.h"
#include "../src/rendering/resolved/resolve.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

namespace r = aether::rendering;
namespace gen = aether::rendering::general;
namespace g = aether::rendering::gpu;
#define CHECK(x) do { if (!(x)) { std::cerr << "FAIL " << __LINE__ << ": " #x "\n"; std::exit(1); } } while (0)
#define OK(x) CHECK((x) == AETHER_OK)

static std::vector<unsigned char> slurp(const char* path) {
  std::ifstream f(path, std::ios::binary);
  CHECK(f.good());
  return {std::istreambuf_iterator<char>(f), {}};
}

// Lo que hace la superficie con GPU, con la emulación en lugar del dispositivo.
struct EmulatingSink final : gen::PreparedSink {
  std::uint32_t width, height;
  double scale;
  bool paints{};  // true: dice que pintó (la CPU no pinta el cuadro)
  bool called{};
  g::EncodeResult encoded{};
  std::optional<r::resolved::ResolveFailure> resolve_failure;
  std::vector<std::uint8_t> pixels;
  g::GlyphAtlas atlas;
  g::AtlasImage image;
  g::DrawList list;
  EmulatingSink(std::uint32_t w, std::uint32_t h, double s) : width(w), height(h), scale(s) {}
  bool paint(const r::preparation::PreparedFrame& frame,
             std::span<const std::shared_ptr<const r::text::GlyphMaskA8>> masks) noexcept override {
    called = true;
    auto resolved = r::resolved::resolve(frame, width, height, scale);
    if (auto* f = std::get_if<r::resolved::ResolveFailure>(&resolved)) {
      resolve_failure = *f;
      return false;
    }
    atlas.begin_frame();
    encoded = g::encode(std::get<r::resolved::Frame>(resolved), list, g::GlyphInputs{masks, &atlas});
    if (encoded.status != g::EncodeStatus::ok) return false;
    pixels = g::emulate(list, image);
    return paints;
  }
};

struct Outcome {
  bool accepted{};
  g::EncodeResult encoded{};
  int max_diff{-1};
  std::size_t differing{};
};

static int checks = 0;

static Outcome run(aether_text_host_t host, const char* html, const char* css, int css_w, int css_h, int quarters) {
  gpu_pages::Scene scene;
  gpu_pages::build(scene, host, html, css, css_w, css_h);
  const float dpi = float(quarters) / 4.0f;
  const int w = (css_w * quarters + 2) / 4, h = (css_h * quarters + 2) / 4;
  r::FrameStore store;
  CHECK(store.resize({w, h, dpi}) == r::FrameStatus::ok);
  EmulatingSink sink{std::uint32_t(w), std::uint32_t(h), double(dpi)};
  gen::Report report;
  const auto outcome = gen::render_display_list(store, scene.list, &host->host, 0, dpi, report, nullptr, &sink);
  CHECK(!outcome.preparation);
  CHECK(outcome.render.status == r::software::Status::ok);
  CHECK(sink.called);
  CHECK(!sink.resolve_failure);
  Outcome o;
  o.encoded = sink.encoded;
  o.accepted = sink.encoded.status == g::EncodeStatus::ok;
  if (!o.accepted) return o;
  std::span<const std::uint8_t> view;
  r::Viewport v;
  std::uint64_t seq = 0;
  CHECK(store.confirmed_view(view, v, seq) == r::FrameStatus::ok);
  CHECK(view.size() == sink.pixels.size());
  o.max_diff = 0;
  for (std::size_t i = 0; i < view.size(); ++i) {
    const int d = std::abs(int(view[i]) - int(sink.pixels[i]));
    if (d) ++o.differing;
    if (d > o.max_diff) o.max_diff = d;
  }
  ++checks;
  return o;
}

int main(int argc, char** argv) {
  CHECK(argc >= 3);
  const auto regular = slurp(argv[1]);
  const auto bold = slurp(argv[2]);
  aether_text_host_t host = nullptr;
  OK(aether_text_host_create(&host));
  OK(aether_text_host_add_font(host, "DejaVu Sans", 400, regular.data(), regular.size()));
  OK(aether_text_host_add_font(host, "DejaVu Sans", 700, bold.data(), bold.size()));
  OK(aether_text_host_add_alias(host, "sans-serif", "DejaVu Sans"));

  // 1. Páginas de aplicación: la GPU las pinta y queda a 1/255 de la CPU.
  for (const auto& page : gpu_pages::pages)
    for (const int quarters : {4, 5, 6, 8}) {
      const auto o = run(host, page.html, page.css, page.w, page.h, quarters);
      if (!o.accepted)
        std::cerr << page.name << " x" << quarters / 4.0 << ": la GPU rechaza el comando " << o.encoded.source
                  << " (motivo " << int(o.encoded.refused) << ", estado " << int(o.encoded.status) << ")\n";
      CHECK(o.accepted);
      std::printf("%s a escala %.2f: %zu bytes distintos de la CPU, como mucho %d/255\n", page.name, quarters / 4.0,
                  o.differing, o.max_diff);
      CHECK(o.max_diff <= 1);
    }

  // 2. Sombra con radio: todavía no la pinta la GPU, el cuadro va por la CPU.
  {
    const auto o = run(host, gpu_pages::rounded_shadow_html, gpu_pages::rounded_shadow_css, 260, 140, 4);
    CHECK(!o.accepted);
    CHECK(o.encoded.status == g::EncodeStatus::unsupported);
    std::printf("sombra con radio: la GPU rechaza el comando %u (motivo %d), la pinta la CPU\n", o.encoded.source,
                int(o.encoded.refused));
    ++checks;
  }

  // 3. Un receptor que pinta deja el cuadro de la CPU sin hacer.
  {
    gpu_pages::Scene scene;
    gpu_pages::build(scene, host, gpu_pages::form_html, gpu_pages::form_css, 400, 340);
    r::FrameStore store;
    CHECK(store.resize({400, 340, 1}) == r::FrameStatus::ok);
    EmulatingSink sink(400, 340, 1);
    sink.paints = true;
    gen::Report report;
    const auto outcome = gen::render_display_list(store, scene.list, &host->host, 0, 1, report, nullptr, &sink);
    CHECK(!outcome.preparation && outcome.render.status == r::software::Status::ok);
    CHECK(sink.called && !sink.pixels.empty());
    std::optional<r::Frame> frame;
    CHECK(store.copy_confirmed(frame) == r::FrameStatus::ok);
    CHECK(!frame);
    // Y el siguiente cuadro, sin receptor, sí lo pinta la CPU (la caché de
    // cuadros preparados no se quedó a medias).
    const auto again = gen::render_display_list(store, scene.list, &host->host, 0, 1, report);
    CHECK(!again.preparation && again.render.status == r::software::Status::ok);
    CHECK(store.copy_confirmed(frame) == r::FrameStatus::ok);
    CHECK(frame && frame->pixels.size() == sink.pixels.size());
    int max_diff = 0;
    for (std::size_t i = 0; i < sink.pixels.size(); ++i) max_diff = std::max(max_diff, std::abs(int(frame->pixels[i]) - int(sink.pixels[i])));
    CHECK(max_diff <= 1);
    ++checks;
  }

  aether_text_host_destroy(host);
  std::printf("aether.gpu-general: %d comprobaciones\n", checks);
  return 0;
}
