// Escenas de comparación del backend GPU contra la CPU, compartidas por
// test_gpu_encoder (Linux, emulación del shader) y gpu_d3d11_selftest
// (Windows, dispositivo Direct3D 11 real). Solo usan comandos preparados, así
// que no dependen de Direct3D.
#pragma once

#include <aether/rendering/preparation/paint_snapshot.hpp>
#include "../src/rendering/text/glyph_mask_a8.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace aether::rendering::gpu_scenes {
namespace p = aether::rendering::preparation;

inline constexpr std::uint32_t width = 160, height = 120;

using Mask = std::shared_ptr<const text::GlyphMaskA8>;

struct Scene {
  std::string name;
  std::vector<p::Command> commands;
  bool exact{};  // bordes enteros: idéntica byte a byte
  float dpi{1};
  // T6.5: escenas de texto. La CPU las pinta con render_general y estas
  // máscaras; la GPU las codifica con las mismas (gpu::GlyphInputs).
  bool text{};
  std::vector<Mask> masks;
};

inline p::Radii radii(float r) { return {r, r, r, r, r, r, r, r}; }

inline const p::Fill& background() {
  static const p::Fill b{{0, 0, float(width), float(height)}, {}, {.95f, .94f, .9f, 1}};
  return b;
}

// Grupo de bordes con esquinas rectas: caja exterior, grosor de cada lado
// (arriba, derecha, abajo, izquierda) y estilo (AETHER_BORDER_STYLE_*, 0 para
// un lado ausente) y color de cada uno.
inline p::BorderGroup border(p::Rect outer, std::array<float, 4> t, std::array<int, 4> styles, std::array<p::Color, 4> colors) {
  p::BorderGroup g{};
  g.outer = outer;
  g.inner = {outer.x + t[3], outer.y + t[0], outer.width - t[1] - t[3], outer.height - t[0] - t[2]};
  for (std::size_t s = 0; s < 4; ++s) g.sides[s] = {styles[s] != 0, styles[s], colors[s]};
  return g;
}
inline p::BorderGroup border(p::Rect outer, float t, int style, p::Color color) {
  return border(outer, {t, t, t, t}, {style, style, style, style}, {color, color, color, color});
}

// Radios de un grupo como los da CSS: los exteriores, y los interiores
// encogidos en cada eje lo que mide el lado que los acorta, sin bajar de 0.
inline p::BorderGroup with_radii(p::BorderGroup g, p::Radii r) {
  const float top = g.inner.y - g.outer.y, left = g.inner.x - g.outer.x;
  const float right = g.outer.x + g.outer.width - g.inner.x - g.inner.width, bottom = g.outer.y + g.outer.height - g.inner.y - g.inner.height;
  const auto in = [](float v, float t) { return std::max(0.0f, v - t); };
  g.outer_radii = r;
  p::Radii q{in(r.top_left_x, left),     in(r.top_left_y, top),       in(r.top_right_x, right),   in(r.top_right_y, top),
             in(r.bottom_right_x, right), in(r.bottom_right_y, bottom), in(r.bottom_left_x, left), in(r.bottom_left_y, bottom)};
  // Si un radio exterior pasa de su grosor y el vecino no, el par interior
  // puede no caber en la caja interior: se reduce como manda CSS, todos por
  // el mismo factor.
  float f = 1;
  const auto limit = [&](float a, float b, float side) { if (a + b > side) f = std::min(f, side / (a + b) * .999f); };
  limit(q.top_left_x, q.top_right_x, g.inner.width);
  limit(q.bottom_left_x, q.bottom_right_x, g.inner.width);
  limit(q.top_left_y, q.bottom_left_y, g.inner.height);
  limit(q.top_right_y, q.bottom_right_y, g.inner.height);
  if (f < 1)
    q = {q.top_left_x * f,     q.top_left_y * f,     q.top_right_x * f,   q.top_right_y * f,
         q.bottom_right_x * f, q.bottom_right_y * f, q.bottom_left_x * f, q.bottom_left_y * f};
  g.inner_radii = q;
  return g;
}

// Generador con semilla fija: las mismas escenas en cualquier plataforma.
struct Random {
  std::uint32_t seed = 12345;
  std::uint32_t next() { seed = seed * 1664525u + 1013904223u; return seed >> 8; }
  float uniform01() { return float(next() % 1000000) / 1000000.0f; }
  float range(float lo, float hi) { return lo + (hi - lo) * uniform01(); }
  p::Color color() {
    // Orden de evaluación fijo (los argumentos de una llamada no lo tienen).
    const float r = range(0, 1), g = range(0, 1), b = range(0, 1), a = range(.15f, 1);
    return {r, g, b, a};
  }
};

// T6.8: una imagen de prueba BGRA8 premultiplicada de w x h, con color y
// alfa que cambian de texel a texel (canales nunca mayores que el alfa).
inline std::shared_ptr<const p::DecodedImage> test_image(int w, int h, std::uint32_t seed) {
  auto img = std::make_shared<p::DecodedImage>();
  img->width = w;
  img->height = h;
  img->pixels.resize(std::size_t(w) * std::size_t(h) * 4);
  Random rnd{seed};
  for (std::size_t i = 0; i < img->pixels.size(); i += 4) {
    const unsigned a = rnd.next() % 4 == 0 ? 255u : 40u + rnd.next() % 216u;
    for (int c = 0; c < 3; ++c) img->pixels[i + std::size_t(c)] = std::uint8_t(rnd.next() % (a + 1));
    img->pixels[i + 3] = std::uint8_t(a);
  }
  return img;
}

// T6.10: capas afines sin remuestrear (preparation::Image::affine), que solo
// pinta la GPU: la CPU las rechaza y la ruta general la remuestrea ella misma
// (aether.gpu-general compara las dos). Aquí sirven para comparar el shader
// con su emulación. Capa de lw x lh texeles para un rectángulo local de
// (lw - 2) / scale x (lh - 2) / scale, girado angle grados alrededor de su
// centro, que cae en (cx, cy) del dispositivo.
inline p::Image affine_layer(int lw, int lh, std::uint32_t seed, double angle, double skew, double scale, double cx, double cy, int g, bool exact) {
  const double t = angle * 3.14159265358979323846 / 180, co = std::cos(t), si = std::sin(t);
  // Matriz al dispositivo: rotación por sesgo horizontal; centro local (w/2, h/2).
  const double w = (lw - 2) / scale, h = (lh - 2) / scale;
  const double m11 = co, m12 = si, m21 = -si + co * skew, m22 = co + si * skew;  // (x, y) -> (m11 x + m21 y, m12 x + m22 y)
  const double det = m11 * m22 - m12 * m21;
  const double tx = cx - (m11 * w / 2 + m21 * h / 2), ty = cy - (m12 * w / 2 + m22 * h / 2);
  auto a = std::make_shared<p::AffineSampling>();
  a->a = m22 / det;
  a->b = -m12 / det;
  a->c = -m21 / det;
  a->d = m11 / det;
  a->e = -(a->a * tx + a->c * ty);
  a->f = -(a->b * tx + a->d * ty);
  a->scale = scale;
  a->ox = a->oy = -1 / scale;
  a->gx = a->gy = g;
  a->exact = exact;
  // Caja del dispositivo: las cuatro esquinas, en enteros.
  double l = 1e9, tp = 1e9, r = -1e9, b = -1e9;
  for (const auto& [x, y] : {std::pair{0.0, 0.0}, std::pair{w, 0.0}, std::pair{0.0, h}, std::pair{w, h}}) {
    const double X = m11 * x + m21 * y + tx, Y = m12 * x + m22 * y + ty;
    l = std::min(l, X), tp = std::min(tp, Y), r = std::max(r, X), b = std::max(b, Y);
  }
  l = std::floor(l) - 1, tp = std::floor(tp) - 1, r = std::ceil(r) + 1, b = std::ceil(b) + 1;
  p::Image im;
  im.destination = {float(l), float(tp), float(r - l), float(b - tp)};
  im.source = {0, 0, float(lw), float(lh)};
  im.opacity = 1;
  im.image = test_image(lw, lh, seed);
  im.affine = std::move(a);
  return im;
}

inline std::vector<Scene> affine_scenes() {
  std::vector<Scene> out;
  const p::Fill bg = background();
  out.push_back({"capa girada 8 grados", {bg, affine_layer(122, 82, 11, 8, 0, 2, 80, 60, 2, false)}, false, 1});
  out.push_back({"capa girada 90 grados exacta", {bg, affine_layer(62, 42, 12, 90, 0, 1, 80, 60, 1, true)}, false, 1});
  out.push_back({"capa con sesgo y 3x3 muestras", {bg, affine_layer(140, 90, 13, -12, .25, 3, 70, 55, 3, false)}, false, 1});
  out.push_back({"capa girada bajo recorte con radio y opacidad",
                 {bg, p::PushClip{{20, 15, 120, 90}, radii(24)}, p::BeginOpacity{1, 0, .6f}, affine_layer(160, 120, 14, 33, 0, 2, 80, 60, 2, false),
                  p::EndOpacity{1}, p::PopClip{}},
                 false, 1});
  return out;
}

inline std::vector<Scene> scenes(int random_count = 60) {
  const auto bg = background();
  std::vector<Scene> out;
  const auto same = [&](std::string name, std::vector<p::Command> commands, bool exact) { out.push_back({std::move(name), std::move(commands), exact, 1}); };

  same("rectangulos enteros", {bg, p::Fill{{10, 10, 50, 30}, {}, {1, 0, 0, 1}}, p::Fill{{30, 20, 60, 50}, {}, {0, .5f, 1, .5f}},
                               p::Fill{{0, 100, 160, 20}, {}, {0, 0, 0, .25f}}}, true);
  same("rectangulos fraccionarios", {bg, p::Fill{{10.25f, 10.5f, 50.3f, 30.7f}, {}, {1, 0, 0, 1}},
                                     p::Fill{{30.1f, 20.9f, 60.6f, 50.2f}, {}, {0, .5f, 1, .6f}}, p::Fill{{100.5f, 0.5f, .3f, 90}, {}, {0, 0, 0, 1}}}, false);
  same("sin fondo", {p::Fill{{10.5f, 10.5f, 40, 40}, {}, {.2f, .4f, .6f, .7f}}}, false);
  same("radio uniforme", {bg, p::Fill{{10, 10, 60, 40}, radii(8), {.1f, .3f, .8f, 1}}, p::Fill{{80.5f, 12.25f, 50, 50}, radii(25), {.8f, .2f, .1f, .8f}}}, false);
  same("radios elipticos por esquina", {bg, p::Fill{{10, 10, 100, 60}, {12, 6, 4, 4, 20, 10, 0, 0}, {.2f, .6f, .3f, 1}},
                                        p::Fill{{20.5f, 75.25f, 120, 30}, {3, 9, 9, 3, 0, 0, 15, 15}, {0, 0, 0, .5f}}}, false);
  same("trazos", {bg, p::Stroke{{10, 10, 60, 40}, {}, 2, {0, 0, 0, 1}}, p::Stroke{{80.5f, 10.5f, 60, 40}, {}, 1, {1, 0, 0, 1}},
                  p::Stroke{{20.3f, 60.7f, 50, 40}, {}, 3.5f, {0, 0, 1, .6f}}, p::Stroke{{100, 70, 10, 10}, {}, 30, {0, .5f, 0, 1}}}, false);
  same("trazos enteros", {bg, p::Stroke{{10, 10, 60, 40}, {}, 2, {0, 0, 0, 1}}, p::Stroke{{100, 70, 10, 10}, {}, 30, {0, .5f, 0, 1}}}, true);
  same("trazos con radio", {bg, p::Stroke{{10, 10, 60, 40}, radii(10), 2, {0, 0, 0, 1}}, p::Stroke{{80, 10, 60, 40}, radii(3), 8, {1, 0, 0, .7f}},
                            p::Stroke{{20.5f, 60.5f, 50, 40}, {12, 6, 0, 0, 20, 10, 4, 8}, 4, {0, 0, 1, 1}}}, false);
  same("recortes y traslaciones",
       {bg, p::PushClip{{20.5f, 15.25f, 100, 70}, radii(0)}, p::Fill{{0, 0, 160, 120}, {}, {.3f, .3f, .9f, 1}},
        p::PushTransform{{1, 0, 0, 1, 7.5f, -3.25f}}, p::PushClip{{30, 30, 60, 60}, radii(0)}, p::Fill{{20, 20, 100, 100}, radii(10), {1, .5f, 0, .8f}},
        p::Stroke{{35, 35, 40, 40}, radii(6), 3, {0, 0, 0, 1}}, p::PopClip{}, p::PopTransform{}, p::PopClip{},
        p::PushScroll{3, 0, 12.5}, p::Fill{{100, 80, 50, 50}, radii(4), {0, 1, 0, .5f}}, p::PopScroll{}},
       false);
  same("capas", {bg, p::Fill{{10, 10, 80, 60}, {}, {1, 0, 0, 1}}, p::BeginOpacity{1, 0, .5f}, p::Fill{{40, 30, 80, 60}, {}, {0, 0, 1, 1}},
                 p::Fill{{60, 50, 80, 60}, radii(12), {0, 1, 0, .8f}}, p::BeginOpacity{2, 1, .35f}, p::Stroke{{20.5f, 20.5f, 100, 80}, {}, 6, {0, 0, 0, 1}},
                 p::EndOpacity{2}, p::EndOpacity{1}, p::Fill{{0, 0, 30, 30}, {}, {1, 1, 0, .5f}}},
       false);
  same("capa vacia", {bg, p::BeginOpacity{1, 0, .5f}, p::EndOpacity{1}}, true);
  same("fuera de la ventana", {bg, p::Fill{{-50, -50, 60.5f, 60.5f}, radii(20), {1, 0, 0, 1}}, p::Fill{{150, 110, 50, 50}, radii(20), {0, 0, 1, 1}},
                               p::Fill{{300, 300, 10, 10}, {}, {0, 0, 0, 1}}}, false);
  for (const float dpi : {1.25f, 2.f})
    out.push_back({"densidad " + std::to_string(dpi).substr(0, 4), {bg, p::Fill{{10.5f, 10.5f, 40, 30}, radii(6), {0, 0, 0, 1}}}, false, dpi});

  // T6.4, segundo paso: bordes con esquinas rectas.
  {
    const p::Color black{0, 0, 0, 1}, red{.8f, .1f, .1f, 1}, blue{.1f, .2f, .9f, .6f}, green{.1f, .6f, .2f, 1}, tan{.75f, .6f, .4f, 1};
    same("bordes lisos enteros",
         {bg, border({10, 10, 60, 40}, 2, AETHER_BORDER_STYLE_SOLID, black),
          border({80, 10, 70, 50}, {1, 3, 5, 8}, {4, 4, 4, 4}, {red, blue, green, black}),
          border({10, 60, 60, 50}, {6, 0, 6, 4}, {4, 4, 4, 0}, {red, red, blue, green})},
         true);
    std::vector<p::Command> styles{bg};
    const int all[]{AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_DASHED, AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_DOUBLE,
                    AETHER_BORDER_STYLE_GROOVE, AETHER_BORDER_STYLE_RIDGE, AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_OUTSET};
    for (int k = 0; k < 8; ++k)
      styles.push_back(border({float(4 + 39 * (k % 4)), float(6 + 56 * (k / 4)), 34, 50}, 6, all[k], k % 2 ? tan : blue));
    same("bordes de cada estilo", std::move(styles), false);
    std::vector<p::Command> fractional{bg};
    for (int k = 0; k < 8; ++k) {
      const float t = .75f + 1.35f * float(k);
      fractional.push_back(border({3.3f + 39.2f * float(k % 4), 4.6f + 57.1f * float(k / 4), 33.4f, 52.3f}, {t, t * .5f + .3f, t, t * 1.5f},
                                  {all[k], all[(k + 1) % 8], all[(k + 3) % 8], all[(k + 5) % 8]}, {red, blue, green, tan}));
    }
    same("bordes fraccionarios mezclados", std::move(fractional), false);
    same("bordes recortados y trasladados",
         {bg, p::PushClip{{15.5f, 12.25f, 120, 80}, radii(0)}, p::PushTransform{{1, 0, 0, 1, 6.5f, -4.25f}},
          border({0, 0, 70, 50}, {3, 5, 7, 2.5f}, {AETHER_BORDER_STYLE_DASHED, AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE},
                 {red, blue, green, tan}),
          p::PopTransform{}, p::PushScroll{4, 0, 9.5f}, border({60.25f, 40.5f, 90, 60}, 4.5f, AETHER_BORDER_STYLE_RIDGE, green), p::PopScroll{}, p::PopClip{}},
         false);
    same("bordes finos y lados ausentes",
         {bg, border({10.5f, 10.5f, 60, 40}, 1, AETHER_BORDER_STYLE_SOLID, black), border({80, 10, 60, 40}, .5f, AETHER_BORDER_STYLE_DASHED, red),
          border({10, 60, 60, 40}, {.25f, 1.5f, 0, 2}, {AETHER_BORDER_STYLE_DOTTED, 0, AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_INSET}, {red, blue, green, tan}),
          border({80, 60, 60, 40}, {12, 20, 12, 20}, {AETHER_BORDER_STYLE_OUTSET, AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_DOTTED},
                 {red, blue, green, tan})},
         false);
    same("bordes en una capa", {bg, p::BeginOpacity{1, 0, .6f}, border({20, 20, 100, 70}, 9, AETHER_BORDER_STYLE_GROOVE, tan),
                                p::Fill{{50, 40, 30, 20}, {}, red}, p::EndOpacity{1}},
         false);
    // T6.4, tercer paso: bordes con radios (lisos, doble, groove, ridge, inset
    // y outset), circulares, elípticos y por esquina.
    same("bordes lisos con radio", {bg, with_radii(border({10, 10, 60, 40}, 3, AETHER_BORDER_STYLE_SOLID, black), radii(10)),
                                     with_radii(border({80, 10, 70, 50}, {2, 6, 9, 4}, {4, 4, 4, 4}, {red, blue, green, black}), radii(14)),
                                     with_radii(border({10, 60, 60, 50}, {6, 0, 6, 4}, {4, 4, 4, 0}, {red, red, blue, green}), radii(8))}, false);
    same("bordes con radios elipticos y por esquina",
         {bg, with_radii(border({8.5f, 6.25f, 70, 50}, {4, 7, 3, 9}, {4, 4, 4, 4}, {red, blue, green, tan}), {20, 10, 5, 15, 30, 25, 0, 0}),
          with_radii(border({88, 8, 64, 48}, 5, AETHER_BORDER_STYLE_SOLID, blue), {30, 20, 30, 20, 30, 20, 30, 20}),
          with_radii(border({12, 64, 50, 50}, 18, AETHER_BORDER_STYLE_SOLID, green), radii(12)),
          with_radii(border({80.3f, 62.7f, 72.4f, 51.1f}, {1.5f, 2.25f, 3.5f, 0.75f}, {4, 4, 4, 4}, {black, red, blue, green}), {6, 18, 24, 4, 2, 2, 12, 30})}, false);
    {
      std::vector<p::Command> rounded_styles{bg};
      const int all[]{AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE, AETHER_BORDER_STYLE_RIDGE,
                      AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_OUTSET, AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE};
      for (int k = 0; k < 8; ++k) {
        const float t = k < 6 ? 7.0f : 2.5f;
        const p::Radii r = k % 3 == 0 ? radii(14) : k % 3 == 1 ? p::Radii{16, 8, 6, 12, 16, 8, 6, 12} : p::Radii{4, 4, 17, 17, 4, 4, 17, 17};
        rounded_styles.push_back(with_radii(border({float(3 + 39 * (k % 4)), float(5 + 57 * (k / 4)), 35.5f, 51.25f}, {t, t * .75f, t, t * 1.25f},
                                                   {all[k], all[k], all[k], all[k]}, {k % 2 ? tan : blue, red, green, black}),
                                            r));
      }
      same("bordes con radios de cada estilo", std::move(rounded_styles), false);
    }
    // T6.4, cuarto paso: discontinuo con radios (longitud de arco de rounded_dash).
    {
      const int D = AETHER_BORDER_STYLE_DASHED, S = AETHER_BORDER_STYLE_SOLID;
      same("bordes discontinuos con radios",
           {bg, with_radii(border({6, 6, 70, 50}, 3, D, black), radii(14)),
            with_radii(border({84.5f, 6.25f, 70, 52}, {2, 5, 3.5f, 1.25f}, {D, D, D, D}, {red, blue, green, black}), {24, 10, 6, 18, 30, 20, 0, 0}),
            with_radii(border({8, 62, 60, 52}, {12, 3, 12, 3}, {D, S, D, D}, {blue, red, green, tan}), {6, 6, 20, 30, 10, 4, 24, 24}),
            with_radii(border({80.3f, 64.7f, 72.4f, 50.1f}, {1.5f, 0, 2.75f, 6}, {D, D, D, D}, {tan, red, blue, green}), {30, 3, 2, 22, 12, 12, 5, 28})},
           false);
      same("bordes discontinuos con radios en una capa",
           {bg, p::PushClip{{4, 4, 120, 100}, radii(0)}, p::BeginOpacity{1, 0, .6f},
            with_radii(border({10.25f, 8.75f, 100, 80}, {4, 7, 2, 9}, {D, D, S, D}, {red, blue, green, black}), {40, 25, 10, 40, 35, 30, 18, 9}),
            p::EndOpacity{1}, p::PopClip{}},
           false);
    }
    same("bordes con radios recortados en una capa",
         {bg, p::PushClip{{15.5f, 12, 120, 70}, radii(0)}, p::BeginOpacity{1, 0, .7f},
          with_radii(border({5, 5, 90, 60}, {10, 4, 6, 12}, {AETHER_BORDER_STYLE_RIDGE, AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_OUTSET, AETHER_BORDER_STYLE_DOUBLE},
                            {tan, blue, red, green}),
                     {25, 15, 10, 30, 40, 20, 5, 5}),
          p::EndOpacity{1}, p::PushTransform{{1, 0, 0, 1, 7.25f, 3.5f}},
          with_radii(border({90, 50, 50, 40}, 6, AETHER_BORDER_STYLE_GROOVE, black), radii(20)), p::PopTransform{}, p::PopClip{}}, false);
    // T6.4, quinto paso: punteado con radios (discos de rounded_dot), solo,
    // junto a discontinuo y en una capa recortada y trasladada.
    {
      const int P = AETHER_BORDER_STYLE_DOTTED, D = AETHER_BORDER_STYLE_DASHED, S = AETHER_BORDER_STYLE_SOLID;
      same("bordes punteados con radios",
           {bg, with_radii(border({6, 6, 70, 50}, 3, P, black), radii(14)),
            with_radii(border({84.5f, 6.25f, 70, 52}, {2, 5, 3.5f, 1.25f}, {P, P, P, P}, {red, blue, green, black}), {24, 10, 6, 18, 30, 20, 0, 0}),
            with_radii(border({8, 62, 60, 52}, {12, 3, 12, 3}, {P, S, D, P}, {blue, red, green, tan}), {6, 6, 20, 30, 10, 4, 24, 24}),
            with_radii(border({80.3f, 64.7f, 72.4f, 50.1f}, {1.5f, 0, 2.75f, 6}, {P, D, P, P}, {tan, red, blue, green}), {30, 3, 2, 22, 12, 12, 5, 28})},
           false);
      same("bordes punteados con radios en una capa",
           {bg, p::PushClip{{4, 4, 120, 100}, radii(0)}, p::BeginOpacity{1, 0, .6f}, p::PushTransform{{1, 0, 0, 1, 3.25f, -1.5f}},
            with_radii(border({10.25f, 8.75f, 100, 80}, {4, 7, 2, 9}, {P, P, S, D}, {red, blue, green, black}), {40, 25, 10, 40, 35, 30, 18, 9}),
            p::PopTransform{}, p::EndOpacity{1}, p::PopClip{}},
           false);
    }
    out.push_back({"bordes densidad 1.25", {bg, border({10.5f, 10.5f, 60, 40}, 3, AETHER_BORDER_STYLE_DOTTED, black)}, false, 1.25f});
  }

  Random rnd;
  for (int scene = 0; scene < random_count; ++scene) {
    std::vector<p::Command> cmds{bg};
    int clips = 0, layers = 0;
    std::vector<std::uint64_t> scopes;  // 0: recorte; otro: capa con ese id
    const int count = 6 + int(rnd.next() % 14);
    for (int i = 0; i < count; ++i) {
      const float x = rnd.range(-20, float(width)), y = rnd.range(-20, float(height)), w = rnd.range(0.5f, 90), h = rnd.range(0.5f, 70);
      const float m = std::min(w, h) / 2;
      const unsigned kind = rnd.next() % 10;
      if (kind < 3) cmds.push_back(p::Fill{{x, y, w, h}, {}, rnd.color()});
      else if (kind < 5) cmds.push_back(p::Fill{{x, y, w, h}, radii(rnd.range(0, m)), rnd.color()});
      else if (kind == 5) {
        const float a = rnd.range(0, w / 2), b = rnd.range(0, h / 2), c = rnd.range(0, w / 2), d = rnd.range(0, h / 2);
        cmds.push_back(p::Fill{{x, y, w, h}, {a, b, c, d, a, d, c, b}, rnd.color()});
      } else if (kind == 6) cmds.push_back(p::Stroke{{x, y, w, h}, rnd.next() % 2 ? radii(rnd.range(0, m)) : radii(0), rnd.range(.25f, 12), rnd.color()});
      else if (kind == 7 && clips < 3) { cmds.push_back(p::PushClip{{x, y, w + 40, h + 40}, radii(0)}); ++clips; scopes.push_back(0); }
      else if (kind == 8 && layers < 3) {
        std::uint64_t parent = 0;
        for (const auto id : scopes) if (id) parent = id;
        cmds.push_back(p::BeginOpacity{std::uint64_t(100 + i), parent, rnd.range(0, 1)});
        ++layers;
        scopes.push_back(std::uint64_t(100 + i));
      } else cmds.push_back(p::Fill{{x, y, w, h}, {}, rnd.color()});
    }
    for (auto k = scopes.rbegin(); k != scopes.rend(); ++k) {
      if (*k) cmds.push_back(p::EndOpacity{*k});
      else cmds.push_back(p::PopClip{});
    }
    out.push_back({"aleatoria " + std::to_string(scene), std::move(cmds), false, 1});
  }
  // Bordes aleatorios, con su propia semilla para no cambiar las escenas de antes.
  Random brnd{777};
  for (int scene = 0; scene < random_count / 2; ++scene) {
    std::vector<p::Command> cmds{bg};
    const int count = 3 + int(brnd.next() % 8);
    bool clipped = false;
    for (int i = 0; i < count; ++i) {
      // En una rejilla de 1/64: la caja interior que sale de restar grosores
      // queda exacta en float y dentro de la exterior.
      const auto grid = [](float v) { return std::round(v * 64) / 64; };
      const float x = grid(brnd.range(-20, float(width))), y = grid(brnd.range(-20, float(height))), w = grid(brnd.range(1, 100)),
                  h = grid(brnd.range(1, 80));
      const unsigned kind = brnd.next() % 8;
      if (kind == 0) { cmds.push_back(p::Fill{{x, y, w, h}, {}, brnd.color()}); continue; }
      if (kind == 1 && !clipped) { cmds.push_back(p::PushClip{{x, y, w + 40, h + 40}, radii(0)}); clipped = true; continue; }
      std::array<float, 4> t{};
      std::array<int, 4> st{};
      std::array<p::Color, 4> col{};
      for (int s = 0; s < 4; ++s) {
        t[std::size_t(s)] = brnd.next() % 5 == 0 ? 0.0f : grid(brnd.range(.25f, 12));
        st[std::size_t(s)] = int(brnd.next() % 10);
        if (st[std::size_t(s)] == 1) st[std::size_t(s)] = 0;  // hidden no llega como lado
        col[std::size_t(s)] = brnd.color();
      }
      if (t[1] + t[3] >= w) t[1] = t[3] = grid(w * .3f);
      if (t[0] + t[2] >= h) t[0] = t[2] = grid(h * .3f);
      cmds.push_back(border({x, y, w, h}, t, st, col));
    }
    if (clipped) cmds.push_back(p::PopClip{});
    out.push_back({"bordes aleatorios " + std::to_string(scene), std::move(cmds), false, 1});
  }
  // Bordes aleatorios con radios (T6.4, tercer paso), otra semilla. Sin
  // discontinuo ni punteado, que con radios la GPU todavía no pinta.
  Random rrnd{4242};
  for (int scene = 0; scene < random_count / 2; ++scene) {
    std::vector<p::Command> cmds{bg};
    const int count = 3 + int(rrnd.next() % 6);
    for (int i = 0; i < count; ++i) {
      const auto grid = [](float v) { return std::round(v * 64) / 64; };
      const float x = grid(rrnd.range(-20, float(width))), y = grid(rrnd.range(-20, float(height))), w = grid(rrnd.range(4, 100)),
                  h = grid(rrnd.range(4, 80));
      std::array<float, 4> t{};
      std::array<int, 4> st{};
      std::array<p::Color, 4> col{};
      static constexpr int styles[]{0, AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_GROOVE,
                                    AETHER_BORDER_STYLE_RIDGE, AETHER_BORDER_STYLE_INSET, AETHER_BORDER_STYLE_OUTSET};
      for (int s = 0; s < 4; ++s) {
        t[std::size_t(s)] = rrnd.next() % 6 == 0 ? 0.0f : grid(rrnd.range(.25f, 14));
        st[std::size_t(s)] = styles[rrnd.next() % 8];
        col[std::size_t(s)] = rrnd.color();
      }
      if (t[1] + t[3] >= w) t[1] = t[3] = grid(w * .3f);
      if (t[0] + t[2] >= h) t[0] = t[2] = grid(h * .3f);
      // Radios que caben: cada par de un mismo lado suma como mucho el lado.
      float r[8];
      for (float& v : r) v = rrnd.next() % 5 == 0 ? 0.0f : grid(rrnd.range(0, 30));
      if (rrnd.next() % 2) { r[1] = r[0]; r[3] = r[2]; r[5] = r[4]; r[7] = r[6]; }  // circulares
      const auto fit = [&](int a, int b, float side) {
        if (r[a] + r[b] > side) { const float k = side / (r[a] + r[b]); r[a] = grid(r[a] * k * .99f); r[b] = grid(r[b] * k * .99f); }
      };
      fit(0, 2, w); fit(6, 4, w); fit(1, 7, h); fit(3, 5, h);
      cmds.push_back(with_radii(border({x, y, w, h}, t, st, col), {r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]}));
    }
    out.push_back({"bordes con radios aleatorios " + std::to_string(scene), std::move(cmds), false, 1});
  }
  // Discontinuo con radios (T6.4, cuarto paso): otra semilla, con lados
  // discontinuos en la mitad de los casos.
  Random drnd{9090};
  for (int scene = 0; scene < random_count / 2; ++scene) {
    std::vector<p::Command> cmds{bg};
    const int count = 3 + int(drnd.next() % 5);
    for (int i = 0; i < count; ++i) {
      const auto grid = [](float v) { return std::round(v * 64) / 64; };
      const float x = grid(drnd.range(-20, float(width))), y = grid(drnd.range(-20, float(height))), w = grid(drnd.range(6, 110)),
                  h = grid(drnd.range(6, 90));
      std::array<float, 4> t{};
      std::array<int, 4> st{};
      std::array<p::Color, 4> col{};
      static constexpr int styles[]{AETHER_BORDER_STYLE_DASHED, AETHER_BORDER_STYLE_DASHED, AETHER_BORDER_STYLE_DASHED, AETHER_BORDER_STYLE_DASHED,
                                    0, AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_RIDGE};
      for (int s = 0; s < 4; ++s) {
        t[std::size_t(s)] = drnd.next() % 7 == 0 ? 0.0f : grid(drnd.range(.25f, 12));
        st[std::size_t(s)] = styles[drnd.next() % 8];
        col[std::size_t(s)] = drnd.color();
      }
      if (st[0] == 0 && st[1] == 0 && st[2] == 0 && st[3] == 0) st[0] = AETHER_BORDER_STYLE_DASHED;  // un grupo sin lados no es válido
      if (t[1] + t[3] >= w) t[1] = t[3] = grid(w * .3f);
      if (t[0] + t[2] >= h) t[0] = t[2] = grid(h * .3f);
      float r[8];
      for (float& v : r) v = drnd.next() % 6 == 0 ? 0.0f : grid(drnd.range(0, 40));
      if (drnd.next() % 2) { r[1] = r[0]; r[3] = r[2]; r[5] = r[4]; r[7] = r[6]; }
      const auto fit = [&](int a, int b, float side) {
        if (r[a] + r[b] > side) { const float k = side / (r[a] + r[b]); r[a] = grid(r[a] * k * .99f); r[b] = grid(r[b] * k * .99f); }
      };
      fit(0, 2, w); fit(6, 4, w); fit(1, 7, h); fit(3, 5, h);
      cmds.push_back(with_radii(border({x, y, w, h}, t, st, col), {r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]}));
    }
    out.push_back({"bordes discontinuos con radios aleatorios " + std::to_string(scene), std::move(cmds), false, 1});
  }
  // Punteado con radios (T6.4, quinto paso): otra semilla, con lados
  // punteados en la mitad de los casos y alguno discontinuo.
  Random prnd{7070};
  for (int scene = 0; scene < random_count / 2; ++scene) {
    std::vector<p::Command> cmds{bg};
    const int count = 3 + int(prnd.next() % 5);
    for (int i = 0; i < count; ++i) {
      const auto grid = [](float v) { return std::round(v * 64) / 64; };
      const float x = grid(prnd.range(-20, float(width))), y = grid(prnd.range(-20, float(height))), w = grid(prnd.range(6, 110)),
                  h = grid(prnd.range(6, 90));
      std::array<float, 4> t{};
      std::array<int, 4> st{};
      std::array<p::Color, 4> col{};
      static constexpr int styles[]{AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_DOTTED,
                                    0, AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_DASHED, AETHER_BORDER_STYLE_GROOVE};
      for (int s = 0; s < 4; ++s) {
        t[std::size_t(s)] = prnd.next() % 7 == 0 ? 0.0f : grid(prnd.range(.25f, 12));
        st[std::size_t(s)] = styles[prnd.next() % 8];
        col[std::size_t(s)] = prnd.color();
      }
      if (st[0] == 0 && st[1] == 0 && st[2] == 0 && st[3] == 0) st[0] = AETHER_BORDER_STYLE_DOTTED;  // un grupo sin lados no es válido
      if (t[1] + t[3] >= w) t[1] = t[3] = grid(w * .3f);
      if (t[0] + t[2] >= h) t[0] = t[2] = grid(h * .3f);
      float r[8];
      for (float& v : r) v = prnd.next() % 6 == 0 ? 0.0f : grid(prnd.range(0, 40));
      if (prnd.next() % 2) { r[1] = r[0]; r[3] = r[2]; r[5] = r[4]; r[7] = r[6]; }
      const auto fit = [&](int a, int b, float side) {
        if (r[a] + r[b] > side) { const float k = side / (r[a] + r[b]); r[a] = grid(r[a] * k * .99f); r[b] = grid(r[b] * k * .99f); }
      };
      fit(0, 2, w); fit(6, 4, w); fit(1, 7, h); fit(3, 5, h);
      // Como rounded_dot::make: el tramo recto de un lado punteado va de un
      // ancla de esquina a la otra; si se cruzan, la CPU rechaza el grupo
      // (border_radii) y la escena no sirve para comparar píxeles.
      bool crossed = false;
      for (int s = 0; s < 4; ++s) {
        if (st[std::size_t(s)] != AETHER_BORDER_STYLE_DOTTED || !(t[std::size_t(s)] > 0)) continue;
        static constexpr int start[]{0, 1, 3, 0}, end[]{1, 2, 2, 3};
        const bool horizontal = s % 2 == 0;
        const auto anchor = [&](int k, bool first) {
          const double rx = r[2 * k], ry = r[2 * k + 1];
          const bool left = k == 0 || k == 3, top = k < 2;
          const double wv = t[left ? 3 : 1], wh = t[top ? 0 : 2], length = horizontal ? w : h;
          const double radius = horizontal ? rx : ry, half = horizontal ? wv / 2 : wh / 2;
          double from_edge = t[std::size_t(s)] / 2;
          if (rx > 0 && ry > 0) from_edge = rx - wv / 2 > 0 && ry - wh / 2 > 0 ? radius : half;
          return first ? from_edge : length - from_edge;
        };
        if (anchor(start[s], true) > anchor(end[s], false)) crossed = true;
      }
      if (crossed) continue;
      cmds.push_back(with_radii(border({x, y, w, h}, t, st, col), {r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]}));
    }
    out.push_back({"bordes punteados con radios aleatorios " + std::to_string(scene), std::move(cmds), false, 1});
  }
  // Recortes con radio (T6.9): uniformes, por esquina o elípticos, anidados,
  // con bordes y capas dentro, como la CPU de T4.7.
  {
    const p::Color black{0, 0, 0, 1}, red{.8f, .1f, .1f, 1}, blue{.1f, .2f, .9f, .6f};
    same("recorte redondeado",
         {bg, p::PushClip{{20.5f, 15.25f, 100, 70}, radii(14)}, p::Fill{{0, 0, 160, 120}, {}, {.3f, .3f, .9f, 1}},
          p::Fill{{60, 40, 80, 60}, radii(9), {1, .5f, 0, .8f}}, p::Stroke{{10.5f, 10.5f, 70, 50}, {}, 4, black}, p::PopClip{},
          p::PushClip{{130, 20, 26, 26}, radii(13)}, p::Fill{{120, 10, 40, 40}, {}, red}, p::PopClip{}},
         false);
    same("recorte eliptico", {bg, p::PushClip{{10, 10, 120, 90}, {30, 10, 5, 5, 20, 20, 0, 0}}, p::Fill{{0, 0, 160, 120}, {}, blue},
                              p::Stroke{{14.5f, 14.5f, 112, 82}, radii(6), 3, black}, p::PopClip{}},
         false);
    same("recortes redondeados anidados",
         {bg, p::PushClip{{10, 10, 130, 95}, radii(24)}, p::Fill{{0, 0, 160, 120}, {}, {.9f, .85f, .7f, 1}},
          p::PushTransform{{1, 0, 0, 1, 7.5f, -3.25f}}, p::PushClip{{40, 30, 100, 80}, {18, 8, 4, 4, 30, 12, 0, 0}},
          p::Fill{{0, 0, 160, 120}, {}, red}, p::PushClip{{60, 50, 60, 40}, radii(0)}, p::Fill{{0, 0, 160, 120}, {}, blue}, p::PopClip{},
          p::PopClip{}, p::PopTransform{}, p::PopClip{}},
         false);
    same("bordes dentro de un recorte redondeado",
         {bg, p::PushClip{{15, 12, 125, 92}, radii(20)},
          border({5, 5, 80, 60}, 6, AETHER_BORDER_STYLE_SOLID, red),
          with_radii(border({60, 40, 95, 75}, {4, 6, 3, 8}, {AETHER_BORDER_STYLE_DASHED, AETHER_BORDER_STYLE_DOTTED, AETHER_BORDER_STYLE_DOUBLE,
                                                             AETHER_BORDER_STYLE_GROOVE}, {black, red, blue, black}), radii(14)),
          with_radii(border({20, 70, 40, 40}, 5, AETHER_BORDER_STYLE_DOTTED, blue), radii(12)), p::PopClip{}},
         false);
    same("capa dentro de un recorte redondeado",
         {bg, p::PushClip{{10.5f, 10.5f, 120, 90}, {25, 25, 10, 10, 25, 25, 10, 10}}, p::BeginOpacity{1, 0, .5f},
          p::Fill{{0, 0, 160, 120}, {}, red}, p::Fill{{30, 30, 60, 40}, radii(8), blue}, p::EndOpacity{1},
          p::PushScroll{3, 0, 12.5}, p::Fill{{50, 50, 100, 60}, {}, {0, .6f, .2f, .7f}}, p::PopScroll{}, p::PopClip{}},
         false);
  }
  // T6.6: degradados lineales. Ninguna es exacta: la GPU interpola en float
  // y la CPU en double, así que un byte puede caer al otro lado del redondeo.
  {
    const auto grad = [](p::Rect rect, p::Rect area, float dx, float dy, std::vector<p::GradientStop> stops, p::Radii r = {}, float opacity = 1) {
      p::LinearGradientFill g;
      g.rect = rect;
      g.gradient_rect = area;
      g.radii = r;
      g.direction_x = dx;
      g.direction_y = dy;
      g.opacity = opacity;
      g.stops = std::move(stops);
      return g;
    };
    const p::Color red{1, 0, 0, 1}, blue{0, 0, 1, 1}, clear{0, 1, 0, 0}, half{1, .8f, 0, .5f};
    const std::vector<p::GradientStop> two{{0, red}, {1, blue}};
    same("degradado horizontal", {bg, grad({10, 10, 140, 30}, {10, 10, 140, 30}, 1, 0, two)}, false);
    same("degradado vertical y diagonal",
         {bg, grad({10, 10, 60, 100}, {10, 10, 60, 100}, 0, 1, {{0, red}, {.5f, half}, {1, blue}}),
          grad({80.5f, 10.25f, 70.3f, 90.6f}, {80.5f, 10.25f, 70.3f, 90.6f}, .7071f, -.7071f, {{0, half}, {.3f, blue}, {1, clear}})},
         false);
    same("degradado con paradas duras",
         {bg, grad({10, 10, 140, 40}, {10, 10, 140, 40}, 1, 0, {{0, red}, {.5f, red}, {.5f, blue}, {1, blue}}),
          grad({10.5f, 60.5f, 140, 40}, {10.5f, 60.5f, 140, 40}, .6f, .8f, {{.25f, half}, {.25f, blue}, {.75f, blue}, {.75f, red}})},
         false);
    same("degradado de paradas iguales y caja propia",
         {bg, grad({10, 10, 60, 40}, {10, 10, 60, 40}, 1, 0, {{.5f, half}, {.5f, half}}),
          grad({80, 10, 70, 100}, {40, -20, 150, 160}, -.2873f, .9578f, two)},
         false);
    same("degradado con radios",
         {bg, grad({10, 10, 60, 40}, {10, 10, 60, 40}, 1, 0, two, radii(12)),
          grad({80.5f, 12.25f, 70, 50}, {80.5f, 12.25f, 70, 50}, 0, 1, {{0, half}, {1, blue}}, radii(25)),
          grad({10.5f, 60.5f, 130, 50}, {10.5f, 60.5f, 130, 50}, .8944f, .4472f, {{0, red}, {.5f, red}, {.5f, blue}, {1, clear}}, {20, 10, 4, 4, 30, 15, 0, 0})},
         false);
    same("degradado con opacidad y en una capa",
         {bg, grad({10, 10, 140, 40}, {10, 10, 140, 40}, 1, 0, two, {}, .5f), p::BeginOpacity{1, 0, .6f},
          grad({20.5f, 40.5f, 100, 60}, {20.5f, 40.5f, 100, 60}, 0, 1, {{0, half}, {1, blue}}, radii(10), .8f), p::EndOpacity{1}},
         false);
    same("degradado recortado y trasladado",
         {bg, p::PushClip{{15.5f, 12.25f, 120, 80}, {20, 20, 8, 8, 20, 20, 8, 8}}, grad({0, 0, 160, 120}, {0, 0, 160, 120}, .7071f, .7071f, two),
          p::PushTransform{{1, 0, 0, 1, 7.5f, -3.25f}}, p::PushClip{{30, 30, 60, 60}, radii(0)},
          grad({20, 20, 100, 100}, {20, 20, 100, 100}, 0, 1, {{0, half}, {.5f, red}, {1, blue}}, radii(10)), p::PopClip{}, p::PopTransform{}, p::PopClip{},
          p::PushScroll{3, 0, 12.5}, grad({100, 80, 50, 50}, {100, 80, 50, 50}, -1, 0, two, radii(4)), p::PopScroll{}},
         false);
  }
  // Degradados aleatorios con rellenos y recortes alrededor.
  Random grnd{2718};
  for (int scene = 0; scene < random_count / 3; ++scene) {
    std::vector<p::Command> cmds{bg};
    bool clipped = false;
    const int count = 2 + int(grnd.next() % 5);
    for (int i = 0; i < count; ++i) {
      const float x = grnd.range(-20, 140), y = grnd.range(-20, 100), w = grnd.range(4, 90), h = grnd.range(4, 70);
      const auto kind = grnd.next() % 6;
      if (kind == 0) { cmds.push_back(p::Fill{{x, y, w, h}, {}, grnd.color()}); continue; }
      if (kind == 1 && !clipped) {
        const float r = grnd.range(0, std::min(w + 40, h + 40) / 2);
        cmds.push_back(p::PushClip{{x, y, w + 40, h + 40}, radii(r)});
        clipped = true;
        continue;
      }
      p::LinearGradientFill g;
      g.rect = {x, y, w, h};
      const float gx = x + grnd.range(-10, 10), gy = y + grnd.range(-10, 10);
      g.gradient_rect = {gx, gy, w + grnd.range(-3, 30), h + grnd.range(-3, 30)};
      const float angle = grnd.range(0, 6.2831853f);
      g.direction_x = std::cos(angle);
      g.direction_y = std::sin(angle);
      g.opacity = grnd.next() % 3 == 0 ? grnd.range(.2f, 1) : 1;
      const int stops = 2 + int(grnd.next() % 3);
      float offset = 0;
      for (int k = 0; k < stops; ++k) {
        offset = grnd.next() % 4 == 0 ? offset : std::min(1.0f, offset + grnd.range(0, .6f));
        g.stops.push_back({offset, grnd.color()});
      }
      const auto shape = grnd.next() % 3;
      const float m = std::min(w, h) / 2;
      if (shape == 1) g.radii = radii(grnd.range(0, m));
      else if (shape == 2) {
        const float a = grnd.range(0, m), b = grnd.range(0, m), c = grnd.range(0, m), d = grnd.range(0, m);
        g.radii = {a, b, c, d, a, d, c, b};
      }
      cmds.push_back(std::move(g));
    }
    if (clipped) cmds.push_back(p::PopClip{});
    out.push_back({"degradados aleatorios " + std::to_string(scene), std::move(cmds), false, 1});
  }
  // T6.7: sombras exteriores rectangulares. Ninguna es exacta: la GPU usa la
  // primitiva de la gaussiana en float y la CPU una cuadratura en double.
  {
    const auto shadow = [](p::Rect r, float dx, float dy, float blur, float spread, p::Color c) {
      return p::BoxShadow{r, {}, {dx, dy, blur, spread, c, 0}};
    };
    const p::Color ink{0, 0, 0, .6f}, blue{.1f, .2f, .7f, .9f}, warm{.9f, .4f, .1f, .5f};
    same("sombra sin desenfoque",
         {bg, shadow({20, 20, 50, 30}, 3, 4, 0, 2, ink), p::Fill{{20, 20, 50, 30}, {}, {1, 1, 1, 1}},
          shadow({90.5f, 15.25f, 40.5f, 30.75f}, -2.5f, 3.25f, 0, -1.5f, blue)},
         false);
    same("sombras desenfocadas",
         {bg, shadow({20, 20, 50, 30}, 3, 4, 4, 0, ink), p::Fill{{20, 20, 50, 30}, {}, {1, 1, 1, 1}},
          shadow({90.5f, 15.25f, 40.5f, 30.75f}, -2.5f, 6.25f, 10, 2.5f, blue), shadow({30.25f, 70.5f, 90, 30}, 0, 0, 30, -4, warm),
          shadow({120, 80, 20, 20}, 5, 5, 1, 0, ink)},
         false);
    same("sombra que cubre el elemento y sombra vacía",
         {bg, shadow({40, 30, 60, 40}, 0, 0, 64, 10, warm), shadow({10, 10, 8, 8}, 2, 2, 6, -5, ink), shadow({60, 50, 20, 20}, 40, 30, 8, 0, blue)},
         false);
    same("sombras bajo recortes con radio",
         {bg, p::PushClip{{15.5f, 12.25f, 120, 80}, radii(24)}, shadow({20, 20, 110, 70}, 4, 6, 12, 3, ink),
          p::PushClip{{30, 30, 90, 60}, {30, 10, 20, 0, 15, 25, 10, 0}}, shadow({35.5f, 35.25f, 70, 40}, -6, 8, 16, 4, blue),
          shadow({50, 60, 30, 20}, 0, 0, 0, 6, warm), p::PopClip{}, p::PopClip{}},
         false);
    same("sombra en una capa, trasladada y desplazada",
         {bg, p::BeginOpacity{1, 0, .6f}, p::PushTransform{{1, 0, 0, 1, 7.5f, -3.25f}}, shadow({20, 20, 60, 40}, 3, 3, 8, 1, blue),
          p::Fill{{20, 20, 60, 40}, {}, {1, 1, 1, 1}}, p::PopTransform{}, p::EndOpacity{1}, p::PushScroll{3, 0, 12.5f},
          shadow({90, 60, 50, 40}, -4, 4, 20, 0, ink), p::PopScroll{}},
         false);
  }
  // Sombras aleatorias con rellenos y, a veces, un recorte con radio.
  Random srnd{1618};
  for (int scene = 0; scene < random_count / 3; ++scene) {
    std::vector<p::Command> cmds{bg};
    bool clipped = false;
    const int count = 2 + int(srnd.next() % 5);
    for (int i = 0; i < count; ++i) {
      const float x = srnd.range(-20, 140), y = srnd.range(-20, 100), w = srnd.range(4, 90), h = srnd.range(4, 70);
      const auto kind = srnd.next() % 6;
      if (kind == 0) { cmds.push_back(p::Fill{{x, y, w, h}, {}, srnd.color()}); continue; }
      if (kind == 1 && !clipped) {
        if (srnd.next() % 2) cmds.push_back(p::PushClip{{x, y, w + 40, h + 40}, radii(srnd.range(0, std::min(w + 40, h + 40) / 2))});
        else {
          const float m = std::min(w + 40, h + 40) / 2;
          const float a = srnd.range(0, m), b = srnd.range(0, m), c = srnd.range(0, m), d = srnd.range(0, m);
          cmds.push_back(p::PushClip{{x, y, w + 40, h + 40}, {a, b, c, d, b, a, d, c}});
        }
        clipped = true;
        continue;
      }
      const float blur = srnd.next() % 4 == 0 ? 0.0f : srnd.range(1, 48);
      const float spread = srnd.next() % 3 == 0 ? 0.0f : srnd.range(-6, 10);
      cmds.push_back(p::BoxShadow{{x, y, w, h}, {}, {srnd.range(-15, 15), srnd.range(-15, 15), blur, spread, srnd.color(), 0}});
      if (srnd.next() % 2) cmds.push_back(p::Fill{{x, y, w, h}, {}, srnd.color()});
    }
    if (clipped) cmds.push_back(p::PopClip{});
    out.push_back({"sombras aleatorias " + std::to_string(scene), std::move(cmds), false, 1});
  }
  // T6.7, segunda parte: sombras exteriores con radios (rounded_shadow.h de la
  // CPU). Fijas y aleatorias con su propia semilla; sin recortes con radio, que
  // la GPU rechaza con estas sombras.
  {
    const auto rshadow = [](p::Rect r, p::Radii k, float dx, float dy, float blur, float spread, p::Color c) {
      return p::BoxShadow{r, k, {dx, dy, blur, spread, c, 0}};
    };
    const p::Color ink{0, 0, 0, .6f}, blue{.1f, .2f, .7f, .9f}, warm{.9f, .4f, .1f, .5f}, white{1, 1, 1, 1};
    same("sombras con radios",
         {bg, rshadow({20, 20, 60, 40}, radii(8), 0, 2, 8, 0, ink), p::Fill{{20, 20, 60, 40}, radii(8), white},
          rshadow({100.5f, 15.25f, 45.5f, 30.75f}, {12, 4, 0, 9, 6, 12, 0, 3}, -2.5f, 3.25f, 10, 2.5f, blue),
          rshadow({30.25f, 75.5f, 70, 24}, radii(12), 1, 1, 3, -4, warm), rshadow({120, 70, 30, 30}, radii(15), 4, 4, 30, 6, ink)},
         false);
    same("sombras con radios sin desenfoque",
         {bg, rshadow({20, 20, 60, 40}, radii(10), 3, 4, 0, 2, ink), p::Fill{{20, 20, 60, 40}, radii(10), white},
          rshadow({100.5f, 15.25f, 45.5f, 30.75f}, {14, 3, 0, 9, 6, 12, 0, 3}, -2.5f, 3.25f, 0, -1.5f, blue)},
         false);
    same("sombras con radios grandes y pequeños",
         {bg, rshadow({30, 25, 90, 60}, radii(30), 0, 0, 2, 0, ink), rshadow({140, 20, 40, 40}, radii(20), 5, 8, 64, 10, warm),
          rshadow({20, 100, 30, 10}, {2, 1, 2, 1, 1, 2, 1, 2}, 0, 1, 1, 0, blue), rshadow({70, 95, 50, 20}, radii(4), 0, 0, 6, -2, ink)},
         false);
    same("sombra con radios en una capa, trasladada y desplazada",
         {bg, p::BeginOpacity{1, 0, .6f}, p::PushTransform{{1, 0, 0, 1, 7.5f, -3.25f}}, rshadow({20, 20, 60, 40}, radii(9), 3, 3, 8, 1, blue),
          p::Fill{{20, 20, 60, 40}, radii(9), white}, p::PopTransform{}, p::EndOpacity{1}, p::PushClip{{10, 10, 150, 100}, {}},
          p::PushScroll{3, 0, 12.5f}, rshadow({90, 60, 50, 40}, radii(14), -4, 4, 20, 0, ink), p::PopScroll{}, p::PopClip{}},
         false);
  }
  // Sombras con radios bajo recortes con radio que no tocan ningún píxel de
  // ellas: la CPU las calcula sin el recorte y la GPU también. Una tarjeta en
  // un panel redondeado con margen, anidados, elípticos y con desplazamiento.
  {
    const auto rshadow = [](p::Rect r, p::Radii k, float dx, float dy, float blur, float spread, p::Color c) {
      return p::BoxShadow{r, k, {dx, dy, blur, spread, c, 0}};
    };
    const p::Color ink{0, 0, 0, .5f}, blue{.1f, .2f, .7f, .8f}, white{1, 1, 1, 1}, panel{.94f, .95f, .97f, 1};
    same("sombras con radios bajo recorte con radio",
         {bg, p::PushClip{{4, 4, 152, 112}, radii(16)}, p::Fill{{4, 4, 152, 112}, {}, panel},
          rshadow({30, 28, 60, 40}, radii(8), 0, 2, 6, 0, ink), p::Fill{{30, 28, 60, 40}, radii(8), white},
          rshadow({100.5f, 30.25f, 35.5f, 50.75f}, {10, 4, 0, 6, 6, 10, 0, 3}, -1.5f, 2.25f, 4, 1, blue), p::PopClip{}},
         false);
    same("sombras con radios bajo recortes con radio anidados y desplazados",
         {bg, p::PushClip{{2, 2, 156, 116}, {20, 10, 8, 8, 14, 12, 6, 6}}, p::PushTransform{{1, 0, 0, 1, 3.5f, -2.25f}},
          p::PushClip{{10, 12, 140, 96}, radii(12)}, p::PushScroll{3, 0, 6.5f},
          rshadow({40, 40, 70, 40}, radii(10), 2, 3, 8, -1, ink), p::Fill{{40, 40, 70, 40}, radii(10), white}, p::PopScroll{},
          p::PopClip{}, p::PopTransform{}, p::PopClip{}},
         false);
  }
  // Sombras con radios que un recorte con radio corta: la CPU las calcula en el
  // dispositivo, con el recorte, y la GPU usa esos mismos bytes en baldosas.
  {
    const auto rshadow = [](p::Rect r, p::Radii k, float dx, float dy, float blur, float spread, p::Color c) {
      return p::BoxShadow{r, k, {dx, dy, blur, spread, c, 0}};
    };
    const p::Color ink{0, 0, 0, .5f}, blue{.1f, .2f, .6f, .8f}, white{1, 1, 1, 1}, panel{.94f, .95f, .97f, 1};
    same("sombras con radios cortadas por un recorte con radio",
         {bg, p::PushClip{{10, 10, 100, 90}, radii(12)}, rshadow({40, 40, 60, 50}, radii(6), 3, 4, 4, 1, blue), p::PopClip{},
          p::PushClip{{24, 24, 120, 70}, radii(12)}, p::Fill{{24, 24, 120, 70}, {}, panel}, rshadow({20, 20, 80, 40}, radii(10), 0, 2, 6, 0, ink),
          p::Fill{{20, 20, 80, 40}, radii(10), white}, p::PopClip{}},
         false);
    same("sombras con radios cortadas por recortes elípticos y anidados",
         {bg, p::PushClip{{6, 8, 148, 104}, {24, 12, 6, 18, 10, 30, 14, 8}}, p::PushTransform{{1, 0, 0, 1, 2.5f, 1.25f}},
          p::PushClip{{12, 14, 120, 80}, radii(16)}, rshadow({8, 10, 70, 50}, {14, 8, 4, 10, 6, 12, 2, 9}, -2, 3, 10, 2, ink),
          rshadow({90.5f, 60.25f, 50, 40}, radii(12), 4, 4, 0, 1.5f, blue), p::PopClip{}, p::PopTransform{}, p::PopClip{}},
         false);
    same("sombra con radios grande cortada por un recorte con radio",
         {bg, p::PushClip{{20, 15, 120, 90}, radii(30)}, rshadow({10, 5, 140, 110}, radii(20), 0, 0, 24, 4, ink), p::PopClip{}}, false);
  }
  // T4.2: desenfoque menor que 1 px (la CPU, en forma cerrada), rectas y con radios.
  {
    const p::Color ink{0, 0, 0, .6f}, blue{.1f, .2f, .7f, .9f}, white{1, 1, 1, 1};
    same("sombras con desenfoque menor que un pixel",
         {bg, p::BoxShadow{{20, 20, 60, 40}, {}, {2, 3, .5f, 0, ink, 0}}, p::Fill{{20, 20, 60, 40}, {}, white},
          p::BoxShadow{{100.5f, 15.25f, 45.5f, 30.75f}, {}, {-1.5f, 2.25f, .1f, 1.5f, blue, 0}},
          p::BoxShadow{{30.25f, 75.5f, 70, 24}, radii(10), {1, 2, .75f, 0, ink, 0}}, p::Fill{{30.25f, 75.5f, 70, 24}, radii(10), white},
          p::BoxShadow{{120, 70, 30, 30}, {12, 4, 0, 9, 6, 12, 0, 3}, {3, 3, .25f, 2, blue, 0}}},
         false);
  }
  Random shrnd{2718};
  for (int scene = 0; scene < random_count / 3; ++scene) {
    std::vector<p::Command> cmds{bg};
    const int count = 2 + int(shrnd.next() % 4);
    for (int i = 0; i < count; ++i) {
      const float x = shrnd.range(-20, 140), y = shrnd.range(-20, 100), w = shrnd.range(6, 90), h = shrnd.range(6, 70);
      const float m = std::min(w, h) / 2;
      p::Radii k{};
      const auto shape = shrnd.next() % 3;
      if (shape == 0) k = radii(shrnd.range(0, m));
      else {
        const float a = shrnd.range(0, m), b = shrnd.range(0, m), c = shrnd.range(0, m), d = shrnd.range(0, m);
        k = shape == 1 ? p::Radii{a, b, c, d, a, b, c, d} : p::Radii{a, b, c, d, d, c, b, a};
      }
      const float blur = shrnd.next() % 4 == 0 ? 0.0f : shrnd.range(1, 40);
      const float spread = shrnd.next() % 3 == 0 ? 0.0f : shrnd.range(-6, 10);
      cmds.push_back(p::BoxShadow{{x, y, w, h}, k, {shrnd.range(-12, 12), shrnd.range(-12, 12), blur, spread, shrnd.color(), 0}});
      if (shrnd.next() % 2) cmds.push_back(p::Fill{{x, y, w, h}, k, shrnd.color()});
    }
    out.push_back({"sombras con radios aleatorias " + std::to_string(scene), std::move(cmds), false, 1});
  }
  // Sombras con radios bajo recortes con radio aleatorios (uno o dos, con
  // radios uniformes o por esquina): cortadas o no, la GPU las pinta.
  Random scrnd{8128};
  for (int scene = 0; scene < random_count / 3; ++scene) {
    std::vector<p::Command> cmds{bg};
    const int depth = 1 + int(scrnd.next() % 2);
    for (int d = 0; d < depth; ++d) {
      const float x = scrnd.range(-10, 60), y = scrnd.range(-10, 40), w = scrnd.range(40, 150), h = scrnd.range(30, 110);
      const float m = std::min(w, h) / 2;
      p::Radii k = radii(scrnd.range(1, m));
      if (scrnd.next() % 2) {
        const float a = scrnd.range(0, m), b = scrnd.range(0, m), c = scrnd.range(0, m), e = scrnd.range(0, m);
        k = p::Radii{a, b, c, e, e, c, b, a};
      }
      cmds.push_back(p::PushClip{{x, y, w, h}, k});
    }
    const int count = 1 + int(scrnd.next() % 3);
    for (int i = 0; i < count; ++i) {
      const float x = scrnd.range(-20, 130), y = scrnd.range(-20, 90), w = scrnd.range(8, 90), h = scrnd.range(8, 70);
      const float m = std::min(w, h) / 2;
      const p::Radii k = scrnd.next() % 2 ? radii(scrnd.range(1, m)) : p::Radii{scrnd.range(0, m), scrnd.range(0, m), scrnd.range(0, m), scrnd.range(0, m),
                                                                                    scrnd.range(0, m), scrnd.range(0, m), scrnd.range(0, m), scrnd.range(0, m)};
      const float blur = scrnd.next() % 4 == 0 ? 0.0f : scrnd.range(1, 30);
      const float spread = scrnd.next() % 3 == 0 ? 0.0f : scrnd.range(-4, 8);
      cmds.push_back(p::BoxShadow{{x, y, w, h}, k, {scrnd.range(-10, 10), scrnd.range(-10, 10), blur, spread, scrnd.color(), 0}});
      if (scrnd.next() % 2) cmds.push_back(p::Fill{{x, y, w, h}, k, scrnd.color()});
    }
    for (int d = 0; d < depth; ++d) cmds.push_back(p::PopClip{});
    out.push_back({"sombras con radios bajo recortes con radio aleatorios " + std::to_string(scene), std::move(cmds), false, 1});
  }
  // Recortes con radio aleatorios: hasta tres anidados, con traslaciones, y
  // dentro rellenos, trazos y bordes.
  Random crnd{5150};
  for (int scene = 0; scene < random_count / 2; ++scene) {
    std::vector<p::Command> cmds{bg};
    const auto grid = [](float v) { return std::round(v * 64) / 64; };
    const int depth = 1 + int(crnd.next() % 3);
    std::vector<p::Command> closing;
    for (int d = 0; d < depth; ++d) {
      if (crnd.next() % 3 == 0) {
        const float tx = grid(crnd.range(-12, 12)), ty = grid(crnd.range(-12, 12));
        cmds.push_back(p::PushTransform{{1, 0, 0, 1, tx, ty}});
        closing.push_back(p::PopTransform{});
      }
      const float x = grid(crnd.range(-10, 90)), y = grid(crnd.range(-10, 70)), w = grid(crnd.range(20, 140)), h = grid(crnd.range(20, 100));
      float r[8];
      const int kind = int(crnd.next() % 4);
      if (kind == 0) { for (float& v : r) v = 0; }
      else if (kind == 1) { const float u = grid(crnd.range(1, std::min(w, h) / 2)); for (float& v : r) v = u; }
      else {
        for (float& v : r) v = crnd.next() % 5 == 0 ? 0.0f : grid(crnd.range(0, 40));
        const auto fit = [&](int a, int b, float side) {
          if (r[a] + r[b] > side) { const float k = side / (r[a] + r[b]); r[a] = grid(r[a] * k * .99f); r[b] = grid(r[b] * k * .99f); }
        };
        fit(0, 2, w); fit(6, 4, w); fit(1, 7, h); fit(3, 5, h);
      }
      cmds.push_back(p::PushClip{{x, y, w, h}, {r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]}});
      closing.push_back(p::PopClip{});
    }
    const int count = 2 + int(crnd.next() % 4);
    for (int i = 0; i < count; ++i) {
      const float x = grid(crnd.range(-20, float(width))), y = grid(crnd.range(-20, float(height))), w = grid(crnd.range(6, 120)),
                  h = grid(crnd.range(6, 90));
      const float rad = crnd.next() % 2 ? 0.0f : grid(crnd.range(0, std::min(w, h) / 2));
      const auto col = crnd.color();
      switch (crnd.next() % 4) {
        case 0: cmds.push_back(p::Fill{{x, y, w, h}, radii(rad), col}); break;
        case 1: cmds.push_back(p::Stroke{{x, y, w, h}, radii(rad), grid(crnd.range(.5f, 6)), col}); break;
        case 2: {
          const float t = grid(crnd.range(.5f, std::min(w, h) / 4));
          static constexpr int styles[]{AETHER_BORDER_STYLE_SOLID, AETHER_BORDER_STYLE_DOUBLE, AETHER_BORDER_STYLE_DASHED, AETHER_BORDER_STYLE_RIDGE};
          cmds.push_back(with_radii(border({x, y, w, h}, t, styles[crnd.next() % 4], col), radii(rad)));
          break;
        }
        default: cmds.push_back(p::Fill{{x, y, w, h}, {}, col}); break;
      }
    }
    for (auto it = closing.rbegin(); it != closing.rend(); ++it) cmds.push_back(*it);
    out.push_back({"recortes con radio aleatorios " + std::to_string(scene), std::move(cmds), false, 1});
  }
  // T6.8: imágenes (tramos de DRAW_BACKGROUND_IMAGE ya resueltos), escaladas,
  // recortadas, con opacidad, en mosaico, dentro de recortes con y sin radio
  // y en capas. Otra semilla.
  {
    const auto pic = test_image(7, 5, 1), photo = test_image(32, 24, 2), dot = test_image(1, 1, 3);
    const auto img = [](std::shared_ptr<const p::DecodedImage> i, p::Rect d, p::Rect src, float op) { return p::Image{d, src, op, std::move(i)}; };
    same("imagenes escaladas",
         {bg, img(pic, {10, 10, 70, 50}, {0, 0, 7, 5}, 1), img(pic, {90.25f, 12.5f, 33.5f, 21.75f}, {1, 1, 5, 3}, 1),
          img(photo, {20, 70, 16, 12}, {0, 0, 32, 24}, .6f), img(photo, {50, 68.5f, 64, 48}, {4, 2, 20, 14}, 1),
          img(dot, {125, 70, 20, 20}, {0, 0, 1, 1}, .8f)},
         false);
    std::vector<p::Command> tiles{bg};
    for (int j = 0; j < 4; ++j)
      for (int i = 0; i < 6; ++i) tiles.push_back(img(pic, {5.5f + 21 * float(i), 4.25f + 15 * float(j), 21, 15}, {0, 0, 7, 5}, 1));
    same("imagenes en mosaico", std::move(tiles), false);
    same("imagenes recortadas",
         {bg, p::PushClip{{20.5f, 15.25f, 80, 50}, {}}, img(photo, {10, 10, 100, 70}, {0, 0, 32, 24}, 1), p::PopClip{},
          p::PushClip{{100, 20, 50, 60}, radii(14)}, img(pic, {95, 15, 60, 70}, {0, 0, 7, 5}, .9f), p::PopClip{},
          p::PushClip{{30, 72, 60, 24}, {10, 3, 0, 8, 6, 10, 0, 4}}, img(photo, {25, 70, 70, 30}, {2, 2, 28, 12}, 1), p::PopClip{}},
         false);
    same("imagenes en una capa, trasladadas",
         {bg, p::BeginOpacity{1, 0, .7f}, p::PushTransform{{1, 0, 0, 1, 6.5f, -2.25f}}, img(photo, {20, 20, 64, 48}, {0, 0, 32, 24}, 1),
          p::PopTransform{}, p::EndOpacity{1}, p::PushScroll{3, 0, 7.5f}, img(pic, {100, 40, 35, 25}, {0, 0, 7, 5}, .5f), p::PopScroll{}},
         false);
  }
  Random irnd{31415};
  for (int scene = 0; scene < random_count / 3; ++scene) {
    std::vector<p::Command> cmds{bg};
    const auto picture = test_image(1 + int(irnd.next() % 40), 1 + int(irnd.next() % 30), 10 + std::uint32_t(scene));
    const float iw = float(picture->width), ih = float(picture->height);
    bool clipped = false;
    const int count = 2 + int(irnd.next() % 5);
    for (int i = 0; i < count; ++i) {
      const float x = irnd.range(-20, 140), y = irnd.range(-20, 100), w = irnd.range(2, 90), h = irnd.range(2, 70);
      const auto kind = irnd.next() % 5;
      if (kind == 0) { cmds.push_back(p::Fill{{x, y, w, h}, {}, irnd.color()}); continue; }
      if (kind == 1 && !clipped) {
        cmds.push_back(p::PushClip{{x, y, w + 30, h + 30}, radii(irnd.range(0, std::min(w + 30, h + 30) / 2))});
        clipped = true;
        continue;
      }
      const float sx = irnd.range(0, iw - 1), sy = irnd.range(0, ih - 1);
      const float sw = irnd.range(.5f, iw - sx), sh = irnd.range(.5f, ih - sy);
      const float op = irnd.next() % 3 == 0 ? irnd.range(.2f, 1) : 1;
      cmds.push_back(p::Image{{x, y, w, h}, {sx, sy, sw, sh}, op, picture});
    }
    if (clipped) cmds.push_back(p::PopClip{});
    out.push_back({"imagenes aleatorias " + std::to_string(scene), std::move(cmds), false, 1});
  }
  // T6.11: filtros de fondo sobre franjas, un degradado y formas con radio.
  {
    using Steps = std::vector<p::FilterStep>;
    constexpr int blur = 0, bright = 1, contrast = 2, saturate = 3;
    const auto behind = [&] {
      std::vector<p::Command> c{bg};
      p::LinearGradientFill g{};
      g.rect = g.gradient_rect = {0, 0, 90, 60};
      g.direction_x = .8f; g.direction_y = .6f;
      g.stops = {{0, {.9f, .1f, .2f, 1}}, {1, {.1f, .3f, .9f, 1}}};
      c.push_back(g);
      for (int i = 0; i < 12; ++i) c.push_back(p::Fill{{float(4 + 13 * i), 50, 6, 55}, {}, {i % 2 ? .1f : .9f, .2f, .5f, 1}});
      c.push_back(p::Fill{{95, 10, 50, 50}, radii(20), {.05f, .6f, .3f, .7f}});
      return c;
    };
    const auto filter = [](p::Rect r, p::Radii q, Steps steps) { return p::BackdropFilter{r, q, std::move(steps)}; };
    const auto over = [&](std::string name, std::vector<p::Command> extra, float dpi = 1) {
      auto c = behind();
      c.insert(c.end(), extra.begin(), extra.end());
      out.push_back({std::move(name), std::move(c), false, dpi});
    };
    const p::Rect panel{30, 20, 90, 70};
    for (const float size : {1.f, 4.f, 7.5f, 8.f, 12.f, 20.f, 40.f, 90.f})
      over("filtro de fondo blur " + std::to_string(size), {filter(panel, radii(12), {{blur, size}}), p::Fill{panel, radii(12), {1, 1, 1, .3f}}});
    over("filtro de fondo brightness", {filter(panel, radii(12), {{bright, .5f}}), filter({5, 95, 40, 20}, {}, {{bright, 1.7f}})});
    over("filtro de fondo contrast", {filter(panel, radii(12), {{contrast, .4f}}), filter({5, 95, 40, 20}, {}, {{contrast, 2}})});
    over("filtro de fondo saturate", {filter(panel, radii(12), {{saturate, 0}}), filter({5, 95, 40, 20}, {}, {{saturate, 2.5f}})});
    over("filtro de fondo con los cuatro", {filter(panel, {14, 6, 0, 0, 20, 12, 8, 8}, {{bright, 1.1f}, {contrast, .9f}, {blur, 14}, {saturate, 1.8f}, {bright, .9f}})});
    over("filtro de fondo fraccionario y fuera", {filter({-15.5f, -8.25f, 60, 50}, radii(9), {{blur, 10}}), filter({120.25f, 80.5f, 70, 70}, {}, {{blur, 3}})});
    over("filtro de fondo a sangre", {filter({0, 0, float(width), float(height)}, {}, {{blur, 16}})});
    over("filtro de fondo bajo recortes", {p::PushClip{{40, 15, 60, 60}, radii(18)}, filter(panel, radii(12), {{blur, 9}}), p::PopClip{},
                                          p::PushClip{{10.5f, 80.25f, 50, 30}, {}}, filter({0, 70, 90, 45}, {}, {{saturate, 0}, {blur, 5}}), p::PopClip{}});
    over("filtros de fondo encadenados", {filter(panel, radii(12), {{blur, 8}}), p::Fill{{50, 40, 30, 30}, radii(5), {1, 0, 0, 1}},
                                         filter({40, 30, 60, 50}, radii(6), {{blur, 6}}), filter({60, 10, 60, 50}, {}, {{contrast, 1.5f}})});
    p::BoxShadow drop{};
    drop.rect = panel;
    drop.radii = radii(12);
    drop.shadow = {0, 5, 12, 0, {0, 0, 0, .5f}, 0};
    over("filtro de fondo en su grupo", {p::BeginOpacity{1, 0, .6f}, filter(panel, radii(12), {{blur, 9}}), p::Fill{panel, radii(12), {1, 1, 1, .4f}}, p::EndOpacity{1}});
    over("filtro de fondo en su grupo, con sombra", {p::BeginOpacity{1, 0, .8f}, drop, filter(panel, radii(12), {{blur, 9}}), p::Fill{panel, radii(12), {1, 1, 1, .4f}}, p::EndOpacity{1}});
    over("filtro de fondo en el grupo de un antepasado",
         {p::BeginOpacity{1, 0, .7f}, p::Fill{{20, 15, 80, 60}, {}, {.2f, .4f, .9f, 1}}, filter(panel, radii(12), {{blur, 7}}),
          p::BeginOpacity{2, 1, .9f}, filter({60, 60, 60, 40}, {}, {{bright, .6f}}), p::EndOpacity{2}, p::EndOpacity{1}});
  }
  // Otra semilla: paneles al azar.
  Random frnd{61109};
  for (int scene = 0; scene < random_count / 3; ++scene) {
    std::vector<p::Command> cmds{bg};
    std::uint64_t group = 0;
    bool open = false;
    const int count = 5 + int(frnd.next() % 7);
    for (int i = 0; i < count; ++i) {
      const float w = frnd.range(6, 110), h = frnd.range(6, 90), x = frnd.range(-20, 130), y = frnd.range(-20, 95);
      const float rad = frnd.next() % 2 ? frnd.range(0, std::min(w, h) / 2 - .01f) : 0;
      const auto kind = frnd.next() % 5;
      if (kind == 4) {
        if (open) cmds.push_back(p::EndOpacity{group});
        else cmds.push_back(p::BeginOpacity{++group, 0, frnd.range(.3f, 1)});
        open = !open;
      } else if (kind >= 2 && i > 1) {
        p::BackdropFilter f{{x, y, w, h}, radii(rad), {}};
        if (frnd.next() % 4 == 0) f.steps.push_back({1 + int(frnd.next() % 3), frnd.range(.2f, 2)});
        if (frnd.next() % 5) f.steps.push_back({0, frnd.range(.5f, 45)});
        if (frnd.next() % 3 == 0) f.steps.push_back({1 + int(frnd.next() % 3), frnd.range(.2f, 2)});
        if (f.steps.empty()) f.steps.push_back({3, 0});
        cmds.push_back(std::move(f));
      } else cmds.push_back(p::Fill{{x, y, w, h}, radii(rad), frnd.color()});
    }
    if (open) cmds.push_back(p::EndOpacity{group});
    out.push_back({"filtros de fondo aleatorios " + std::to_string(scene), std::move(cmds), false, 1});
  }
  return out;
}

// ---- Texto (T6.5) -------------------------------------------------------
//
// Fuentes sintéticas (bytes distintos, así su identidad también lo es) y
// máscaras A8 aleatorias para cada glifo 1..3 y cada fase de 1/4 de píxel:
// las posiciones de las escenas van en cuartos de píxel, así que solo hacen
// falta las fases 0, 16, 32 y 48.
struct TextKit {
  std::shared_ptr<const text::FontInstance> fonts[2];
  std::vector<Mask> masks;
};
inline TextKit text_kit() {
  TextKit kit;
  for (int f = 0; f < 2; ++f)
    kit.fonts[f] = std::make_shared<const text::FontInstance>(std::vector<std::uint8_t>{std::uint8_t(1 + f)}, "SYNTHETIC_NOT_A_FONT", 0,
                                                              640 + 64 * f, 0);
  Random rnd{2468};
  for (int f = 0; f < 2; ++f)
    for (unsigned id = 1; id <= 3; ++id)
      for (unsigned py = 0; py < 64; py += 16)
        for (unsigned px = 0; px < 64; px += 16) {
          const std::uint32_t w = 3 + rnd.next() % 10, h = 4 + rnd.next() % 11, stride = w + rnd.next() % 3;
          const std::int32_t left = std::int32_t(rnd.next() % 5) - 2, top = 6 + std::int32_t(rnd.next() % 7);
          std::vector<std::uint8_t> bytes(std::size_t(stride) * h);
          for (auto& b : bytes) {
            const auto v = rnd.next() % 8;
            b = v == 0 ? 0 : v == 1 ? 255 : std::uint8_t(rnd.next() % 256);
          }
          kit.masks.push_back(std::make_shared<const text::GlyphMaskA8>(kit.fonts[f], id, 0, px, py, w, h, stride, left, top, std::move(bytes)));
        }
  // Un glifo vacío (espacio): máscara 0x0.
  for (int f = 0; f < 2; ++f)
    for (unsigned py = 0; py < 64; py += 16)
      for (unsigned px = 0; px < 64; px += 16)
        kit.masks.push_back(std::make_shared<const text::GlyphMaskA8>(kit.fonts[f], 4, 0, px, py, 0, 0, 0, 0, 0, std::vector<std::uint8_t>{}));
  return kit;
}

// Tirada de glifos: avances y desplazamientos en 26.6, múltiplos de 16.
inline std::shared_ptr<const text::ShapedRun> text_run(std::shared_ptr<const text::FontInstance> font, std::vector<text::Glyph> glyphs) {
  std::string source(glyphs.size(), 'x');
  for (std::size_t i = 0; i < glyphs.size(); ++i) glyphs[i].cluster = std::uint32_t(i);
  if (source.empty()) source = " ";
  return std::make_shared<const text::ShapedRun>(std::move(font), std::move(source), std::move(glyphs), aether_text_metrics_t{40, 14, 11});
}
inline p::Text text_at(std::shared_ptr<const text::ShapedRun> run, float x, float baseline, p::Color color) {
  p::Text t{};
  t.text = run->source;
  t.rect = {x, baseline - 11, 40, 14};
  t.font_family = "synthetic";
  t.font_size = float(run->font->size_26_6) / 64;
  t.font_weight = 400;
  t.color = color;
  t.native = p::NativeText{run, baseline};
  return t;
}
inline p::TextShadow shadow_of(const p::Text& t, float dx, float dy, p::Color color) {
  p::TextShadow s{};
  s.text = t.text;
  s.rect = t.rect;
  s.font_family = t.font_family;
  s.font_size = t.font_size;
  s.font_weight = t.font_weight;
  s.shadow.offset_x = dx;
  s.shadow.offset_y = dy;
  s.shadow.color = {color.r, color.g, color.b, color.a};
  s.native = t.native;
  return s;
}

inline std::vector<Scene> text_scenes(int random_count = 20) {
  const auto kit = text_kit();
  const auto bg = background();
  std::vector<Scene> out;
  const auto add = [&](std::string name, std::vector<p::Command> commands, bool exact) {
    out.push_back({std::move(name), std::move(commands), exact, 1, true, kit.masks});
  };
  const auto word = [&](int f, std::initializer_list<unsigned> ids, std::int32_t advance) {
    std::vector<text::Glyph> g;
    for (unsigned id : ids) g.push_back({id, 0, advance, 0, 0, 0});
    return text_run(kit.fonts[f], std::move(g));
  };
  const p::Color ink{.1f, .1f, .15f, 1}, red{.9f, .1f, .1f, .8f}, blue{.1f, .3f, .9f, .6f};
  add("texto en la rejilla entera",
      {bg, text_at(word(0, {1, 2, 3, 4, 1, 2}, 10 * 64), 8, 20, ink), text_at(word(1, {3, 3, 1}, 12 * 64), 30, 60, red)}, true);
  add("texto con fases de un cuarto",
      {bg, text_at(word(0, {1, 2, 3, 1, 2, 3}, 9 * 64 + 16), 8.25f, 20.5f, ink), text_at(word(1, {2, 1, 3, 2}, 11 * 64 + 48), 20.75f, 70.25f, blue),
       p::Fill{{60, 40, 50, 30}, {}, {.9f, .8f, .2f, .5f}}, text_at(word(0, {3, 2, 1}, 7 * 64 + 32), 62.5f, 58.75f, red)},
      false);
  {
    std::vector<text::Glyph> g{{1, 0, 10 * 64, 0, 16, -16}, {2, 0, 10 * 64, 32, 0, 48}, {3, 0, 10 * 64, -16, -32, 16}};
    add("texto con desplazamientos por glifo", {bg, text_at(text_run(kit.fonts[0], g), 40.25f, 50, ink)}, false);
  }
  add("texto bajo recorte fraccionario",
      {bg, p::PushClip{{10.3f, 12.6f, 70.45f, 20.2f}, {}}, text_at(word(0, {1, 2, 3, 1, 2, 3, 1}, 10 * 64), 8, 25, ink), p::PopClip{},
       p::PushClip{{40.5f, 50.5f, 60, 40}, {}}, text_at(word(1, {3, 2, 1, 3, 2}, 11 * 64 + 16), 30.25f, 62.5f, red), p::PopClip{}},
      false);
  add("texto bajo recorte redondeado",
      {bg, p::PushClip{{10.5f, 10.5f, 100, 50}, radii(20)}, p::Fill{{0, 0, 160, 120}, {}, {.85f, .9f, 1, 1}},
       text_at(word(0, {1, 2, 3, 1, 2, 3, 1, 2, 3, 1, 2}, 9 * 64 + 48), 4, 22, ink), text_at(word(1, {2, 3, 1, 2, 3, 1, 2, 3, 1}, 11 * 64), 6.5f, 58.25f, red),
       p::PopClip{}, p::PushClip{{70, 60, 80, 50}, {30, 5, 10, 25, 20, 5, 10, 15}}, p::PushClip{{60, 62.5f, 90, 40}, radii(12)},
       text_at(word(0, {3, 1, 2, 3, 1, 2, 3}, 12 * 64), 62.25f, 75.75f, blue), text_at(word(1, {1, 1, 2, 2, 3}, 13 * 64 + 16), 66, 104.5f, ink),
       p::PopClip{}, p::PopClip{}},
      false);
  add("texto en capa y trasladado",
      {bg, p::BeginOpacity{1, 0, .6f}, text_at(word(0, {1, 2, 3, 2, 1}, 10 * 64), 10, 30, red), p::PushTransform{{1, 0, 0, 1, 3.25f, 5.5f}},
       text_at(word(1, {3, 2, 1}, 12 * 64), 10, 30, blue), p::PopTransform{}, p::EndOpacity{1}, p::PushScroll{2, 0, 10.75f},
       text_at(word(0, {2, 2, 3, 3}, 11 * 64), 50.5f, 90.25f, ink), p::PopScroll{}},
      false);
  {
    const auto t = text_at(word(0, {1, 2, 3, 1, 2}, 10 * 64 + 32), 12.25f, 40.5f, ink);
    const auto t2 = text_at(word(1, {3, 1, 2}, 12 * 64), 70, 90, {1, 1, 1, 1});
    add("sombra de texto sin desenfoque", {bg, shadow_of(t, 1.5f, 2.25f, {0, 0, 0, .5f}), t, shadow_of(t2, -2, 1.75f, {.2f, .2f, .6f, .9f}), t2},
        false);
  }
  add("texto en el borde de la ventana",
      {bg, text_at(word(0, {1, 2, 3, 1, 2, 3}, 10 * 64), -6.5f, 6.25f, ink), text_at(word(1, {3, 2, 1, 3}, 12 * 64), 120.75f, 118.5f, red),
       text_at(word(0, {2, 3}, 9 * 64), 150, 60, blue)},
      false);
  // Aleatorias: tiradas en cuartos de píxel con recortes (con y sin radio),
  // traslaciones, capas, sombras sin desenfoque y figuras encima y debajo.
  Random trnd{1357};
  const auto quarter = [&](float lo, float hi) { return std::round(trnd.range(lo, hi) * 4) / 4; };
  for (int scene = 0; scene < random_count; ++scene) {
    std::vector<p::Command> cmds{bg};
    std::vector<p::Command> closing;
    if (trnd.next() % 2) {
      const float x = quarter(-10, 60), y = quarter(-10, 50), w = quarter(40, 150), h = quarter(30, 100);
      const float r = trnd.next() % 2 ? 0.0f : std::round(trnd.range(1, std::min(w, h) / 2) * 64) / 64;
      cmds.push_back(p::PushClip{{x + (trnd.next() % 2 ? .3f : 0), y, w, h}, radii(r)});
      closing.push_back(p::PopClip{});
    }
    if (trnd.next() % 3 == 0) {
      cmds.push_back(p::PushTransform{{1, 0, 0, 1, quarter(-10, 10), quarter(-10, 10)}});
      closing.push_back(p::PopTransform{});
    }
    const bool layer = trnd.next() % 4 == 0;
    if (layer) cmds.push_back(p::BeginOpacity{1, 0, trnd.range(.2f, .9f)});
    const int runs = 2 + int(trnd.next() % 4);
    for (int i = 0; i < runs; ++i) {
      if (trnd.next() % 4 == 0) {
        const auto c = trnd.color();
        cmds.push_back(p::Fill{{quarter(-10, 150), quarter(-10, 110), quarter(5, 60), quarter(5, 40)}, radii(0), c});
      }
      std::vector<text::Glyph> g;
      const int n = 1 + int(trnd.next() % 10);
      for (int k = 0; k < n; ++k)
        g.push_back({1 + trnd.next() % 4, 0, std::int32_t(16 * (24 + trnd.next() % 40)), std::int32_t(16 * (int(trnd.next() % 5) - 2)) * (trnd.next() % 4 == 0),
                     std::int32_t(16 * (int(trnd.next() % 5) - 2)), std::int32_t(16 * (int(trnd.next() % 5) - 2))});
      const auto t = text_at(text_run(kit.fonts[trnd.next() % 2], std::move(g)), quarter(-20, 140), quarter(0, 125), trnd.color());
      if (trnd.next() % 4 == 0) cmds.push_back(shadow_of(t, quarter(-4, 4), quarter(-4, 4), trnd.color()));
      cmds.push_back(t);
    }
    if (layer) cmds.push_back(p::EndOpacity{1});
    for (auto it = closing.rbegin(); it != closing.rend(); ++it) cmds.push_back(*it);
    out.push_back({"texto aleatorio " + std::to_string(scene), std::move(cmds), false, 1, true, kit.masks});
  }
  return out;
}

}  // namespace aether::rendering::gpu_scenes
