// Repintado parcial del backend GPU. Ver list_damage.h.
#include "list_damage.h"

#include "encoder.h"

#include <algorithm>
#include <cstring>

namespace aether::rendering::gpu {
namespace {

namespace dmg = software::damage;

// Si ShapeInstance gana un campo, revisa add_references: un índice nuevo a
// DrawList::data o a un atlas tiene que entrar en la clave por su contenido.
static_assert(sizeof(ShapeInstance) == 192 && sizeof(ShapeInstance) % 8 == 0);
constexpr std::size_t shape_words = sizeof(ShapeInstance) / 4;
constexpr std::size_t color0_word = offsetof(ShapeInstance, color) / 4;
constexpr std::size_t flags1_word = offsetof(ShapeInstance, flags) / 4 + 1;
constexpr std::size_t clip0_word = offsetof(ShapeInstance, clip) / 4;

constexpr std::uint64_t slot_of(std::uint32_t page, std::uint32_t x, std::uint32_t y) noexcept {
  return (std::uint64_t(page) << 32) | (std::uint64_t(y) << 16) | x;
}

PixelBox in_window(const std::int32_t* box, int width, int height) noexcept {
  return dmg::meet({box[0], box[1], box[2], box[3]}, {0, 0, width, height});
}

// Cuatro carriles independientes: una figura son 24 palabras de 64 bits y hay
// miles por cuadro. Una colisión no estropea nada, las claves se comparan enteras.
std::uint64_t hash_words(const std::uint32_t* w, std::size_t n) noexcept {
  constexpr std::uint64_t k = 0xff51afd7ed558ccdull;
  std::uint64_t h[4] = {0x9e3779b97f4a7c15ull ^ n, 0xbf58476d1ce4e5b9ull, 0x94d049bb133111ebull, 0x2545f4914f6cdd1dull};
  std::size_t i = 0;
  for (; i + 8 <= n; i += 8)
    for (std::size_t j = 0; j < 4; ++j) {
      std::uint64_t v;
      std::memcpy(&v, w + i + 2 * j, 8);
      h[j] = (h[j] ^ v) * k;
      h[j] ^= h[j] >> 32;
    }
  for (; i < n; ++i) {
    h[0] = (h[0] ^ w[i]) * k;
    h[0] ^= h[0] >> 32;
  }
  for (std::size_t j = 1; j < 4; ++j) {
    h[0] = (h[0] ^ h[j]) * k;
    h[0] ^= h[0] >> 32;
  }
  return h[0];
}

// T6.11: la zona que lee un filtro, con su caja (la caja puede tener píxeles que
// ningún grupo lee, pero al repintarlos hace falta lo que había debajo).
PixelBox reads_of(const Backdrop& b) noexcept { return {b.read.l, b.read.t, b.read.r, b.read.b}; }

// Lo que decide el resultado de un filtro además de su figura y de lo pintado
// debajo, campo a campo: las estructuras tienen relleno sin inicializar.
void add_filter(const Backdrop& b, std::vector<std::uint32_t>& words) {
  const auto number = [&](float v) {
    std::uint32_t u;
    std::memcpy(&u, &v, 4);
    words.push_back(u);
  };
  const filters::Plan& p = b.plan;
  words.push_back(b.below_layer);
  words.push_back(std::uint32_t(p.group_count));
  words.push_back(std::uint32_t(p.color_count));
  for (int k = 0; k < p.color_count; ++k)
    for (const auto& row : p.colors[std::size_t(k)].m)
      for (const float v : row) number(v);
  for (int k = 0; k < p.group_count; ++k) {
    const filters::Group& g = p.groups[std::size_t(k)];
    words.push_back(std::uint32_t(g.first_color));
    words.push_back(std::uint32_t(g.colors));
    words.push_back(g.blurred);
    if (!g.blurred) continue;
    words.push_back(std::uint32_t(g.blur.shift));
    words.push_back(std::uint32_t(g.blur.radius));
    for (const float v : g.blur.weight) number(v);
  }
}

void to_region(const dmg::Region& r, PaintRegion& out) noexcept {
  out = {};
  out.full = r.full;
  if (r.full) return;
  out.count = r.count;
  out.pixels = r.pixels;
  std::copy_n(r.boxes, r.count, out.boxes);
}

void add_region(const PaintRegion& r, std::vector<PixelBox>& pending) {
  for (int i = 0; i < r.count; ++i) dmg::add_box(pending, r.boxes[i]);
}

void finish_region(std::vector<PixelBox>& pending, int width, int height, PaintRegion& out) {
  dmg::Region r;
  dmg::finish(pending, r, width, height);
  to_region(r, out);
}

}  // namespace

void close_over_readers(const std::vector<BackdropReader>& readers, int width, int height, PaintRegion& region) {
  if (readers.empty()) return;
  // Las cajas solo crecen, así que termina: en el peor caso, la ventana entera.
  for (bool grown = true; grown && !region.full;) {
    grown = false;
    for (const auto& r : readers) {
      if (region.full) break;
      const PixelBox reads = dmg::meet(r.reads, {0, 0, width, height});
      if (dmg::empty(reads)) continue;
      bool touched = false, inside = false;
      for (int i = 0; i < region.count; ++i) {
        const PixelBox& b = region.boxes[i];
        touched = touched || !dmg::empty(dmg::meet(b, reads));
        inside = inside || (b.l <= reads.l && b.t <= reads.t && b.r >= reads.r && b.b >= reads.b);
      }
      if (!touched || inside) continue;
      std::vector<PixelBox> pending(region.boxes, region.boxes + region.count);
      dmg::add_box(pending, reads);
      finish_region(pending, width, height, region);
      grown = true;
    }
  }
}

void ListDamage::describe(const DrawList& list, Keys& keys) {
  const int width = int(list.width), height = int(list.height);
  keys.valid = true;
  keys.width = list.width;
  keys.height = list.height;
  keys.words.clear();
  keys.items.clear();
  keys.readers.clear();
  keys.words.reserve(list.shapes.size() * shape_words);
  keys.items.reserve(list.shapes.size() + list.commands.size());
  // Sitios que sube esta lista: un glifo, una baldosa o una imagen en un sitio
  // recién subido puede tener el mismo índice que otra cosa del cuadro
  // anterior (una página desalojada), así que no se empareja con nada.
  const std::vector<AtlasUpload>* const sources[2] = {&list.atlas_uploads, &list.image_uploads};
  for (int a = 0; a < 2; ++a) {
    uploads_[a].clear();
    for (const auto& u : *sources[a]) uploads_[a].push_back(slot_of(u.page, u.x, u.y));
    std::sort(uploads_[a].begin(), uploads_[a].end());
  }
  const auto uploaded = [&](int a, std::uint32_t page, float x, float y) {
    return !uploads_[a].empty() &&
           std::binary_search(uploads_[a].begin(), uploads_[a].end(), slot_of(page, std::uint32_t(x), std::uint32_t(y)));
  };
  const auto add_data = [&](std::size_t first, std::size_t count) {  // en floats
    const std::size_t at = keys.words.size();
    if (first > list.data.size() || count > list.data.size() - first) return false;
    keys.words.resize(at + count);
    std::memcpy(keys.words.data() + at, list.data.data() + first, count * 4);
    return true;
  };

  // Sustituye los índices de la figura por lo que hay en ellos. false: no se
  // sabe qué lee (un tipo nuevo o un registro imposible) y cuenta como cambiada.
  const auto add_references = [&](const ShapeInstance& s, std::size_t at, bool& renewed) {
    const auto word = [&](std::size_t i) -> std::uint32_t& { return keys.words[at + i]; };
    if (s.clip[0] != no_clip) {
      word(clip0_word) = 0;
      if (!add_data(s.clip[0], std::size_t(s.clip[1]) * clip_curve_texels * 4)) return false;
    }
    switch (ShapeKind(s.flags[2])) {
      case ShapeKind::shape: return true;
      case ShapeKind::border: {
        word(color0_word) = 0;
        const std::size_t record = std::size_t(s.color[0]) * 4;
        std::size_t texels = 4 + ((s.flags[1] & 1u) ? dash_record_texels : 0);
        if (s.flags[1] & 2u) {
          // Registro de rounded_dot: los centros que nombran sus cuatro lados.
          const std::size_t sides = record + texels * 4;
          if (sides + 64 > list.data.size()) return false;
          std::size_t centers = 0;
          for (std::size_t k = 0; k < 4; ++k)
            centers = std::max(centers, std::size_t(list.data[sides + 16 * k + 11]) + std::size_t(list.data[sides + 16 * k + 12]));
          texels += dot_record_texels(centers);
        }
        return add_data(record, texels * 4);
      }
      case ShapeKind::glyph: renewed = uploaded(0, s.flags[0], s.inner[0], s.inner[1]); return true;
      case ShapeKind::gradient: {
        word(color0_word) = 0;
        const std::size_t stops = s.color[1];
        return add_data(s.color[0], (stops + 3) / 4 * 4 + stops * 4);
      }
      case ShapeKind::shadow: {
        if (s.flags[0] == 0) return true;
        word(flags1_word) = 0;
        // Baldosas del registro, 8 floats cada una: cuatro (flags[0] = 1) o las
        // que diga flags[0] (una sombra que corta un recorte con radio lleva más).
        const std::size_t tiles = s.flags[0] == 1 ? 4 : s.flags[0];
        if (!add_data(s.flags[1], tiles * 8)) return false;
        const float* tile = list.data.data() + s.flags[1];
        for (std::size_t k = 0; k < tiles; ++k, tile += 8)
          if (tile[0] < tile[2] && tile[1] < tile[3]) renewed = renewed || uploaded(0, std::uint32_t(tile[4]), tile[5], tile[6]);
        return true;
      }
      case ShapeKind::image: renewed = uploaded(1, s.flags[0], s.inner[0], s.inner[1]); return true;
      case ShapeKind::backdrop: return true;  // su filtro lo añade add_shape
    }
    return false;
  };

  const auto close_item = [&](Item& it) {
    it.count = std::uint32_t(keys.words.size() - it.first);
    it.hash = hash_words(keys.words.data() + it.first, it.count);
  };
  // Eventos de capa: su clave es la opacidad. Su caja, la unión de lo que
  // contiene la capa, se sabe al cerrarla y no entra en la clave: si dos capas
  // emparejadas no cubren lo mismo es por figuras sin pareja, que ya son daño,
  // y donde la capa no tiene nada componerla no cambia el píxel.
  const auto close_event = [&](Item& it, CommandKind kind, std::uint32_t opacity, const PixelBox& box) {
    it.box = box;
    it.first = std::uint32_t(keys.words.size());
    keys.words.push_back(std::uint32_t(kind));
    keys.words.push_back(opacity);
    close_item(it);
  };
  open_.clear();
  const auto grow_layer = [&](const PixelBox& box) {
    if (!open_.empty()) keys.items[open_.back()].box = dmg::join(keys.items[open_.back()].box, box);
  };
  const auto add_shape = [&](const ShapeInstance& s, const Backdrop* filter) {
    Item it;
    it.box = in_window(s.box, width, height);
    if (dmg::empty(it.box)) return;  // no pinta nada
    it.first = std::uint32_t(keys.words.size());
    std::uint32_t raw[shape_words];
    std::memcpy(raw, &s, sizeof s);
    keys.words.insert(keys.words.end(), raw, raw + shape_words);
    bool renewed = false;
    if (!add_references(s, it.first, renewed)) renewed = true;
    if (filter) {
      add_filter(*filter, keys.words);
      keys.readers.push_back({reads_of(*filter)});
    }
    it.renewed = renewed;
    close_item(it);
    keys.items.push_back(it);
    grow_layer(it.box);
  };
  for (const auto& c : list.commands) {
    if (c.kind == CommandKind::backdrop) {  // T6.11: una figura y su filtro
      add_shape(list.shapes[c.first], &list.backdrops[c.count]);
      continue;
    }
    if (c.kind == CommandKind::begin_layer) {
      open_.push_back(keys.items.size());
      keys.items.emplace_back();
      continue;
    }
    if (c.kind == CommandKind::end_layer) {
      if (open_.empty()) continue;  // el codificador cierra lo que abre
      const std::size_t begin = open_.back();
      open_.pop_back();
      const PixelBox box = keys.items[begin].box;
      close_event(keys.items[begin], CommandKind::begin_layer, c.opacity, box);
      Item end;
      close_event(end, CommandKind::end_layer, c.opacity, box);
      keys.items.push_back(end);
      grow_layer(box);
      continue;
    }
    for (std::uint32_t i = c.first; i < c.first + c.count; ++i) add_shape(list.shapes[i], nullptr);
  }
}

const ListDamage::Plan& ListDamage::next(const DrawList& list, std::uint32_t buffer_age) {
  describe(list, next_);
  plan_ = {};
  const int width = int(list.width), height = int(list.height);
  if (shown_.valid && shown_.width == list.width && shown_.height == list.height) {
    const auto& a = shown_;
    const auto& b = next_;
    dmg::Region changed;
    dmg::compare(
        a.items.size(), b.items.size(), [&](std::size_t i) { return a.items[i].box; }, [&](std::size_t j) { return b.items[j].box; },
        [&](std::size_t i) { return a.items[i].hash; }, [&](std::size_t j) { return b.items[j].hash; },
        [&](std::size_t i, std::size_t j) {
          const Item &x = a.items[i], &y = b.items[j];
          return !y.renewed && x.count == y.count &&
                 std::memcmp(a.words.data() + x.first, b.words.data() + y.first, std::size_t(x.count) * 4) == 0;
        },
        width, height, scratch_, changed);
    plan_.unmatched = changed.unmatched;
    to_region(changed, plan_.changed);
    close_over_readers(next_.readers, width, height, plan_.changed);
  }
  // Lo que falta en el búfer trasero: este daño y el de los cuadros que se
  // presentaron después de pintarlo.
  if (buffer_age == 0 || buffer_age > max_age || plan_.changed.full) return plan_;
  bool known = true, more = false;
  for (std::uint32_t k = 0; k + 1 < buffer_age; ++k) {
    known = known && !history_[k].full;
    more = more || history_[k].count > 0;
  }
  if (!known) return plan_;
  plan_.paint = plan_.changed;
  if (!more) return plan_;
  auto& pending = scratch_.pending;
  pending.clear();
  add_region(plan_.changed, pending);
  for (std::uint32_t k = 0; k + 1 < buffer_age; ++k) add_region(history_[k], pending);
  finish_region(pending, width, height, plan_.paint);
  close_over_readers(next_.readers, width, height, plan_.paint);
  return plan_;
}

void ListDamage::unchanged() {
  std::swap(shown_, next_);
  next_.valid = false;
}

void ListDamage::presented() {
  unchanged();
  for (std::uint32_t k = max_age - 2; k > 0; --k) history_[k] = history_[k - 1];
  history_[0] = plan_.changed;
}

void ListDamage::invalidate() noexcept {
  shown_.valid = false;
  for (auto& h : history_) h = {};
}

void cut(const DrawList& list, const PaintRegion& region, Cut& out) {
  out.clear();
  const int width = int(list.width), height = int(list.height);
  // Extensión de cada capa, por su orden begin_layer. Un filtro de fondo lee
  // su capa también donde nada la pinta, así que ahí tiene que estar borrada.
  std::vector<PixelBox> extent(list.commands.size());
  std::vector<std::size_t> open;
  for (std::size_t i = 0; i < list.commands.size(); ++i) {
    const auto& c = list.commands[i];
    if (c.kind == CommandKind::begin_layer) {
      open.push_back(i);
    } else if (c.kind == CommandKind::end_layer) {
      const PixelBox box = extent[open.back()];
      open.pop_back();
      extent[i] = box;
      if (!open.empty()) extent[open.back()] = dmg::join(extent[open.back()], box);
    } else if (c.kind == CommandKind::backdrop) {
      if (!open.empty()) extent[open.back()] = dmg::join(extent[open.back()], reads_of(list.backdrops[c.count]));
    } else if (!open.empty()) {
      for (std::uint32_t k = c.first; k < c.first + c.count; ++k)
        extent[open.back()] = dmg::join(extent[open.back()], in_window(list.shapes[k].box, width, height));
    }
  }
  for (int b = 0; b < region.count; ++b) {
    const PixelBox box = region.boxes[b];
    out.clears.push_back(box);
    const std::size_t pass = out.commands.size();
    for (std::size_t i = 0; i < list.commands.size(); ++i) {
      const auto& c = list.commands[i];
      if (c.kind == CommandKind::backdrop) {
        // Si toca la caja, la caja contiene todo lo que lee (close_over_readers).
        const auto& s = list.shapes[c.first];
        if (dmg::empty(dmg::meet({s.box[0], s.box[1], s.box[2], s.box[3]}, box))) continue;
        out.commands.push_back({CommandKind::backdrop, std::uint32_t(out.shapes.size()), c.count, c.opacity, c.source});
        out.shapes.push_back(s);
        out.regions.push_back(box);
        continue;
      }
      if (c.kind != CommandKind::shapes) {
        const PixelBox part = dmg::meet(extent[i], box);
        if (dmg::empty(part)) continue;  // la capa entera queda fuera, con lo que contiene
        if (c.kind == CommandKind::end_layer && out.commands.back().kind == CommandKind::begin_layer) {
          out.commands.pop_back();  // nada de la capa toca esta caja
          out.regions.pop_back();
          continue;
        }
        out.commands.push_back(c);
        out.regions.push_back(part);
        continue;
      }
      for (std::uint32_t k = c.first; k < c.first + c.count; ++k) {
        const auto& s = list.shapes[k];
        if (dmg::empty(dmg::meet({s.box[0], s.box[1], s.box[2], s.box[3]}, box))) continue;
        const auto index = std::uint32_t(out.shapes.size());
        out.shapes.push_back(s);
        if (out.commands.size() > pass && out.commands.back().kind == CommandKind::shapes) {
          ++out.commands.back().count;
        } else {
          out.commands.push_back({CommandKind::shapes, index, 1, c.opacity, c.source});
          out.regions.push_back(box);
        }
      }
    }
  }
}

}  // namespace aether::rendering::gpu
