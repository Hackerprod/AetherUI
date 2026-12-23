// Render propio, T1.2 paso 4: la admision del planificador sale de una tabla de
// capacidades del backend (resolved/backend_capabilities.h) y cada rechazo dice
// que capacidad falto (Result::refused). Esta prueba fija:
//  1. la tabla de la CPU (lo que hoy pinta, ni mas ni menos);
//  2. el motivo y el indice de cada rechazo con esa tabla;
//  3. que con la tabla de la CPU la salida es la misma que sin pasar tabla;
//  4. que unas capacidades mas estrechas rechazan lo que la CPU pintaria;
//  5. que unas capacidades mas amplias no hacen que la CPU pinte lo que no sabe.
// Mutaciones comprobadas a mano: devolver otro motivo en una rama, leer un
// limite escrito en el nucleo en lugar de la tabla, o no estrechar con
// `narrow`, hacen fallar esta prueba.
#include "../src/rendering/software/software_renderer.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

using namespace aether::rendering;
namespace p = aether::rendering::preparation;
namespace s = aether::rendering::software;
using R = resolved::Refusal;

namespace {
int failures = 0;
void require(bool ok, const char* what) {
  if (!ok) { std::fprintf(stderr, "FAIL: %s\n", what); ++failures; }
}
p::Radii radii(float r) { return {r, r, r, r, r, r, r, r}; }
p::PreparedFrame prepare(std::vector<p::Command> commands) {
  auto r = p::prepare(p::Snapshot{std::move(commands)});
  if (!std::holds_alternative<p::PreparedFrame>(r)) { std::fprintf(stderr, "FAIL: prepare\n"); std::exit(1); }
  return std::move(std::get<p::PreparedFrame>(r));
}
p::BorderGroup border(int style, float width) {
  p::BorderGroup b{};
  b.outer = {10, 10, 120, 80}; b.inner = {10 + width, 10 + width, 120 - 2 * width, 80 - 2 * width};
  for (auto& side : b.sides) side = {true, style, {.2f, .3f, .4f, 1}};
  return b;
}
p::BoxShadow shadow(aether_shadow sh) { return {{40, 40, 60, 50}, {}, sh}; }
aether_shadow blur(float b) { return {3, 4, b, 1, {.1f, .2f, .6f, .8f}, 0}; }
const p::Fill background{{0, 0, 200, 200}, {}, {1, 1, 1, 1}};

struct Out { s::Result result; std::vector<std::uint8_t> pixels; };
Out render(std::vector<p::Command> commands, const resolved::BackendCapabilities* caps = nullptr, float dpi = 1) {
  FrameStore store;
  if (store.resize({200, 200, dpi}) != FrameStatus::ok) { std::fprintf(stderr, "FAIL: resize\n"); std::exit(1); }
  const auto frame = prepare(std::move(commands));
  Out out;
  out.result = caps ? s::render(store, frame, *caps) : s::render(store, frame);
  std::span<const std::uint8_t> view; Viewport v; std::uint64_t seq = 0;
  if (out.result.status == s::Status::ok && store.confirmed_view(view, v, seq) == FrameStatus::ok)
    out.pixels.assign(view.begin(), view.end());
  return out;
}
// Rechazo con motivo e indice del comando (el fondo va primero: indice 1).
void refused(const char* what, std::vector<p::Command> commands, R why, const resolved::BackendCapabilities* caps = nullptr,
             std::size_t index = 1) {
  commands.insert(commands.begin(), background);
  const auto r = render(std::move(commands), caps).result;
  if (r.status != s::Status::unsupported || r.refused != why || r.command_index != index) {
    std::fprintf(stderr, "FAIL %s: estado %d, motivo %s, indice %zu (esperado %s, %zu)\n", what, int(r.status),
                 resolved::refusal_name(r.refused), r.command_index, resolved::refusal_name(why), index);
    ++failures;
  }
}
void painted(const char* what, std::vector<p::Command> commands, const resolved::BackendCapabilities* caps) {
  commands.insert(commands.begin(), background);
  const auto plain = render(commands);
  const auto with = render(std::move(commands), caps);
  if (plain.result.status != s::Status::ok || with.result.status != s::Status::ok || with.result.refused != R::none ||
      plain.pixels != with.pixels || plain.result.pixel_budget != with.result.pixel_budget) {
    std::fprintf(stderr, "FAIL %s: estados %d y %d\n", what, int(plain.result.status), int(with.result.status));
    ++failures;
  }
}
}  // namespace

int main() {
  const auto cpu = s::capabilities();
  // 1. La tabla de la CPU.
  require(cpu.dpi_mask == 15, "densidades 1, 1.25, 1.5 y 2");
  require(cpu.rounded_shapes && cpu.rounded_clips, "figuras y recortes redondeados");
  require(cpu.non_uniform_fills, "rellenos de color con radios por esquina o elipticos (T4.2)");
  require(cpu.non_uniform_clips, "recortes con radios por esquina o elipticos (T4.2)");
  require(cpu.non_uniform_gradients, "degradados con radios por esquina o elipticos (T4.2)");
  require(cpu.non_uniform_strokes, "trazos con radios por esquina o elipticos (T4.2)");
  require(cpu.border_styles == ((1u << AETHER_BORDER_STYLE_SOLID) | (1u << AETHER_BORDER_STYLE_DASHED) | (1u << AETHER_BORDER_STYLE_DOTTED) |
                                (1u << AETHER_BORDER_STYLE_DOUBLE) | (1u << AETHER_BORDER_STYLE_GROOVE) | (1u << AETHER_BORDER_STYLE_RIDGE) |
                                (1u << AETHER_BORDER_STYLE_INSET) | (1u << AETHER_BORDER_STYLE_OUTSET)),
          "bordes solido, discontinuo y, desde T4.4, punteado, doble, groove, ridge, inset y outset");
  require(cpu.dashed_min_thickness == 1.0 / 64 && cpu.dashed_max_thickness == 8192 && cpu.dashed_max_segments == 4096, "limites del discontinuo");
  require(cpu.shadow_max_extent == 8192 && cpu.shadow_max_blur == 8192 && cpu.shadow_min_blur == 0,
          "limites de sombra (desde T4.2, desenfoque menor que 1 en forma cerrada; desde T4.3, hasta 8192)");
  require(cpu.text_shadow_max_offset == 8192, "desplazamiento de sombra de texto");
  require(cpu.rounded_borders, "bordes por lado solidos con radios (T4.2)");
  require(cpu.rounded_dashed_borders, "bordes discontinuos con radios (T4.2, octavo paso)");
  require(cpu.rounded_layered_borders, "doble, groove, ridge, inset y outset con radios (T4.4, tercer paso)");
  require(cpu.rounded_dotted_borders, "punteado con radios (T4.4, cuarto paso)");
  require(cpu.rounded_shadows, "sombras exteriores con radios (T4.2)");
  require(cpu.nested_rounded_clips && cpu.borders_in_rounded_clip, "recortes redondeados anidados y bordes bajo ellos (T4.7)");
  require(cpu.shadows_in_rounded_clip, "sombras rectangulares bajo recorte redondeado (T4.7)");
  require(cpu.inset_shadows, "sombras interiores, con radios o sin ellos (T4.3)");
  require(!cpu.affine_transforms && !cpu.non_uniform_radii &&
          !cpu.blurred_text_shadows && !cpu.spread_text_shadows, "lo que la CPU no pinta no figura");
  require(resolved::narrow(cpu, cpu) == cpu, "estrechar con ella misma no cambia nada");

  // 2. Motivo de cada rechazo con la tabla de la CPU.
  p::Radii uneven = radii(4); uneven.top_left_x = 6;
  refused("transformacion", {p::PushTransform{{2, 0, 0, 2, 0, 0}}, p::PopTransform{}}, R::transform);
  // Un relleno de color con radios desiguales se pinta (T4.2); sin esa capacidad,
  // o en un trazo, o con radios que no caben en la caja, se rechaza.
  {
    const p::Fill fill{{10, 10, 50, 40}, uneven, {1, 0, 0, 1}};
    const auto r = render({background, fill}).result;
    require(r.status == s::Status::ok && r.refused == R::none, "relleno con radios desiguales pintado");
    auto without = cpu; without.non_uniform_fills = false;
    refused("radios desiguales sin la capacidad", {fill}, R::radii, &without);
    // Un trazo con radios desiguales se pinta (T4.2, cuarto paso); sin esa
    // capacidad, o si sus esquinas interiores no caben en el hueco, se rechaza.
    const p::Stroke stroke{{10, 10, 50, 40}, uneven, 2, {0, 0, 0, 1}};
    const auto painted = render({background, stroke}).result;
    require(painted.status == s::Status::ok && painted.refused == R::none, "trazo con radios desiguales pintado");
    auto no_strokes = cpu; no_strokes.non_uniform_strokes = false;
    refused("trazo desigual sin la capacidad", {stroke}, R::radii, &no_strokes);
    const p::Radii big{40, 20, 8, 8, 8, 8, 8, 8};  // hueco de 26 de ancho; esquina interior de 28
    refused("trazo desigual con esquinas interiores que no caben", {p::Stroke{{10, 10, 50, 40}, big, 24, {0, 0, 0, 1}}}, R::radii);
    p::Radii wide = uneven; wide.top_right_x = 45;
    refused("radios desiguales que no caben", {p::Fill{{10, 10, 50, 40}, wide, {1, 0, 0, 1}}}, R::radii);
    // Bajo un recorte redondeado se combina con el recorte (T4.2, segundo paso).
    const auto under = render({background, p::PushClip{{0, 0, 150, 150}, radii(10)}, fill, p::PopClip{}}).result;
    require(under.status == s::Status::ok && under.refused == R::none, "radios desiguales bajo recorte redondeado pintados");
  }
  // Un recorte con radios desiguales se aplica (T4.2, segundo paso); sin esa
  // capacidad o con radios que no caben, se rechaza. Dentro de otro recorte curvo
  // se aplica desde T4.7 (primer paso); sin esa capacidad, se rechaza.
  {
    const p::Fill fill{{10, 10, 50, 40}, radii(4), {1, 0, 0, 1}};
    const auto r = render({background, p::PushClip{{5, 5, 80, 60}, uneven}, fill, p::PopClip{}}).result;
    require(r.status == s::Status::ok && r.refused == R::none, "recorte con radios desiguales aplicado");
    auto without = cpu; without.non_uniform_clips = false;
    refused("recorte desigual sin la capacidad", {p::PushClip{{5, 5, 80, 60}, uneven}, fill, p::PopClip{}}, R::radii, &without);
    p::Radii wide = uneven; wide.top_right_x = 80;
    refused("recorte desigual que no cabe", {p::PushClip{{5, 5, 80, 60}, wide}, fill, p::PopClip{}}, R::radii);
    painted("recorte desigual anidado", {p::PushClip{{0, 0, 150, 150}, radii(10)}, p::PushClip{{5, 5, 80, 60}, uneven},
                                         fill, p::PopClip{}, p::PopClip{}}, &cpu);
    painted("recorte redondeado dentro de uno desigual", {p::PushClip{{5, 5, 80, 60}, uneven}, p::PushClip{{10, 10, 50, 40}, radii(5)},
                                         fill, p::PopClip{}, p::PopClip{}}, &cpu);
    auto flat = cpu; flat.nested_rounded_clips = false;
    refused("recorte desigual anidado sin la capacidad", {p::PushClip{{0, 0, 150, 150}, radii(10)}, p::PushClip{{5, 5, 80, 60}, uneven},
                                         p::PopClip{}, p::PopClip{}}, R::nested_rounded_clip, &flat, 2);
  }
  // Un degradado con radios desiguales se pinta (T4.2, tercer paso); sin esa
  // capacidad o con radios que no caben, se rechaza.
  {
    p::LinearGradientFill g{};
    g.rect = {10, 10, 50, 40}; g.gradient_rect = g.rect; g.radii = uneven;
    g.direction_x = 0; g.direction_y = 1; g.opacity = 1;
    g.stops = {{0, {1, 0, 0, 1}}, {1, {0, 0, 1, 1}}};
    const auto r = render({background, g}).result;
    require(r.status == s::Status::ok && r.refused == R::none, "degradado con radios desiguales pintado");
    const auto under = render({background, p::PushClip{{5, 5, 80, 60}, uneven}, g, p::PopClip{}}).result;
    require(under.status == s::Status::ok && under.refused == R::none, "degradado desigual bajo recorte desigual pintado");
    auto without = cpu; without.non_uniform_gradients = false;
    refused("degradado desigual sin la capacidad", {g}, R::radii, &without);
    auto wide = g; wide.radii.top_right_x = 45;
    refused("degradado desigual que no cabe", {wide}, R::radii);
  }
  refused("radio mayor que media caja", {p::Fill{{10, 10, 50, 40}, radii(30), {1, 0, 0, 1}}}, R::radii);
  painted("recorte redondeado anidado", {p::PushClip{{10, 10, 100, 100}, radii(10)}, p::PushClip{{20, 20, 50, 50}, radii(5)},
                                         p::Fill{{0, 0, 120, 120}, {}, {1, 0, 0, 1}}, p::PopClip{}, p::PopClip{}}, &cpu);
  refused("trazo sin area", {p::Stroke{{10, 10, 0, 40}, {}, 3, {0, 0, 0, 1}}}, R::degenerate_stroke);
  for (int style : {AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE,
                    AETHER_BORDER_STYLE_RIDGE, AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_OUTSET}) {
    painted("estilo de borde recto (T4.4)", {border(style, 4)}, &cpu);
    // Con radios (tercer paso: doble, groove, ridge, inset y outset; cuarto paso:
    // punteado) se pintan; sin su capacidad se rechazan con su motivo, nunca
    // como solido.
    auto curved = border(style, 4); curved.outer_radii = radii(5); curved.inner_radii = radii(1);
    painted("estilo de borde con radios (T4.4)", {curved}, &cpu);
    auto without = cpu;
    if (style == AETHER_BORDER_STYLE_DOTTED) without.rounded_dotted_borders = false;
    else without.rounded_layered_borders = false;
    refused("estilo de borde con radios sin la capacidad", {curved}, R::border_radii, &without);
    if (style == AETHER_BORDER_STYLE_DOTTED) {
      // Punteado con radios mas fino que el discontinuo mas fino: rechazo.
      auto thin = border(style, 1.0f / 128); thin.outer_radii = radii(5); thin.inner_radii = radii(4.99f);
      refused("punteado con radios finisimo", {thin}, R::dashed_border);
      // Esquinas cuyos tramos se pisan en la linea media del punteado. Con los
      // radios interiores de CSS (exterior menos grosor) no pasa; este grupo trae
      // radios interiores pequenos: la esquina de radio 115 acaba en x = 125 y la
      // de la derecha, sin curva media (radio 5, lado de 20), empieza en 120. No
      // hay reparto con la regla: rechazo y no un reparto inventado.
      auto overlap = border(style, 4); overlap.inner = {14, 14, 96, 72};
      overlap.outer_radii = {115, 20, 5, 5, 0, 0, 0, 0}; overlap.inner_radii = radii(1);
      refused("punteado con esquinas que se pisan", {overlap}, R::border_radii);
      // Circulos punteados (border-radius:50%) con coordenadas fraccionarias: el
      // tramo recto es cero y no debe salir negativo por redondeo del float.
      for (float x : {10.3f, 17.77f, 101.1f}) {
        const float d = 33.3f, half = d / 2, wd = 3;
        auto circle = border(style, wd);
        circle.outer = {x, x * 0.7f, d, d}; circle.inner = {x + wd, x * 0.7f + wd, d - 2 * wd, d - 2 * wd};
        circle.outer_radii = radii(half); circle.inner_radii = radii(half - wd);
        painted("circulo punteado", {circle}, &cpu);
      }
    }
  }
  refused("borde discontinuo finisimo", {border(AETHER_BORDER_STYLE_DASHED, 1.0f / 128)}, R::dashed_border);
  {
    // T4.2, quinto paso: bordes por lado solidos con radios.
    auto b = border(AETHER_BORDER_STYLE_SOLID, 4); b.outer_radii = radii(5); b.inner_radii = radii(1);
    painted("borde redondeado", {b}, &cpu);
    auto without = cpu; without.rounded_borders = false;
    refused("borde redondeado sin la capacidad", {b}, R::border_radii, &without);
    auto dashed = border(AETHER_BORDER_STYLE_DASHED, 4); dashed.outer_radii = radii(5); dashed.inner_radii = radii(1);
    // Octavo paso: discontinuos con radios, repartidos por longitud de arco.
    painted("borde discontinuo redondeado", {dashed}, &cpu);
    auto no_dash = cpu; no_dash.rounded_dashed_borders = false;
    refused("borde discontinuo redondeado sin la capacidad", {dashed}, R::border_radii, &no_dash);
    auto mixed = b; mixed.sides[1].style = AETHER_BORDER_STYLE_DASHED;
    painted("borde redondeado con un lado discontinuo", {mixed}, &cpu);
    refused("borde redondeado con un lado discontinuo sin la capacidad", {mixed}, R::border_radii, &no_dash);
    auto wide = b; wide.outer_radii.top_right_x = 1000;
    refused("borde con radios que no caben", {wide}, R::border_radii);
  }
  // Bordes bajo un recorte redondeado (T4.7, primer paso): se pintan; sin la
  // capacidad, se rechazan.
  painted("borde bajo recorte redondeado", {p::PushClip{{0, 0, 150, 150}, radii(10)}, border(AETHER_BORDER_STYLE_SOLID, 4), p::PopClip{}}, &cpu);
  {
    auto c = cpu; c.borders_in_rounded_clip = false;
    refused("borde bajo recorte redondeado sin la capacidad", {p::PushClip{{0, 0, 150, 150}, radii(10)}, border(AETHER_BORDER_STYLE_SOLID, 4), p::PopClip{}},
            R::nested_rounded_clip, &c, 2);
  }
  {
    // T4.3: la sombra interior se pinta; sin la capacidad, se rechaza.
    auto sh = blur(6); sh.inset = 1;
    painted("sombra interior", {shadow(sh)}, nullptr);
    auto c = cpu; c.inset_shadows = false;
    refused("sombra interior sin la capacidad", {shadow(sh)}, R::shadow_shape, &c);
  }
  // Sombra exterior con radios (T4.2, septimo paso): se pinta, uniformes, por
  // esquina o elipticos, con desenfoque o sin el; sin la capacidad, con radios
  // que no caben en la caja o bajo un recorte redondeado, se rechaza.
  {
    p::BoxShadow round = shadow(blur(6)); round.radii = radii(10);
    p::BoxShadow uneven = shadow(blur(6)); uneven.radii = {12, 8, 4, 4, 0, 0, 20, 10};
    p::BoxShadow sharp = shadow(blur(0)); sharp.radii = radii(10);
    for (const auto* sh : {&round, &uneven, &sharp}) {
      const auto r = render({background, *sh}).result;
      require(r.status == s::Status::ok && r.refused == R::none, "sombra con radios pintada");
      require(r.cost[s::CostKind::shadow_corner_evaluations] > 0 || sh == &sharp, "la sombra con radios cobra sus evaluaciones");
    }
    auto without = cpu; without.rounded_shadows = false;
    refused("sombra con radios sin la capacidad", {round}, R::shadow_shape, &without);
    p::BoxShadow wide = round; wide.radii.top_right_x = 1000;
    refused("sombra con radios que no caben", {wide}, R::shadow_shape);
    // T4.7, tercer paso: con radios bajo un recorte redondeado tambien se pinta;
    // sin la capacidad se rechaza.
    for (const auto* sh : {&round, &sharp}) {
      const auto r = render({background, p::PushClip{{0, 0, 150, 150}, radii(50)}, *sh, p::PopClip{}}).result;
      require(r.status == s::Status::ok && r.refused == R::none, "sombra con radios bajo recorte redondeado pintada");
      require(r.cost[s::CostKind::corner_samples] > 0 && r.cost[s::CostKind::clip_corner_samples] > 0 &&
              r.cost[s::CostKind::shadow_clip_tests] > 0,
              "la sombra con radios bajo recorte cobra sus subceldas, las pruebas del recorte y las de sus vertices");
    }
    auto no_clip = cpu; no_clip.shadows_in_rounded_clip = false;
    refused("sombra con radios bajo recorte redondeado sin la capacidad", {p::PushClip{{0, 0, 150, 150}, radii(10)}, round, p::PopClip{}},
            R::nested_rounded_clip, &no_clip, 2);
  }
  // Sombra rectangular bajo un recorte redondeado (T4.7, segundo paso): se pinta
  // y cobra sus celdas; sin la capacidad, se rechaza.
  {
    const std::vector<p::Command> clipped{p::PushClip{{0, 0, 150, 150}, radii(50)}, shadow(blur(6)), p::PopClip{}};
    const auto r = render(clipped).result;
    require(r.status == s::Status::ok && r.refused == R::none, "sombra rectangular bajo recorte redondeado pintada");
    require(r.cost[s::CostKind::shadow_clip_pixels] > 0 && r.cost[s::CostKind::shadow_clip_lines] > 0, "la sombra bajo recorte cobra sus celdas");
    require(r.cost[s::CostKind::shadow_clip_tests] > 0 && r.cost[s::CostKind::clip_corner_samples] == 0,
            "la sombra rectangular bajo recorte no cobra 256 muestras por pixel de esquina, sino sus tramos");
    auto c = cpu; c.shadows_in_rounded_clip = false;
    refused("sombra bajo recorte redondeado sin la capacidad", clipped, R::nested_rounded_clip, &c, 2);
  }
  // Desde T4.3 el tope del desenfoque es el de la extension (8192).
  painted("sombra con desenfoque 100", {shadow(blur(100))}, &cpu);
  refused("sombra muy desenfocada", {shadow(blur(8193))}, R::shadow_blur);
  // Desde T4.2 el desenfoque menor que 1 se pinta (forma cerrada, shadow_math.h);
  // con una tabla que pide un minimo de 1, como la de la GPU, se rechaza.
  painted("sombra con desenfoque menor que 1", {shadow(blur(.5f))}, &cpu);
  painted("sombra con desenfoque de un dieciseisavo", {shadow(blur(.0625f))}, &cpu);
  {
    auto c = cpu; c.shadow_min_blur = 1;
    refused("sombra con desenfoque menor que el minimo de la tabla", {shadow(blur(.5f))}, R::shadow_blur, &c);
  }
  {
    auto sh = blur(6); sh.offset_x = 9000;
    refused("sombra muy desplazada", {shadow(sh)}, R::shadow_extent);
  }
  {
    const auto r = render({background}, nullptr, 3).result;
    require(r.status == s::Status::unsupported && r.refused == R::dpi, "densidad 3 rechazada por densidad");
  }

  // 3. Con la tabla de la CPU, lo mismo que sin tabla.
  const std::vector<p::Command> scene = {
      p::Fill{{10, 10, 50, 40}, radii(8), {.5f, .2f, .1f, 1}},
      p::Stroke{{70, 10, 50, 40}, radii(6), 2, {0, .4f, 0, 1}},
      border(AETHER_BORDER_STYLE_DASHED, 3),
      shadow(blur(6)),
      p::PushClip{{120, 120, 60, 50}, radii(10)},
      p::Fill{{110, 110, 80, 70}, {}, {.9f, .6f, .1f, 1}},
      p::PopClip{},
  };
  painted("escena con la tabla de la CPU", scene, &cpu);
  {
    const auto r = render({background}, &cpu, 2).result;
    require(r.status == s::Status::ok && r.refused == R::none, "densidad 2 se pinta");
  }

  // 4. Capacidades mas estrechas.
  {
    auto c = cpu; c.shadow_max_blur = 4;
    refused("desenfoque por encima del limite estrecho", {shadow(blur(6))}, R::shadow_blur, &c);
    painted("desenfoque dentro del limite estrecho", {shadow(blur(4))}, &c);
  }
  {
    auto c = cpu; c.border_styles = 1u << AETHER_BORDER_STYLE_SOLID;
    refused("discontinuo no admitido", {border(AETHER_BORDER_STYLE_DASHED, 3)}, R::border_style, &c);
    painted("solido admitido", {border(AETHER_BORDER_STYLE_SOLID, 3)}, &c);
  }
  {
    auto c = cpu; c.rounded_shapes = false;
    refused("figura redondeada no admitida", {p::Fill{{10, 10, 50, 40}, radii(8), {1, 0, 0, 1}}}, R::radii, &c);
    painted("figura recta admitida", {p::Fill{{10, 10, 50, 40}, {}, {1, 0, 0, 1}}}, &c);
  }
  {
    auto c = cpu; c.rounded_clips = false;
    refused("recorte redondeado no admitido", {p::PushClip{{10, 10, 100, 100}, radii(10)}, p::PopClip{}}, R::radii, &c);
  }
  {
    auto c = cpu; c.dpi_mask = 1;
    const auto r = render({background}, &c, 2).result;
    require(r.status == s::Status::unsupported && r.refused == R::dpi, "densidad 2 fuera de una tabla estrecha");
  }
  {
    auto c = cpu; c.shadow_max_extent = 100;
    auto sh = blur(6); sh.offset_x = 150;
    refused("desplazamiento por encima del limite estrecho", {shadow(sh)}, R::shadow_extent, &c);
  }

  // 5. Capacidades mas amplias no amplian la CPU.
  {
    auto c = cpu; c.affine_transforms = true; c.shadow_max_blur = 100000; c.inset_shadows = true;
    c.border_styles = ~0u; c.dpi_mask = 0xff;
    require(resolved::narrow(cpu, c) == cpu, "la interseccion con algo mas amplio es la CPU");
    refused("transformacion con tabla amplia", {p::PushTransform{{2, 0, 0, 2, 0, 0}}, p::PopTransform{}}, R::transform, &c);
    refused("desenfoque 9000 con tabla amplia", {shadow(blur(9000))}, R::shadow_blur, &c);
    auto inset = blur(6); inset.inset = true;
    painted("sombra interior con tabla amplia", {shadow(inset)}, &c);
    painted("escena con tabla amplia", scene, &c);
  }

  if (failures) return 1;
  std::puts("capacidades del backend: tabla de la CPU, 14 motivos de rechazo, 6 tablas estrechas y 1 amplia");
  return 0;
}
