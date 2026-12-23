#ifdef NDEBUG
#error assertions required
#endif
// Render propio, T6.16: la superficie con GPU recibe el cuadro preparado de la
// ruta general (gen::PreparedSink) y lo resuelve, lo codifica y lo pinta. Esta
// prueba hace ese mismo recorrido sin GPU, con la emulación del pixel shader,
// sobre páginas reales del motor (documento, estilos, layout, lista pública y
// host de texto propio), y lo compara con lo que pinta la CPU del mismo cuadro:
//  1. Páginas de aplicación (tarjetas, formulario, lista con bordes de estilos,
//     recortes con radio, degradados, sombras (también con radio), texto normal y
//     negrita) a escala 1, 1,25, 1,5 y 2: la GPU las acepta todas y queda,
//     como mucho, a 1/255 por canal de la CPU.
//  2. Lo que la GPU aún no pinta (una imagen más ancha que una página del atlas)
//     cae a la CPU con su motivo
//     y el índice de su comando.
//  3. Un receptor que pinta (devuelve true) deja el FrameStore sin cuadro
//     nuevo: la CPU no pinta ese cuadro. El mismo cuadro otra vez sale de la
//     caché de cuadros preparados, también para el receptor.
//     Si dice que ya lo muestra (still_showing), no se le pide pintarlo.
//  4. ABI 0.55: aether_display_list_create copia una lista desde comandos
//     (la entrada del módulo .NET): misma lista comando a comando y mismos
//     píxeles, y rechaza entradas inválidas sin tocar nada.
// argv[1] = DejaVuSans.ttf, argv[2] = DejaVuSans-Bold.ttf (fixtures del repo).
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
#include "gpu_pages.h"
#include "../src/rendering/general/general_render.h"
#include "../src/rendering/general/text_host_handle.h"
#include "../src/rendering/general/image_store_handle.h"
#include "../src/rendering/gpu/emulator.h"
#include "../src/rendering/gpu/encoder.h"
#include "../src/rendering/gpu/glyph_atlas.h"
#include "../src/rendering/gpu/list_damage.h"
#include "../src/rendering/native_frame.h"
#include "../src/rendering/resolved/resolve.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <chrono>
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
  int affine{};   // affine_layer_limit (T6.10): 0, la CPU remuestrea las capas afines
  bool showing{};  // still_showing: ya muestra el cuadro anterior
  bool asked{};
  bool called{};
  g::EncodeResult encoded{};
  std::optional<r::resolved::ResolveFailure> resolve_failure;
  std::vector<std::uint8_t> pixels;
  g::GlyphAtlas atlas;
  g::ImageAtlas image_atlas;
  g::AtlasImage image;
  g::DrawList list;
  EmulatingSink(std::uint32_t w, std::uint32_t h, double s) : width(w), height(h), scale(s) {}
  int affine_layer_limit() const noexcept override { return affine; }
  bool still_showing() noexcept override {
    asked = true;
    return showing;
  }
  bool paint(const r::preparation::PreparedFrame& frame,
             std::span<const std::shared_ptr<const r::text::GlyphMaskA8>> masks) noexcept override {
    called = true;
    r::resolved::Bindings bindings;
    auto resolved = r::resolved::resolve(frame, width, height, scale, &bindings);
    if (auto* f = std::get_if<r::resolved::ResolveFailure>(&resolved)) {
      resolve_failure = *f;
      return false;
    }
    atlas.begin_frame();
    encoded = g::encode(std::get<r::resolved::Frame>(resolved), list, g::GlyphInputs{masks, &atlas, bindings.images, &image_atlas});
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
  std::size_t images{};  // tramos de imagen en la lista de la GPU
};

static int checks = 0;

static Outcome run(aether_text_host_t host, const char* html, const char* css, int css_w, int css_h, int quarters,
                   aether_image_store_t images = nullptr, std::uint32_t flags = 0, gen::Report* out_report = nullptr) {
  gpu_pages::Scene scene;
  gpu_pages::build(scene, host, html, css, css_w, css_h, images);
  const float dpi = float(quarters) / 4.0f;
  const int w = (css_w * quarters + 2) / 4, h = (css_h * quarters + 2) / 4;
  r::FrameStore store;
  CHECK(store.resize({w, h, dpi}) == r::FrameStatus::ok);
  EmulatingSink sink{std::uint32_t(w), std::uint32_t(h), double(dpi)};
  gen::Report report;
  const auto outcome = gen::render_display_list(store, scene.list, &host->host, flags, dpi, report, images ? &images->registry : nullptr, &sink);
  if (out_report) *out_report = report;
  CHECK(!outcome.preparation);
  CHECK(outcome.render.status == r::software::Status::ok);
  CHECK(sink.called);
  CHECK(!sink.resolve_failure);
  Outcome o;
  o.encoded = sink.encoded;
  o.accepted = sink.encoded.status == g::EncodeStatus::ok;
  if (!o.accepted) return o;
  for (const auto& shape : sink.list.shapes)
    if (shape.flags[2] == std::uint32_t(g::ShapeKind::image)) ++o.images;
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

  // 1b. Tarjeta girada: la CPU pinta el giro en una capa (T4.1) y la GPU
  // dibuja la imagen remuestreada.
  for (const int quarters : {4, 8}) {
    const auto o = run(host, gpu_pages::rotated_html, gpu_pages::rotated_css, 300, 200, quarters);
    if (!o.accepted)
      std::cerr << "tarjeta girada x" << quarters / 4.0 << ": la GPU rechaza el comando " << o.encoded.source << " (motivo "
                << int(o.encoded.refused) << ", estado " << int(o.encoded.status) << ")\n";
    CHECK(o.accepted);
    std::printf("tarjeta girada a escala %.2f: %zu tramos de imagen, %zu bytes distintos de la CPU, como mucho %d/255\n", quarters / 4.0,
                o.images, o.differing, o.max_diff);
    CHECK(o.images > 0);
    CHECK(o.max_diff <= 2);
  }

  // 1c. Ámbitos afines (T6.10): con affine_layer_limit la ruta general deja la
  // capa sin remuestrear y la GPU la remuestrea; el cuadro queda a 1/255 del de
  // la CPU, que remuestrea ella misma.
  for (const int quarters : {4, 6, 8}) {
    gpu_pages::Scene scene;
    gpu_pages::build(scene, host, gpu_pages::affine_html, gpu_pages::affine_css, 520, 300);
    const float dpi = float(quarters) / 4.0f;
    const int w = (520 * quarters + 2) / 4, h = (300 * quarters + 2) / 4;
    r::FrameStore cpu_store, gpu_store;
    CHECK(cpu_store.resize({w, h, dpi}) == r::FrameStatus::ok && gpu_store.resize({w, h, dpi}) == r::FrameStatus::ok);
    gen::Report cpu_report, gpu_report;
    const auto c = gen::render_display_list(cpu_store, scene.list, &host->host, 0, dpi, cpu_report, nullptr, nullptr);
    CHECK(!c.preparation && c.render.status == r::software::Status::ok);
    EmulatingSink sink{std::uint32_t(w), std::uint32_t(h), double(dpi)};
    sink.affine = int(g::image_page_size);
    sink.paints = true;
    const auto q = gen::render_display_list(gpu_store, scene.list, &host->host, 0, dpi, gpu_report, nullptr, &sink);
    CHECK(!q.preparation && q.render.status == r::software::Status::ok && sink.encoded.status == g::EncodeStatus::ok);
    std::size_t affine = 0;
    for (const auto& sh : sink.list.shapes)
      if (sh.flags[2] == std::uint32_t(g::ShapeKind::image) && sh.flags[1] != 0) ++affine;
    std::span<const std::uint8_t> view;
    r::Viewport v;
    std::uint64_t seq = 0;
    CHECK(cpu_store.confirmed_view(view, v, seq) == r::FrameStatus::ok && view.size() == sink.pixels.size());
    int worst = 0;
    std::size_t differing = 0, over1 = 0;
    for (std::size_t i = 0; i < view.size() && i < sink.pixels.size(); ++i) {
      const int d = std::abs(int(view[i]) - int(sink.pixels[i]));
      if (d) ++differing;
      if (d > 1) ++over1;
      worst = std::max(worst, d);
    }
    if (const char* dump = std::getenv("AETHER_AFFINE_DUMP"); dump && quarters == 4) {
      std::FILE* f = std::fopen(dump, "wb");
      if (f) {
        std::fwrite(view.data(), 1, view.size(), f);
        std::fwrite(sink.pixels.data(), 1, sink.pixels.size(), f);
        std::fclose(f);
      }
    }
    std::printf("ámbitos afines a escala %.2f: %zu capas remuestreadas por la GPU, %zu bytes distintos de la CPU (%zu a más de 1/255), como mucho %d/255\n",
                double(dpi), affine, differing, over1, worst);
    CHECK(affine == 5);
    CHECK(worst <= 2 && over1 * 10000 <= view.size());
    // Si el receptor no pinta el cuadro, se repite con el remuestreo de la CPU:
    // el cuadro es el de la CPU, byte a byte.
    {
      r::FrameStore again;
      CHECK(again.resize({w, h, dpi}) == r::FrameStatus::ok);
      EmulatingSink refusing{std::uint32_t(w), std::uint32_t(h), double(dpi)};
      refusing.affine = int(g::image_page_size);
      gen::Report rep;
      const auto o = gen::render_display_list(again, scene.list, &host->host, 0, dpi, rep, nullptr, &refusing);
      CHECK(!o.preparation && o.render.status == r::software::Status::ok);
      std::span<const std::uint8_t> other;
      CHECK(again.confirmed_view(other, v, seq) == r::FrameStatus::ok);
      CHECK(other.size() == view.size() && std::equal(other.begin(), other.end(), view.begin()));
    }
    ++checks;
  }

  // 2. Una imagen más ancha que una página del atlas (4096 px): no la pinta
  // la GPU, el cuadro va por la CPU.
  {
    aether_image_store_t wide = nullptr;
    CHECK(aether_image_store_create(&wide) == AETHER_OK);
    gpu_pages::add_wide(wide);
    const auto o = run(host, gpu_pages::fallback_html, gpu_pages::fallback_css, 260, 140, 4, wide);
    CHECK(!o.accepted);
    CHECK(o.encoded.status != g::EncodeStatus::ok);
    std::printf("imagen de %d px: la GPU rechaza el comando %u (estado %d), la pinta la CPU\n", gpu_pages::wide_width, o.encoded.source,
                int(o.encoded.status));
    aether_image_store_destroy(wide);
    ++checks;
  }

  // 2b. Una sombra con desenfoque de 80 px (el tope es 64): con
  // diagnostic_flag (AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE) se omite,
  // queda en el informe y la GPU pinta el resto del cuadro.
  {
    gen::Report rep;
    const auto o = run(host, gpu_pages::wide_blur_html, gpu_pages::wide_blur_css, 260, 140, 6, nullptr, gen::diagnostic_flag, &rep);
    CHECK(o.accepted);
    CHECK(rep.dropped + rep.degraded >= 1 && rep.issue_count >= 1);
    CHECK(rep.first_issue_reason == gen::Reason::box_shadow_range);
    std::printf("sombra de 80 px en modo aproximado: %u omitidos, %u aproximados, motivo %u, la GPU pinta el resto (%d/255 de la CPU)\n",
                rep.dropped, rep.degraded, unsigned(rep.first_issue_reason), o.max_diff);
    CHECK(o.max_diff <= 1);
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
    // El mismo cuadro otra vez: no se vuelve a preparar y el receptor lo pinta
    // desde la caché, igual.
    const auto first = sink.pixels;
    sink.called = false;
    sink.pixels.clear();
    const auto cached = gen::render_display_list(store, scene.list, &host->host, 0, 1, report, nullptr, &sink);
    CHECK(!cached.preparation && cached.render.status == r::software::Status::ok);
    CHECK(sink.called && report.reused_preparation && sink.pixels == first);
    CHECK(store.copy_confirmed(frame) == r::FrameStatus::ok);
    CHECK(!frame);
    // Si el receptor ya muestra ese cuadro, no se le pide que lo pinte y la
    // CPU tampoco lo pinta.
    sink.called = false;
    sink.asked = false;
    sink.showing = true;
    const auto shown = gen::render_display_list(store, scene.list, &host->host, 0, 1, report, nullptr, &sink);
    CHECK(!shown.preparation && shown.render.status == r::software::Status::ok);
    CHECK(sink.asked && !sink.called && report.reused_preparation);
    CHECK(store.copy_confirmed(frame) == r::FrameStatus::ok);
    CHECK(!frame);
    sink.showing = false;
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

  // 3b. El panel grande con tarjetas redondeadas: las baldosas de las
  // esquinas de sus sombras se calculan en el primer cuadro y el siguiente,
  // distinto (cambia la barra), ya no sube ninguna.
  {
    const std::string html = gpu_pages::big_cards_html();
    const std::string css_b = std::string(gpu_pages::big_cards_css) + ".bar{background-image:none;background-color:#7a2bd6}";
    gpu_pages::Scene a, b;
    gpu_pages::build(a, host, html.c_str(), gpu_pages::big_cards_css, 1920, 1080);
    gpu_pages::build(b, host, html.c_str(), css_b.c_str(), 1920, 1080);
    r::FrameStore store;
    CHECK(store.resize({1920, 1080, 1}) == r::FrameStatus::ok);
    EmulatingSink sink(1920, 1080, 1);
    sink.paints = true;
    double ms[2]{};
    std::size_t uploads[2]{};
    for (int f = 0; f < 2; ++f) {
      gen::Report report;
      const auto t0 = std::chrono::steady_clock::now();
      const auto outcome = gen::render_display_list(store, (f ? b : a).list, &host->host, 0, 1, report, nullptr, &sink);
      ms[f] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
      CHECK(!outcome.preparation && outcome.render.status == r::software::Status::ok && sink.encoded.status == g::EncodeStatus::ok);
      uploads[f] = sink.list.atlas_uploads.size();
    }
    std::printf("panel grande: %zu subidas al atlas en el primer cuadro y %zu en el segundo (%.1f y %.1f ms con la emulación)\n", uploads[0],
                uploads[1], ms[0], ms[1]);
    CHECK(uploads[0] > 0 && uploads[1] == 0);
  }

  // 3c. T6.8: el panel con una miniatura por tarjeta. Las imágenes van por la
  // GPU (un tramo por miniatura visible, una sola subida al atlas) y el cuadro
  // es el de la CPU; a escala 1 y 2.
  {
    aether_image_store_t images = nullptr;
    CHECK(aether_image_store_create(&images) == AETHER_OK);
    gpu_pages::add_thumb(images);
    const std::string html = gpu_pages::thumb_cards_html(), css = gpu_pages::thumb_cards_css();
    for (const int quarters : {4, 8}) {
      gpu_pages::Scene scene;
      gpu_pages::build(scene, host, html.c_str(), css.c_str(), 1920, 1080, images);
      const float dpi = float(quarters) / 4.0f;
      const int w = (1920 * quarters + 2) / 4, h = (1080 * quarters + 2) / 4;
      r::FrameStore store;
      CHECK(store.resize({w, h, dpi}) == r::FrameStatus::ok);
      EmulatingSink sink{std::uint32_t(w), std::uint32_t(h), double(dpi)};
      gen::Report report;
      const auto outcome = gen::render_display_list(store, scene.list, &host->host, 0, dpi, report, &images->registry, &sink);
      CHECK(!outcome.preparation && outcome.render.status == r::software::Status::ok && sink.encoded.status == g::EncodeStatus::ok);
      std::size_t tiles = 0;
      for (const auto& sh : sink.list.shapes) tiles += sh.flags[2] == std::uint32_t(g::ShapeKind::image);
      std::span<const std::uint8_t> view;
      r::Viewport v;
      std::uint64_t seq = 0;
      CHECK(store.confirmed_view(view, v, seq) == r::FrameStatus::ok && view.size() == sink.pixels.size());
      int worst = 0;
      std::size_t over1 = 0;
      for (std::size_t i = 0; i < view.size() && i < sink.pixels.size(); ++i) {
        const int d = std::abs(int(view[i]) - int(sink.pixels[i]));
        if (d > 1) ++over1;
        worst = std::max(worst, d);
      }
      std::printf("panel con miniaturas a escala %.0f: %zu tramos de imagen por la GPU, %zu subidas de imagen, como mucho %d/255 de la CPU (%zu bytes a mas de 1/255)\n",
                  double(dpi), tiles, sink.list.image_uploads.size(), worst, over1);
      // Las que caben en la ventana (las filas de abajo quedan fuera). Una
      // muestra bilineal que cae justo en medio de dos bytes puede redondear
      // al otro lado en float que en double, en la opacidad y en el canal, y
      // dar 2/255: se admite en muy pocos bytes, como en T6.15.
      CHECK(tiles >= 20 && worst <= 2 && over1 * 10000 <= view.size());
    }
    aether_image_store_destroy(images);
  }

  // 3d. T4.5 y T4.8: el panel con la cifra de cada tarjeta en degradado y con
  // sombra difusa. Todo va por la GPU, las teselas se suben una vez y el
  // segundo cuadro, distinto, no sube ninguna.
  {
    const std::string html = gpu_pages::big_cards_html(), css = gpu_pages::effects_cards_css();
    const std::string css_b = css + ".bar{background-image:none;background-color:#7a2bd6}";
    for (const int quarters : {4, 8}) {
      gpu_pages::Scene scenes[2];
      gpu_pages::build(scenes[0], host, html.c_str(), css.c_str(), 1920, 1080);
      gpu_pages::build(scenes[1], host, html.c_str(), css_b.c_str(), 1920, 1080);
      const float dpi = float(quarters) / 4.0f;
      const int w = (1920 * quarters + 2) / 4, h = (1080 * quarters + 2) / 4;
      r::FrameStore store;
      CHECK(store.resize({w, h, dpi}) == r::FrameStatus::ok);
      EmulatingSink sink{std::uint32_t(w), std::uint32_t(h), double(dpi)};
      std::size_t tiles = 0, uploads[2] = {}, different = 0;
      for (int f = 0; f < 2; ++f) {
        gen::Report report;
        const auto outcome = gen::render_display_list(store, scenes[f].list, &host->host, 0, dpi, report, nullptr, &sink);
        CHECK(!outcome.preparation && outcome.render.status == r::software::Status::ok && sink.encoded.status == g::EncodeStatus::ok);
        CHECK(report.issue_count == 0);
        uploads[f] = sink.list.image_uploads.size() + sink.list.atlas_uploads.size();
        tiles = 0;
        for (const auto& sh : sink.list.shapes) tiles += sh.flags[2] == std::uint32_t(g::ShapeKind::image);
        std::span<const std::uint8_t> view;
        r::Viewport v;
        std::uint64_t seq = 0;
        CHECK(store.confirmed_view(view, v, seq) == r::FrameStatus::ok && view.size() == sink.pixels.size());
        for (std::size_t i = 0; i < view.size() && i < sink.pixels.size(); ++i) different += std::abs(int(view[i]) - int(sink.pixels[i])) > 1;
      }
      std::printf("panel con efectos de texto a escala %.0f: %zu teselas de degradado, %zu subidas en el primer cuadro y %zu en el segundo, %zu bytes a mas de 1/255 de la CPU\n",
                  double(dpi), tiles, uploads[0], uploads[1], different);
      CHECK(tiles >= 20 && uploads[0] > 0 && uploads[1] == 0 && different == 0);
    }
  }

  // 3e. T6.17: el panel con un cambio pequeño (una cifra), uno mediano (14
  // tarjetas) y uno total (el fondo), sobre dos búferes que se alternan como
  // los de la cadena de intercambio: el repintado parcial deja el mismo cuadro
  // que el entero, y el cambio pequeño repinta poco.
  {
    gpu_pages::Variants panel(host, gpu_pages::big_cards_html(), gpu_pages::big_cards_css, 1920, 1080, ">1000<", ">1006<", 14);
    r::FrameStore store;
    CHECK(store.resize({1920, 1080, 1}) == r::FrameStatus::ok);
    EmulatingSink sink(1920, 1080, 1);
    sink.paints = true;
    g::ListDamage damage;
    g::Cut cut;
    std::vector<std::uint8_t> buffers[2];
    int presents = 0;
    const char* const names[] = {"nada", "cambio pequeño", "cambio mediano", "cambio total"};
    int before = 0;
    for (const int v : {0, 1, 0, 1, 2, 0, 3}) {
      gen::Report report;
      const auto outcome = gen::render_display_list(store, panel.scenes[v].list, &host->host, 0, 1, report, nullptr, &sink);
      CHECK(!outcome.preparation && outcome.render.status == r::software::Status::ok && sink.encoded.status == g::EncodeStatus::ok);
      const auto t0 = std::chrono::steady_clock::now();
      const auto& plan = damage.next(sink.list, presents >= 2 ? 2 : 0);
      if (!plan.paint.full) g::cut(sink.list, plan.paint, cut);
      const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
      auto& back = buffers[presents % 2];
      if (plan.paint.full) back = sink.pixels;
      else CHECK(g::emulate_cut(sink.list, cut, sink.image, back));
      CHECK(back == sink.pixels);
      std::printf("panel, %s: cambia el %.2f %% de la ventana, se repinta el %.2f %% con %zu de %zu figuras (%.0f us de comparar y cortar)\n", names[v ? v : before],
                  plan.changed.full ? 100.0 : 100.0 * double(plan.changed.pixels) / (1920.0 * 1080), plan.paint.full ? 100.0 : 100.0 * double(plan.paint.pixels) / (1920.0 * 1080),
                  plan.paint.full ? sink.list.shapes.size() : cut.shapes.size(), sink.list.shapes.size(), us);
      if (presents >= 2 && v == 1) CHECK(!plan.paint.full && plan.paint.pixels * 100 < 1920 * 1080);
      if (v == 2) CHECK(!plan.paint.full);
      ++presents;
      damage.presented();
      before = v;
    }
    ++checks;
  }

  // 4. Lista creada desde comandos.
  for (const auto& page : gpu_pages::pages) {
    gpu_pages::Scene scene;
    gpu_pages::build(scene, host, page.html, page.css, page.w, page.h);
    const int32_t n = aether_display_list_get_count(scene.list);
    CHECK(n > 0);
    std::vector<aether_paint_command_t> commands(static_cast<std::size_t>(n));
    for (int32_t i = 0; i < n; ++i) CHECK(aether_display_list_get_command(scene.list, i, &commands[std::size_t(i)]) == AETHER_OK);
    aether_display_list_t copy = nullptr;
    CHECK(aether_display_list_create(commands.data(), commands.size(), &copy) == AETHER_OK && copy);
    CHECK(aether_display_list_get_count(copy) == n);
    const auto same_text = [](const char* a, const char* b) { return a && b && !std::strcmp(a, b); };
    for (int32_t i = 0; i < n; ++i) {
      aether_paint_command_t c{};
      CHECK(aether_display_list_get_command(copy, i, &c) == AETHER_OK);
      const auto& o = commands[std::size_t(i)];
      CHECK(c.tag == o.tag);
      switch (c.tag) {
        case AETHER_PAINT_DRAW_TEXT:
          CHECK(same_text(c.data.draw_text.text, o.data.draw_text.text));
          CHECK(!std::strcmp(c.data.draw_text.font_family, o.data.draw_text.font_family));
          CHECK(c.data.draw_text.font_size == o.data.draw_text.font_size && c.data.draw_text.font_weight == o.data.draw_text.font_weight);
          CHECK(!std::memcmp(&c.data.draw_text.rect, &o.data.draw_text.rect, sizeof(aether_rectf)));
          break;
        case AETHER_PAINT_FILL_ROUNDED_RECT_GRADIENT: {
          const auto& a = c.data.fill_rounded_rect_gradient.gradient;
          const auto& b = o.data.fill_rounded_rect_gradient.gradient;
          CHECK(a.stop_count == b.stop_count && a.stops != b.stops);
          CHECK(!std::memcmp(a.stops, b.stops, sizeof(aether_gradient_stop) * std::size_t(a.stop_count)));
          break;
        }
        case AETHER_PAINT_FILL_ROUNDED_RECT:
          CHECK(!std::memcmp(&c.data.fill_rounded_rect, &o.data.fill_rounded_rect, sizeof(c.data.fill_rounded_rect)));
          break;
        case AETHER_PAINT_FILL_BORDER_SIDE:
          CHECK(!std::memcmp(&c.data.fill_border_side, &o.data.fill_border_side, sizeof(c.data.fill_border_side)));
          break;
        case AETHER_PAINT_DRAW_BOX_SHADOW:
          CHECK(!std::memcmp(&c.data.draw_box_shadow, &o.data.draw_box_shadow, sizeof(c.data.draw_box_shadow)));
          break;
        default: break;
      }
      aether_paint_command_free(&c);
    }
    // Mismos píxeles por la CPU.
    std::vector<std::uint8_t> pixels[2];
    for (int k = 0; k < 2; ++k) {
      r::FrameStore store;
      CHECK(store.resize({page.w, page.h, 1}) == r::FrameStatus::ok);
      gen::Report report;
      const auto out = gen::render_display_list(store, k ? copy : scene.list, &host->host, 0, 1, report);
      CHECK(!out.preparation && out.render.status == r::software::Status::ok);
      std::optional<r::Frame> frame;
      CHECK(store.copy_confirmed(frame) == r::FrameStatus::ok && frame);
      pixels[k] = frame->pixels;
    }
    CHECK(pixels[0] == pixels[1]);
    aether_display_list_destroy(copy);
    for (auto& c : commands) aether_paint_command_free(&c);
    ++checks;
  }
  {
    aether_display_list_t out = reinterpret_cast<aether_display_list_t>(1);
    CHECK(aether_display_list_create(nullptr, 0, nullptr) == AETHER_ERROR_NULL_ARG);
    CHECK(aether_display_list_create(nullptr, 1, &out) == AETHER_ERROR_NULL_ARG && !out);
    CHECK(aether_display_list_create(nullptr, 0, &out) == AETHER_OK && out && aether_display_list_get_count(out) == 0);
    aether_display_list_destroy(out);
    aether_paint_command_t bad{};
    bad.tag = AETHER_PAINT_DRAW_TEXT;  // sin texto
    CHECK(aether_display_list_create(&bad, 1, &out) == AETHER_ERROR_INVALID_ARGUMENT && !out);
    bad = {};
    bad.tag = aether_paint_command_tag_t(99);
    CHECK(aether_display_list_create(&bad, 1, &out) == AETHER_ERROR_INVALID_ARGUMENT);
    bad = {};
    bad.tag = AETHER_PAINT_FILL_ROUNDED_RECT_GRADIENT;
    bad.data.fill_rounded_rect_gradient.gradient.stop_count = 3;  // sin paradas
    CHECK(aether_display_list_create(&bad, 1, &out) == AETHER_ERROR_INVALID_ARGUMENT);
    bad.data.fill_rounded_rect_gradient.gradient.stop_count = -1;
    CHECK(aether_display_list_create(&bad, 1, &out) == AETHER_ERROR_INVALID_ARGUMENT);
    CHECK(aether_display_list_create(&bad, std::size_t(AETHER_DISPLAY_LIST_CREATE_MAX_COMMANDS) + 1, &out) == AETHER_ERROR_LIMIT_EXCEEDED);
    ++checks;
  }

  aether_text_host_destroy(host);
  std::printf("aether.gpu-general: %d comprobaciones\n", checks);
  return 0;
}
