// Pasadas del filtro de fondo en la GPU (T6.11).
//
// Un filtro (DrawList::backdrops) se pinta así: se copia la zona que lee del
// destino a una textura (la instantánea), se transforma con las pasadas de
// make_passes, cada una de la textura anterior a otra de trabajo, y la figura se
// dibuja con ShapeKind::backdrop leyendo la última. Aquí solo está la geometría,
// la misma que recorre la CPU (software/backdrop_filter.h), que usan igual el
// dispositivo y el emulador.
#ifndef AETHER_RENDERING_GPU_BACKDROP_PASSES_H
#define AETHER_RENDERING_GPU_BACKDROP_PASSES_H

#include "draw_list.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace aether::rendering::gpu {

// cbuffer Backdrop de shaders/backdrop_pass.hlsli.
struct BackdropConstants {
  std::int32_t source[4]{};
  std::int32_t target[4]{};
  std::int32_t counts[4]{};
  float weight[16]{};
  float color[48][4]{};
};
static_assert(sizeof(BackdropConstants) == 880, "BackdropConstants debe coincidir con el cbuffer Backdrop");

enum class BackdropPassKind : std::uint8_t { colors, halve, gauss_h, gauss_v };
struct BackdropPass {
  BackdropPassKind kind{};
  std::int32_t width{}, height{};  // del rectángulo que llena, desde (0, 0)
  BackdropConstants constants{};
};
struct BackdropPasses {
  filters::Box read{};               // píxeles del destino que forman la instantánea
  BackdropConstants over{};          // capa sobre lo de debajo (Backdrop::below_layer)
  std::vector<BackdropPass> passes;
  BackdropConstants last{};          // la figura
  std::int32_t width{1}, height{1};  // de las texturas de trabajo
};

inline BackdropPasses make_passes(const Backdrop& b, int width, int height) {
  using filters::Range;
  BackdropPasses out;
  const filters::Plan& p = b.plan;
  const filters::Group* blur = nullptr;
  int leading = 0;
  if (p.group_count && p.groups[0].blurred) {
    blur = &p.groups[0];
    leading = blur->colors;
  }
  out.read = filters::read_box(p, b.out, width, height);
  const auto colors = [&](BackdropConstants& c, int first, int count) {
    c.counts[0] = count;
    for (int k = 0; k < count; ++k)
      for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 4; ++column) c.color[k * 3 + row][column] = p.colors[std::size_t(first + k)].m[row][column];
  };
  // Entrada de la pasada siguiente: al principio, la instantánea.
  std::int32_t source[4]{out.read.l, out.read.t, width, height};
  const auto pass = [&](BackdropPassKind kind, Range x, Range y) -> BackdropConstants& {
    BackdropPass q;
    q.kind = kind;
    q.width = x.b - x.a;
    q.height = y.b - y.a;
    std::copy(source, source + 4, q.constants.source);
    q.constants.target[0] = x.a;
    q.constants.target[1] = y.a;
    out.width = std::max(out.width, q.width);
    out.height = std::max(out.height, q.height);
    source[0] = x.a;
    source[1] = y.a;
    if (kind != BackdropPassKind::colors) source[2] = source[3] = 0;  // celdas: ya no hay bordes que repetir
    out.passes.push_back(q);
    return out.passes.back().constants;
  };
  std::copy(source, source + 2, out.over.target);  // la capa se lee en sus propias coordenadas
  if (blur) {
    const auto& g = blur->blur;
    if (leading) colors(pass(BackdropPassKind::colors, {out.read.l, out.read.r}, {out.read.t, out.read.b}), blur->first_color, leading);
    const Range bx = filters::blurred_cells({b.out.l, b.out.r}, g.shift), by = filters::blurred_cells({b.out.t, b.out.b}, g.shift);
    const Range tall{by.a - g.radius, by.b + g.radius};
    for (int s = 1; s <= g.shift; ++s) {
      Range x{bx.a - g.radius, bx.b + g.radius}, y = tall;
      for (int k = g.shift; k > s; --k) { x = filters::halved_input(x); y = filters::halved_input(y); }
      pass(BackdropPassKind::halve, x, y);
    }
    for (const auto kind : {BackdropPassKind::gauss_h, BackdropPassKind::gauss_v}) {
      auto& c = pass(kind, bx, kind == BackdropPassKind::gauss_h ? tall : by);
      // Sin reducir, la pasada horizontal ya lee fuera de la superficie en
      // vertical (filas repetidas), así que la vertical no tiene que acotar.
      c.target[2] = g.radius;
      std::copy(g.weight, g.weight + filters::max_radius + 1, c.weight);
    }
    out.last.target[3] = g.shift;
  }
  std::copy(source, source + 4, out.last.source);
  colors(out.last, leading, p.color_count - leading);
  return out;
}

}  // namespace aether::rendering::gpu
#endif
