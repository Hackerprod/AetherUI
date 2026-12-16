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
  return out;
}

}  // namespace aether::rendering::gpu_scenes
