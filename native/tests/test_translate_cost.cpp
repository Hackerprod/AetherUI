/* Ciclo 05 (§3.4, §4.2): coste y píxeles del kernel para translate (K1–K7).
 * Modelo: native/tests/test_shadow_cost.cpp (prepare/render), pero SIN
 * assert() y sin #error bajo NDEBUG: debe pasar en Release (patrón
 * require() + exit(1)).
 * Compila las fuentes internas en el binario (patrón test_gradient_angle_runtime):
 * el test + software_renderer.cpp + native_frame.cpp + las 3 fuentes de
 * preparación que usa prepare(Snapshot) (aether_command_source.cpp,
 * paint_snapshot.cpp, preparation_metrics.cpp; native_command_source.cpp
 * referencia símbolos ABI que solo existen en Core — desviación D1 del
 * ciclo 03). Sin enlazar AetherUI::Core.
 * Recuento: cada aserción suma 1 (prepare/get no cuentan, a diferencia del
 * test de sombras del ciclo 04); total 35 checks (§4.2).
 * Presupuesto por escena (§2.3): 120000 (viewport) + 120000 (Fill fondo) +
 * píxeles del recto recortado; la traslación es gratis (PushTransform no
 * llama a charge()). BGRA en las aserciones de píxel. */
#include "../src/rendering/software/software_renderer.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <vector>

using namespace aether::rendering;
namespace p = aether::rendering::preparation;
namespace s = aether::rendering::software;

namespace {
size_t checks = 0;
void require(bool condition, const char* detail) {
  ++checks;
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s (check %zu)\n", detail, checks);
    std::exit(1);
  }
}

p::PreparedFrame prepare(std::vector<p::Command> commands) {
  auto r = p::prepare(p::Snapshot{std::move(commands)});
  if (!std::holds_alternative<p::PreparedFrame>(r)) {
    std::fprintf(stderr, "FAIL: prepare\n");
    std::exit(1);
  }
  return std::move(std::get<p::PreparedFrame>(r));
}

Frame get(FrameStore& store) {
  std::optional<Frame> out;
  if (store.copy_confirmed(out) != FrameStatus::ok || !out) {
    std::fprintf(stderr, "FAIL: copy_confirmed\n");
    std::exit(1);
  }
  return *out;
}

std::array<int, 4> pixel(const Frame& f, int x, int y) {
  const auto n = std::size_t(y) * f.stride + std::size_t(x) * 4;
  return {f.pixels[n], f.pixels[n + 1], f.pixels[n + 2], f.pixels[n + 3]};
}

void require_pixel(FrameStore& store, int x, int y, std::array<int, 4> want, const char* label) {
  ++checks;
  const auto got = pixel(get(store), x, y);
  if (got != want) {
    std::fprintf(stderr, "FAIL %s: pixel (%d,%d) = (%d,%d,%d,%d), want (%d,%d,%d,%d)\n",
                 label, x, y, got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
    std::exit(1);
  }
}

void require_budget(const s::Result& r, std::uint64_t want, const char* label) {
  ++checks;
  if (r.status != s::Status::ok || r.pixel_budget != want) {
    std::fprintf(stderr, "FAIL %s: status=%d budget=%llu want=%llu\n", label, int(r.status),
                 (unsigned long long)r.pixel_budget, (unsigned long long)want);
    std::exit(1);
  }
}

void require_unsupported(FrameStore& store, std::vector<p::Command> commands, const char* label) {
  ++checks;
  auto r = s::render(store, prepare(std::move(commands)));
  if (r.status != s::Status::unsupported) {
    std::fprintf(stderr, "FAIL %s: status=%d want unsupported\n", label, int(r.status));
    std::exit(1);
  }
}

p::Radii zero_radii() { return {0, 0, 0, 0, 0, 0, 0, 0}; }

p::Color bg() { return {244.0f / 255, 246.0f / 255, 250.0f / 255, 1.0f}; }
p::Color red() { return {1, 0, 0, 1}; }

p::Fill fill(p::Rect rect, p::Color c) { return {rect, zero_radii(), c}; }

p::Matrix mat(float m11, float m12, float m21, float m22, float dx, float dy) {
  p::Matrix m{};
  m.m11 = m11; m.m12 = m12; m.m21 = m21; m.m22 = m22; m.dx = dx; m.dy = dy;
  return m;
}

p::PushTransform push(float dx, float dy) { return p::PushTransform{mat(1, 0, 0, 1, dx, dy)}; }
}  // namespace

int main() {
  FrameStore store;
  require(store.resize({400, 300, 1}) == FrameStatus::ok, "resize 400x300");
  /* K1: traslación simple. 250000 = 120000 + 120000 + 10000. */
  {
    auto r = s::render(store, prepare({fill({0, 0, 400, 300}, bg()), push(50, 30),
                                       fill({0, 0, 100, 100}, red()), p::PopTransform{}}));
    require_budget(r, 250000, "K1 budget");
    require_pixel(store, 60, 40, {0, 0, 255, 255}, "K1 (60,40)");
    require_pixel(store, 149, 129, {0, 0, 255, 255}, "K1 (149,129)");
    require_pixel(store, 150, 130, {250, 246, 244, 255}, "K1 (150,130)");
    require_pixel(store, 10, 10, {250, 246, 244, 255}, "K1 (10,10)");
  }
  /* K2: negativa. 243600 = 120000 + 120000 + 3600. */
  {
    auto r = s::render(store, prepare({fill({0, 0, 400, 300}, bg()), push(-20, -10),
                                       fill({20, 10, 60, 60}, red()), p::PopTransform{}}));
    require_budget(r, 243600, "K2 budget");
    require_pixel(store, 5, 5, {0, 0, 255, 255}, "K2 (5,5)");
    require_pixel(store, 59, 59, {0, 0, 255, 255}, "K2 (59,59)");
    require_pixel(store, 60, 60, {250, 246, 244, 255}, "K2 (60,60)");
    require_pixel(store, 85, 75, {250, 246, 244, 255}, "K2 (85,75)");
  }
  /* K3: anidadas (10,0)+(0,20). 241600 = 120000 + 120000 + 1600. */
  {
    auto r = s::render(store, prepare({fill({0, 0, 400, 300}, bg()), push(10, 0), push(0, 20),
                                       fill({0, 0, 40, 40}, red()), p::PopTransform{},
                                       p::PopTransform{}}));
    require_budget(r, 241600, "K3 budget");
    require_pixel(store, 15, 25, {0, 0, 255, 255}, "K3 (15,25)");
    require_pixel(store, 49, 59, {0, 0, 255, 255}, "K3 (49,59)");
    require_pixel(store, 50, 60, {250, 246, 244, 255}, "K3 (50,60)");
    require_pixel(store, 5, 5, {250, 246, 244, 255}, "K3 (5,5)");
  }
  /* K4: recorte parcial. 245000 = 120000 + 120000 + 5000. */
  {
    auto r = s::render(store, prepare({fill({0, 0, 400, 300}, bg()), push(350, 0),
                                       fill({0, 0, 100, 100}, red()), p::PopTransform{}}));
    require_budget(r, 245000, "K4 budget");
    require_pixel(store, 399, 50, {0, 0, 255, 255}, "K4 (399,50)");
    require_pixel(store, 350, 0, {0, 0, 255, 255}, "K4 (350,0)");
    require_pixel(store, 349, 50, {250, 246, 244, 255}, "K4 (349,50)");
  }
  /* K5: fuera del viewport + topes. 240000 = 120000 + 120000 + 0. Borde
   * dx=65436 -> recto r=65536 exacto, OK. Solo render -> unsupported:
   * dx=65437, dx=100000, anidadas 40000+40000, escala, rotación 45°. */
  {
    auto r = s::render(store, prepare({fill({0, 0, 400, 300}, bg()), push(400, 0),
                                       fill({0, 0, 100, 100}, red()), p::PopTransform{}}));
    require_budget(r, 240000, "K5 budget");
    require_pixel(store, 399, 50, {250, 246, 244, 255}, "K5 (399,50)");
    require_pixel(store, 0, 0, {250, 246, 244, 255}, "K5 (0,0)");
  }
  {
    auto r = s::render(store, prepare({fill({0, 0, 400, 300}, bg()), push(65436, 0),
                                       fill({0, 0, 100, 100}, red()), p::PopTransform{}}));
    require_budget(r, 240000, "K5 dx=65436 budget");
  }
  require_unsupported(store, {fill({0, 0, 400, 300}, bg()), push(65437, 0),
                                  fill({0, 0, 100, 100}, red()), p::PopTransform{}},
                      "K5 dx=65437");
  require_unsupported(store, {fill({0, 0, 400, 300}, bg()), push(100000, 0),
                                  fill({0, 0, 10, 10}, red()), p::PopTransform{}},
                      "K5 dx=100000");
  require_unsupported(store, {fill({0, 0, 400, 300}, bg()), push(40000, 0), push(40000, 0),
                                  fill({0, 0, 10, 10}, red()), p::PopTransform{},
                                  p::PopTransform{}},
                      "K5 anidadas 40000+40000");
  require_unsupported(store, {fill({0, 0, 400, 300}, bg()),
                                  p::PushTransform{mat(2, 0, 0, 2, 0, 0)},
                                  fill({0, 0, 50, 50}, red()), p::PopTransform{}},
                      "K5 scale(2)");
  {
    const float c = 0.70710678f;
    require_unsupported(store, {fill({0, 0, 400, 300}, bg()),
                                    p::PushTransform{mat(c, -c, c, c, 0, 0)},
                                    fill({0, 0, 50, 50}, red()), p::PopTransform{}},
                        "K5 rotate(45deg)");
  }
  /* K6: identidad. 250000, como K1. */
  {
    auto r = s::render(store, prepare({fill({0, 0, 400, 300}, bg()), push(0, 0),
                                       fill({0, 0, 100, 100}, red()), p::PopTransform{}}));
    require_budget(r, 250000, "K6 budget");
    require_pixel(store, 10, 10, {0, 0, 255, 255}, "K6 (10,10)");
    require_pixel(store, 99, 99, {0, 0, 255, 255}, "K6 (99,99)");
    require_pixel(store, 100, 100, {250, 246, 244, 255}, "K6 (100,100)");
  }
  /* K7: borde de recto trasladado con la geometría del div de superficie
   * (24,24,480,84). dx=65032 -> r=65536 exacto, OK, 240000. dx=65033 ->
   * r=65537, unsupported. */
  {
    auto r = s::render(store, prepare({fill({0, 0, 400, 300}, bg()), push(65032, 0),
                                       fill({24, 24, 480, 84}, red()), p::PopTransform{}}));
    require_budget(r, 240000, "K7 dx=65032 budget");
  }
  require_unsupported(store, {fill({0, 0, 400, 300}, bg()), push(65033, 0),
                                  fill({24, 24, 480, 84}, red()), p::PopTransform{}},
                      "K7 dx=65033");
  std::printf("TRANSLATE COST PASS (%zu checks)\n", checks);
  return 0;
}
