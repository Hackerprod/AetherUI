// Atlas de glifos A8 del backend GPU (T6.5).
//
// Las máscaras A8 son las mismas que pinta la CPU (text::GlyphMaskA8, que
// produce el host de texto); el atlas solo decide dónde vive cada una en las
// páginas de una textura A8 del dispositivo y qué rectángulos hay que subir.
// No toca ningún API gráfico: el codificador lo llena y deja en
// DrawList::atlas_uploads lo nuevo de cada cuadro, el dispositivo sube solo
// eso y el emulador hace lo mismo sobre su copia en memoria.
//
// Empaquetado por estantes dentro de cada página. Una máscara se identifica
// por su valor (fuente, cara, tamaño, opciones de rasterizado, glifo y fase),
// no por su puntero, así que el host puede volver a dar la misma máscara en
// otro objeto sin que se suba otra vez. Cuando no cabe, se abre otra página
// y, con todas abiertas, se vacía entera la página usada hace más tiempo que
// no use el cuadro en curso (desalojo por páginas). Si el cuadro en curso
// necesita más de lo que caben todas las páginas, el codificador devuelve
// limit_exceeded y quien llama cae a la CPU.
#ifndef AETHER_RENDERING_GPU_GLYPH_ATLAS_H
#define AETHER_RENDERING_GPU_GLYPH_ATLAS_H

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <map>
#include <optional>
#include <tuple>
#include <vector>

namespace aether::rendering::gpu {

inline constexpr std::uint32_t atlas_page_size = 1024;  // texeles de lado
inline constexpr std::uint32_t atlas_max_pages = 8;     // 8 MB de A8 como mucho

// Identidad de una máscara: id de la fuente (resolved::font_id, 128 bits),
// cara, tamaño en 26.6, opciones de rasterizado, glifo y fase x, y en 1/64.
using GlyphKey = std::tuple<std::uint64_t, std::uint64_t, std::uint32_t, std::int32_t, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t>;

struct AtlasUpload {
  std::uint32_t page{}, x{}, y{}, width{}, height{};
  std::vector<std::uint8_t> bytes;  // width * height texels de su atlas, sin relleno de fila
};

struct AtlasSlot { std::uint32_t page{}, x{}, y{}; };

// Qué estado del atlas supone una lista: el atlas (id, distinto en cada
// GlyphAtlas y tras cada clear) y su número de cuadro codificado con éxito
// (sequence, desde 1). Un dispositivo, que guarda las páginas entre cuadros,
// acepta la lista si es el primer cuadro de ese atlas (sube todo lo que usa),
// si es el mismo cuadro que la última vez o el siguiente al último que dibujó;
// si no, le faltarían máscaras y la rechaza: quien llama vacía el atlas y
// vuelve a codificar. id 0: la lista no usa el atlas.
struct AtlasState {
  std::uint64_t id{}, sequence{};
  constexpr bool follows(AtlasState last) const noexcept {
    return id == 0 || sequence == 1 || (id == last.id && (sequence == last.sequence || sequence == last.sequence + 1));
  }
};

// T6.8: la misma mecánica sirve a las imágenes (ImageAtlas, BGRA8): páginas
// de PageSize texels de lado, MaxPages como mucho y Bytes por texel.
template <std::uint32_t PageSize, std::uint32_t MaxPages, std::uint32_t Bytes>
class BasicAtlas {
public:
  static constexpr std::uint32_t page_size = PageSize, max_pages = MaxPages, bytes_per_texel = Bytes;
  // Empieza un cuadro: nada de lo que se use desde aquí se puede desalojar
  // hasta el siguiente begin_frame.
  void begin_frame() noexcept { ++frame_; }

  // Sitio de una máscara de width x height. `fill` copia sus bytes cuando
  // hay que subirla: fill(std::uint8_t* out) con width*height*Bytes bytes.
  // nullopt si no cabe sin desalojar algo que usa el cuadro en curso.
  template <class Fill>
  std::optional<AtlasSlot> place(const GlyphKey& key, std::uint32_t width, std::uint32_t height, Fill&& fill,
                                 std::vector<AtlasUpload>& uploads) {
    if (auto it = entries_.find(key); it != entries_.end()) {
      it->second.frame = frame_;
      pages_[it->second.slot.page].frame = frame_;
      return it->second.slot;
    }
    if (width == 0 || height == 0 || width > PageSize || height > PageSize) return std::nullopt;
    std::optional<AtlasSlot> slot;
    for (std::uint32_t p = 0; p < pages_.size() && !slot; ++p) slot = pack(p, width, height);
    if (!slot && pages_.size() < MaxPages) {
      pages_.emplace_back();
      slot = pack(std::uint32_t(pages_.size() - 1), width, height);
    }
    if (!slot) {
      // La página que lleva más tiempo sin usarse, si no es del cuadro en curso.
      std::uint32_t oldest = 0;
      for (std::uint32_t p = 1; p < pages_.size(); ++p)
        if (pages_[p].frame < pages_[oldest].frame) oldest = p;
      if (pages_.empty() || pages_[oldest].frame == frame_) return std::nullopt;
      evict(oldest);
      slot = pack(oldest, width, height);
      if (!slot) return std::nullopt;
    }
    pages_[slot->page].frame = frame_;
    AtlasUpload u{slot->page, slot->x, slot->y, width, height, {}};
    u.bytes.resize(std::size_t(width) * height * Bytes);
    fill(u.bytes.data());
    uploads.push_back(std::move(u));
    entries_.emplace(key, Entry{*slot, width, height, frame_, frame_});
    uploaded_bytes_ += std::uint64_t(width) * height * Bytes;
    return slot;
  }

  std::uint32_t pages() const noexcept { return std::uint32_t(pages_.size()); }
  std::size_t glyphs() const noexcept { return entries_.size(); }
  std::uint64_t evictions() const noexcept { return evictions_; }
  std::uint64_t uploaded_bytes() const noexcept { return uploaded_bytes_; }  // desde que existe
  void clear() noexcept { *this = BasicAtlas{}; }
  // El cuadro en curso se codificó entero: su estado para la lista.
  AtlasState commit() noexcept { return {id_, ++sequence_}; }
  // El cuadro en curso no llega al dispositivo (el codificador falló y su
  // lista quedó vacía): se olvidan las máscaras que subía, así el cuadro
  // siguiente las vuelve a subir. El sitio que ocupaban queda sin usar hasta
  // que se desaloje su página.
  void forget_frame() noexcept {
    for (auto it = entries_.begin(); it != entries_.end();)
      it = it->second.added == frame_ ? entries_.erase(it) : std::next(it);
  }

private:
  struct Shelf { std::uint32_t y{}, height{}, x{}; };
  struct Page { std::vector<Shelf> shelves; std::uint32_t top{}; std::uint64_t frame{}; };
  struct Entry { AtlasSlot slot; std::uint32_t width{}, height{}; std::uint64_t frame{}, added{}; };

  // Estantes: el primero de la página donde cabe con la menor altura que
  // admita el glifo; si no, un estante nuevo de la altura del glifo.
  std::optional<AtlasSlot> pack(std::uint32_t p, std::uint32_t w, std::uint32_t h) {
    Page& page = pages_[p];
    Shelf* best = nullptr;
    for (auto& s : page.shelves)
      if (s.height >= h && PageSize - s.x >= w && (!best || s.height < best->height)) best = &s;
    // Un estante mucho más alto que el glifo desperdicia la página: se abre otro
    // si hay sitio y el glifo ocupa menos de la mitad.
    if (best && best->height > 2 * h && PageSize - page.top >= h) best = nullptr;
    if (!best) {
      if (PageSize - page.top < h) return std::nullopt;
      page.shelves.push_back({page.top, h, 0});
      page.top += h;
      best = &page.shelves.back();
    }
    const AtlasSlot slot{p, best->x, best->y};
    best->x += w;
    return slot;
  }

  void evict(std::uint32_t p) {
    for (auto it = entries_.begin(); it != entries_.end();)
      it = it->second.slot.page == p ? entries_.erase(it) : std::next(it);
    pages_[p] = Page{};
    ++evictions_;
  }

  static std::uint64_t next_id() noexcept {
    static std::atomic<std::uint64_t> counter{0};
    return ++counter;
  }

  std::map<GlyphKey, Entry> entries_;
  std::vector<Page> pages_;
  std::uint64_t frame_{0}, evictions_{0}, uploaded_bytes_{0};
  std::uint64_t id_{next_id()}, sequence_{0};
};

using GlyphAtlas = BasicAtlas<atlas_page_size, atlas_max_pages, 1>;
// T6.8: imágenes BGRA8 premultiplicadas, como las decodifica el motor. Una
// imagen más grande que una página la pinta la CPU.
inline constexpr std::uint32_t image_page_size = 2048;
inline constexpr std::uint32_t image_max_pages = 4;  // 64 MB de BGRA8 como mucho
// Lado máximo de una imagen en la GPU: más de una página va en trozos de una
// página (encoder.cpp, ae_image_at); más de 4096, la CPU.
inline constexpr std::uint32_t image_max_side = 2 * image_page_size;
static_assert(image_page_size == 2048, "ae_image_at parte las imágenes en trozos de 2048 (>> 11)");
using ImageAtlas = BasicAtlas<image_page_size, image_max_pages, 4>;

}  // namespace aether::rendering::gpu
#endif
