// Codificador del backend GPU (T6.1). Ver encoder.h.
//
// Las reglas de admisión copian las de la CPU (software/render_kernel.h,
// plan_events) para rellenos, trazos, recortes, transformaciones y capas, en
// el mismo orden, para que los dos backends rechacen los mismos cuadros por el
// mismo motivo mientras compartan capacidades. Las cuentas se hacen en double,
// como en la CPU, y solo al final se pasan a float locales al origen entero de
// cada figura.
#include "encoder.h"

#include "../software/rounded_dash.h"
#include "../software/rounded_dot.h"
#include "../software/rounded_shadow.h"
#include "../software/render_kernel.h"
#include "../software/shadow_math.h"

#include "../resolved/resolve.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <deque>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace aether::rendering::gpu {
namespace {
// Primer campo de la clave de una baldosa de sombra en el atlas de glifos: no
// es el id de ninguna fuente (las fuentes usan resolved::font_id).
constexpr std::uint64_t shadow_tile_tag = 0x5348414457ull << 24;

using resolved::Refusal;
namespace rs = aether::rendering::resolved;

struct Box { double l, t, r, b; };
struct Corners { double x[4]{}, y[4]{}; };

Box intersect(Box a, Box b) noexcept { return {std::max(a.l, b.l), std::max(a.t, b.t), std::min(a.r, b.r), std::min(a.b, b.b)}; }
bool empty(Box r) noexcept { return r.r <= r.l || r.b <= r.t; }
bool bounded(Box r) noexcept {
  const auto ok = [](double v) { return std::isfinite(v) && std::abs(v) <= 65536; };
  return ok(r.l) && ok(r.t) && ok(r.r) && ok(r.b);
}
Box translated(const rs::Rect& r, double dx, double dy) noexcept {
  return {r.x + dx, r.y + dy, r.x + r.width + dx, r.y + r.height + dy};
}
bool uniform(const rs::Radii& r) noexcept {
  const double v = r.top_left.x;
  return r.top_left.y == v && r.top_right.x == v && r.top_right.y == v && r.bottom_right.x == v && r.bottom_right.y == v &&
         r.bottom_left.x == v && r.bottom_left.y == v;
}
bool zero(const rs::Radii& r) noexcept { return uniform(r) && r.top_left.x == 0; }
Corners corners_of(const rs::Radii& r) noexcept {
  return {{r.top_left.x, r.top_right.x, r.bottom_right.x, r.bottom_left.x}, {r.top_left.y, r.top_right.y, r.bottom_right.y, r.bottom_left.y}};
}
// Igual que radii_fit de la CPU: lados positivos y radios reducidos por la
// regla de CSS, con la holgura del redondeo en float de esa reducción.
bool radii_fit(const Corners& c, double w, double h) noexcept {
  if (!(w > 0 && h > 0)) return false;
  for (int k = 0; k < 4; ++k)
    if (!(c.x[k] >= 0 && c.y[k] >= 0 && std::isfinite(c.x[k]) && std::isfinite(c.y[k]))) return false;
  const double slack = 1 + 1e-5;
  return !(c.x[0] + c.x[1] > w * slack || c.x[3] + c.x[2] > w * slack || c.y[0] + c.y[3] > h * slack || c.y[1] + c.y[2] > h * slack);
}
bool translation(const rs::Matrix& m) noexcept { return m.m11 == 1 && m.m12 == 0 && m.m21 == 0 && m.m22 == 1; }
unsigned byte(double v) noexcept { return unsigned(std::floor(v * 255 + 0.5)); }

struct Failure {
  EncodeStatus status{EncodeStatus::ok};
  Refusal why{Refusal::none};
  std::uint32_t operation{}, source{std::numeric_limits<std::uint32_t>::max()};
};

class Encoder {
 public:
  Encoder(const rs::Frame& f, DrawList& out, const rs::BackendCapabilities& caps, const GlyphInputs* glyphs)
      : f_(f), out_(out), caps_(caps), glyphs_(glyphs) {}

  EncodeResult run() {
    out_.clear();
    if (rs::validate(f_)) return {EncodeStatus::invalid};
    // T6.5: la lista de máscaras se valida antes de nada, como en la CPU.
    if (glyphs_) {
      atlas_ = glyphs_->atlas ? glyphs_->atlas : &local_atlas_;
      atlas_->begin_frame();
      if (const EncodeStatus s = index_masks(); s != EncodeStatus::ok) return {s};
    }
    out_.width = f_.width;
    out_.height = f_.height;
    viewport_ = {0, 0, double(f_.width), double(f_.height)};
    if (!caps_.admits_dpi(f_.device_scale)) return fail_now(EncodeStatus::unsupported, Refusal::dpi, 0, 0);
    // Transformaciones y recortes se rechazan, como en la CPU, en el comando
    // que los abre aunque nada se dibuje dentro: se apunta el primero y gana
    // el que llegue antes en el orden de entrada.
    Failure early;
    for (std::size_t i = 1; i < f_.transforms.size(); ++i) {
      const auto& t = f_.transforms[i];
      if (!translation(t.local) || !translation(t.device)) { note(early, Refusal::transform, t.source); continue; }
      if (t.scroll == rs::none && (!offset_ok(t.local.dx) || !offset_ok(t.local.dy) || !offset_ok(t.device.dx) || !offset_ok(t.device.dy)))
        note(early, Refusal::coordinates, t.source);
    }
    clip_boxes_.resize(f_.clips.size());
    clip_records_.assign(f_.clips.size(), ClipRecord{});
    for (std::size_t i = 0; i < f_.clips.size(); ++i) {
      const auto& c = f_.clips[i];
      const auto& m = f_.transforms[c.transform].device;
      const Box parent = c.parent == rs::none ? viewport_ : clip_boxes_[c.parent];
      const Box own = translated(c.rect, m.dx, m.dy);
      clip_boxes_[i] = intersect(parent, own);
      if (!translation(m)) continue;  // ya apuntado en su transformación
      if ((c.transform != 0 || m.dx != 0 || m.dy != 0) && !bounded(own)) { note(early, Refusal::coordinates, c.source); continue; }
      if (!zero(c.radii)) {
        bool curved_parent = false;
        for (auto a = c.parent; a != rs::none; a = f_.clips[a].parent) curved_parent = curved_parent || !zero(f_.clips[a].radii);
        if (curved_parent && !caps_.nested_rounded_clips) { note(early, Refusal::nested_rounded_clip, c.source); continue; }
        const bool even = uniform(c.radii);
        const double radius = even ? c.radii.top_left.x : 0;
        bool ok = caps_.rounded_clips;
        if (!even) ok = ok && caps_.non_uniform_clips && radii_fit(corners_of(c.radii), c.rect.width, c.rect.height);
        else ok = ok && c.rect.width > 0 && c.rect.height > 0 && 2 * radius <= std::min(c.rect.width, c.rect.height);
        // T6.9: los admitidos se pintan (cada figura prueba la cadena de
        // curvas, ver clip_chain).
        if (!ok) note(early, Refusal::radii, c.source);
      }
    }

    std::vector<std::uint32_t> layers;  // opacidad (byte) de cada capa abierta
    filters::GroupStart group;          // T6.11, como en la CPU
    for (std::size_t i = 0; i < f_.operations.size(); ++i) {
      const auto& o = f_.operations[i];
      if (early.status != EncodeStatus::ok && early.source <= o.source) return finish(early);
      current_ = std::uint32_t(i);
      source_ = o.source;
      Failure failed;
      if (o.kind == rs::OperationKind::begin_layer) group.begin();
      else if (o.kind == rs::OperationKind::box_shadow) {
        const auto& r = f_.shadows[o.payload].rect;
        group.shadow(r.x, r.y, r.width, r.height);
      } else if (o.kind != rs::OperationKind::backdrop_filter) group.other();
      switch (o.kind) {
        case rs::OperationKind::begin_layer:
          if (layers.size() >= max_layer_depth) { failed = {EncodeStatus::limit_exceeded, Refusal::none, current_, source_}; break; }
          layers.push_back(byte(o.opacity));
          out_.max_layer_depth = std::max<std::uint32_t>(out_.max_layer_depth, std::uint32_t(layers.size()));
          out_.commands.push_back({CommandKind::begin_layer, 0, 0, layers.back(), o.source});
          break;
        case rs::OperationKind::end_layer:
          out_.commands.push_back({CommandKind::end_layer, 0, 0, layers.back(), o.source});
          layers.pop_back();
          break;
        case rs::OperationKind::fill: failed = fill(o); break;
        case rs::OperationKind::stroke: failed = stroke(o); break;
        case rs::OperationKind::borders: failed = borders(o); break;
        case rs::OperationKind::glyphs: failed = glyphs(o); break;
        case rs::OperationKind::box_shadow: failed = box_shadow(o); break;
        case rs::OperationKind::image: failed = image(o); break;
        case rs::OperationKind::backdrop_filter: {
          const auto& r = f_.backdrops[o.payload].rect;
          failed = backdrop(o, group.filter(r.x, r.y, r.width, r.height));
          break;
        }
        default: failed = refuse(Refusal::command); break;
      }
      if (failed.status != EncodeStatus::ok) {
        if (early.status != EncodeStatus::ok && early.source < failed.source) return finish(early);
        return finish(failed);
      }
    }
    if (early.status != EncodeStatus::ok) return finish(early);
    if (atlas_) out_.atlas = atlas_->commit();
    if (image_atlas_) out_.images = image_atlas_->commit();
    return {};
  }

 private:
  static bool offset_ok(double v) noexcept { return std::isfinite(v) && std::abs(v) <= 65536; }
  void note(Failure& f, Refusal why, std::uint32_t source) const {
    if (f.status == EncodeStatus::ok || source < f.source) {
      f.status = EncodeStatus::unsupported;
      f.why = why;
      f.source = source;
      // La operación que se informa es la primera que sale del comando o de
      // después de él.
      f.operation = std::uint32_t(f_.operations.size());
      for (std::size_t i = 0; i < f_.operations.size(); ++i)
        if (f_.operations[i].source >= source) { f.operation = std::uint32_t(i); break; }
    }
  }
  EncodeResult fail_now(EncodeStatus s, Refusal why, std::uint32_t op, std::uint32_t source) {
    // Las máscaras subidas en este cuadro no llegan al dispositivo.
    if (atlas_ && !out_.atlas_uploads.empty()) atlas_->forget_frame();
    if (image_atlas_ && !out_.image_uploads.empty()) image_atlas_->forget_frame();
    out_.clear();
    return {s, why, op, source};
  }
  EncodeResult finish(const Failure& f) { return fail_now(f.status, f.why, f.operation, f.source); }
  Failure refuse(Refusal why) const { return {EncodeStatus::unsupported, why, current_, source_}; }

  // Recorte rectangular de la operación y su traslación. Falla si la
  // transformación no es una traslación (ya apuntado al principio).
  bool place(const rs::Operation& o, double& dx, double& dy, Box& clip, bool& displaced) const {
    const auto& m = f_.transforms[o.transform].device;
    if (!translation(m)) return false;
    dx = m.dx;
    dy = m.dy;
    displaced = o.transform != 0 || dx != 0 || dy != 0;
    clip = o.clip == rs::none ? viewport_ : clip_boxes_[o.clip];
    return true;
  }

  Failure fill(const rs::Operation& o) {
    const auto& v = f_.fills[o.payload];
    if (v.paint.kind == rs::PaintKind::linear_gradient) return gradient_fill(o, v);
    if (v.paint.kind != rs::PaintKind::solid || o.opacity != 1) return refuse(Refusal::command);
    const bool even = uniform(v.radii);
    const double radius = even ? v.radii.top_left.x : 0;
    const Corners c = corners_of(v.radii);
    if (!even) {
      if (!caps_.non_uniform_fills || !caps_.rounded_shapes || !radii_fit(c, v.rect.width, v.rect.height)) return refuse(Refusal::radii);
    } else if (radius > 0 && (!caps_.rounded_shapes || v.rect.width <= 0 || v.rect.height <= 0 ||
                              2 * radius > std::min(v.rect.width, v.rect.height))) {
      return refuse(Refusal::radii);
    }
    double dx, dy;
    Box clip;
    bool displaced;
    if (!place(o, dx, dy, clip, displaced)) return refuse(Refusal::transform);
    const Box original = translated(v.rect, dx, dy);
    if (displaced && !bounded(original)) return refuse(Refusal::coordinates);
    const bool rounded = !even || radius > 0;
    // Precisión del float (propia de la GPU): una figura redondeada se mide
    // contra su caja original, que tiene que estar en el rango de la ventana.
    if (rounded && !bounded(original)) return refuse(Refusal::coordinates);
    const Box r = intersect(clip, original);
    if (empty(r)) return {};
    return emit(o, v.paint.color, r, original, rounded ? &c : nullptr, {}, {}, nullptr);
  }

  // T6.11: filtro de fondo, con los rechazos de la CPU (render_kernel.h, rama
  // BackdropFilter) y dos propios: más de un desenfoque en la cadena, y una
  // superficie tan grande que las texturas de trabajo no caben.
  Failure backdrop(const rs::Operation& o, bool below_layer) {
    if (!caps_.backdrop_filters) return refuse(Refusal::backdrop);
    const auto& v = f_.backdrops[o.payload];
    double dx, dy;
    Box clip;
    bool displaced;
    if (!place(o, dx, dy, clip, displaced)) return refuse(Refusal::transform);
    const Box original = translated(v.rect, dx, dy);
    if (!bounded(original)) return refuse(Refusal::coordinates);
    const bool even = uniform(v.radii);
    const double radius = even ? v.radii.top_left.x : 0;
    const Corners c = corners_of(v.radii);
    if (!even ? (!caps_.non_uniform_fills || !caps_.rounded_shapes || !radii_fit(c, v.rect.width, v.rect.height))
              : (radius > 0 && (!caps_.rounded_shapes || v.rect.width <= 0 || v.rect.height <= 0 ||
                                2 * radius > std::min(v.rect.width, v.rect.height))))
      return refuse(Refusal::radii);
    if (v.step_count > std::uint32_t(filters::max_steps)) return refuse(Refusal::backdrop);
    filters::Step steps[filters::max_steps];
    for (std::uint32_t k = 0; k < v.step_count; ++k) {
      const auto& s = f_.filter_steps[v.first_step + k];
      steps[k].kind = filters::Kind(s.kind);
      steps[k].amount = steps[k].kind == filters::Kind::blur ? filters::sigma_of_blur(s.amount) : s.amount;
    }
    Backdrop b;
    if (!filters::make_plan(steps, int(v.step_count), b.plan)) return refuse(Refusal::backdrop);
    const Box r = intersect(clip, original);
    if (b.plan.identity() || empty(r)) return {};
    constexpr std::uint32_t largest = 16384 - 2 * filters::max_radius - 2;
    if (b.plan.blurs() > 1 || (b.plan.blurs() == 1 && (!b.plan.groups[0].blurred || f_.width > largest || f_.height > largest)))
      return refuse(Refusal::backdrop);
    b.below_layer = below_layer;
    b.out = {int(std::floor(r.l)), int(std::floor(r.t)), int(std::ceil(r.r)), int(std::ceil(r.b))};
    const auto read = filters::read_box(b.plan, b.out, int(f_.width), int(f_.height));
    b.read = {std::min(read.l, b.out.l), std::min(read.t, b.out.t), std::max(read.r, b.out.r), std::max(read.b, b.out.b)};
    out_.backdrops.push_back(b);
    backdrop_ = true;
    const Failure f = emit(o, {}, r, original, !even || radius > 0 ? &c : nullptr, {}, {}, nullptr);
    backdrop_ = false;
    return f;
  }

  // T6.6: relleno con degradado lineal, con las reglas y rechazos de la rama
  // de degradados de la CPU (render_kernel.h): coordenadas del relleno y de la
  // caja del degradado, radios como un relleno (con non_uniform_gradients),
  // la opacidad del comando dentro de cada muestra.
  Failure gradient_fill(const rs::Operation& o, const rs::Fill& v) {
    if (v.paint.gradient >= f_.gradients.size()) return refuse(Refusal::command);
    const auto& g = f_.gradients[v.paint.gradient];
    double dx, dy;
    Box clip;
    bool displaced;
    if (!place(o, dx, dy, clip, displaced)) return refuse(Refusal::transform);
    const Box original = translated(v.rect, dx, dy), area = translated(g.box, dx, dy);
    if (displaced && (!bounded(original) || !bounded(area))) return refuse(Refusal::coordinates);
    const bool even = uniform(v.radii);
    const double radius = even ? v.radii.top_left.x : 0;
    const Corners c = corners_of(v.radii);
    if (!even) {
      if (!caps_.non_uniform_gradients || !caps_.rounded_shapes || !radii_fit(c, v.rect.width, v.rect.height)) return refuse(Refusal::radii);
    } else if (radius > 0 && (!caps_.rounded_shapes || v.rect.width <= 0 || v.rect.height <= 0 ||
                              2 * radius > std::min(v.rect.width, v.rect.height))) {
      return refuse(Refusal::radii);
    }
    const bool rounded = !even || radius > 0;
    if (rounded && !bounded(original)) return refuse(Refusal::coordinates);
    const Box r = intersect(clip, original);
    if (empty(r)) return {};
    // Registro de paradas: offsets (rellenos hasta múltiplo de 4) y colores
    // premultiplicados en double, como gradient_sample.
    const std::size_t n = g.stop_count, offsets = (n + 3) / 4 * 4;
    const std::size_t texels = offsets / 4 + n;
    if (out_.data_texels() + texels > max_data_texels) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
    const auto record = std::uint32_t(out_.data.size());
    for (std::size_t k = 0; k < offsets; ++k) out_.data.push_back(k < n ? f_.stops[g.first_stop + k].offset : 0.0f);
    for (std::size_t k = 0; k < n; ++k) {
      const auto& sc = f_.stops[g.first_stop + k].color;
      const double a = sc.a;
      out_.data.insert(out_.data.end(), {float(sc.b * a), float(sc.g * a), float(sc.r * a), float(a)});
    }
    const Gradient gp{&g, area, record, double(o.opacity)};
    return emit(o, {}, r, original, rounded ? &c : nullptr, {}, {}, nullptr, &gp);
  }

  // T6.7: sombra exterior rectangular, con los rechazos de la CPU en su orden
  // (render_kernel.h, rama BoxShadow): forma, recorte con radio, extensión,
  // coordenadas de la caja, desenfoque y coordenadas de la figura y su soporte
  // de 4 sigma. Con radios (segunda parte), la figura sigue la regla de CSS
  // para la extensión (rounded_shadow::spread_radii) y el hueco es la caja
  // redondeada; bajo un recorte con radio la pinta cuando el recorte no cambia
  // ningún píxel (clip_leaves_shadow), y si no la deja a la CPU.
  Failure box_shadow(const rs::Operation& o) {
    const auto& v = f_.shadows[o.payload];
    double dx, dy;
    Box clip;
    bool displaced;
    if (!place(o, dx, dy, clip, displaced)) return refuse(Refusal::transform);
    (void)displaced;
    const Box box = translated(v.rect, dx, dy);
    const Corners corners = corners_of(v.radii);
    bool round_box = false;
    for (int k = 0; k < 4; ++k)
      if (corners.x[k] != 0 || corners.y[k] != 0) round_box = true;
    if (v.inset || (round_box && !caps_.rounded_shadows)) return refuse(Refusal::shadow_shape);
    if (round_box && !radii_fit(corners, v.rect.width, v.rect.height)) return refuse(Refusal::shadow_shape);
    const bool curved = curved_clip(o);
    if (curved && !caps_.shadows_in_rounded_clip) return refuse(Refusal::nested_rounded_clip);
    const double extent = caps_.shadow_max_extent;
    if (v.rect.width > extent || v.rect.height > extent || std::abs(v.offset_x) > extent || std::abs(v.offset_y) > extent ||
        std::abs(v.spread) > extent)
      return refuse(Refusal::shadow_extent);
    if (!bounded(box)) return refuse(Refusal::coordinates);
    if (v.blur_radius > caps_.shadow_max_blur || (v.blur_radius > 0 && v.blur_radius < caps_.shadow_min_blur)) return refuse(Refusal::shadow_blur);
    const double spread = v.spread, sigma = v.blur_radius / 2;
    const Box source{box.l - spread + v.offset_x, box.t - spread + v.offset_y, box.r + spread + v.offset_x, box.b + spread + v.offset_y};
    const Box support{source.l - 4 * sigma, source.t - 4 * sigma, source.r + 4 * sigma, source.b + 4 * sigma};
    if (!bounded(source) || !bounded(support)) return refuse(Refusal::coordinates);
    if (empty(source)) return {};
    const Box r = intersect(clip, support);
    if (empty(r)) return {};
    if (!round_box) return emit_shadow(o, v.color, r, source, box, sigma);
    namespace rsh = software::rounded_shadow;
    rsh::Radii hole{};
    for (int k = 0; k < 4; ++k)
      if (corners.x[k] > 0 && corners.y[k] > 0) { hole.x[k] = corners.x[k]; hole.y[k] = corners.y[k]; }
    const rsh::Radii figure = rsh::spread_radii(hole, spread, source.r - source.l, source.b - source.t);
    if (!rsh::shape_fits(figure, sigma)) return refuse(Refusal::shadow_extent);
    if (!(rsh::any_radius(hole) || rsh::any_radius(figure))) return emit_shadow(o, v.color, r, source, box, sigma);
    // Bajo un recorte con radio, la CPU calcula la sombra en coordenadas
    // locales, sin el recorte, cuando ningún píxel del dibujo suma subceldas
    // de él (render_kernel.h, rama BoxShadow): entonces la GPU pinta lo mismo
    // sin recorte. Si alguno las suma, emit_clipped_round_shadow.
    if (curved && !clip_leaves_shadow(o, r, source, box, sigma, figure, hole))
      return emit_clipped_round_shadow(o, v.color, r, source, box, sigma, figure, hole);
    return emit_round_shadow(o, v.color, r, source, box, sigma, figure, hole, curved);
  }

  // La decisión "local" de la CPU para una sombra con radios bajo recorte con
  // radio: todas las filas centrales al recorte, o ningún píxel no central que
  // sume subceldas (rounded_shadow::Tables::work con el recorte). La cadena de
  // recortes se construye como en render_kernel.h (PushClip): solo los que
  // tienen radio, el más interior primero.
  // La cadena de recortes con radio de o como la de la CPU (CurvedClip), en
  // chain; devuelve el más interior o nullptr si no hay ninguno.
  const software::render_kernel::CurvedClip* curve_chain(const rs::Operation& o, std::deque<software::render_kernel::CurvedClip>& chain) const {
    namespace rk = software::render_kernel;
    std::vector<std::uint32_t> ids;
    for (auto i = o.clip; i != rs::none; i = f_.clips[i].parent)
      if (!zero(f_.clips[i].radii)) ids.push_back(i);
    const rk::CurvedClip* outer = nullptr;
    for (auto it = ids.rbegin(); it != ids.rend(); ++it) {
      const auto& c = f_.clips[*it];
      const auto& m = f_.transforms[c.transform].device;
      const Box b = translated(c.rect, m.dx, m.dy);
      rk::CurvedClip k{};
      k.original = {b.l, b.t, b.r, b.b};
      if (uniform(c.radii)) {
        k.radius = c.radii.top_left.x;
      } else {
        const Corners q = corners_of(c.radii);
        k.elliptic = true;
        for (int j = 0; j < 4; ++j) {
          k.corners.x[j] = q.x[j];
          k.corners.y[j] = q.y[j];
        }
      }
      k.outer = outer;
      chain.push_back(k);
      outer = &chain.back();
    }
    return outer;
  }

  bool clip_leaves_shadow(const rs::Operation& o, Box r, Box source, Box box, double sigma,
                          const software::rounded_shadow::Radii& figure, const software::rounded_shadow::Radii& hole) {
    namespace rk = software::render_kernel;
    std::deque<rk::CurvedClip> chain;
    if (!curve_chain(o, chain)) return true;
    const rk::CurvedClip& curve = chain.back();
    const int tx0 = int(std::floor(r.l)), tx1 = int(std::ceil(r.r)), ty0 = int(std::floor(r.t)), ty1 = int(std::ceil(r.b));
    bool central = true;
    for (int y = ty0; y < ty1 && central; ++y) {
      const auto c = rk::shadow_clip_central(curve, y, tx0, tx1);
      central = c.a == tx0 && c.b == tx1;
    }
    if (central) return true;
    namespace rsh = software::rounded_shadow;
    rsh::Tables<std::vector<double>, std::vector<int>> tables({}, {}, {}, {}, {}, {});
    const rk::ShadowClip clip{&curve};
    tables.shape({source.l, source.t, source.r, source.b}, figure, {box.l, box.t, box.r, box.b}, hole, sigma, {r.l, r.t, r.r, r.b}, tx0,
                 tx1, ty0, ty1, clip);
    return tables.work(clip).clipped == 0;
  }

  // T6.7, segunda parte: la sombra rectangular más, cerca de cada esquina, una
  // baldosa del atlas con los bytes de cobertura que da la CPU
  // (rounded_shadow::Tables, como render_kernel.h con tablas locales). La
  // baldosa de la esquina k cubre los píxeles de la zona de su muesca y de la
  // caja de esquina del hueco (sin desenfoque, las cajas de esquina de la
  // figura y del hueco): fuera de ellas la CPU da la cobertura rectangular.
  // Se calcula en coordenadas locales al primer píxel del dibujo, así dos
  // sombras con la misma geometría local comparten baldosas, también entre
  // cuadros (las guarda el atlas de glifos).
  Failure emit_round_shadow(const rs::Operation& o, const rs::Color& color, Box rect, Box source, Box excluded, double sigma,
                            const software::rounded_shadow::Radii& figure, const software::rounded_shadow::Radii& hole,
                            bool unclipped = false) {
    namespace rsh = software::rounded_shadow;
    namespace sm = software::shadow_math;
    if (!atlas_) {
      atlas_ = &local_atlas_;
      atlas_->begin_frame();
    }
    const double x0 = std::floor(rect.l), y0 = std::floor(rect.t), x1 = std::ceil(rect.r), y1 = std::ceil(rect.b);
    const int nx = int(x1 - x0), ny = int(y1 - y0);
    const rsh::Box ls{source.l - x0, source.t - y0, source.r - x0, source.b - y0};
    const rsh::Box lb{excluded.l - x0, excluded.t - y0, excluded.r - x0, excluded.b - y0};
    const rsh::Box lr{rect.l - x0, rect.t - y0, rect.r - x0, rect.b - y0};
    // Caja de píxeles [a, b) de un intervalo, acotada al dibujo.
    struct Tile { int l{}, t{}, r{}, b{}; };
    const auto cover_box = [](Tile& t, double l, double tp, double r, double b) {
      const Tile n{int(std::floor(l)), int(std::floor(tp)), int(std::ceil(r)), int(std::ceil(b))};
      if (n.l >= n.r || n.t >= n.b) return;
      if (t.l >= t.r) t = n;
      else t = {std::min(t.l, n.l), std::min(t.t, n.t), std::max(t.r, n.r), std::max(t.b, n.b)};
    };
    Tile tiles[4];
    for (int k = 0; k < 4; ++k) {
      Tile& t = tiles[k];
      const bool fig = figure.x[k] > 0 && figure.y[k] > 0, hol = hole.x[k] > 0 && hole.y[k] > 0;
      if (sigma > 0) {
        if (fig) {
          const rsh::Corner c = rsh::corner_of(ls, figure, k, sigma);
          cover_box(t, c.zone.l, c.zone.t, c.zone.r, c.zone.b);
        }
      } else if (fig) {
        const rsh::Box q = rsh::corner_box(ls, figure, k);
        cover_box(t, q.l, q.t, q.r, q.b);
      }
      if (hol) {
        const rsh::Box q = rsh::corner_box(lb, hole, k);
        cover_box(t, q.l, q.t, q.r, q.b);
      }
      t = {std::max(t.l, 0), std::max(t.t, 0), std::min(t.r, nx), std::min(t.b, ny)};
      if (t.l >= t.r || t.t >= t.b) t = {};
      if (std::uint32_t(t.r - t.l) > atlas_page_size || std::uint32_t(t.b - t.t) > atlas_page_size)
        return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
    }
    // Identidad de la geometría local: dos hashes de sus números.
    std::uint64_t h1 = 0xcbf29ce484222325ull, h2 = 0x84222325cbf29ce4ull;
    const auto mix = [&](double v) {
      std::uint64_t bits;
      std::memcpy(&bits, &v, sizeof bits);
      for (int b = 0; b < 8; ++b) {
        const auto byte = std::uint64_t((bits >> (8 * b)) & 0xffu);
        h1 = (h1 ^ byte) * 0x100000001b3ull;
        h2 = (h2 ^ (byte + 0x9eu)) * 0x100000001b3ull;
      }
    };
    for (double v : {ls.l, ls.t, ls.r, ls.b, lb.l, lb.t, lb.r, lb.b, lr.l, lr.t, lr.r, lr.b, sigma, double(nx), double(ny)}) mix(v);
    for (int k = 0; k < 4; ++k) {
      mix(figure.x[k]);
      mix(figure.y[k]);
      mix(hole.x[k]);
      mix(hole.y[k]);
    }
    // Tablas y ejes de la CPU, solo si alguna baldosa es nueva.
    std::optional<rsh::Tables<std::vector<double>, std::vector<int>>> tables;
    std::vector<double> axes;
    const auto prepare = [&] {
      if (tables) return;
      tables.emplace(std::vector<double>{}, std::vector<double>{}, std::vector<double>{}, std::vector<double>{},
                     std::vector<double>{}, std::vector<int>{});
      tables->shape(ls, figure, lb, hole, sigma, lr, 0, nx, 0, ny);
      tables->fill();
      axes.resize(2 * std::size_t(nx + ny));
      const auto axis = [&](int n, double low, double high, double a, double b, double el, double eh, double* all, double* part) {
        for (int i = 0; i < n; ++i) {
          const double lo = std::max(double(i), low), hi = std::min(double(i) + 1, high);
          const double v = lo < hi ? sm::integral(lo, hi, a, b, sigma) : 0.0;
          const double e = lo < hi ? sm::integral(std::max(lo, el), std::min(hi, eh), a, b, sigma) : 0.0;
          all[i] = std::clamp(v, 0.0, std::max(0.0, hi - lo));
          part[i] = std::clamp(e, 0.0, all[i]);
        }
      };
      axis(nx, lr.l, lr.r, ls.l, ls.r, lb.l, lb.r, axes.data(), axes.data() + nx);
      axis(ny, lr.t, lr.b, ls.t, ls.b, lb.t, lb.b, axes.data() + 2 * nx, axes.data() + 2 * nx + ny);
    };
    if (out_.data_texels() + 8 > max_data_texels) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
    const auto record = std::uint32_t(out_.data.size());
    for (int k = 0; k < 4; ++k) {
      const Tile t = tiles[k];
      if (t.l >= t.r) {
        out_.data.insert(out_.data.end(), {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f});
        continue;
      }
      const auto w = std::uint32_t(t.r - t.l), h = std::uint32_t(t.b - t.t);
      const GlyphKey key{shadow_tile_tag, h1, std::uint32_t(k), std::int32_t(t.l), std::uint32_t(t.t), w, h, std::uint32_t(h2)};
      bool failed = false;
      const auto slot = atlas_->place(key, w, h,
                                      [&](std::uint8_t* to) {
                                        prepare();
                                        const double* cols = axes.data();
                                        const double* rows = axes.data() + 2 * nx;
                                        for (int y = t.t; y < t.b; ++y) {
                                          const auto inside = tables->inside_hole(y);
                                          for (int x = t.l; x < t.r; ++x) {
                                            double covered = sm::cover(cols[x], rows[y], cols[nx + x], rows[ny + y]);
                                            if (x >= inside.first && x < inside.second) covered = 0;
                                            else covered = tables->cover(x, y, covered, cols[x], rows[y]);
                                            if (!std::isfinite(covered)) failed = true;
                                            *to++ = std::uint8_t(covered > 0 ? unsigned(std::min(covered, 1.0) * 255 + 0.5) : 0u);
                                          }
                                        }
                                      },
                                      out_.atlas_uploads);
      if (!slot || failed) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
      out_.data.insert(out_.data.end(), {float(t.l), float(t.t), float(t.r), float(t.b), float(slot->page), float(slot->x), float(slot->y), 0.0f});
    }
    return emit_shadow(o, color, rect, source, excluded, sigma, record, unclipped);
  }

  // Sombra con radios que un recorte con radio corta: la CPU no la calcula en
  // coordenadas locales sino en las del dispositivo, con el recorte
  // (render_kernel.h, rama BoxShadow y el pintado del oráculo). El codificador
  // hace la misma cuenta, con las mismas tablas y ejes, para los píxeles que la
  // necesitan: las zonas de esquina de la sombra y, por cada cuarto del dibujo,
  // la caja de los píxeles no centrales al recorte. Se guardan como baldosas
  // (hasta 8); fuera de ellas los píxeles son centrales al recorte y la GPU da
  // la sombra rectangular, como la CPU.
  Failure emit_clipped_round_shadow(const rs::Operation& o, const rs::Color& color, Box rect, Box source, Box excluded, double sigma,
                                    const software::rounded_shadow::Radii& figure, const software::rounded_shadow::Radii& hole) {
    namespace rk = software::render_kernel;
    namespace rsh = software::rounded_shadow;
    namespace sm = software::shadow_math;
    std::deque<rk::CurvedClip> chain;
    const rk::CurvedClip* curve = curve_chain(o, chain);
    if (!curve) return refuse(Refusal::nested_rounded_clip);
    if (!atlas_) {
      atlas_ = &local_atlas_;
      atlas_->begin_frame();
    }
    const int x0 = int(std::floor(rect.l)), y0 = int(std::floor(rect.t)), x1 = int(std::ceil(rect.r)), y1 = int(std::ceil(rect.b));
    const int nx = x1 - x0, ny = y1 - y0;
    const rsh::Box as{source.l, source.t, source.r, source.b}, ab{excluded.l, excluded.t, excluded.r, excluded.b},
        ar{rect.l, rect.t, rect.r, rect.b};
    struct Tile { int l{}, t{}, r{}, b{}; };
    const auto grow = [](Tile& t, int l, int tp, int r, int b) {
      if (l >= r || tp >= b) return;
      if (t.l >= t.r) t = {l, tp, r, b};
      else t = {std::min(t.l, l), std::min(t.t, tp), std::max(t.r, r), std::max(t.b, b)};
    };
    const auto grow_box = [&](Tile& t, double l, double tp, double r, double b) {
      grow(t, int(std::floor(l)), int(std::floor(tp)), int(std::ceil(r)), int(std::ceil(b)));
    };
    std::vector<Tile> tiles(8);
    for (int k = 0; k < 4; ++k) {
      const bool fig = figure.x[k] > 0 && figure.y[k] > 0, hol = hole.x[k] > 0 && hole.y[k] > 0;
      if (fig) {
        if (sigma > 0) {
          const rsh::Corner c = rsh::corner_of(as, figure, k, sigma);
          grow_box(tiles[k], c.zone.l, c.zone.t, c.zone.r, c.zone.b);
        } else {
          const rsh::Box q = rsh::corner_box(as, figure, k);
          grow_box(tiles[k], q.l, q.t, q.r, q.b);
        }
      }
      if (hol) {
        const rsh::Box q = rsh::corner_box(ab, hole, k);
        grow_box(tiles[k], q.l, q.t, q.r, q.b);
      }
    }
    // Píxeles no centrales al recorte, por cuartos del dibujo.
    const int mid = y0 + ny / 2;
    for (int y = y0; y < y1; ++y) {
      const auto c = rk::shadow_clip_central(*curve, y, x0, x1);
      const int half = y < mid ? 0 : 2;
      grow(tiles[4 + half], x0, y, std::min(c.a, x1), y + 1);
      grow(tiles[5 + half], std::max(c.b, x0), y, x1, y + 1);
    }
    for (auto& t : tiles) {
      t = {std::max(t.l, x0) - x0, std::max(t.t, y0) - y0, std::min(t.r, x1) - x0, std::min(t.b, y1) - y0};
      if (t.l >= t.r || t.t >= t.b) t = {};
      if (std::uint32_t(t.r - t.l) > atlas_page_size || std::uint32_t(t.b - t.t) > atlas_page_size)
        return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
    }
    // Identidad: la geometría en el dispositivo y la cadena de recortes.
    std::uint64_t h1 = 0x6a09e667f3bcc909ull, h2 = 0xbb67ae8584caa73bull;
    const auto mix = [&](double v) {
      std::uint64_t bits;
      std::memcpy(&bits, &v, sizeof bits);
      for (int b = 0; b < 8; ++b) {
        const auto byte = std::uint64_t((bits >> (8 * b)) & 0xffu);
        h1 = (h1 ^ byte) * 0x100000001b3ull;
        h2 = (h2 ^ (byte + 0x5bu)) * 0x100000001b3ull;
      }
    };
    for (double v : {as.l, as.t, as.r, as.b, ab.l, ab.t, ab.r, ab.b, ar.l, ar.t, ar.r, ar.b, sigma, double(x0), double(y0), double(nx), double(ny)})
      mix(v);
    for (int k = 0; k < 4; ++k) {
      mix(figure.x[k]);
      mix(figure.y[k]);
      mix(hole.x[k]);
      mix(hole.y[k]);
    }
    for (const rk::CurvedClip* k = curve; k; k = k->outer) {
      for (double v : {k->original.l, k->original.t, k->original.r, k->original.b, k->radius, k->elliptic ? 1.0 : 0.0}) mix(v);
      for (int j = 0; j < 4; ++j) {
        mix(k->corners.x[j]);
        mix(k->corners.y[j]);
      }
    }
    // Tablas y ejes de la CPU, solo si alguna baldosa es nueva.
    std::optional<rsh::Tables<std::vector<double>, std::vector<int>>> tables;
    std::vector<double> axes;
    const rk::ShadowClip clip{curve};
    bool failed = false;
    const auto prepare = [&] {
      if (tables) return;
      tables.emplace(std::vector<double>{}, std::vector<double>{}, std::vector<double>{}, std::vector<double>{},
                     std::vector<double>{}, std::vector<int>{});
      tables->shape(as, figure, ab, hole, sigma, ar, x0, x1, y0, y1, clip);
      tables->fill();
      axes.resize(2 * std::size_t(nx + ny));
      int skip[2]{};
      if (rk::shadow_axes({rect.l, rect.t, rect.r, rect.b}, {source.l, source.t, source.r, source.b},
                          {excluded.l, excluded.t, excluded.r, excluded.b}, sigma, x0, x1, y0, y1, true, nullptr, nullptr, axes.data(),
                          skip) != software::Status::ok)
        failed = true;
    };
    if (out_.data_texels() + 16 > max_data_texels) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
    const auto record = std::uint32_t(out_.data.size());
    for (std::uint32_t k = 0; k < 8; ++k) {
      const Tile t = tiles[k];
      if (t.l >= t.r) {
        out_.data.insert(out_.data.end(), {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f});
        continue;
      }
      const auto w = std::uint32_t(t.r - t.l), h = std::uint32_t(t.b - t.t);
      const GlyphKey key{shadow_tile_tag, h1, 8 + k, std::int32_t(t.l), std::uint32_t(t.t), w, h, std::uint32_t(h2)};
      const auto slot = atlas_->place(key, w, h,
                                      [&](std::uint8_t* to) {
                                        prepare();
                                        if (failed) return;
                                        const double* cols = axes.data();
                                        const double* rows = axes.data() + 2 * nx;
                                        for (int ly = t.t; ly < t.b; ++ly) {
                                          const int y = y0 + ly;
                                          const auto central = rk::shadow_clip_central(*curve, y, x0, x1);
                                          const bool special = tables->special_row(y);
                                          const auto inside = special ? tables->inside_hole(y) : std::pair<int, int>{x1, x1};
                                          for (int lx = t.l; lx < t.r; ++lx) {
                                            const int x = x0 + lx;
                                            double covered = sm::cover(cols[lx], rows[ly], cols[nx + lx], rows[ny + ly]);
                                            bool off = x < central.a || x >= central.b;
                                            if (off && !tables->needs_cells(x, y, clip)) off = false;
                                            if (off) covered = tables->clipped_cover(x, y, clip);
                                            else if (special)
                                              covered = x >= inside.first && x < inside.second ? 0.0 : tables->cover(x, y, covered, cols[lx], rows[ly]);
                                            if (!sm::bounded(covered, 1)) failed = true;
                                            covered = std::clamp(covered, 0.0, 1.0);
                                            *to++ = std::uint8_t(covered > 0 ? unsigned(covered * 255 + 0.5) : 0u);
                                          }
                                        }
                                      },
                                      out_.atlas_uploads);
      if (!slot || failed) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
      out_.data.insert(out_.data.end(), {float(t.l), float(t.t), float(t.r), float(t.b), float(slot->page), float(slot->x), float(slot->y), 0.0f});
    }
    return emit_shadow(o, color, rect, source, excluded, sigma, record, false, 8);
  }

  // T6.8: un tramo de imagen, como la rama de imágenes de la CPU
  // (render_kernel.h): se recorta a la cadena de recortes y se muestrea desde
  // el tramo entero. Los píxeles viven en el atlas de imágenes, que solo sube
  // lo nuevo; una imagen más grande que una página va por la CPU.
  Failure image(const rs::Operation& o) {
    const auto& v = f_.image_draws[o.payload];
    if (!glyphs_ || v.image >= glyphs_->images.size() || !glyphs_->images[v.image]) return refuse(Refusal::resource);
    const auto& decoded = *glyphs_->images[v.image];
    const auto& resource = f_.images[v.image];
    if (decoded.width <= 0 || decoded.height <= 0 || std::uint32_t(decoded.width) != resource.width ||
        std::uint32_t(decoded.height) != resource.height || decoded.pixels.size() != std::size_t(decoded.width) * std::size_t(decoded.height) * 4)
      return refuse(Refusal::resource);
    double dx, dy;
    Box clip;
    bool displaced;
    if (!place(o, dx, dy, clip, displaced)) return refuse(Refusal::transform);
    (void)displaced;
    const Box original = translated(v.destination, dx, dy);
    // El muestreo se mide contra el tramo entero: en el rango del float.
    if (!bounded(original)) return refuse(Refusal::coordinates);
    // T6.10: una capa afín la remuestrea el shader con la cuenta de la CPU, en
    // píxeles enteros del dispositivo (la ruta general la deja ahí).
    if (v.affine && (dx != std::floor(dx) || dy != std::floor(dy) || original.l != std::floor(original.l) ||
                     original.t != std::floor(original.t)))
      return refuse(Refusal::transform);
    const Box r = intersect(clip, original);
    if (empty(r)) return {};
    const auto w = std::uint32_t(decoded.width), h = std::uint32_t(decoded.height);
    if (w > image_page_size || h > image_page_size) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
    if (!image_atlas_) {
      image_atlas_ = glyphs_->image_atlas ? glyphs_->image_atlas : &local_image_atlas_;
      image_atlas_->begin_frame();
    }
    const GlyphKey key{resource.id.high, resource.id.low, 0, 0, w, h, 0, 0};
    const auto slot = image_atlas_->place(key, w, h,
                                          [&decoded](std::uint8_t* to) { std::memcpy(to, decoded.pixels.data(), decoded.pixels.size()); },
                                          out_.image_uploads);
    if (!slot) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
    if (out_.shapes.size() >= max_shapes) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
    ShapeInstance s{};
    const double x0 = std::floor(r.l), y0 = std::floor(r.t), x1 = std::ceil(r.r), y1 = std::ceil(r.b);
    s.box[0] = std::int32_t(x0);
    s.box[1] = std::int32_t(y0);
    s.box[2] = std::int32_t(x1);
    s.box[3] = std::int32_t(y1);
    const auto local = [&](Box b, float* to) {
      to[0] = float(b.l - x0);
      to[1] = float(b.t - y0);
      to[2] = float(b.r - x0);
      to[3] = float(b.b - y0);
    };
    local(r, s.rect);
    local(original, s.original);
    s.inner_original[0] = float(v.source.x);
    s.inner_original[1] = float(v.source.y);
    s.inner_original[2] = float(v.source.width);
    s.inner_original[3] = float(v.source.height);
    s.inner[0] = float(slot->x);
    s.inner[1] = float(slot->y);
    s.inner[2] = float(w);
    s.inner[3] = float(h);
    s.inner_radii_x[0] = float(o.opacity);
    s.flags[0] = slot->page;
    s.flags[2] = std::uint32_t(ShapeKind::image);
    if (v.affine) {
      // q(X, Y) = scale * (inversa * (X, Y) - (ox, oy)) en el píxel X de la
      // tesela de la CPU, que es el del dispositivo menos el desplazamiento.
      const auto& a = v.sample;
      const double X0 = x0 - dx, Y0 = y0 - dy;
      s.flags[1] = a.exact ? 2u : 1u;
      s.radii_x[0] = float(a.scale * a.a);
      s.radii_x[1] = float(a.scale * a.b);
      s.radii_x[2] = float(a.scale * a.c);
      s.radii_x[3] = float(a.scale * a.d);
      s.radii_y[0] = float(a.scale * (a.a * X0 + a.c * Y0 + a.e - a.ox));
      s.radii_y[1] = float(a.scale * (a.b * X0 + a.d * Y0 + a.f - a.oy));
      s.radii_y[2] = float(a.exact ? 1 : a.gx);
      s.radii_y[3] = float(a.exact ? 1 : a.gy);
    }
    if (const Failure f = clip_chain(o, s); f.status != EncodeStatus::ok) return f;
    push(o, s);
    return {};
  }

  bool curved_clip(const rs::Operation& o) const {
    for (auto i = o.clip; i != rs::none; i = f_.clips[i].parent)
      if (!zero(f_.clips[i].radii)) return true;
    return false;
  }

  // tiles: registro de baldosas de una sombra con radios (no_clip si no hay).
  Failure emit_shadow(const rs::Operation& o, const rs::Color& color, Box rect, Box source, Box excluded, double sigma,
                      std::uint32_t tiles = no_clip, bool unclipped = false, std::uint32_t tile_count = 4) {
    if (out_.shapes.size() >= max_shapes) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
    ShapeInstance s{};
    const double x0 = std::floor(rect.l), y0 = std::floor(rect.t), x1 = std::ceil(rect.r), y1 = std::ceil(rect.b);
    s.box[0] = std::int32_t(x0);
    s.box[1] = std::int32_t(y0);
    s.box[2] = std::int32_t(x1);
    s.box[3] = std::int32_t(y1);
    const auto local = [&](Box b, float* to) {
      to[0] = float(b.l - x0);
      to[1] = float(b.t - y0);
      to[2] = float(b.r - x0);
      to[3] = float(b.b - y0);
    };
    local(rect, s.rect);
    local(source, s.original);
    local(excluded, s.inner_original);
    s.inner[0] = float(sigma);
    if (tiles != no_clip) {
      s.flags[0] = tile_count;  // baldosas del registro (ae_shadow_tile)
      s.flags[1] = tiles;
    }
    s.color[0] = byte(color.b);
    s.color[1] = byte(color.g);
    s.color[2] = byte(color.r);
    s.color[3] = byte(color.a);
    s.flags[2] = std::uint32_t(ShapeKind::shadow);
    // unclipped: el recorte con radio no cambia ningún píxel (clip_leaves_shadow).
    if (unclipped) s.clip[0] = no_clip;
    else if (const Failure f = clip_chain(o, s); f.status != EncodeStatus::ok) return f;
    push(o, s);
    return {};
  }

  Failure stroke(const rs::Operation& o) {
    const auto& v = f_.strokes[o.payload];
    if (v.paint.kind != rs::PaintKind::solid || o.opacity != 1) return refuse(Refusal::command);
    const bool even = uniform(v.radii);
    const double radius = even ? v.radii.top_left.x : 0;
    const Corners c = corners_of(v.radii);
    if (!even) {
      if (!caps_.non_uniform_strokes || !caps_.rounded_shapes || !radii_fit(c, v.rect.width, v.rect.height)) return refuse(Refusal::radii);
    } else if (radius > 0 && (!caps_.rounded_shapes || v.rect.width <= 0 || v.rect.height <= 0 ||
                              2 * radius > std::min(v.rect.width, v.rect.height))) {
      return refuse(Refusal::radii);
    }
    if (!(v.width > 0)) return {};
    // Una línea central sin área puede ser un borde grueso de CSS cuya caja no
    // se puede reconstruir: se rechaza, nunca se omite (como la CPU).
    if (v.rect.width == 0 || v.rect.height == 0) return refuse(Refusal::degenerate_stroke);
    double dx, dy;
    Box clip;
    bool displaced;
    if (!place(o, dx, dy, clip, displaced)) return refuse(Refusal::transform);
    const Box center = translated(v.rect, dx, dy);
    const double half = v.width / 2;
    const Box original{center.l - half, center.t - half, center.r + half, center.b + half};
    const Box inner_original{center.l + half, center.t + half, center.r - half, center.b - half};
    if (displaced && (!bounded(original) || !bounded(inner_original))) return refuse(Refusal::coordinates);
    Corners out{}, in{};
    bool rounded = false, inner_rounded = false;
    if (!even) {
      rounded = inner_rounded = true;
      for (int k = 0; k < 4; ++k)
        if (c.x[k] > 0 && c.y[k] > 0) {
          out.x[k] = c.x[k] + half;
          out.y[k] = c.y[k] + half;
          in.x[k] = std::max(c.x[k] - half, 0.0);
          in.y[k] = std::max(c.y[k] - half, 0.0);
        }
      if (!empty(inner_original) && !radii_fit(in, inner_original.r - inner_original.l, inner_original.b - inner_original.t))
        return refuse(Refusal::radii);
    } else if (radius > 0) {
      const double outer_radius = radius + half, inner_radius = std::max(radius - half, 0.0);
      rounded = true;
      inner_rounded = inner_radius > 0;
      for (int k = 0; k < 4; ++k) {
        out.x[k] = out.y[k] = outer_radius;
        in.x[k] = in.y[k] = inner_radius;
      }
    }
    if ((rounded && !bounded(original)) || (inner_rounded && !bounded(inner_original))) return refuse(Refusal::coordinates);
    const Box outer = intersect(clip, original);
    if (empty(outer)) return {};
    const Box inner = intersect(clip, inner_original);
    return emit(o, v.paint.color, outer, original, rounded ? &out : nullptr, inner, inner_original, inner_rounded ? &in : nullptr);
  }

  // ---- Texto (T6.5) -------------------------------------------------------
  //
  // Las mismas reglas que la rama Text/TextShadow de la CPU en su ruta
  // general (render_kernel.h): rejilla de 1/64 con llround, la máscara de la
  // fase de cada glifo, su caja entera desde los bearings y el recorte
  // rectangular fraccionario. Las sombras de texto llegan como otra tirada
  // con el origen desplazado; las de desenfoque cero son texto.
  using MaskKey = std::tuple<const void*, std::uint32_t, std::uint32_t, unsigned, unsigned>;
  EncodeStatus index_masks() {
    if (glyphs_->masks.size() > text::max_frame_glyphs) return EncodeStatus::limit_exceeded;
    std::set<MaskKey> seen;
    std::uint64_t bytes = 0;
    for (const auto& m : glyphs_->masks) {
      if (!m) return EncodeStatus::invalid_mask;
      // Repetida para la CPU: mismo objeto de fuente y misma clave.
      if (!seen.insert({m->font.get(), m->glyph_id, m->flags, m->phase_x, m->phase_y}).second) return EncodeStatus::invalid_mask;
      if (m->bytes.size() > text::max_mask_bytes - bytes) return EncodeStatus::limit_exceeded;
      bytes += m->bytes.size();
      const auto id = rs::detail::font_id(m->font->source_hash);
      // Dos objetos de fuente con los mismos bytes, cara, tamaño y opciones
      // dan la misma máscara: vale la primera.
      masks_.emplace(GlyphKey{id.high, id.low, m->font->face_index, m->font->size_26_6, m->flags, m->glyph_id, m->phase_x, m->phase_y},
                     m.get());
    }
    return EncodeStatus::ok;
  }

  Failure glyphs(const rs::Operation& o) {
    const auto& v = f_.glyph_runs[o.payload];
    if (!glyphs_) return refuse(Refusal::resource);
    if (v.paint.kind != rs::PaintKind::solid || o.opacity != 1) return refuse(Refusal::command);
    // Sombra con desenfoque: T6.7 (la GPU aún no publica blurred_text_shadows).
    if (v.blur_radius != 0) return refuse(Refusal::text_shadow);
    double dx, dy;
    Box clip;
    bool displaced;
    if (!place(o, dx, dy, clip, displaced)) return refuse(Refusal::transform);
    const auto grid = [](double n, std::int64_t& out) {
      if (!std::isfinite(n) || std::abs(n) > 65536) return false;
      out = std::int64_t(std::llround(n * 64));
      return true;
    };
    std::int64_t bx, by;
    if (!grid(v.origin_x + dx, bx) || !grid(v.origin_y + dy, by)) return refuse(Refusal::text_position);
    const auto& font = f_.fonts[v.font];
    const auto size = std::int32_t(std::llround(v.size * 64));
    const auto floor64 = [](std::int64_t n) { return n / 64 - (n % 64 < 0); };
    for (std::uint32_t k = 0; k < v.glyph_count; ++k) {
      const auto& g = f_.glyphs[v.first_glyph + k];
      if (++glyph_uses_ > text::max_frame_glyphs) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
      // El pluma de la CPU se acota en 2^40 unidades de 1/64.
      if (!(std::abs(g.x) < 0x1p34 && std::abs(g.y) < 0x1p34)) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
      const std::int64_t x = bx + std::llround(g.x * 64), y = by + std::llround(g.y * 64);
      const std::int64_t ix = floor64(x), iy = floor64(y);
      const auto found = masks_.find(GlyphKey{font.id.high, font.id.low, font.face_index, size, v.style_flags, g.id,
                                              std::uint32_t(x - ix * 64), std::uint32_t(y - iy * 64)});
      if (found == masks_.end()) return {EncodeStatus::missing_mask, Refusal::none, current_, source_};
      const text::GlyphMaskA8& m = *found->second;
      const std::int64_t left = ix + m.bearing_left, top = iy - m.bearing_top;
      const Box original{double(left), double(top), double(left + m.width), double(top + m.height)};
      if (displaced && !bounded(original)) return refuse(Refusal::coordinates);
      const Box r = intersect(clip, original);
      if (empty(r)) continue;
      // Precisión del float: la caja de la máscara, local a su píxel, en rango.
      if (!bounded(original)) return refuse(Refusal::coordinates);
      const auto slot = atlas_->place(found->first, m.width, m.height,
                                      [&m](std::uint8_t* to) {
                                        for (std::uint32_t row = 0; row < m.height; ++row)
                                          std::memcpy(to + std::size_t(row) * m.width, m.bytes.data() + std::size_t(row) * m.stride, m.width);
                                      },
                                      out_.atlas_uploads);
      if (!slot) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
      if (const Failure f = emit_glyph(o, v.paint.color, r, original, *slot); f.status != EncodeStatus::ok) return f;
    }
    return {};
  }

  Failure emit_glyph(const rs::Operation& o, const rs::Color& color, Box rect, Box original, AtlasSlot slot) {
    if (out_.shapes.size() >= max_shapes) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
    ShapeInstance s{};
    const double x0 = std::floor(rect.l), y0 = std::floor(rect.t), x1 = std::ceil(rect.r), y1 = std::ceil(rect.b);
    s.box[0] = std::int32_t(x0);
    s.box[1] = std::int32_t(y0);
    s.box[2] = std::int32_t(x1);
    s.box[3] = std::int32_t(y1);
    const auto local = [&](Box b, float* to) {
      to[0] = float(b.l - x0);
      to[1] = float(b.t - y0);
      to[2] = float(b.r - x0);
      to[3] = float(b.b - y0);
    };
    local(rect, s.rect);
    local(original, s.original);
    s.inner[0] = float(slot.x);
    s.inner[1] = float(slot.y);
    s.color[0] = byte(color.b);
    s.color[1] = byte(color.g);
    s.color[2] = byte(color.r);
    s.color[3] = byte(color.a);
    s.flags[0] = slot.page;
    s.flags[2] = std::uint32_t(ShapeKind::glyph);
    if (const Failure f = clip_chain(o, s); f.status != EncodeStatus::ok) return f;
    push(o, s);
    return {};
  }

  // Grupo de bordes: las reglas de admisión de la CPU en su orden (radios,
  // coordenadas, estilos y límites del discontinuo). Con radios se pintan los
  // lados lisos, doble, groove, ridge, inset y outset; el discontinuo y el
  // punteado con radios todavía no (faltan sus capacidades).
  Failure borders(const rs::Operation& o) {
    const auto& v = f_.borders[o.payload];
    const bool curved = !zero(v.outer_radii) || !zero(v.inner_radii);
    double dx, dy;
    Box clip;
    bool displaced;
    if (!place(o, dx, dy, clip, displaced)) return refuse(Refusal::transform);
    const Box outer = translated(v.outer, dx, dy), inner = translated(v.inner, dx, dy);
    const Corners oc = corners_of(v.outer_radii), ic = corners_of(v.inner_radii);
    if (curved) {
      using S = rs::BorderStyle;
      if (!caps_.rounded_borders || !caps_.rounded_shapes) return refuse(Refusal::border_radii);
      for (const auto& side : v.sides) {
        const S style = side.style;
        if (style == S::none || style == S::solid) continue;
        const bool layered = style == S::double_line || style == S::groove || style == S::ridge || style == S::inset || style == S::outset;
        if (!(style == S::dashed && caps_.rounded_dashed_borders) && !(layered && caps_.rounded_layered_borders) &&
            !(style == S::dotted && caps_.rounded_dotted_borders))
          return refuse(Refusal::border_radii);
      }
      if (!radii_fit(oc, outer.r - outer.l, outer.b - outer.t)) return refuse(Refusal::border_radii);
      if (!empty(inner) && !radii_fit(ic, inner.r - inner.l, inner.b - inner.t)) return refuse(Refusal::border_radii);
    }
    if (empty(outer) || empty(inner) || !bounded(outer) || !bounded(inner) || inner.l < outer.l || inner.r > outer.r || inner.t < outer.t ||
        inner.b > outer.b)
      return refuse(Refusal::coordinates);
    // Grosor de cada lado como border_math::thickness (coordenadas del grupo).
    const double thickness[4]{v.inner.y - v.outer.y, v.outer.x + v.outer.width - v.inner.x - v.inner.width,
                              v.outer.y + v.outer.height - v.inner.y - v.inner.height, v.inner.x - v.outer.x};
    for (int side = 0; side < 4; ++side) {
      const auto style = v.sides[std::size_t(side)].style;
      if (style == rs::BorderStyle::none) continue;
      const double t = thickness[side], length = side % 2 == 0 ? v.outer.width : v.outer.height;
      if (!caps_.admits_border_style(std::uint32_t(style))) return refuse(Refusal::border_style);
      if (style == rs::BorderStyle::dashed && t > 0 &&
          (t < caps_.dashed_min_thickness || t > caps_.dashed_max_thickness || length / (6 * t) > caps_.dashed_max_segments))
        return refuse(Refusal::dashed_border);
    }
    const Box r = intersect(clip, outer);
    if (empty(r)) return {};
    // Píxeles que recorre la CPU (floor..ceil de r) menos los que quedan
    // enteros dentro del hueco, que no pintan: hasta cuatro tiras (arriba,
    // abajo, izquierda, derecha) sin píxeles en común. Con radios, el hueco
    // que se salta es la caja interior sin las columnas (o las filas) de sus
    // cajas de esquina, la de las dos que deja más área; el resto de píxeles
    // del hueco los descarta el shader.
    Box hole = inner;
    if (curved) {
      const Box across{inner.l + std::max(ic.x[0], ic.x[3]), inner.t, inner.r - std::max(ic.x[1], ic.x[2]), inner.b};
      const Box down{inner.l, inner.t + std::max(ic.y[0], ic.y[1]), inner.r, inner.b - std::max(ic.y[2], ic.y[3])};
      const auto area = [](Box b) { return empty(b) ? 0.0 : (b.r - b.l) * (b.b - b.t); };
      hole = area(across) >= area(down) ? across : down;
    }
    const double X0 = std::floor(r.l), Y0 = std::floor(r.t), X1 = std::ceil(r.r), Y1 = std::ceil(r.b);
    const double hx0 = std::max(X0, std::ceil(hole.l)), hy0 = std::max(Y0, std::ceil(hole.t));
    const double hx1 = std::min(X1, std::floor(hole.r)), hy1 = std::min(Y1, std::floor(hole.b));
    // Registro del grupo en DrawList::data: el color de cada lado y, con radios
    // y algún lado discontinuo, la geometría de rounded_dash (cuarto paso);
    // con radios y algún lado punteado, los discos de rounded_dot (quinto
    // paso), con los mismos rechazos que la CPU.
    bool dashed = false, dotted = false;
    for (const auto& side : v.sides) {
      dashed = dashed || side.style == rs::BorderStyle::dashed;
      dotted = dotted || side.style == rs::BorderStyle::dotted;
    }
    const bool arc = curved && dashed, round_dots = curved && dotted;
    namespace rdot = aether::rendering::software::rounded_dot;
    rdot::Dots dots;
    if (round_dots) {
      switch (rdot::make(group_of(v), caps_.dashed_max_segments, dots)) {
        case rdot::Build::radii: return refuse(Refusal::border_radii);
        case rdot::Build::too_many: return refuse(Refusal::dashed_border);
        case rdot::Build::ok: break;
      }
      for (const auto& sd : dots.sides)
        if (sd.rounded && 2 * sd.radius < caps_.dashed_min_thickness) return refuse(Refusal::dashed_border);
    }
    const std::size_t texels = 4 + (arc ? dash_record_texels : 0) + (round_dots ? dot_record_texels(dots.centers.size()) : 0);
    if (out_.data_texels() + texels > max_data_texels) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
    const auto record = std::uint32_t(out_.data_texels());
    for (int k = 0; k < 4; ++k) {
      const auto& c = v.sides[std::size_t(k)].color;
      out_.data.insert(out_.data.end(), {float(c.b), float(c.g), float(c.r), float(c.a)});
    }
    if (arc) push_dash(v);
    if (round_dots) push_dots(v, dots);
    std::uint32_t styles = 0;
    for (int side = 0; side < 4; ++side) styles |= std::uint32_t(v.sides[std::size_t(side)].style) << (8 * side);
    const auto strip = [&](double x0, double y0, double x1, double y1) -> Failure {
      if (x1 <= x0 || y1 <= y0) return {};
      if (out_.shapes.size() >= max_shapes) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
      ShapeInstance s{};
      s.box[0] = std::int32_t(x0);
      s.box[1] = std::int32_t(y0);
      s.box[2] = std::int32_t(x1);
      s.box[3] = std::int32_t(y1);
      const auto local = [&](Box b, float* to) {
        to[0] = float(b.l - x0);
        to[1] = float(b.t - y0);
        to[2] = float(b.r - x0);
        to[3] = float(b.b - y0);
      };
      local(r, s.rect);
      local(outer, s.original);
      local(inner, s.inner_original);
      for (int k = 0; k < 4; ++k) {
        s.inner[k] = float(thickness[k]);
        s.radii_x[k] = float(oc.x[k]);
        s.radii_y[k] = float(oc.y[k]);
        s.inner_radii_x[k] = float(ic.x[k]);
        s.inner_radii_y[k] = float(ic.y[k]);
      }
      s.color[0] = record;
      s.flags[0] = curved ? 1u : 0u;
      s.flags[1] = (arc ? 1u : 0u) | (round_dots ? 2u : 0u);
      s.flags[2] = std::uint32_t(ShapeKind::border);
      s.flags[3] = styles;
      if (const Failure f = clip_chain(o, s); f.status != EncodeStatus::ok) return f;
      push(o, s);
      return {};
    };
    if (hx1 <= hx0 || hy1 <= hy0) return strip(X0, Y0, X1, Y1);
    Failure f = strip(X0, Y0, X1, hy0);
    if (f.status == EncodeStatus::ok) f = strip(X0, hy1, X1, Y1);
    if (f.status == EncodeStatus::ok) f = strip(X0, hy0, hx0, hy1);
    if (f.status == EncodeStatus::ok) f = strip(hx1, hy0, X1, hy1);
    return f;
  }

  // El grupo como lo ve la CPU (prep::BorderGroup, en float).
  static aether::rendering::preparation::BorderGroup group_of(const rs::Borders& v) {
    namespace prep = aether::rendering::preparation;
    const auto rect = [](const rs::Rect& r) { return prep::Rect{float(r.x), float(r.y), float(r.width), float(r.height)}; };
    const auto radii = [](const rs::Radii& r) {
      prep::Radii o{};
      o.top_left_x = float(r.top_left.x); o.top_left_y = float(r.top_left.y);
      o.top_right_x = float(r.top_right.x); o.top_right_y = float(r.top_right.y);
      o.bottom_right_x = float(r.bottom_right.x); o.bottom_right_y = float(r.bottom_right.y);
      o.bottom_left_x = float(r.bottom_left.x); o.bottom_left_y = float(r.bottom_left.y);
      return o;
    };
    prep::BorderGroup g{};
    g.outer = rect(v.outer);
    g.inner = rect(v.inner);
    g.outer_radii = radii(v.outer_radii);
    g.inner_radii = radii(v.inner_radii);
    for (int k = 0; k < 4; ++k) {
      g.sides[std::size_t(k)].present = v.sides[std::size_t(k)].style != rs::BorderStyle::none;
      g.sides[std::size_t(k)].style = int(v.sides[std::size_t(k)].style);
    }
    return g;
  }

  // Geometría de rounded_dash del grupo, la misma que calcula la CPU (en
  // coordenadas del grupo, en double), con las posiciones pasadas a relativas
  // a la esquina superior izquierda de la caja exterior y luego a float. El
  // shader mide las muestras igual (coverage.hlsli, ae_dash_position).
  void push_dash(const rs::Borders& v) {
    namespace rd = aether::rendering::software::rounded_dash;
    const auto g = group_of(v);
    const rd::Geometry geo = rd::make(g);
    const double ox = g.outer.x, oy = g.outer.y;
    const std::size_t first = out_.data.size();
    for (const auto& c : geo.corners) {
      out_.data.insert(out_.data.end(), {c.round ? 1.0f : 0.0f, float(c.rx), float(c.ry), float(c.cx - ox), float(c.cy - oy), float(c.sx),
                                         float(c.sy), float(c.split), float(c.at_split), float(c.quarter)});
      for (double t : c.theta) out_.data.push_back(float(t));
      for (double l : c.length) out_.data.push_back(float(l));
    }
    for (int k = 0; k < 4; ++k) {
      const auto& d = geo.sides[std::size_t(k)];
      const double o = k % 2 == 0 ? ox : oy;
      out_.data.insert(out_.data.end(), {float(d.length), float(d.period), float(d.start_part), float(d.straight_start - o),
                                         float(d.straight_end - o), float(d.end_part)});
    }
    out_.data.resize(first + dash_record_texels * 4, 0.0f);
  }

  // Discos de rounded_dot (coverage.hlsli, ae_rounded_dot): 16 floats por lado
  // y luego los centros de las esquinas, todo relativo a la esquina superior
  // izquierda de la caja exterior.
  void push_dots(const rs::Borders& v, const aether::rendering::software::rounded_dot::Dots& dots) {
    const double ox = float(v.outer.x), oy = float(v.outer.y);
    const std::size_t first = out_.data.size();
    for (int k = 0; k < 4; ++k) {
      const auto& d = dots.sides[std::size_t(k)];
      const bool h = k % 2 == 0;
      const double along = h ? ox : oy, across = h ? oy : ox;
      out_.data.insert(out_.data.end(), {d.rounded ? 1.0f : 0.0f, float(d.radius), float(d.r2), float(d.n), float(d.step), float(d.start_arc),
                                         float(d.straight), d.start_round ? 1.0f : 0.0f, d.end_round ? 1.0f : 0.0f, float(d.origin - along),
                                         float(d.line - across), float(d.first), float(d.count), 0.0f, 0.0f, 0.0f});
    }
    for (const auto& c : dots.centers) out_.data.insert(out_.data.end(), {float(c.x - ox), float(c.y - oy)});
    out_.data.resize(first + dot_record_texels(dots.centers.size()) * 4, 0.0f);
  }

  void push(const rs::Operation& o, const ShapeInstance& s) {
    const auto index = std::uint32_t(out_.shapes.size());
    out_.shapes.push_back(s);
    if (backdrop_) {
      out_.shapes.back().flags[2] = std::uint32_t(ShapeKind::backdrop);
      out_.commands.push_back({CommandKind::backdrop, index, std::uint32_t(out_.backdrops.size() - 1), 255, o.source});
      return;
    }
    if (!out_.commands.empty() && out_.commands.back().kind == CommandKind::shapes) ++out_.commands.back().count;
    else out_.commands.push_back({CommandKind::shapes, index, 1, 255, o.source});
  }

  // T6.6: degradado de un relleno (ShapeKind::gradient, ver draw_list.h).
  struct Gradient {
    const rs::LinearGradient* g{};
    Box area{};
    std::uint32_t record{};
    double opacity{1};
  };
  Failure emit(const rs::Operation& o, const rs::Color& color, Box rect, Box original, const Corners* outer, Box inner,
               Box inner_original, const Corners* hole, const Gradient* gradient = nullptr) {
    if (out_.shapes.size() >= max_shapes) return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
    ShapeInstance s{};
    // Los mismos píxeles que recorre la CPU: de floor(l) a ceil(r).
    const double x0 = std::floor(rect.l), y0 = std::floor(rect.t), x1 = std::ceil(rect.r), y1 = std::ceil(rect.b);
    s.box[0] = std::int32_t(x0);
    s.box[1] = std::int32_t(y0);
    s.box[2] = std::int32_t(x1);
    s.box[3] = std::int32_t(y1);
    const auto local = [&](Box b, float* to) {
      to[0] = float(b.l - x0);
      to[1] = float(b.t - y0);
      to[2] = float(b.r - x0);
      to[3] = float(b.b - y0);
    };
    local(rect, s.rect);
    // Sin esquinas solo cuenta el recorte; la caja original no se lee.
    local(outer ? original : rect, s.original);
    if (outer)
      for (int k = 0; k < 4; ++k) {
        s.radii_x[k] = float(outer->x[k]);
        s.radii_y[k] = float(outer->y[k]);
      }
    if (!empty(inner)) {
      local(inner, s.inner);
      local(hole ? inner_original : inner, s.inner_original);
      if (hole)
        for (int k = 0; k < 4; ++k) {
          s.inner_radii_x[k] = float(hole->x[k]);
          s.inner_radii_y[k] = float(hole->y[k]);
        }
    }
    s.color[0] = byte(color.b);
    s.color[1] = byte(color.g);
    s.color[2] = byte(color.r);
    s.color[3] = byte(color.a);
    s.flags[0] = outer ? 1u : 0u;
    s.flags[1] = hole && !empty(inner) ? 1u : 0u;
    if (gradient) {
      // t de gradient_sample, en coordenadas locales: el origen entero de la
      // figura se resta en double y el float solo guarda lo pequeño.
      const auto& g = *gradient->g;
      const Box a = gradient->area;
      const double length = (a.r - a.l) * std::abs(g.direction_x) + (a.b - a.t) * std::abs(g.direction_y);
      const double cx = (a.l + a.r) * .5, cy = (a.t + a.b) * .5;
      const double numerator = (x0 - cx) * g.direction_x + (y0 - cy) * g.direction_y;
      const bool valid = length > 0 && std::isfinite(length);
      s.inner[0] = float(valid ? .5 + numerator / length : numerator);
      s.inner[1] = float(valid ? g.direction_x / length : g.direction_x);
      s.inner[2] = float(valid ? g.direction_y / length : g.direction_y);
      s.inner[3] = float(gradient->opacity);
      s.color[0] = gradient->record;
      s.color[1] = g.stop_count;
      s.color[2] = valid ? 0u : 1u;
      s.color[3] = 0;
      s.flags[2] = std::uint32_t(ShapeKind::gradient);
    }
    if (const Failure f = clip_chain(o, s); f.status != EncodeStatus::ok) return f;
    push(o, s);
    return {};
  }

  // T6.9: curvas de los recortes redondeados activos (la cadena outer de la
  // CPU: todos los antepasados con radios, el más interior primero), una vez
  // por recorte, en DrawList::data.
  struct ClipRecord {
    bool built{};
    std::uint32_t first{no_clip}, count{};
    double ox{}, oy{};
  };
  Failure clip_chain(const rs::Operation& o, ShapeInstance& s) {
    s.clip[0] = no_clip;
    if (o.clip == rs::none) return {};
    ClipRecord& rec = clip_records_[o.clip];
    if (!rec.built) {
      std::vector<std::uint32_t> chain;
      for (auto i = o.clip; i != rs::none; i = f_.clips[i].parent)
        if (!zero(f_.clips[i].radii)) chain.push_back(i);
      if (!chain.empty()) {
        if (out_.data_texels() + chain.size() * clip_curve_texels > max_data_texels)
          return {EncodeStatus::limit_exceeded, Refusal::none, current_, source_};
        const auto box_of = [&](std::uint32_t i) {
          const auto& m = f_.transforms[f_.clips[i].transform].device;
          return translated(f_.clips[i].rect, m.dx, m.dy);
        };
        const Box first = box_of(chain.front());
        rec.ox = std::floor(first.l);
        rec.oy = std::floor(first.t);
        rec.first = std::uint32_t(out_.data.size());
        rec.count = std::uint32_t(chain.size());
        for (const auto i : chain) {
          const auto& c = f_.clips[i];
          const Box b = box_of(i);
          const bool even = uniform(c.radii);
          const Corners k = corners_of(c.radii);
          out_.data.insert(out_.data.end(), {float(b.l - rec.ox), float(b.t - rec.oy), float(b.r - rec.ox), float(b.b - rec.oy),
                                             float(even ? c.radii.top_left.x : 0), even ? 0.0f : 1.0f, 0.0f, 0.0f});
          for (int j = 0; j < 4; ++j) out_.data.push_back(even ? 0.0f : float(k.x[j]));
          for (int j = 0; j < 4; ++j) out_.data.push_back(even ? 0.0f : float(k.y[j]));
        }
      }
      rec.built = true;
    }
    if (rec.first == no_clip) return {};
    if (s.flags[2] == std::uint32_t(ShapeKind::border) && !caps_.borders_in_rounded_clip) return refuse(Refusal::nested_rounded_clip);
    s.clip[0] = rec.first;
    s.clip[1] = rec.count;
    s.clip[2] = std::uint32_t(std::int32_t(rec.ox - s.box[0]));
    s.clip[3] = std::uint32_t(std::int32_t(rec.oy - s.box[1]));
    return {};
  }

  const rs::Frame& f_;
  DrawList& out_;
  rs::BackendCapabilities caps_;
  Box viewport_{};
  std::vector<Box> clip_boxes_;
  std::vector<ClipRecord> clip_records_;
  std::uint32_t current_{}, source_{};
  bool backdrop_{};  // la figura que se emite es la de un filtro de fondo
  const GlyphInputs* glyphs_{};
  GlyphAtlas local_atlas_;
  GlyphAtlas* atlas_{};
  ImageAtlas local_image_atlas_;
  ImageAtlas* image_atlas_{};
  std::map<GlyphKey, const text::GlyphMaskA8*> masks_;
  std::size_t glyph_uses_{};
};

}  // namespace

EncodeResult encode(const resolved::Frame& frame, DrawList& list, const resolved::BackendCapabilities& caps) {
  return Encoder(frame, list, resolved::narrow(caps, gpu_capabilities), nullptr).run();
}

EncodeResult encode(const resolved::Frame& frame, DrawList& list, const GlyphInputs& glyphs, const resolved::BackendCapabilities& caps) {
  return Encoder(frame, list, resolved::narrow(caps, gpu_capabilities), &glyphs).run();
}

}  // namespace aether::rendering::gpu
