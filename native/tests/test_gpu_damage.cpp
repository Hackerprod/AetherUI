// Render propio, T6.17: el repintado parcial de la GPU da el mismo cuadro que
// repintarlo entero. Sin GPU: el corte de la lista (gpu/list_damage.h) se pinta
// con la emulación del pixel shader sobre una cadena de intercambio simulada.
//
//  1. Secuencias aleatorias (gpu_sequences.h) con 1, 2 y 3 búferes: tras cada
//     cuadro el búfer trasero es, byte a byte, el cuadro entero, y fuera de lo
//     que se declara cambiado el cuadro es el que se veía (lo que promete
//     Present1). Entre medias, cambios de tamaño, cuadros pintados por la CPU,
//     pérdida del dispositivo y desalojos del atlas de glifos.
//  2. Casos concretos: la lista repetida no repinta nada; un cambio pequeño,
//     poco; un glifo recién subido a un sitio ya usado cuenta como cambio; un
//     registro que solo cambia de sitio, no.
//  3. Filtros de fondo (elementos que leen lo pintado debajo): la ampliación
//     del daño a su alcance, con un pintor de juguete.
#include "../src/rendering/gpu/emulator.h"
#include "../src/rendering/gpu/encoder.h"
#include "../src/rendering/gpu/list_damage.h"
#include "../src/rendering/resolved/resolve.h"
#include "gpu_sequences.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

using namespace aether::rendering;
namespace p = aether::rendering::preparation;
namespace g = aether::rendering::gpu;
namespace scenes = aether::rendering::gpu_scenes;

namespace {
std::atomic<int> failures{0};
void require(bool ok, const std::string& what) {
  if (!ok && ++failures <= 20) std::fprintf(stderr, "FAIL: %s\n", what.c_str());
}

using Pixels = std::vector<std::uint8_t>;

bool encode(std::vector<p::Command> commands, std::uint32_t w, std::uint32_t h, const std::vector<scenes::Mask>& masks, g::GlyphAtlas& atlas,
            g::ImageAtlas& images, g::DrawList& list) {
  auto prepared = p::prepare(p::Snapshot{std::move(commands)});
  if (!std::holds_alternative<p::PreparedFrame>(prepared)) return false;
  resolved::Bindings bindings;
  auto r = resolved::resolve(std::get<p::PreparedFrame>(prepared), w, h, 1, &bindings);
  if (!std::holds_alternative<resolved::Frame>(r)) return false;
  atlas.begin_frame();
  return g::encode(std::get<resolved::Frame>(r), list, g::GlyphInputs{masks, &atlas, bindings.images, &images}).status == g::EncodeStatus::ok;
}

struct Totals {
  std::size_t frames{}, partial{}, unchanged{}, refused{}, evicted{};
  double painted{}, differing{};  // fracción de la ventana, sumada en los parciales
};

// Una cadena de `buffers` búferes que giran, como FLIP_SEQUENTIAL.
struct Chain {
  std::vector<Pixels> buffers;
  std::size_t back{}, presents{};
  void reset(std::size_t n, std::size_t bytes) {
    buffers.assign(n, Pixels(bytes, 0x5A));  // basura: nada puede contar con ella
    back = presents = 0;
  }
  std::uint32_t age() const { return presents >= buffers.size() ? std::uint32_t(buffers.size()) : 0; }
  void present() {
    back = (back + 1) % buffers.size();
    ++presents;
  }
};

void run_sequence(std::uint32_t seed, std::size_t buffers, int frames, Totals& totals) {
  scenes::Sequence sequence(seed);
  scenes::Random events{seed * 7 + 3};
  std::uint32_t w = scenes::width, h = scenes::height;
  g::GlyphAtlas atlas;
  g::ImageAtlas images;
  g::AtlasImage texture;
  g::ListDamage damage;
  g::DrawList list;
  g::Cut cut;
  Chain chain;
  chain.reset(buffers, std::size_t(w) * h * 4);
  Pixels shown;
  for (int f = 0; f < frames; ++f) {
    const std::string where = "semilla " + std::to_string(seed) + ", " + std::to_string(buffers) + " buferes, cuadro " + std::to_string(f);
    if (f) sequence.mutate();
    const auto event = events.next() % 40;
    if (event == 0) {  // cambia el tamaño de la ventana
      w = scenes::width - events.next() % 40;
      h = scenes::height - events.next() % 30;
      chain.reset(buffers, std::size_t(w) * h * 4);
      shown.clear();
    } else if (event == 1) {  // el cuadro anterior lo pintó la CPU
      chain.buffers[chain.back].assign(std::size_t(w) * h * 4, 0x33);
      shown = chain.buffers[chain.back];
      chain.present();
      damage.invalidate();
    } else if (event == 2) {  // se pierde el dispositivo
      atlas = {};
      images = {};
      texture = {};
      damage.invalidate();
      chain.reset(buffers, std::size_t(w) * h * 4);
      shown.clear();
    }
    // Llena el atlas de otra cosa: los glifos y las baldosas del cuadro
    // siguiente desalojan páginas y caen en sitios ya usados.
    std::vector<g::AtlasUpload> junk;
    if (events.next() % 12 == 0) {
      atlas.begin_frame();
      for (std::uint32_t k = 0; k < g::atlas_max_pages; ++k)
        atlas.place(g::GlyphKey{~0ull, std::uint64_t(f), k, 0, 0, 0, 0, 0}, g::atlas_page_size, g::atlas_page_size,
                    [&](std::uint8_t* to) { std::fill_n(to, std::size_t(g::atlas_page_size) * g::atlas_page_size, std::uint8_t(0x77)); }, junk);
      ++totals.evicted;
    }
    if (!encode(sequence.frame(float(w), float(h)), w, h, sequence.masks(), atlas, images, list)) {
      // Algo que la GPU no pinta: ese cuadro es de la CPU. El relleno del
      // atlas no llega al dispositivo, así que se empieza otro.
      ++totals.refused;
      atlas = {};
      images = {};
      texture = {};
      damage.invalidate();
      chain.buffers[chain.back].assign(std::size_t(w) * h * 4, 0x44);
      shown = chain.buffers[chain.back];
      chain.present();
      continue;
    }
    if (!junk.empty()) list.atlas_uploads.insert(list.atlas_uploads.begin(), junk.begin(), junk.end());
    ++totals.frames;
    const auto& plan = damage.next(list, chain.age());
    Pixels& back = chain.buffers[chain.back];
    const Pixels whole = g::emulate(list, texture);
    require(!whole.empty(), where + ": la emulacion rechaza la lista");
    if (plan.changed.nothing()) {
      ++totals.unchanged;
      require(shown == whole, where + ": dice que no cambia nada y cambia");
      damage.unchanged();
      continue;
    }
    if (plan.paint.full) {
      back = whole;
    } else {
      g::cut(list, plan.paint, cut);
      require(g::emulate_cut(list, cut, texture, back), where + ": el corte no se pinta");
      ++totals.partial;
      totals.painted += double(plan.paint.pixels) / (double(w) * h);
      std::size_t changed = 0;
      for (std::size_t i = 0; i < whole.size(); i += 4) changed += !std::equal(whole.begin() + std::ptrdiff_t(i), whole.begin() + std::ptrdiff_t(i) + 4, shown.begin() + std::ptrdiff_t(i));
      totals.differing += double(changed) / (double(w) * h);
      std::size_t bad = 0;
      for (std::size_t i = 0; i < whole.size(); ++i) bad += whole[i] != back[i];
      require(bad == 0, where + ": " + std::to_string(bad) + " bytes distintos del repintado entero");
    }
    if (!plan.changed.full) {
      std::size_t outside = 0;
      for (int y = 0; y < int(h); ++y)
        for (int x = 0; x < int(w); ++x) {
          bool in = false;
          for (int k = 0; k < plan.changed.count; ++k) {
            const auto& b = plan.changed.boxes[k];
            in = in || (x >= b.l && x < b.r && y >= b.t && y < b.b);
          }
          const std::size_t i = (std::size_t(y) * w + std::size_t(x)) * 4;
          outside += !in && !std::equal(whole.begin() + std::ptrdiff_t(i), whole.begin() + std::ptrdiff_t(i) + 4, shown.begin() + std::ptrdiff_t(i));
        }
      require(outside == 0, where + ": " + std::to_string(outside) + " pixeles cambian fuera de lo declarado");
    }
    shown = whole;
    chain.present();
    damage.presented();
  }
}

g::ShapeInstance box_shape(int l, int t, int r, int b, std::uint32_t red) {
  g::ShapeInstance s{};
  s.box[0] = l;
  s.box[1] = t;
  s.box[2] = r;
  s.box[3] = b;
  s.rect[2] = float(r - l);
  s.rect[3] = float(b - t);
  s.color[2] = red;
  s.color[3] = 255;
  s.clip[0] = g::no_clip;
  return s;
}

g::DrawList list_of(std::vector<g::ShapeInstance> shapes) {
  g::DrawList list;
  list.width = 200;
  list.height = 100;
  list.commands.push_back({g::CommandKind::shapes, 0, std::uint32_t(shapes.size()), 255, 0});
  list.shapes = std::move(shapes);
  return list;
}

void cases() {
  g::ListDamage damage;
  const auto show = [&](const g::DrawList& list) -> g::ListDamage::Plan {
    const auto plan = damage.next(list, 1);
    if (plan.changed.nothing()) damage.unchanged();
    else damage.presented();
    return plan;
  };
  auto a = list_of({box_shape(0, 0, 200, 100, 10), box_shape(10, 10, 30, 20, 20), box_shape(100, 50, 120, 60, 30)});
  require(show(a).changed.full, "el primer cuadro es entero");
  require(show(a).changed.nothing(), "la lista repetida no cambia nada");
  auto b = a;
  b.shapes[1].color[2] = 99;
  auto plan = show(b);
  require(!plan.paint.full && plan.paint.count == 1 && plan.paint.pixels == 200 && plan.unmatched == 2, "un color: solo su caja");
  b.shapes[2] = box_shape(102, 50, 122, 60, 30);
  plan = show(b);
  require(!plan.paint.full && plan.paint.count == 1 && plan.paint.pixels == 220, "mover: la caja de antes y la de ahora");
  g::Cut cut;
  g::cut(b, plan.paint, cut);
  require(cut.clears.size() == 1 && cut.shapes.size() == 2 && cut.commands.size() == 1 && cut.commands[0].count == 2,
          "el corte lleva solo lo que toca la caja, en una llamada");

  // Un glifo con la misma instancia: solo es el mismo si su sitio del atlas no
  // se acaba de volver a subir.
  auto text = list_of({box_shape(0, 0, 200, 100, 10), box_shape(40, 40, 50, 52, 0)});
  auto& glyph = text.shapes[1];
  glyph.flags[2] = std::uint32_t(g::ShapeKind::glyph);
  glyph.original[2] = 10;
  glyph.original[3] = 12;
  glyph.inner[0] = 64;
  glyph.inner[1] = 32;
  glyph.flags[0] = 1;
  show(text);
  require(show(text).changed.nothing(), "el mismo glifo no cambia");
  text.atlas_uploads.push_back({1, 64, 32, 10, 12, {}});
  plan = show(text);
  require(!plan.changed.full && plan.changed.pixels == 120, "un glifo recien subido a ese sitio cambia");
  text.atlas_uploads[0].x = 65;
  require(show(text).changed.nothing(), "otra subida no lo toca");

  // Un registro de recorte que solo cambia de sitio en DrawList::data.
  auto clipped = list_of({box_shape(0, 0, 200, 100, 10), box_shape(60, 20, 90, 40, 5)});
  clipped.data.assign(16, 3.0f);
  clipped.shapes[1].clip[0] = 0;
  clipped.shapes[1].clip[1] = 1;
  show(clipped);
  auto shifted = clipped;
  shifted.data.insert(shifted.data.begin(), 8, 7.0f);
  shifted.shapes[1].clip[0] = 8;
  require(show(shifted).changed.nothing(), "un registro que cambia de sitio no es un cambio");
  shifted.data[10] = 4;
  require(show(shifted).changed.pixels == 600, "un registro con otro contenido si");

  // Las baldosas de una sombra con radios: cuatro, u ocho si las corta un recorte.
  for (const std::uint32_t tiles : {1u, 4u, 8u}) {
    auto shadow = list_of({box_shape(0, 0, 200, 100, 10), box_shape(20, 20, 60, 50, 0)});
    auto& s = shadow.shapes[1];
    s.flags[0] = tiles;
    s.flags[2] = std::uint32_t(g::ShapeKind::shadow);
    const std::uint32_t count = tiles == 1 ? 4 : tiles;
    for (std::uint32_t k = 0; k < count; ++k)
      shadow.data.insert(shadow.data.end(), {0, 0, 8, 8, 2, float(8 * k), 16, 0});
    show(shadow);
    require(show(shadow).changed.nothing(), "la misma sombra no cambia");
    shadow.atlas_uploads.push_back({2, 8 * (count - 1), 16, 8, 8, {}});
    require(show(shadow).changed.pixels == 1200, "su ultima baldosa se vuelve a subir");
    shadow.atlas_uploads.clear();
    show(shadow);
    shadow.data[8 * (count - 1) + 5] += 1;
    require(show(shadow).changed.pixels == 1200, "su ultima baldosa cambia de sitio");
  }

  // Un tipo que la comparación no conoce no se da nunca por igual.
  auto unknown = list_of({box_shape(0, 0, 200, 100, 10), box_shape(5, 5, 10, 10, 5)});
  unknown.shapes[1].flags[2] = 77;
  show(unknown);
  require(show(unknown).changed.pixels == 25, "un tipo desconocido se repinta siempre");
}

// Pintor de juguete para los filtros de fondo: rellenos que mezclan y filtros
// que suman lo que hay debajo en un cuadrado de su radio.
struct Op {
  g::PixelBox box;
  int reach{-1};  // -1: relleno
  unsigned value{};
};
using Grid = std::vector<unsigned>;
constexpr int GW = 64, GH = 48;
void toy(const std::vector<Op>& ops, const g::PixelBox& part, Grid& to) {
  for (int y = part.t; y < part.b; ++y) std::fill_n(to.begin() + y * GW + part.l, part.r - part.l, 0u);
  for (const auto& op : ops) {
    const auto b = software::damage::meet(op.box, part);
    const Grid before = op.reach >= 0 ? to : Grid{};
    for (int y = b.t; y < b.b; ++y)
      for (int x = b.l; x < b.r; ++x) {
        unsigned& v = to[std::size_t(y * GW + x)];
        if (op.reach < 0) {
          v = v * 31 + op.value;
          continue;
        }
        unsigned sum = op.value;
        for (int j = std::max(0, y - op.reach); j <= std::min(GH - 1, y + op.reach); ++j)
          for (int i = std::max(0, x - op.reach); i <= std::min(GW - 1, x + op.reach); ++i) sum = sum * 3 + before[std::size_t(j * GW + i)];
        v = sum;
      }
  }
}
void readers() {
  scenes::Random rnd{99};
  std::size_t partial = 0;
  for (int round = 0; round < 3000; ++round) {
    const auto box = [&](int most) {
      const int l = int(rnd.next() % GW), t = int(rnd.next() % GH);
      return software::damage::meet({l, t, l + 1 + int(rnd.next() % unsigned(most)), t + 1 + int(rnd.next() % unsigned(most))}, {0, 0, GW, GH});
    };
    std::vector<Op> ops{{{0, 0, GW, GH}, -1, 5}};
    std::vector<g::BackdropReader> filters;
    for (int i = 0; i < 10; ++i) {
      Op op{box(12), -1, rnd.next()};
      if (rnd.next() % 4 == 0) {
        op.reach = int(rnd.next() % 4);
        filters.push_back({{op.box.l - op.reach, op.box.t - op.reach, op.box.r + op.reach, op.box.b + op.reach}});
      }
      ops.push_back(op);
    }
    Grid shown(GW * GH), whole(GW * GH);
    toy(ops, {0, 0, GW, GH}, shown);
    g::PaintRegion region;
    region.full = false;
    for (int k = 0; k < 2; ++k) {
      Op& op = ops[1 + rnd.next() % 10];
      op.value += 1;
      std::vector<g::PixelBox> pending(region.boxes, region.boxes + region.count);
      software::damage::add_box(pending, op.box);
      region.count = int(pending.size());
      std::copy(pending.begin(), pending.end(), region.boxes);
    }
    toy(ops, {0, 0, GW, GH}, whole);
    g::close_over_readers(filters, GW, GH, region);
    if (region.full) continue;
    ++partial;
    for (int i = 0; i < region.count; ++i) toy(ops, region.boxes[i], shown);
    require(shown == whole, "filtros de fondo, ronda " + std::to_string(round) + ": el parcial no es el entero");
  }
  require(partial > 2000, "filtros de fondo: la mayoria de las rondas son parciales");
}

}  // namespace

int main(int argc, char** argv) {
  // argv[1]: cuadros por secuencia; argv[2]: secuencias por número de búferes.
  const int frames = argc > 1 ? std::atoi(argv[1]) : 120, sequences = argc > 2 ? std::atoi(argv[2]) : 5;
  cases();
  readers();
  // Un hilo por número de búferes (la emulación guarda su estado por hilo).
  Totals totals[3];
  std::vector<std::thread> threads;
  for (std::size_t buffers = 1; buffers <= 3; ++buffers)
    threads.emplace_back([&, buffers] {
      for (int k = 0; k < sequences; ++k) run_sequence(1000 * std::uint32_t(buffers) + std::uint32_t(k), buffers, frames, totals[buffers - 1]);
    });
  for (auto& t : threads) t.join();
  for (std::size_t buffers = 1; buffers <= 3; ++buffers) {
    const Totals& t = totals[buffers - 1];
    const double partial = double(std::max<std::size_t>(1, t.partial));
    std::printf("%zu buferes: %zu cuadros, %zu parciales (repintan %.1f %% de la ventana; cambia el %.1f %%), %zu sin cambios, %zu por la CPU, %zu desalojos del atlas\n",
                buffers, t.frames, t.partial, 100 * t.painted / partial, 100 * t.differing / partial, t.unchanged, t.refused, t.evicted);
    require(t.partial * 3 > t.frames - t.unchanged, "muchos de los cuadros que cambian son parciales");
    require(t.refused * 4 < t.frames, "la GPU pinta casi todos los cuadros");
  }
  if (failures) {
    std::fprintf(stderr, "%d fallos\n", failures.load());
    return 1;
  }
  std::puts("aether.gpu-damage: OK");
  return 0;
}
