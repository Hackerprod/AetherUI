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
  auto resolved = resolved::resolve(frame, W, H, dpi);
  if (!std::holds_alternative<resolved::Frame>(resolved)) { std::fprintf(stderr, "FAIL: resolve\n"); std::exit(1); }
  out.result = g::encode(std::get<resolved::Frame>(resolved), out.list);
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
    require(!c.affine_transforms && !c.non_uniform_gradients && !c.inset_shadows && !c.rounded_shadows && c.shadow_max_blur == 0 && !c.blurred_text_shadows,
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
    not_yet("sombra", {background, p::BoxShadow{{40, 40, 60, 50}, {}, {3, 4, 4, 1, {.1f, .2f, .6f, .8f}, 0}}}, 1);
    p::LinearGradientFill gr; gr.rect = gr.gradient_rect = {10, 10, 50, 30}; gr.direction_x = 1; gr.stops = {{0, {1, 0, 0, 1}}, {1, {0, 0, 1, 1}}};
    not_yet("degradado", {background, p::Fill{{0, 0, 5, 5}, {}, {0, 0, 0, 1}}, gr}, 2);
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

  // 5. Lotes: cada tramo de figuras sin capa es una llamada.
  {
    const auto q = run_gpu(prepare({background, p::Fill{{0, 0, 5, 5}, {}, {0, 0, 0, 1}}, p::Stroke{{5, 5, 10, 10}, {}, 1, {0, 0, 0, 1}},
                                p::BeginOpacity{1, 0, .5f}, p::Fill{{0, 0, 5, 5}, {}, {0, 0, 0, 1}}, p::EndOpacity{1},
                                p::Fill{{300, 300, 5, 5}, {}, {0, 0, 0, 1}}, p::Fill{{1, 1, 5, 5}, {}, {0, 0, 0, 1}}}));
    require(q.result.status == g::EncodeStatus::ok && q.list.shapes.size() == 5 && q.list.commands.size() == 5 && q.list.draw_calls() == 4 &&
                q.list.max_layer_depth == 1,
            "lotes y figuras fuera de la ventana omitidas");
  }

  std::printf("gpu-encoder: %zu escenas, %zu de %zu pixeles con alguna diferencia, diferencia maxima %u/255\n", compared_scenes, differing_pixels,
              compared_pixels, worst);
  if (failures) { std::fprintf(stderr, "%d fallos\n", failures); return 1; }
  std::puts("OK");
  return 0;
}
