// Escenas de comparación del backend GPU contra la CPU, compartidas por
// test_gpu_encoder (Linux, emulación del shader) y gpu_d3d11_selftest
// (Windows, dispositivo Direct3D 11 real). Solo usan comandos preparados, así
// que no dependen de Direct3D.
#pragma once

#include <aether/rendering/preparation/paint_snapshot.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace aether::rendering::gpu_scenes {
namespace p = aether::rendering::preparation;

inline constexpr std::uint32_t width = 160, height = 120;

struct Scene {
  std::string name;
  std::vector<p::Command> commands;
  bool exact{};  // bordes enteros: idéntica byte a byte
  float dpi{1};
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
  return out;
}

}  // namespace aether::rendering::gpu_scenes
