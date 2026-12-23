// Cuadro resuelto del render propio de AetherUI (T1.1 del roadmap).
//
// Es la representación intermedia que comparten todos los backends: el
// resolvedor la produce una vez por cuadro y cada backend (CPU, Direct3D 11,
// Vulkan) la consume sin volver a interpretar la display list. La
// especificación completa está en docs/render-nativo-cuadro-resuelto.md.
//
// Reglas del formato:
//  - Ningún campo dice quién va a pintar: no hay costes de CPU, punteros a
//    píxeles, formatos de textura ni identificadores de un API gráfico.
//  - Los recursos (imágenes, fuentes) se nombran por identidad, nunca por
//    puntero.
//  - La geometría de cada operación está en el espacio local de su nodo de
//    transformación; la matriz `device` de ese nodo la lleva a píxeles de
//    dispositivo. Con el nodo raíz y escala 1 la geometría ya está en píxeles.
//  - Todo son tablas planas con índices, sin memoria propia por operación.
//
// Esta cabecera no depende de aether.h ni de ningún backend.
#ifndef AETHER_RENDERING_RESOLVED_FRAME_H
#define AETHER_RENDERING_RESOLVED_FRAME_H

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace aether::rendering::resolved {

inline constexpr std::uint32_t format_version = 1;

using Index = std::uint32_t;
inline constexpr Index none = 0xFFFFFFFFu;

// Límites propios del formato. Los comprueba validate(); un backend puede
// aceptar menos y lo declara en sus capacidades (T1.3), nunca aquí.
namespace limits {
inline constexpr std::uint32_t max_dimension = 65536;         // píxeles de dispositivo por lado
inline constexpr std::size_t max_operations = 262144;
inline constexpr std::size_t max_nodes = 65536;               // transformaciones, recortes, scrolls
inline constexpr std::size_t max_layer_depth = 256;
inline constexpr std::size_t max_gradient_stops = 64;         // por degradado
inline constexpr std::size_t max_frame_gradient_stops = 65536;
inline constexpr std::size_t max_run_glyphs = 65536;          // por tirada
inline constexpr std::size_t max_frame_glyphs = 1048576;
inline constexpr std::size_t max_filter_steps = 16;           // por filtro
inline constexpr std::size_t max_resources = 65536;           // imágenes y fuentes por cuadro
inline constexpr double max_coordinate = 16777216.0;          // 2^24, exacto en float
inline constexpr double max_font_size = 65536.0;
}

// ---- Valores ---------------------------------------------------------------

// Rectángulo local: origen y tamaño, tal como llega del productor. Guardar el
// tamaño (y no el borde derecho) no pierde nada respecto al float de entrada.
struct Rect { double x{}, y{}, width{}, height{}; };
// Caja en píxeles de dispositivo, por sus bordes.
struct Box { double left{}, top{}, right{}, bottom{}; };

// Misma convención que aether_transform_matrix:
//   x' = x*m11 + y*m21 + dx;  y' = x*m12 + y*m22 + dy
struct Matrix { double m11{1}, m12{}, m21{}, m22{1}, dx{}, dy{}; };

struct Corner { double x{}, y{}; };
struct Radii { Corner top_left{}, top_right{}, bottom_right{}, bottom_left{}; };

// Color sin premultiplicar, componentes en [0,1], tal como llega de la
// display list. El formato no convierte espacios de color.
struct Color { float r{}, g{}, b{}, a{}; };

// Identidad de un recurso: 128 bits derivados de su contenido. Dos cuadros
// que nombran la misma identidad se refieren a los mismos bytes.
struct ResourceId { std::uint64_t high{}, low{}; };

// ---- Tablas ----------------------------------------------------------------

struct ScrollNode { std::int64_t id{}; double x{}, y{}; };

// Árbol de transformaciones. transforms[0] es la raíz. `local` va del nodo
// a su padre; `device` es la acumulada hasta píxeles de dispositivo y es la
// que manda al pintar. Un nodo con `scroll` es una traslación (-x, -y): el
// compositor puede mover el scroll recalculando `device` sin volver a resolver.
struct TransformNode { Index parent{none}; Index scroll{none}; Matrix local{}; Matrix device{}; std::uint32_t source{}; };

// Cadena de recortes. El recorte efectivo es la intersección del nodo con
// todos sus padres. `device_bounds` es un rectángulo conservador en píxeles
// de dispositivo de esa intersección (el "rectángulo" del recorte resuelto);
// la forma exacta la dan `rect`, `radii` y `transform` (la "pila de formas").
struct ClipNode { Index parent{none}; Index transform{}; Rect rect{}; Radii radii{}; Box device_bounds{}; std::uint32_t source{}; };

struct GradientStop { float offset{}; Color color{}; };
struct LinearGradient { Rect box{}; double direction_x{}, direction_y{}; Index first_stop{}; std::uint32_t stop_count{}; };

enum class PaintKind : std::uint8_t { solid, linear_gradient };
struct Paint { PaintKind kind{PaintKind::solid}; Color color{}; Index gradient{none}; };

struct ImageResource { ResourceId id{}; std::uint32_t width{}, height{}; };
struct FontResource { ResourceId id{}; std::uint32_t face_index{}; };

// Posición del glifo relativa al origen de su tirada, en el espacio local.
struct Glyph { std::uint32_t id{}; double x{}, y{}; };

enum class FilterKind : std::uint8_t { blur, brightness, contrast, saturate };
// `amount`: en blur, el radio de desenfoque en el espacio local (sigma =
// radio/2, como BoxShadow); en los demas, el factor de CSS.
struct FilterStep { FilterKind kind{}; double amount{}; };

// Trozo de pintado: rango de operaciones con el identificador que le dio el
// motor, en orden de inicio. Los rangos pueden anidarse (el de fuera va
// antes), pero no solaparse a medias.
struct Chunk { std::int64_t id{}; Index first_operation{}; std::uint32_t operation_count{}; };

// ---- Operaciones -----------------------------------------------------------

enum class OperationKind : std::uint8_t {
 fill, stroke, borders, box_shadow, image, glyphs, backdrop_filter, begin_layer, end_layer
};
enum class Role : std::uint8_t { content, scrollbar_track, scrollbar_thumb, scrollbar_corner };

// Cabecera común. `payload` indexa la tabla de su tipo (end_layer no tiene).
// `source` es el índice del comando de entrada que produjo la operación:
// sirve para que un backend diga qué comando rechaza y para depurar.
struct Operation {
 OperationKind kind{}; Role role{Role::content};
 Index transform{}; Index clip{none}; Index payload{none};
 float opacity{1};
 std::uint32_t source{};
};

struct Fill { Rect rect{}; Radii radii{}; Paint paint{}; };
// Trazo centrado en el borde de `rect`.
struct Stroke { Rect rect{}; Radii radii{}; double width{}; Paint paint{}; };

enum class BorderStyle : std::uint8_t { none, hidden, dotted, dashed, solid, double_line, groove, ridge, inset, outset };
struct BorderSide { BorderStyle style{BorderStyle::none}; Color color{}; };
// Los cuatro lados de una caja como una sola operación, para que las uniones
// en esquina se resuelvan juntas. Orden: arriba, derecha, abajo, izquierda.
struct Borders { Rect outer{}, inner{}; Radii outer_radii{}, inner_radii{}; std::array<BorderSide,4> sides{}; };

// Semántica de CSS: `blur_radius` es el radio de desenfoque (sigma = radio/2).
struct BoxShadow { Rect rect{}; Radii radii{}; double offset_x{}, offset_y{}, blur_radius{}, spread{}; Color color{}; bool inset{}; };

// T6.10: affine, el remuestreo de una capa afín (preparation::AffineSampling);
// solo lo pinta la GPU.
struct AffineSample { double a{1},b{},c{},d{1},e{},f{}; double scale{1},ox{},oy{}; int gx{1},gy{1}; bool exact{}; };
struct ImageDraw { Rect destination{}; Rect source{}; Index image{}; bool affine{}; AffineSample sample{}; };

// Texto ya conformado. Una sombra de texto es otra tirada con el origen
// desplazado, pintura sólida y `blur_radius` mayor que cero.
struct GlyphRun {
 Index font{}; double size{}; std::uint32_t style_flags{};
 double origin_x{}, origin_y{};      // inicio de la línea base
 Index first_glyph{}; std::uint32_t glyph_count{};
 Paint paint{}; double blur_radius{};
};

struct BackdropFilter { Rect rect{}; Radii radii{}; Index first_step{}; std::uint32_t step_count{}; };

// Capa aislada: lo pintado entre begin_layer y end_layer se compone como una
// unidad con la opacidad de la cabecera de begin_layer.
struct Layer { std::uint64_t id{}; Box device_bounds{}; };

struct Frame {
 std::uint32_t version{format_version};
 std::uint32_t width{}, height{};   // píxeles de dispositivo
 double device_scale{1};            // informativo: ya está dentro de las matrices
 std::vector<TransformNode> transforms;
 std::vector<ScrollNode> scrolls;
 std::vector<ClipNode> clips;
 std::vector<LinearGradient> gradients;
 std::vector<GradientStop> stops;
 std::vector<ImageResource> images;
 std::vector<FontResource> fonts;
 std::vector<Glyph> glyphs;
 std::vector<FilterStep> filter_steps;
 std::vector<Chunk> chunks;
 std::vector<Operation> operations;
 std::vector<Fill> fills;
 std::vector<Stroke> strokes;
 std::vector<Borders> borders;
 std::vector<BoxShadow> shadows;
 std::vector<ImageDraw> image_draws;
 std::vector<GlyphRun> glyph_runs;
 std::vector<BackdropFilter> backdrops;
 std::vector<Layer> layers;
};

// ---- Validación estructural ------------------------------------------------

enum class IssueCode : std::uint8_t {
 version = 1, dimensions, limit, root, order, index, number, matrix, scroll,
 rect, radii, color, opacity, paint, gradient, stroke, borders, shadow, image,
 glyphs, filter, chunk, role, payload, layer
};
// `table` nombra la tabla (texto estático) e `index` la fila que falla.
struct Issue { IssueCode code{}; const char* table{""}; std::size_t index{}; };

namespace detail {
inline bool finite(double v) noexcept { return std::isfinite(v) && std::abs(v) <= limits::max_coordinate; }
inline bool ok(const Rect& r) noexcept { return finite(r.x)&&finite(r.y)&&finite(r.width)&&finite(r.height)&&finite(r.x+r.width)&&finite(r.y+r.height)&&r.width>=0&&r.height>=0; }
inline bool ok(const Box& r) noexcept { return finite(r.left)&&finite(r.top)&&finite(r.right)&&finite(r.bottom)&&r.left<=r.right&&r.top<=r.bottom; }
inline bool ok(const Corner& c) noexcept { return finite(c.x)&&finite(c.y)&&c.x>=0&&c.y>=0; }
inline bool ok(const Radii& r) noexcept { return ok(r.top_left)&&ok(r.top_right)&&ok(r.bottom_right)&&ok(r.bottom_left); }
inline bool unit(float v) noexcept { return std::isfinite(v) && v>=0 && v<=1; }
inline bool ok(const Color& c) noexcept { return unit(c.r)&&unit(c.g)&&unit(c.b)&&unit(c.a); }
inline bool ok(const Matrix& m) noexcept { return finite(m.m11)&&finite(m.m12)&&finite(m.m21)&&finite(m.m22)&&finite(m.dx)&&finite(m.dy); }
inline bool same(const Matrix& a,const Matrix& b) noexcept { return a.m11==b.m11&&a.m12==b.m12&&a.m21==b.m21&&a.m22==b.m22&&a.dx==b.dx&&a.dy==b.dy; }
inline bool close(double a,double b) noexcept { double s=std::abs(a)>std::abs(b)?std::abs(a):std::abs(b); if(s<1)s=1; return std::abs(a-b)<=1e-9*s; }
inline bool inside(const Rect& a,const Rect& b) noexcept { return a.x>=b.x&&a.y>=b.y&&a.x+a.width<=b.x+b.width&&a.y+a.height<=b.y+b.height; }
inline bool inside(const Box& a,const Box& b) noexcept { return a.left>=b.left&&a.top>=b.top&&a.right<=b.right&&a.bottom<=b.bottom; }
inline bool range(Index first,std::uint32_t count,std::size_t size) noexcept { return first<=size && count<=size-first; }
}

// Composición "primero a, después b" con la convención de Matrix.
inline Matrix compose(const Matrix& a,const Matrix& b) noexcept {
 return { a.m11*b.m11+a.m12*b.m21, a.m11*b.m12+a.m12*b.m22,
          a.m21*b.m11+a.m22*b.m21, a.m21*b.m12+a.m22*b.m22,
          a.dx*b.m11+a.dy*b.m21+b.dx, a.dx*b.m12+a.dy*b.m22+b.dy };
}

// Devuelve el primer defecto, o nada si el cuadro es coherente. No reserva
// memoria salvo la pila de capas y de trozos (acotadas por los límites).
inline std::optional<Issue> validate(const Frame& f) {
 using namespace detail;
 const auto fail=[](IssueCode c,const char* t,std::size_t i){ return std::optional<Issue>{Issue{c,t,i}}; };
 if(f.version!=format_version) return fail(IssueCode::version,"frame",0);
 if(!f.width||!f.height||f.width>limits::max_dimension||f.height>limits::max_dimension||
    !std::isfinite(f.device_scale)||f.device_scale<=0) return fail(IssueCode::dimensions,"frame",0);
 if(f.operations.size()>limits::max_operations) return fail(IssueCode::limit,"operations",f.operations.size());
 if(f.transforms.size()>limits::max_nodes) return fail(IssueCode::limit,"transforms",f.transforms.size());
 if(f.clips.size()>limits::max_nodes) return fail(IssueCode::limit,"clips",f.clips.size());
 if(f.scrolls.size()>limits::max_nodes) return fail(IssueCode::limit,"scrolls",f.scrolls.size());
 if(f.stops.size()>limits::max_frame_gradient_stops) return fail(IssueCode::limit,"stops",f.stops.size());
 if(f.glyphs.size()>limits::max_frame_glyphs) return fail(IssueCode::limit,"glyphs",f.glyphs.size());
 if(f.images.size()>limits::max_resources) return fail(IssueCode::limit,"images",f.images.size());
 if(f.fonts.size()>limits::max_resources) return fail(IssueCode::limit,"fonts",f.fonts.size());
 const Box whole{0,0,double(f.width),double(f.height)};

 for(std::size_t i=0;i<f.scrolls.size();++i) {
  const auto& s=f.scrolls[i];
  if(s.id<=0||!finite(s.x)||!finite(s.y)) return fail(IssueCode::scroll,"scrolls",i);
 }
 if(f.transforms.empty()||f.transforms[0].parent!=none||f.transforms[0].scroll!=none||
    !same(f.transforms[0].local,f.transforms[0].device)) return fail(IssueCode::root,"transforms",0);
 for(std::size_t i=0;i<f.transforms.size();++i) {
  const auto& t=f.transforms[i];
  if(!ok(t.local)||!ok(t.device)) return fail(IssueCode::number,"transforms",i);
  if(i) {
   if(t.parent>=i) return fail(IssueCode::order,"transforms",i);
   const Matrix e=compose(t.local,f.transforms[t.parent].device);
   if(!close(e.m11,t.device.m11)||!close(e.m12,t.device.m12)||!close(e.m21,t.device.m21)||
      !close(e.m22,t.device.m22)||!close(e.dx,t.device.dx)||!close(e.dy,t.device.dy)) return fail(IssueCode::matrix,"transforms",i);
  }
  if(t.scroll!=none) {
   if(t.scroll>=f.scrolls.size()) return fail(IssueCode::index,"transforms",i);
   const auto& s=f.scrolls[t.scroll];
   if(!same(t.local,Matrix{1,0,0,1,-s.x,-s.y})) return fail(IssueCode::scroll,"transforms",i);
  }
 }
 for(std::size_t i=0;i<f.clips.size();++i) {
  const auto& c=f.clips[i];
  if(c.parent!=none&&c.parent>=i) return fail(IssueCode::order,"clips",i);
  if(c.transform>=f.transforms.size()) return fail(IssueCode::index,"clips",i);
  if(!ok(c.rect)||!ok(c.device_bounds)) return fail(IssueCode::rect,"clips",i);
  if(!ok(c.radii)) return fail(IssueCode::radii,"clips",i);
  if(!inside(c.device_bounds,c.parent==none?whole:f.clips[c.parent].device_bounds)) return fail(IssueCode::rect,"clips",i);
 }
 for(std::size_t i=0;i<f.stops.size();++i)
  if(!unit(f.stops[i].offset)||!ok(f.stops[i].color)) return fail(IssueCode::gradient,"stops",i);
 for(std::size_t i=0;i<f.gradients.size();++i) {
  const auto& g=f.gradients[i];
  if(!ok(g.box)||!finite(g.direction_x)||!finite(g.direction_y)||(g.direction_x==0&&g.direction_y==0)||
     g.stop_count<1||g.stop_count>limits::max_gradient_stops||!range(g.first_stop,g.stop_count,f.stops.size()))
   return fail(IssueCode::gradient,"gradients",i);
  for(std::uint32_t k=1;k<g.stop_count;++k)
   if(f.stops[g.first_stop+k].offset<f.stops[g.first_stop+k-1].offset) return fail(IssueCode::gradient,"gradients",i);
 }
 for(std::size_t i=0;i<f.images.size();++i)
  if(!f.images[i].width||!f.images[i].height||f.images[i].width>limits::max_dimension||f.images[i].height>limits::max_dimension)
   return fail(IssueCode::image,"images",i);
 for(std::size_t i=0;i<f.glyphs.size();++i)
  if(!finite(f.glyphs[i].x)||!finite(f.glyphs[i].y)) return fail(IssueCode::glyphs,"glyphs",i);
 for(std::size_t i=0;i<f.filter_steps.size();++i)
  if(f.filter_steps[i].kind>FilterKind::saturate||!finite(f.filter_steps[i].amount)||f.filter_steps[i].amount<0)
   return fail(IssueCode::filter,"filter_steps",i);

 const auto paint_ok=[&](const Paint& p) {
  if(p.kind==PaintKind::solid) return ok(p.color)&&p.gradient==none;
  return p.kind==PaintKind::linear_gradient&&p.gradient<f.gradients.size();
 };
 for(std::size_t i=0;i<f.fills.size();++i) {
  const auto& v=f.fills[i];
  if(!ok(v.rect)) return fail(IssueCode::rect,"fills",i);
  if(!ok(v.radii)) return fail(IssueCode::radii,"fills",i);
  if(!paint_ok(v.paint)) return fail(IssueCode::paint,"fills",i);
 }
 for(std::size_t i=0;i<f.strokes.size();++i) {
  const auto& v=f.strokes[i];
  if(!ok(v.rect)) return fail(IssueCode::rect,"strokes",i);
  if(!ok(v.radii)) return fail(IssueCode::radii,"strokes",i);
  if(!finite(v.width)||v.width<0) return fail(IssueCode::stroke,"strokes",i);
  if(!paint_ok(v.paint)) return fail(IssueCode::paint,"strokes",i);
 }
 for(std::size_t i=0;i<f.borders.size();++i) {
  const auto& v=f.borders[i];
  if(!ok(v.outer)||!ok(v.inner)||!inside(v.inner,v.outer)) return fail(IssueCode::borders,"borders",i);
  if(!ok(v.outer_radii)||!ok(v.inner_radii)) return fail(IssueCode::radii,"borders",i);
  for(const auto& s:v.sides) {
   if(s.style>BorderStyle::outset) return fail(IssueCode::borders,"borders",i);
   if(!ok(s.color)) return fail(IssueCode::color,"borders",i);
  }
 }
 for(std::size_t i=0;i<f.shadows.size();++i) {
  const auto& v=f.shadows[i];
  if(!ok(v.rect)) return fail(IssueCode::rect,"shadows",i);
  if(!ok(v.radii)) return fail(IssueCode::radii,"shadows",i);
  if(!finite(v.offset_x)||!finite(v.offset_y)||!finite(v.spread)||!finite(v.blur_radius)||v.blur_radius<0) return fail(IssueCode::shadow,"shadows",i);
  if(!ok(v.color)) return fail(IssueCode::color,"shadows",i);
 }
 for(std::size_t i=0;i<f.image_draws.size();++i) {
  const auto& v=f.image_draws[i];
  if(v.image>=f.images.size()) return fail(IssueCode::index,"image_draws",i);
  const auto& r=f.images[v.image];
  if(!ok(v.destination)||!ok(v.source)||!inside(v.source,Rect{0,0,double(r.width),double(r.height)})) return fail(IssueCode::image,"image_draws",i);
 }
 for(std::size_t i=0;i<f.glyph_runs.size();++i) {
  const auto& v=f.glyph_runs[i];
  if(v.font>=f.fonts.size()) return fail(IssueCode::index,"glyph_runs",i);
  if(!std::isfinite(v.size)||v.size<=0||v.size>limits::max_font_size||!finite(v.origin_x)||!finite(v.origin_y)||
     !finite(v.blur_radius)||v.blur_radius<0||v.glyph_count>limits::max_run_glyphs||
     !range(v.first_glyph,v.glyph_count,f.glyphs.size())) return fail(IssueCode::glyphs,"glyph_runs",i);
  if(!paint_ok(v.paint)) return fail(IssueCode::paint,"glyph_runs",i);
 }
 for(std::size_t i=0;i<f.backdrops.size();++i) {
  const auto& v=f.backdrops[i];
  if(!ok(v.rect)) return fail(IssueCode::rect,"backdrops",i);
  if(!ok(v.radii)) return fail(IssueCode::radii,"backdrops",i);
  if(!v.step_count||v.step_count>limits::max_filter_steps||!range(v.first_step,v.step_count,f.filter_steps.size())) return fail(IssueCode::filter,"backdrops",i);
 }
 for(std::size_t i=0;i<f.layers.size();++i)
  if(!f.layers[i].id||!ok(f.layers[i].device_bounds)||!inside(f.layers[i].device_bounds,whole)) return fail(IssueCode::layer,"layers",i);

 std::size_t depth=0;
 for(std::size_t i=0;i<f.operations.size();++i) {
  const auto& o=f.operations[i];
  if(o.transform>=f.transforms.size()||(o.clip!=none&&o.clip>=f.clips.size())) return fail(IssueCode::index,"operations",i);
  if(!unit(o.opacity)) return fail(IssueCode::opacity,"operations",i);
  if(o.role>Role::scrollbar_corner||(o.role!=Role::content&&o.kind!=OperationKind::fill)) return fail(IssueCode::role,"operations",i);
  std::size_t size=0;
  switch(o.kind) {
   case OperationKind::fill: size=f.fills.size(); break;
   case OperationKind::stroke: size=f.strokes.size(); break;
   case OperationKind::borders: size=f.borders.size(); break;
   case OperationKind::box_shadow: size=f.shadows.size(); break;
   case OperationKind::image: size=f.image_draws.size(); break;
   case OperationKind::glyphs: size=f.glyph_runs.size(); break;
   case OperationKind::backdrop_filter: size=f.backdrops.size(); break;
   case OperationKind::begin_layer: size=f.layers.size(); break;
   case OperationKind::end_layer: break;
   default: return fail(IssueCode::payload,"operations",i);
  }
  if(o.kind==OperationKind::end_layer) {
   if(o.payload!=none) return fail(IssueCode::payload,"operations",i);
   if(!depth) return fail(IssueCode::layer,"operations",i);
   --depth;
  } else {
   if(o.payload>=size) return fail(IssueCode::payload,"operations",i);
   if(o.kind==OperationKind::begin_layer && ++depth>limits::max_layer_depth) return fail(IssueCode::layer,"operations",i);
  }
 }
 if(depth) return fail(IssueCode::layer,"operations",f.operations.size());

 std::vector<std::size_t> open; // finales de los trozos abiertos
 for(std::size_t i=0;i<f.chunks.size();++i) {
  const auto& c=f.chunks[i];
  if(!range(c.first_operation,c.operation_count,f.operations.size())) return fail(IssueCode::chunk,"chunks",i);
  const std::size_t end=std::size_t(c.first_operation)+c.operation_count;
  if(i&&c.first_operation<f.chunks[i-1].first_operation) return fail(IssueCode::chunk,"chunks",i);
  while(!open.empty()&&open.back()<=c.first_operation) open.pop_back();
  if(!open.empty()&&end>open.back()) return fail(IssueCode::chunk,"chunks",i);
  if(open.size()>=limits::max_layer_depth) return fail(IssueCode::chunk,"chunks",i);
  open.push_back(end);
 }
 return std::nullopt;
}

// ---- Volcado de depuración --------------------------------------------------
//
// Texto estable, una fila por línea. Cada número se escribe con la forma
// decimal más corta que lo recupera exacto (std::to_chars), de modo que dos
// cuadros dan el mismo texto si y solo si son iguales campo a campo, con
// cualquier compilador conforme. Sirve para comparar cuadros entre versiones.

namespace detail {
struct Writer {
 std::string out;
 template<class T> void number(T v) { char b[40]; const auto r=std::to_chars(b,b+sizeof b,v); out.append(b,r.ptr); }
 Writer& s(const char* t) { out+=t; return *this; }
 Writer& d(double v) { out+=' '; number(v); return *this; }
 Writer& g(float v) { out+=' '; number(v); return *this; }
 Writer& u(std::uint64_t v) { out+=' '; number(v); return *this; }
 Writer& i(std::int64_t v) { out+=' '; number(v); return *this; }
 Writer& x(Index v) { if(v==none) out+=" -"; else u(v); return *this; }
 Writer& r(const Rect& v) { return d(v.x).d(v.y).d(v.width).d(v.height); }
 Writer& b(const Box& v) { return d(v.left).d(v.top).d(v.right).d(v.bottom); }
 Writer& q(const Radii& v) { return d(v.top_left.x).d(v.top_left.y).d(v.top_right.x).d(v.top_right.y).d(v.bottom_right.x).d(v.bottom_right.y).d(v.bottom_left.x).d(v.bottom_left.y); }
 Writer& c(const Color& v) { return g(v.r).g(v.g).g(v.b).g(v.a); }
 Writer& m(const Matrix& v) { return d(v.m11).d(v.m12).d(v.m21).d(v.m22).d(v.dx).d(v.dy); }
 Writer& p(const Paint& v) { if(v.kind==PaintKind::solid) return s(" solid").c(v.color); return s(" gradient").x(v.gradient); }
 Writer& h(const ResourceId& v) { static const char* k="0123456789abcdef"; out+=' ';
  for(const auto w:{v.high,v.low}) { for(int n=60;n>=0;n-=4) out+=k[(w>>n)&15]; }
  return *this; }
 void end() { out+='\n'; }
};
inline const char* name(OperationKind k) noexcept {
 static const char* const n[]={"fill","stroke","borders","box_shadow","image","glyphs","backdrop_filter","begin_layer","end_layer"};
 return std::size_t(k)<9?n[std::size_t(k)]:"?";
}
}

inline std::string dump(const Frame& f) {
 detail::Writer w;
 w.s("aether-resolved").u(f.version).end();
 w.s("frame").u(f.width).u(f.height).d(f.device_scale).end();
 for(const auto& v:f.scrolls) w.s("scroll").i(v.id).d(v.x).d(v.y).end();
 for(const auto& v:f.transforms) w.s("transform").x(v.parent).x(v.scroll).m(v.local).m(v.device).u(v.source).end();
 for(const auto& v:f.clips) w.s("clip").x(v.parent).x(v.transform).r(v.rect).q(v.radii).b(v.device_bounds).u(v.source).end();
 for(const auto& v:f.stops) w.s("stop").g(v.offset).c(v.color).end();
 for(const auto& v:f.gradients) w.s("gradient").r(v.box).d(v.direction_x).d(v.direction_y).u(v.first_stop).u(v.stop_count).end();
 for(const auto& v:f.images) w.s("image-resource").h(v.id).u(v.width).u(v.height).end();
 for(const auto& v:f.fonts) w.s("font-resource").h(v.id).u(v.face_index).end();
 for(const auto& v:f.glyphs) w.s("glyph").u(v.id).d(v.x).d(v.y).end();
 for(const auto& v:f.filter_steps) w.s("filter-step").u(std::uint64_t(v.kind)).d(v.amount).end();
 for(const auto& v:f.chunks) w.s("chunk").i(v.id).u(v.first_operation).u(v.operation_count).end();
 for(const auto& v:f.fills) w.s("fill").r(v.rect).q(v.radii).p(v.paint).end();
 for(const auto& v:f.strokes) w.s("stroke").r(v.rect).q(v.radii).d(v.width).p(v.paint).end();
 for(const auto& v:f.borders) { w.s("borders").r(v.outer).r(v.inner).q(v.outer_radii).q(v.inner_radii);
  for(const auto& side:v.sides) { w.u(std::uint64_t(side.style)).c(side.color); }
  w.end(); }
 for(const auto& v:f.shadows) w.s("box-shadow").r(v.rect).q(v.radii).d(v.offset_x).d(v.offset_y).d(v.blur_radius).d(v.spread).c(v.color).u(v.inset?1:0).end();
 for(const auto& v:f.image_draws) w.s("image").r(v.destination).r(v.source).u(v.image).end();
 for(const auto& v:f.glyph_runs) w.s("glyph-run").u(v.font).d(v.size).u(v.style_flags).d(v.origin_x).d(v.origin_y).u(v.first_glyph).u(v.glyph_count).p(v.paint).d(v.blur_radius).end();
 for(const auto& v:f.backdrops) w.s("backdrop").r(v.rect).q(v.radii).u(v.first_step).u(v.step_count).end();
 for(const auto& v:f.layers) w.s("layer").u(v.id).b(v.device_bounds).end();
 for(const auto& v:f.operations) w.s("op ").s(detail::name(v.kind)).u(std::uint64_t(v.role)).x(v.transform).x(v.clip).x(v.payload).g(v.opacity).u(v.source).end();
 return std::move(w.out);
}

// FNV-1a de 64 bits del volcado: una sola cifra para comparar dos cuadros.
inline std::uint64_t fingerprint(const Frame& f) {
 std::uint64_t h=1469598103934665603ull;
 for(const unsigned char c:dump(f)) { h^=c; h*=1099511628211ull; }
 return h;
}

// Bytes que ocupan las tablas del cuadro (sin la capacidad sobrante).
inline std::size_t byte_size(const Frame& f) noexcept {
 const auto n=[](const auto& v){ return v.size()*sizeof(v[0]); };
 return n(f.transforms)+n(f.scrolls)+n(f.clips)+n(f.gradients)+n(f.stops)+n(f.images)+n(f.fonts)+n(f.glyphs)+
        n(f.filter_steps)+n(f.chunks)+n(f.operations)+n(f.fills)+n(f.strokes)+n(f.borders)+n(f.shadows)+
        n(f.image_draws)+n(f.glyph_runs)+n(f.backdrops)+n(f.layers);
}

} // namespace aether::rendering::resolved
#endif
