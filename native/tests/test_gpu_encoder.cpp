// Render propio, Fase 6 (T6.1, T6.4): backend GPU en Linux, sin GPU.
//
// Comprueba el camino cuadro preparado -> cuadro resuelto -> lista de dibujo
// de la GPU (gpu/encoder.h) -> emulación del pixel shader (gpu/emulator.h)
// contra el backend de CPU, que es la referencia:
//  1. la tabla de capacidades de la GPU (lo que hoy pinta, ni más ni menos);
//  2. escenas de rellenos, trazos, radios, bordes con esquinas rectas,
//     recortes, traslaciones, scroll y capas: con bordes enteros el resultado tiene que ser idéntico byte a
//     byte; con bordes fraccionarios, dentro de la tolerancia de T6.15
//     (bordes con antialias a 2/255 como mucho, nada por encima de 8/255);
//  3. escenas aleatorias con semilla fija, con la misma tolerancia;
//  4. rechazos: mismo estado, motivo y comando que la CPU estrechada a las
//     capacidades de la GPU, y los comandos que la GPU todavía no pinta
//     (bordes con radios, sombras, degradados);
//  5. el lote: figuras seguidas sin capa en medio son una sola llamada.
// La emulación usa la misma fuente que el shader (shaders/coverage.hlsli), así
// que esta prueba vigila la matemática; el dispositivo real lo comprueba
// gpu_d3d11_selftest en Windows con las mismas escenas (gpu_scenes.h).
#include "../src/rendering/gpu/emulator.h"
#include "../src/rendering/gpu/encoder.h"
#include "../src/rendering/resolved/resolve.h"
#include "../src/rendering/software/software_renderer.h"
#include "gpu_scenes.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace aether::rendering;
namespace p = aether::rendering::preparation;
namespace s = aether::rendering::software;
namespace g = aether::rendering::gpu;
using R = resolved::Refusal;

namespace {
int failures = 0;
void require(bool ok, const std::string& what) {
  if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what.c_str()); ++failures; }
}
p::PreparedFrame prepare(std::vector<p::Command> commands) {
  auto r = p::prepare(p::Snapshot{std::move(commands)});
  if (!std::holds_alternative<p::PreparedFrame>(r)) {
    std::fprintf(stderr, "FAIL: prepare (%d en %zu)\n", int(std::get<p::Error>(r).code), std::get<p::Error>(r).index.value_or(999));
    std::exit(1);
  }
  return std::move(std::get<p::PreparedFrame>(r));
}

constexpr std::uint32_t W = gpu_scenes::width, H = gpu_scenes::height;
using gpu_scenes::radii;
const p::Fill background = gpu_scenes::background();

struct Cpu { s::Result result; std::vector<std::uint8_t> pixels; };
Cpu cpu(const p::PreparedFrame& frame, const resolved::BackendCapabilities* caps = nullptr, float dpi = 1) {
  FrameStore store;
  if (store.resize({W, H, dpi}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL: resize\n"); std::exit(1); }
  Cpu out;
  out.result = caps ? s::render(store, frame, *caps) : s::render(store, frame);
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (out.result.status == s::Status::ok && store.confirmed_view(view, v, seq) == FrameStatus::ok) out.pixels.assign(view.begin(), view.end());
  return out;
}
struct Gpu { g::EncodeResult result; g::DrawList list; std::vector<std::uint8_t> pixels; };
Gpu run_gpu(const p::PreparedFrame& frame, double dpi = 1) {
  Gpu out;
  resolved::Bindings bindings;
  auto resolved = resolved::resolve(frame, W, H, dpi, &bindings);
  if (!std::holds_alternative<resolved::Frame>(resolved)) { std::fprintf(stderr, "FAIL: resolve\n"); std::exit(1); }
  out.result = g::encode(std::get<resolved::Frame>(resolved), out.list, g::GlyphInputs{{}, nullptr, bindings.images});
  if (out.result.status == g::EncodeStatus::ok) out.pixels = g::emulate(out.list);
  return out;
}

struct Diff { std::size_t differing{}, over2{}, over8{}; unsigned max{}; };
Diff compare(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
  Diff d;
  for (std::size_t i = 0; i + 3 < a.size() && i + 3 < b.size(); i += 4) {
    unsigned m = 0;
    for (int c = 0; c < 4; ++c) m = std::max(m, unsigned(std::abs(int(a[i + c]) - int(b[i + c]))));
    d.max = std::max(d.max, m);
    d.differing += m > 0;
    d.over2 += m > 2;
    d.over8 += m > 8;
  }
  return d;
}

std::size_t compared_scenes = 0, compared_pixels = 0, differing_pixels = 0;
unsigned worst = 0;

void same(gpu_scenes::Scene& scene) {
  const auto& what = scene.name;
  const bool exact = scene.exact;
  const auto frame = prepare(std::move(scene.commands));
  const auto c = cpu(frame, nullptr, scene.dpi);
  const auto q = run_gpu(frame, scene.dpi);
  if (c.result.status != s::Status::ok || q.result.status != g::EncodeStatus::ok) {
    require(false, what + ": estados cpu " + std::to_string(int(c.result.status)) + " (" + resolved::refusal_name(c.result.refused) +
                       ") gpu " + std::to_string(int(q.result.status)) + " (" + resolved::refusal_name(q.result.refused) + ")");
    return;
  }
  const auto d = compare(c.pixels, q.pixels);
  ++compared_scenes;
  compared_pixels += W * H;
  differing_pixels += d.differing;
  worst = std::max(worst, d.max);
  if (exact) require(d.differing == 0, what + ": " + std::to_string(d.differing) + " pixeles distintos (max " + std::to_string(d.max) + ")");
  // T6.15: bordes con antialias a 2/255 como mucho; como mucho un 0,5 % fuera
  // de tolerancia y ninguno por encima de 8/255.
  require(d.over8 == 0 && d.over2 * 200 <= std::size_t(W) * H,
          what + ": " + std::to_string(d.over2) + " pixeles > 2/255, " + std::to_string(d.over8) + " > 8/255 (max " + std::to_string(d.max) + ")");
}

// Misma respuesta que la CPU estrechada a las capacidades de la GPU.
void refused(const std::string& what, std::vector<p::Command> commands, R why, std::size_t index) {
  const auto frame = prepare(std::move(commands));
  const auto c = cpu(frame, &g::gpu_capabilities);
  const auto q = run_gpu(frame);
  require(c.result.status == s::Status::unsupported && c.result.refused == why && c.result.command_index == index,
          what + ": la cpu da " + resolved::refusal_name(c.result.refused) + " en " + std::to_string(c.result.command_index));
  require(q.result.status == g::EncodeStatus::unsupported && q.result.refused == why && q.result.source == index,
          what + ": la gpu da " + resolved::refusal_name(q.result.refused) + " en " + std::to_string(q.result.source));
  require(q.list.shapes.empty() && q.list.commands.empty(), what + ": lista vacia tras el rechazo");
}
// Comandos que la CPU pinta y la GPU todavía no: rechazo `command` en su índice.
void not_yet(const std::string& what, std::vector<p::Command> commands, std::size_t index) {
  const auto frame = prepare(std::move(commands));
  require(cpu(frame).result.status == s::Status::ok, what + ": la cpu lo pinta");
  const auto q = run_gpu(frame);
  require(q.result.status == g::EncodeStatus::unsupported && q.result.source == index,
          what + ": la gpu da " + resolved::refusal_name(q.result.refused) + " en " + std::to_string(q.result.source));
}

std::size_t text_glyphs = 0;
// T6.5: texto. La CPU con render_general y las máscaras; la GPU con las mismas.
using Masks = std::vector<gpu_scenes::Mask>;
Cpu cpu_text(const p::PreparedFrame& frame, const Masks* masks) {
  FrameStore store;
  if (store.resize({W, H, 1}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL: resize\n"); std::exit(1); }
  Cpu out;
  out.result = masks ? s::render_general(store, frame, *masks) : s::render(store, frame);
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (out.result.status == s::Status::ok && store.confirmed_view(view, v, seq) == FrameStatus::ok) out.pixels.assign(view.begin(), view.end());
  return out;
}
resolved::Frame resolve_or_die(const p::PreparedFrame& frame) {
  auto r = resolved::resolve(frame, W, H, 1);
  if (!std::holds_alternative<resolved::Frame>(r)) { std::fprintf(stderr, "FAIL: resolve\n"); std::exit(1); }
  return std::move(std::get<resolved::Frame>(r));
}
Gpu gpu_text(const p::PreparedFrame& frame, const Masks* masks, g::GlyphAtlas* atlas = nullptr) {
  Gpu out;
  const auto resolved = resolve_or_die(frame);
  out.result = masks ? g::encode(resolved, out.list, g::GlyphInputs{*masks, atlas}) : g::encode(resolved, out.list);
  if (out.result.status == g::EncodeStatus::ok) out.pixels = g::emulate(out.list);
  return out;
}
void same_text(gpu_scenes::Scene& scene) {
  const auto& what = scene.name;
  const auto frame = prepare(std::move(scene.commands));
  const auto c = cpu_text(frame, &scene.masks);
  const auto q = gpu_text(frame, &scene.masks);
  if (c.result.status != s::Status::ok || q.result.status != g::EncodeStatus::ok) {
    require(false, what + ": estados cpu " + std::to_string(int(c.result.status)) + " (" + resolved::refusal_name(c.result.refused) +
                       ") gpu " + std::to_string(int(q.result.status)) + " (" + resolved::refusal_name(q.result.refused) + ")");
    return;
  }
  std::size_t glyphs = 0;
  for (const auto& sh : q.list.shapes) glyphs += sh.flags[2] == std::uint32_t(g::ShapeKind::glyph);
  text_glyphs += glyphs;
  if (what.rfind("texto aleatorio", 0) != 0) require(glyphs > 0, what + ": la lista tiene glifos");
  const auto d = compare(c.pixels, q.pixels);
  ++compared_scenes;
  compared_pixels += W * H;
  differing_pixels += d.differing;
  worst = std::max(worst, d.max);
  if (scene.exact) require(d.differing == 0, what + ": " + std::to_string(d.differing) + " pixeles distintos (max " + std::to_string(d.max) + ")");
  require(d.over8 == 0 && d.over2 * 200 <= std::size_t(W) * H,
          what + ": " + std::to_string(d.over2) + " pixeles > 2/255, " + std::to_string(d.over8) + " > 8/255 (max " + std::to_string(d.max) + ")");
}
// Mismo estado (y motivo e índice si es un rechazo) en la CPU y en la GPU.
void text_status(const std::string& what, std::vector<p::Command> commands, const Masks* masks, s::Status cs, g::EncodeStatus gs,
                 R why = R::none, std::size_t index = 0) {
  const auto frame = prepare(std::move(commands));
  const auto c = cpu_text(frame, masks);
  const auto q = gpu_text(frame, masks);
  require(c.result.status == cs && (why == R::none || (c.result.refused == why && c.result.command_index == index)),
          what + ": la cpu da " + std::to_string(int(c.result.status)) + " " + resolved::refusal_name(c.result.refused) + " en " +
              std::to_string(c.result.command_index));
  require(q.result.status == gs && (why == R::none || (q.result.refused == why && q.result.source == index)),
          what + ": la gpu da " + std::to_string(int(q.result.status)) + " " + resolved::refusal_name(q.result.refused) + " en " +
              std::to_string(q.result.source));
  require(q.list.shapes.empty() && q.list.atlas_uploads.empty(), what + ": lista vacia");
}

}  // namespace

int main() {
  // 1. Tabla de capacidades.
  {
    const auto& c = g::gpu_capabilities;
    require(c.dpi_mask == 15 && c.rounded_shapes && c.non_uniform_fills && c.non_uniform_strokes && c.border_styles == s::capabilities().border_styles &&
                c.dashed_min_thickness == s::capabilities().dashed_min_thickness && c.dashed_max_thickness == s::capabilities().dashed_max_thickness &&
                c.dashed_max_segments == s::capabilities().dashed_max_segments && c.rounded_borders && c.rounded_layered_borders && c.rounded_dashed_borders &&
                c.rounded_dotted_borders && c.rounded_clips && c.non_uniform_clips && c.nested_rounded_clips && c.borders_in_rounded_clip,
            "capacidades admitidas");
    require(c.backdrop_filters, "filtro de fondo (T6.11)");
    require(!c.affine_transforms && c.non_uniform_gradients && !c.inset_shadows && c.rounded_shadows && c.shadows_in_rounded_clip && c.shadow_max_blur == 64 && c.shadow_max_extent == 8192 &&
                !c.blurred_text_shadows,
            "capacidades que la gpu aun no pinta");
    // Los límites numéricos de lo que la GPU no pinta valen 0; el resto tiene que
    // estar también en la CPU.
    auto common = resolved::narrow(c, s::capabilities());
    common.dashed_min_thickness = c.dashed_min_thickness;
    common.shadow_min_blur = c.shadow_min_blur;
    require(common == c, "la gpu no declara nada que la cpu no pinte");
  }

  // 2 y 3. Escenas fijas y aleatorias (las mismas que gpu_d3d11_selftest).
  for (auto& scene : gpu_scenes::scenes()) same(scene);
  // T6.5: texto con máscaras A8, fijas y aleatorias.
  for (auto& scene : gpu_scenes::text_scenes()) same_text(scene);
  std::printf("gpu-encoder: %zu glifos en las escenas de texto\n", text_glyphs);
  require(text_glyphs > 200, "las escenas de texto pintan glifos");

  // T6.10: las capas afines sin remuestrear las codifica la GPU y las rechaza
  // la CPU (motivo de transformación); aether.gpu-general compara el resultado.
  for (auto& scene : gpu_scenes::affine_scenes()) {
    const auto frame = prepare(std::move(scene.commands));
    require(cpu(frame).result.refused == R::transform, scene.name + ": la cpu la rechaza");
    const auto q = run_gpu(frame);
    require(q.result.status == g::EncodeStatus::ok, scene.name + ": la gpu la pinta");
    std::size_t painted = 0;
    for (std::size_t i = 3; i < q.pixels.size(); i += 4) painted += q.pixels[i] != 0;
    require(painted > 0, scene.name + ": pinta algo");
  }

  // 4. Rechazos con el mismo motivo e índice que la CPU con las capacidades de la GPU.
  refused("recorte con radio mayor que media caja", {background, p::PushClip{{10, 10, 50, 20}, radii(12)}, p::Fill{{0, 0, 20, 20}, {}, {1, 0, 0, 1}}, p::PopClip{}},
          R::radii, 1);
  refused("recorte con radios que no caben", {background, p::PushClip{{10, 10, 50, 20}, {40, 2, 40, 2, 0, 0, 0, 0}}, p::Fill{{0, 0, 20, 20}, {}, {1, 0, 0, 1}}, p::PopClip{}},
          R::radii, 1);
  refused("transformacion que no es traslacion", {background, p::PushTransform{{2, 0, 0, 1, 0, 0}}, p::Fill{{0, 0, 20, 20}, {}, {1, 0, 0, 1}}, p::PopTransform{}},
          R::transform, 1);
  refused("radio mayor que media caja", {background, p::Fill{{0, 0, 20, 10}, radii(6), {1, 0, 0, 1}}}, R::radii, 1);
  refused("radios que no caben", {background, p::Fill{{0, 0, 20, 10}, {15, 2, 15, 2, 0, 0, 0, 0}, {1, 0, 0, 1}}}, R::radii, 1);
  refused("trazo degenerado", {background, p::Stroke{{5, 5, 0, 20}, {}, 2, {1, 0, 0, 1}}}, R::degenerate_stroke, 1);
  {
    // Fuera de las capacidades de la GPU (densidad 1,75) ninguno de los dos pinta.
    const auto frame = prepare({background});
    require(cpu(frame, &g::gpu_capabilities, 1.75f).result.refused == R::dpi && run_gpu(frame, 1.75).result.refused == R::dpi, "densidad no admitida");
  }
  {
    // Bordes: radios que no caben, discontinuo y punteado fuera de límites y
    // sin hueco, como la CPU.
    refused("punteado con radios demasiado fino",
            {background, gpu_scenes::with_radii(gpu_scenes::border({10, 10, 50, 30}, 1.0f / 128, AETHER_BORDER_STYLE_DOTTED, {0, 0, 0, 1}), radii(6))},
            R::dashed_border, 1);
    refused("bordes con radios que no caben",
            {background, gpu_scenes::with_radii(gpu_scenes::border({10, 10, 50, 30}, 2, AETHER_BORDER_STYLE_SOLID, {0, 0, 0, 1}), {30, 5, 30, 5, 0, 0, 0, 0})},
            R::border_radii, 1);
    refused("discontinuo demasiado fino", {background, gpu_scenes::border({10, 10, 50, 30}, 1.0f / 128, AETHER_BORDER_STYLE_DASHED, {0, 0, 0, 1})},
            R::dashed_border, 1);
    refused("borde sin hueco", {background, gpu_scenes::border({10, 10, 50, 30}, {15, 2, 15, 2}, {4, 4, 4, 4}, {}), p::Fill{{0, 0, 5, 5}, {}, {0, 0, 0, 1}}},
            R::coordinates, 1);
    // T6.7: los rechazos de las sombras, en el mismo orden que la CPU.
    const auto sh = [](p::Rect r, p::Radii k, float dx, float blur, float spread, int inset) {
      return p::BoxShadow{r, k, {dx, 4, blur, spread, {.1f, .2f, .6f, .8f}, inset}};
    };
    refused("sombra con radios que no caben", {background, sh({40, 40, 60, 50}, {40, 5, 40, 5, 0, 0, 0, 0}, 3, 4, 1, 0)}, R::shadow_shape, 1);
    // T6.11: dos desenfoques con un color en medio son dos cadenas; la pinta la CPU.
    not_yet("filtro de fondo con dos desenfoques separados",
            {gpu_scenes::background(), p::BackdropFilter{{10, 10, 60, 40}, {}, {{0, 6}, {3, 0}, {0, 6}}}}, 1);
    refused("sombra interior", {background, sh({40, 40, 60, 50}, {}, 3, 4, 1, 1)}, R::shadow_shape, 1);
    refused("sombra demasiado extensa", {background, p::Fill{{0, 0, 5, 5}, {}, {0, 0, 0, 1}}, sh({40, 40, 9000, 50}, {}, 3, 4, 1, 0)}, R::shadow_extent, 2);
    refused("sombra demasiado desplazada", {background, sh({40, 40, 60, 50}, {}, 9000, 4, 1, 0)}, R::shadow_extent, 1);
    refused("sombra demasiado desenfocada", {background, sh({40, 40, 60, 50}, {}, 3, 70, 1, 0)}, R::shadow_blur, 1);

    refused("sombra con su caja fuera de rango", {background, sh({65530, 40, 60, 50}, {}, 3, 4, 1, 0)}, R::coordinates, 1);
    refused("sombra cuyo soporte sale de rango", {background, sh({65400, 40, 60, 50}, {}, 3, 40, 1, 0)}, R::coordinates, 1);
    // T6.6: los rechazos de los degradados, en el mismo orden que la CPU.
    p::LinearGradientFill gr; gr.rect = gr.gradient_rect = {10, 10, 50, 30}; gr.direction_x = 1; gr.stops = {{0, {1, 0, 0, 1}}, {1, {0, 0, 1, 1}}};
    auto far = gr; far.gradient_rect = {65000, 10, 500, 30};
    refused("degradado con su caja fuera de rango y desplazado",
            {background, p::PushTransform{{1, 0, 0, 1, 100.5f, 0}}, p::Fill{{0, 0, 5, 5}, {}, {0, 0, 0, 1}}, far, p::PopTransform{}}, R::coordinates, 3);
    auto round = gr; round.radii = radii(16);
    refused("degradado con radio mayor que media caja", {background, round}, R::radii, 1);
    auto uneven = gr; uneven.radii = {30, 2, 30, 2, 0, 0, 0, 0};
    refused("degradado con radios que no caben", {background, uneven}, R::radii, 1);
  }
  {
    // Más capas anidadas de las que admite el backend (8, como la CPU): la
    // preparación ya no deja pasar más, así que el cuadro se escribe a mano.
    resolved::Frame f;
    f.width = W; f.height = H;
    f.transforms.push_back({});
    for (std::uint32_t i = 0; i < 9; ++i) {
      f.layers.push_back({i + 1, {0, 0, double(W), double(H)}});
      resolved::Operation o; o.kind = resolved::OperationKind::begin_layer; o.payload = i; o.source = i;
      f.operations.push_back(o);
    }
    for (std::uint32_t i = 0; i < 9; ++i) {
      resolved::Operation o; o.kind = resolved::OperationKind::end_layer; o.payload = resolved::none; o.source = 9 + i;
      f.operations.push_back(o);
    }
    g::DrawList list;
    const auto r = g::encode(f, list);
    require(r.status == g::EncodeStatus::limit_exceeded && r.operation == 8 && list.commands.empty(), "la gpu limita las capas en la novena");
    f.operations.erase(f.operations.begin() + 8);
    f.operations.pop_back();
    f.layers.pop_back();
    require(g::encode(f, list).status == g::EncodeStatus::ok && list.max_layer_depth == 8, "ocho capas anidadas");
  }

  // T6.5: atlas y rechazos del texto.
  {
    using gpu_scenes::text_kit; using gpu_scenes::text_run; using gpu_scenes::text_at; using gpu_scenes::shadow_of; using gpu_scenes::text_scenes;
    const auto kit = text_kit();
    const Masks& masks = kit.masks;
    const auto run = [&](std::initializer_list<unsigned> ids) {
      std::vector<text::Glyph> gl;
      for (unsigned id : ids) gl.push_back({id, 0, 10 * 64, 0, 0, 0});
      return text_run(kit.fonts[0], std::move(gl));
    };
    const p::Color ink{0, 0, 0, 1};
    // Cuadro estable: con el mismo atlas la segunda lista no sube nada y pinta igual.
    {
      auto scenes = text_scenes(0);
      // Las máscaras de la CPU van por objeto de fuente: las de la propia escena.
      const Masks scene_masks = scenes[1].masks;
      const auto frame = prepare(std::move(scenes[1].commands));
      const auto resolved = resolve_or_die(frame);
      g::GlyphAtlas atlas;
      g::AtlasImage image;
      g::DrawList first, second;
      require(g::encode(resolved, first, g::GlyphInputs{scene_masks, &atlas}).status == g::EncodeStatus::ok, "atlas: primer cuadro");
      const auto a = g::emulate(first, image);
      const auto uploads = first.atlas_uploads.size();
      require(uploads > 0 && uploads == atlas.glyphs() && atlas.pages() == 1, "atlas: el primer cuadro sube cada mascara usada una vez");
      require(g::encode(resolved, second, g::GlyphInputs{scene_masks, &atlas}).status == g::EncodeStatus::ok, "atlas: segundo cuadro");
      require(second.atlas_uploads.empty(), "atlas: el segundo cuadro no sube nada");
      require(g::emulate(second, image) == a, "atlas: el segundo cuadro pinta lo mismo");
      require(a == cpu_text(frame, &scene_masks).pixels, "atlas: igual que la cpu");
      // Una lista que no se dibuja rompe la cadena: la siguiente se rechaza
      // (su estado no sigue al último dibujado) hasta vaciar el atlas.
      g::DrawList skipped, after;
      require(g::encode(resolved, skipped, g::GlyphInputs{scene_masks, &atlas}).status == g::EncodeStatus::ok &&
                  g::encode(resolved, after, g::GlyphInputs{scene_masks, &atlas}).status == g::EncodeStatus::ok,
              "atlas: dos cuadros mas");
      require(g::emulate(after, image).empty(), "atlas: una lista que salta un cuadro se rechaza");
      atlas.clear();
      g::DrawList fresh;
      require(g::encode(resolved, fresh, g::GlyphInputs{scene_masks, &atlas}).status == g::EncodeStatus::ok && fresh.atlas.sequence == 1 &&
                  !fresh.atlas_uploads.empty() && g::emulate(fresh, image) == a,
              "atlas: tras vaciarlo vuelve a subir todo y pinta igual");
      g::DrawList plain;
      require(g::encode(resolve_or_die(prepare({background})), plain).status == g::EncodeStatus::ok && plain.atlas.id == 0 && !g::emulate(plain, image).empty(),
              "atlas: una lista sin atlas no toca la cadena");
    }
    // Presión: máscaras grandes. 40 de 400x300 caben en 8 páginas a 6 por
    // página (48); cuadros de 10 distintas obligan a desalojar páginas viejas y
    // un cuadro de 60 no cabe (limit_exceeded, la lista vacía y el atlas sin sus entradas).
    {
      std::vector<std::shared_ptr<const text::GlyphMaskA8>> big;
      for (unsigned i = 0; i < 60; ++i)
        big.push_back(std::make_shared<const text::GlyphMaskA8>(kit.fonts[0], 100 + i, 0, 0, 0, 400, 300, 400, 0, 10,
                                                                std::vector<std::uint8_t>(400 * 300, std::uint8_t(i + 1))));
      const auto frame_of = [&](unsigned from, unsigned count) {
        std::vector<text::Glyph> gl;
        for (unsigned i = 0; i < count; ++i) gl.push_back({100 + from + i, 0, 0, 0, 0, 0});
        return prepare({background, text_at(text_run(kit.fonts[0], std::move(gl)), 0, 20, {0, 0, 0, 1})});
      };
      g::GlyphAtlas atlas;
      g::AtlasImage image;
      bool ok = true;
      for (unsigned k = 0; k < 6; ++k) {
        const auto frame = frame_of(k * 10, 10);
        const auto resolved = resolve_or_die(frame);
        g::DrawList list;
        ok &= g::encode(resolved, list, g::GlyphInputs{big, &atlas}).status == g::EncodeStatus::ok;
        ok &= g::emulate(list, image) == cpu_text(frame, &big).pixels;
      }
      require(ok && atlas.evictions() > 0 && atlas.pages() == g::atlas_max_pages, "atlas: desalojo por paginas entre cuadros");
      // Vuelve el primer cuadro: sus máscaras se desalojaron y se suben otra vez.
      {
        const auto frame = frame_of(0, 10);
        g::DrawList list;
        require(g::encode(resolve_or_die(frame), list, g::GlyphInputs{big, &atlas}).status == g::EncodeStatus::ok && !list.atlas_uploads.empty() &&
                    g::emulate(list, image) == cpu_text(frame, &big).pixels,
                "atlas: lo desalojado se vuelve a subir");
      }
      const auto glyphs_before = atlas.glyphs();
      g::DrawList list;
      const auto r = g::encode(resolve_or_die(frame_of(0, 60)), list, g::GlyphInputs{big, &atlas});
      require(r.status == g::EncodeStatus::limit_exceeded && list.shapes.empty() && list.atlas_uploads.empty(), "atlas: un cuadro que no cabe");
      require(atlas.glyphs() <= glyphs_before, "atlas: el cuadro que falla no deja entradas nuevas");
      // Tras el fallo, un cuadro normal se pinta bien con el mismo atlas.
      const auto frame = frame_of(20, 10);
      g::DrawList again;
      require(g::encode(resolve_or_die(frame), again, g::GlyphInputs{big, &atlas}).status == g::EncodeStatus::ok &&
                  g::emulate(again, image) == cpu_text(frame, &big).pixels,
              "atlas: despues del fallo");
    }
    // Rechazos y estados, como la CPU.
    text_status("texto sin mascaras", {background, text_at(run({1, 2}), 10, 20, ink)}, nullptr, s::Status::unsupported, g::EncodeStatus::unsupported,
                R::resource, 1);
    {
      Masks missing(masks.begin() + 1, masks.end());  // falta el glifo 1 de la fuente 0 en la fase 0
      text_status("mascara que falta", {background, text_at(run({2, 1}), 10, 20, ink)}, &missing, s::Status::missing_mask, g::EncodeStatus::missing_mask);
      Masks with_null = masks;
      with_null.push_back(nullptr);
      text_status("mascara nula", {background}, &with_null, s::Status::invalid_mask, g::EncodeStatus::invalid_mask);
      Masks repeated = masks;
      repeated.push_back(masks[3]);
      text_status("mascara repetida", {background}, &repeated, s::Status::invalid_mask, g::EncodeStatus::invalid_mask);
    }
    {
      const auto t = text_at(run({1, 2}), 10, 20, ink);
      auto blurred = shadow_of(t, 2, 2, {0, 0, 0, .5f});
      blurred.shadow.blur_radius = 3;
      text_status("sombra de texto con desenfoque", {background, blurred, t}, &masks, s::Status::unsupported, g::EncodeStatus::unsupported,
                  R::text_shadow, 1);
      text_status("texto fuera del rango de coordenadas", {background, text_at(run({1, 2}), 66000, 20, ink)}, &masks, s::Status::unsupported,
                  g::EncodeStatus::unsupported, R::text_position, 1);
    }
  }

  // 5. Lotes: cada tramo de figuras sin capa es una llamada.
  {
    const auto q = run_gpu(prepare({background, p::Fill{{0, 0, 5, 5}, {}, {0, 0, 0, 1}}, p::Stroke{{5, 5, 10, 10}, {}, 1, {0, 0, 0, 1}},
                                p::BeginOpacity{1, 0, .5f}, p::Fill{{0, 0, 5, 5}, {}, {0, 0, 0, 1}}, p::EndOpacity{1},
                                p::Fill{{300, 300, 5, 5}, {}, {0, 0, 0, 1}}, p::Fill{{1, 1, 5, 5}, {}, {0, 0, 0, 1}}}));
    require(q.result.status == g::EncodeStatus::ok && q.list.shapes.size() == 5 && q.list.commands.size() == 5 && q.list.draw_calls() == 4 &&
                q.list.max_layer_depth == 1,
            "lotes y figuras fuera de la ventana omitidas");
  }

  // 6. T6.7, segunda parte: las baldosas de las esquinas de una sombra con
  // radios se comparten entre sombras con la misma geometría local y, con un
  // atlas que dura, entre cuadros.
  {
    const auto cards = [](float dx) {
      std::vector<p::Command> c{background};
      for (int i = 0; i < 3; ++i) {
        const p::Rect r{14 + 46.0f * float(i) + dx, 30, 30, 40};
        c.push_back(p::BoxShadow{r, radii(8), {0, 2, 6, 0, {0, 0, 0, .3f}, 0}});
        c.push_back(p::Fill{r, radii(8), {1, 1, 1, 1}});
      }
      return c;
    };
    g::GlyphAtlas atlas;
    g::AtlasImage image;
    std::size_t first_uploads = 0, second_uploads = 0;
    bool same_pixels = true;
    for (const float dx : {0.0f, 7.0f}) {
      const auto frame = prepare(cards(dx));
      g::DrawList list;
      const auto e = g::encode(resolve_or_die(frame), list, g::GlyphInputs{{}, &atlas});
      require(e.status == g::EncodeStatus::ok, "baldosas de sombra: codifica");
      (dx == 0 ? first_uploads : second_uploads) = list.atlas_uploads.size();
      const auto d = compare(g::emulate(list, image), cpu(frame).pixels);
      same_pixels &= d.max <= 1;
    }
    require(first_uploads == 4 && second_uploads == 0 && same_pixels,
            "baldosas de sombra: 4 para tres tarjetas iguales y ninguna en el cuadro siguiente (" + std::to_string(first_uploads) + ", " +
                std::to_string(second_uploads) + ")");
  }

  std::printf("gpu-encoder: %zu escenas, %zu de %zu pixeles con alguna diferencia, diferencia maxima %u/255\n", compared_scenes, differing_pixels,
              compared_pixels, worst);
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::puts("OK");
  return 0;
}
