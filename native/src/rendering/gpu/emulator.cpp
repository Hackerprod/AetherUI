// Emulador del backend GPU (T6.1). Ver emulator.h.
#include "emulator.h"

#include "backdrop_passes.h"
#include "shaders/hlsl_compat.h"

#include <algorithm>

namespace aether::rendering::gpu {
namespace hlsl_code {
using namespace aether::rendering::gpu::hlsl;
// Como ae_data de shape.hlsl: el float i de DrawList::data de la lista que se emula.
inline thread_local const float* data_floats = nullptr;
inline float ae_data(uint i) { return data_floats[i]; }
// Como ae_atlas de shape.hlsl, sobre AtlasImage.
inline thread_local const std::uint8_t* atlas_texels = nullptr;
inline uint ae_atlas(uint page, uint x, uint y) {
  return atlas_texels[(std::size_t(page) * atlas_page_size + y) * atlas_page_size + x];
}
#define AE_ATLAS 1
// Como ae_image_texel de shape.hlsl, sobre AtlasImage::image_texels.
inline thread_local const std::uint8_t* image_texels = nullptr;
inline uint ae_image_texel(uint page, uint x, uint y) {
  const std::uint8_t* t = image_texels + ((std::size_t(page) * image_page_size + y) * image_page_size + x) * 4;
  return uint(t[0]) | (uint(t[1]) << 8) | (uint(t[2]) << 16) | (uint(t[3]) << 24);
}
#define AE_IMAGES 1
// Discontinuo con radios según el grupo (en la GPU, un pixel shader para cada caso).
#define AE_ARC_MODE 2
#define AE_CLIP_MODE 1
#include "shaders/coverage.hlsli"
// Como backdrop_pass.hlsli: constantes y textura de la pasada que se emula.
struct AeTexel { float b; float g; float r; float a; };
inline thread_local const BackdropConstants* backdrop_constants = nullptr;
inline thread_local const AeTexel* backdrop_texels = nullptr;
inline thread_local int backdrop_width = 0;
inline AeTexel ae_bd_load(int x, int y) { return backdrop_texels[std::size_t(y) * std::size_t(backdrop_width) + std::size_t(x)]; }
inline float ae_bd_weight(int k) { return backdrop_constants->weight[k]; }
inline float ae_bd_color(int step, int row, int column) { return backdrop_constants->color[step * 3 + row][column]; }
#include "shaders/backdrop.hlsli"
}  // namespace hlsl_code

namespace {

hlsl_code::AeClip load_clip(const ShapeInstance& s) {
  hlsl_code::AeClip c;
  c.record = s.clip[0];
  c.count = s.clip[0] == no_clip ? 0u : s.clip[1];
  c.ox = float(std::int32_t(s.clip[2]));
  c.oy = float(std::int32_t(s.clip[3]));
  return c;
}

hlsl_code::AeShape load(const ShapeInstance& s) {
  using namespace hlsl_code;
  const auto rect = [](const float* v) { return ae_rect(v[0], v[1], v[2], v[3]); };
  const auto corners = [](const float* x, const float* y) {
    AeCorners c;
    c.x0 = x[0]; c.x1 = x[1]; c.x2 = x[2]; c.x3 = x[3];
    c.y0 = y[0]; c.y1 = y[1]; c.y2 = y[2]; c.y3 = y[3];
    return c;
  };
  AeShape o;
  o.rect = rect(s.rect);
  o.original = rect(s.original);
  o.outer = corners(s.radii_x, s.radii_y);
  o.outer_rounded = s.flags[0];
  o.inner = rect(s.inner);
  o.inner_original = rect(s.inner_original);
  o.hole = corners(s.inner_radii_x, s.inner_radii_y);
  o.inner_rounded = s.flags[1];
  o.b = s.color[0];
  o.g = s.color[1];
  o.r = s.color[2];
  o.a = s.color[3];
  o.clip = load_clip(s);
  return o;
}

hlsl_code::AeCorners load_corners(const float* x, const float* y) {
  hlsl_code::AeCorners c;
  c.x0 = x[0]; c.x1 = x[1]; c.x2 = x[2]; c.x3 = x[3];
  c.y0 = y[0]; c.y1 = y[1]; c.y2 = y[2]; c.y3 = y[3];
  return c;
}

// Como to_border de shape.hlsl: los colores salen de DrawList::data.
hlsl_code::AeBorder load_border(const ShapeInstance& s, const std::vector<float>& data) {
  using namespace hlsl_code;
  const auto rect = [](const float* v) { return ae_rect(v[0], v[1], v[2], v[3]); };
  AeBorder g;
  g.rect = rect(s.rect);
  g.outer = rect(s.original);
  g.inner = rect(s.inner_original);
  g.t0 = s.inner[0]; g.t1 = s.inner[1]; g.t2 = s.inner[2]; g.t3 = s.inner[3];
  const float* c = data.data() + std::size_t(s.color[0]) * 4;
  g.b0 = c[0]; g.g0 = c[1]; g.r0 = c[2]; g.a0 = c[3];
  g.b1 = c[4]; g.g1 = c[5]; g.r1 = c[6]; g.a1 = c[7];
  g.b2 = c[8]; g.g2 = c[9]; g.r2 = c[10]; g.a2 = c[11];
  g.b3 = c[12]; g.g3 = c[13]; g.r3 = c[14]; g.a3 = c[15];
  g.styles = s.flags[3];
  g.oc = load_corners(s.radii_x, s.radii_y);
  g.ic = load_corners(s.inner_radii_x, s.inner_radii_y);
  g.curved = s.flags[0];
  g.dash = (s.flags[1] & 1u) != 0u ? (s.color[0] + 4u) * 4u : AE_NO_DASH;
  g.clip = load_clip(s);
  g.dot = (s.flags[1] & 2u) != 0u ? (s.color[0] + 4u + ((s.flags[1] & 1u) != 0u ? AE_DASH_TEXELS : 0u)) * 4u : AE_NO_DASH;
  return g;
}

hlsl_code::AeGlyph load_glyph(const ShapeInstance& s) {
  using namespace hlsl_code;
  AeGlyph g;
  g.rect = ae_rect(s.rect[0], s.rect[1], s.rect[2], s.rect[3]);
  g.original = ae_rect(s.original[0], s.original[1], s.original[2], s.original[3]);
  g.ax = uint(s.inner[0]);
  g.ay = uint(s.inner[1]);
  g.page = s.flags[0];
  g.b = s.color[0];
  g.g = s.color[1];
  g.r = s.color[2];
  g.a = s.color[3];
  g.clip = load_clip(s);
  return g;
}

// Como ps_gradient de shape.hlsl: la tabla de paradas sale de DrawList::data.
hlsl_code::AeGradient load_gradient(const ShapeInstance& s) {
  using namespace hlsl_code;
  AeGradient g;
  g.rect = ae_rect(s.rect[0], s.rect[1], s.rect[2], s.rect[3]);
  g.original = ae_rect(s.original[0], s.original[1], s.original[2], s.original[3]);
  g.corners = load_corners(s.radii_x, s.radii_y);
  g.rounded = s.flags[0];
  g.t0 = s.inner[0];
  g.kx = s.inner[1];
  g.ky = s.inner[2];
  g.opacity = s.inner[3];
  g.stops = s.color[0];
  g.count = s.color[1];
  g.degenerate = s.color[2];
  g.clip = load_clip(s);
  return g;
}

// Como ps_shadow de shape.hlsl.
hlsl_code::AeShadow load_shadow(const ShapeInstance& s) {
  using namespace hlsl_code;
  AeShadow h;
  h.rect = ae_rect(s.rect[0], s.rect[1], s.rect[2], s.rect[3]);
  h.source = ae_rect(s.original[0], s.original[1], s.original[2], s.original[3]);
  h.excluded = ae_rect(s.inner_original[0], s.inner_original[1], s.inner_original[2], s.inner_original[3]);
  h.sigma = s.inner[0];
  h.b = s.color[0];
  h.g = s.color[1];
  h.r = s.color[2];
  h.a = s.color[3];
  h.clip = load_clip(s);
  h.round = s.flags[0];
  h.tiles = s.flags[1];
  return h;
}

// Como ps_image de shape.hlsl.
hlsl_code::AeImage load_image(const ShapeInstance& s) {
  using namespace hlsl_code;
  AeImage m;
  m.shape = AeShape{};
  m.shape.rect = ae_rect(s.rect[0], s.rect[1], s.rect[2], s.rect[3]);
  m.shape.original = ae_rect(s.original[0], s.original[1], s.original[2], s.original[3]);
  m.shape.outer = AeCorners{};
  m.shape.outer_rounded = 0u;
  m.shape.inner = ae_rect(0.0f, 0.0f, 0.0f, 0.0f);
  m.shape.inner_original = ae_rect(0.0f, 0.0f, 0.0f, 0.0f);
  m.shape.hole = AeCorners{};
  m.shape.inner_rounded = 0u;
  m.shape.clip = load_clip(s);
  m.sx = s.inner_original[0];
  m.sy = s.inner_original[1];
  m.sw = s.inner_original[2];
  m.sh = s.inner_original[3];
  m.ax = uint(s.inner[0]);
  m.ay = uint(s.inner[1]);
  m.iw = uint(s.inner[2]);
  m.ih = uint(s.inner[3]);
  m.page = s.flags[0];
  m.opacity = s.inner_radii_x[0];
  m.affine = s.flags[1];
  m.mxx = s.radii_x[0];
  m.myx = s.radii_x[1];
  m.mxy = s.radii_x[2];
  m.myy = s.radii_x[3];
  m.qx = s.radii_y[0];
  m.qy = s.radii_y[1];
  m.gx = uint(s.radii_y[2]);
  m.gy = uint(s.radii_y[3]);
  return m;
}

// T6.11: el filtro `b` con la figura `s` sobre `target` (de w x h), leyendo de él
// o, si below no es nulo, de `below` con `target` encima. Solo pinta en `part`.
void draw_backdrop(const Backdrop& b, const ShapeInstance& s, std::vector<std::uint8_t>& target, const std::vector<std::uint8_t>* below, int w, int h,
                   const PixelBox& part) {
  using namespace hlsl_code;
  const BackdropPasses passes = make_passes(b, w, h);
  const auto& r = passes.read;
  // La instantánea, B8G8R8A8_UNORM.
  std::vector<AeTexel> from(std::size_t(r.r - r.l) * std::size_t(r.b - r.t)), to;
  int width = r.r - r.l;
  for (int y = r.t; y < r.b; ++y)
    for (int x = r.l; x < r.r; ++x) {
      const auto i = (std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4;
      uint v[4];
      for (std::size_t c = 0; c < 4; ++c) v[c] = below ? ae_over(target[i + c], (*below)[i + c], target[i + 3]) : target[i + c];
      from[std::size_t(y - r.t) * std::size_t(width) + std::size_t(x - r.l)] = {float(v[0]) / 255.0f, float(v[1]) / 255.0f, float(v[2]) / 255.0f, float(v[3]) / 255.0f};
    }
  const auto bind = [&](const BackdropConstants& c) {
    backdrop_constants = &c;
    backdrop_texels = from.data();
    backdrop_width = width;
    AeSource o;
    o.x = c.source[0]; o.y = c.source[1]; o.width = c.source[2]; o.height = c.source[3];
    return o;
  };
  // Las texturas de trabajo son R16G16B16A16_UNORM.
  const auto store = [](float v) { return std::floor(saturate(v) * 65535.0f + 0.5f) / 65535.0f; };
  for (const auto& p : passes.passes) {
    const auto& c = p.constants;
    const AeSource o = bind(c);
    to.resize(std::size_t(p.width) * std::size_t(p.height));
    for (int j = 0; j < p.height; ++j)
      for (int i = 0; i < p.width; ++i) {
        const int x = i + c.target[0], y = j + c.target[1];
        const AeTexel t = p.kind == BackdropPassKind::colors  ? ae_bd_colors(ae_bd_cell(o, x, y), c.counts[0])
                          : p.kind == BackdropPassKind::halve ? ae_bd_halve(o, x, y)
                          : p.kind == BackdropPassKind::gauss_h ? ae_bd_gauss(o, c.target[2], x, y, 1, 0)
                                                                : ae_bd_gauss(o, c.target[2], x, y, 0, 1);
        to[std::size_t(j) * std::size_t(p.width) + std::size_t(i)] = {store(t.b), store(t.g), store(t.r), store(t.a)};
      }
    from.swap(to);
    width = p.width;
  }
  const AeSource o = bind(passes.last);
  const AeShape shape = load(s);
  for (int y = std::max(part.t, s.box[1]); y < std::min(part.b, s.box[3]); ++y)
    for (int x = std::max(part.l, s.box[0]); x < std::min(part.r, s.box[2]); ++x) {
      const AeTexel t = ae_bd_colors(ae_bd_enlarge(o, passes.last.target[3], x, y), passes.last.counts[0]);
      const AeReplace p = ae_backdrop_shade(shape, float(x - s.box[0]), float(y - s.box[1]), t);
      auto* d = target.data() + (std::size_t(y) * std::size_t(w) + std::size_t(x)) * 4;
      d[0] = std::uint8_t(ae_over(p.b, d[0], p.c));
      d[1] = std::uint8_t(ae_over(p.g, d[1], p.c));
      d[2] = std::uint8_t(ae_over(p.r, d[2], p.c));
      d[3] = std::uint8_t(ae_over(p.a, d[3], p.c));
    }
}

}  // namespace

bool AtlasImage::apply(const DrawList& list) {
  if (!list.atlas.follows(last) || !list.images.follows(last_images)) return false;
  if (list.atlas.id != 0) last = list.atlas;
  if (list.images.id != 0) last_images = list.images;
  for (const auto& u : list.atlas_uploads)
    for (std::uint32_t row = 0; row < u.height; ++row)
      std::copy_n(u.bytes.data() + std::size_t(row) * u.width, u.width,
                  texels.data() + (std::size_t(u.page) * atlas_page_size + u.y + row) * atlas_page_size + u.x);
  if (!list.image_uploads.empty() && image_texels.empty())
    image_texels.resize(std::size_t(image_page_size) * image_page_size * image_max_pages * 4);
  for (const auto& u : list.image_uploads)
    for (std::uint32_t row = 0; row < u.height; ++row)
      std::copy_n(u.bytes.data() + std::size_t(row) * u.width * 4, std::size_t(u.width) * 4,
                  image_texels.data() + ((std::size_t(u.page) * image_page_size + u.y + row) * image_page_size + u.x) * 4);
  return true;
}

std::vector<std::uint8_t> emulate(const DrawList& list) {
  AtlasImage atlas;
  return emulate(list, atlas);
}

namespace {
// Pinta sobre `base`: la lista entera (cut nulo, base transparente) o un corte.
std::vector<std::uint8_t> run(const DrawList& list, const Cut* cut, AtlasImage& atlas, std::vector<std::uint8_t> base) {
  using namespace hlsl_code;
  atlas_texels = atlas.texels.data();
  image_texels = atlas.image_texels.data();
  data_floats = list.data.data();
  const std::size_t w = list.width, h = list.height, size = w * h * 4;
  std::vector<std::vector<std::uint8_t>> stack;
  stack.push_back(std::move(base));
  const auto& shapes = cut ? cut->shapes : list.shapes;
  const auto& commands = cut ? cut->commands : list.commands;
  const PixelBox window{0, 0, int(w), int(h)};
  for (std::size_t n = 0; n < commands.size(); ++n) {
    const auto& c = commands[n];
    const PixelBox part = cut ? software::damage::meet(cut->regions[n], window) : window;  // la tijera
    if (c.kind == CommandKind::begin_layer) {
      // En un corte la GPU solo borra su caja: lo de fuera es lo que hubiera,
      // aquí un valor que se notaría si algo lo leyera.
      stack.emplace_back(size, std::uint8_t(cut ? 0xA5 : 0));
      for (int y = part.t; cut && y < part.b; ++y)
        std::fill_n(stack.back().begin() + (std::ptrdiff_t(y) * std::ptrdiff_t(w) + part.l) * 4, std::ptrdiff_t(part.r - part.l) * 4, std::uint8_t(0));
      continue;
    }
    if (c.kind == CommandKind::end_layer) {
      const auto layer = std::move(stack.back());
      stack.pop_back();
      auto& dst = stack.back();
      for (int y = part.t; y < part.b; ++y) {
        const std::size_t row = std::size_t(y) * w * 4;
        for (std::size_t i = row + std::size_t(part.l) * 4; i < row + std::size_t(part.r) * 4; i += 4) {
          const AePixel p = ae_layer(layer[i], layer[i + 1], layer[i + 2], layer[i + 3], c.opacity);
          dst[i] = std::uint8_t(ae_over(p.b, dst[i], p.a));
          dst[i + 1] = std::uint8_t(ae_over(p.g, dst[i + 1], p.a));
          dst[i + 2] = std::uint8_t(ae_over(p.r, dst[i + 2], p.a));
          dst[i + 3] = std::uint8_t(ae_over(p.a, dst[i + 3], p.a));
        }
      }
      continue;
    }
    auto& dst = stack.back();
    if (c.kind == CommandKind::backdrop) {
      const auto& b = list.backdrops[c.count];
      draw_backdrop(b, shapes[c.first], dst, b.below_layer ? &stack[stack.size() - 2] : nullptr, int(w), int(h), part);
      continue;
    }
    for (std::uint32_t k = c.first; k < c.first + c.count; ++k) {
      const auto& s = shapes[k];
      const bool border = s.flags[2] == std::uint32_t(ShapeKind::border);
      const bool glyph = s.flags[2] == std::uint32_t(ShapeKind::glyph);
      const bool gradient = s.flags[2] == std::uint32_t(ShapeKind::gradient);
      const bool shadow = s.flags[2] == std::uint32_t(ShapeKind::shadow);
      const bool image = s.flags[2] == std::uint32_t(ShapeKind::image);
      const AeShape shape = border || glyph || gradient || shadow || image ? AeShape{} : load(s);
      const AeImage picture = image ? load_image(s) : AeImage{};
      const AeShadow blur = shadow ? load_shadow(s) : AeShadow{};
      const AeGradient fill = gradient ? load_gradient(s) : AeGradient{};
      const AeGlyph mask = glyph ? load_glyph(s) : AeGlyph{};
      const AeBorder group = border ? load_border(s, list.data) : AeBorder{};
      // Igual que el rasterizador: solo los píxeles de la caja dentro de la ventana.
      const int x0 = std::max(s.box[0], part.l), y0 = std::max(s.box[1], part.t);
      const int x1 = std::min(s.box[2], part.r), y1 = std::min(s.box[3], part.b);
      for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
          const float lx = float(x - s.box[0]), ly = float(y - s.box[1]);
          const AePixel p = border     ? ae_border_shade(group, lx, ly)
                            : glyph    ? ae_glyph_shade(mask, lx, ly)
                            : gradient ? ae_gradient_shade(fill, lx, ly)
                            : shadow   ? ae_shadow_shade(blur, lx, ly)
                            : image    ? ae_image_shade(picture, lx, ly)
                                       : ae_shade(shape, lx, ly);
          auto* d = dst.data() + (std::size_t(y) * w + std::size_t(x)) * 4;
          d[0] = std::uint8_t(ae_over(p.b, d[0], p.a));
          d[1] = std::uint8_t(ae_over(p.g, d[1], p.a));
          d[2] = std::uint8_t(ae_over(p.r, d[2], p.a));
          d[3] = std::uint8_t(ae_over(p.a, d[3], p.a));
        }
    }
  }
  return std::move(stack.front());
}
}  // namespace

std::vector<std::uint8_t> emulate(const DrawList& list, AtlasImage& atlas) {
  if (!atlas.apply(list)) return {};
  return run(list, nullptr, atlas, std::vector<std::uint8_t>(std::size_t(list.width) * list.height * 4));
}

bool emulate_cut(const DrawList& list, const Cut& cut, AtlasImage& atlas, std::vector<std::uint8_t>& pixels) {
  if (pixels.size() != std::size_t(list.width) * list.height * 4 || !atlas.apply(list)) return false;
  for (const auto& b : cut.clears)
    for (int y = b.t; y < b.b; ++y)
      std::fill_n(pixels.begin() + (std::ptrdiff_t(y) * std::ptrdiff_t(list.width) + b.l) * 4, std::ptrdiff_t(b.r - b.l) * 4, std::uint8_t(0));
  pixels = run(list, &cut, atlas, std::move(pixels));
  return true;
}

}  // namespace aether::rendering::gpu
