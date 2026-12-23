#pragma once
#include "software_renderer.h"
#include "shadow_math.h"
#include "shadow_axis_cache.h"
#include "rounded_shadow.h"
#include "border_math.h"
#include "rounded_dash.h"
#include "rounded_dot.h"
#include "damage.h"
#include "backdrop_draw.h"
#ifdef AETHER_RESOLVED_SHADOW
#include "resolved_shadow.h"
#endif
#ifdef AETHER_RESOLVED_PLAN
#include "resolved_plan.h"
#endif
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <cmath>
#include <new>
#include <vector>
#include <map>
#include <set>
#include <tuple>
#include <chrono>
#include <bit>
#include <cstring>
#include <array>
#include <optional>
#include <deque>
#include <concepts>
#include <type_traits>
namespace aether::rendering::software::render_kernel {
constexpr std::uint64_t max_work = 50000000;
// T1.3: el tope crece con el objetivo. Nunca baja de max_work, asi que hasta
// unos 2,08 millones de pixeles (1080p incluido) rechaza lo mismo que antes;
// por encima permite 24 unidades por pixel del objetivo (4K: 199 millones).
// El tope por superficie de 64 MiB del FrameStore lo acota a unos 403 millones.
constexpr std::uint64_t work_per_target_pixel = 24;
inline constexpr std::uint64_t work_limit(std::uint64_t target_pixels) noexcept {
 return target_pixels>max_work/work_per_target_pixel?std::max(max_work,target_pixels*work_per_target_pixel):max_work;
}
using resolved::Refusal;
// T1.2, paso 4: lo que esta CPU sabe pintar. El planificador lo consulta en
// lugar de llevar los limites escritos en cada rama. Quien llama solo puede
// estrecharlo (resolved::narrow).
inline constexpr resolved::BackendCapabilities cpu_capabilities=[]{
 resolved::BackendCapabilities c{};
 c.dpi_mask=1|2|4|8;                 // 1, 1.25, 1.5 y 2
 c.rounded_shapes=true;c.rounded_clips=true;
 c.non_uniform_fills=true;          // T4.2, primer paso: rellenos de color
 c.non_uniform_clips=true;          // T4.2, segundo paso: recortes
 c.non_uniform_gradients=true;      // T4.2, tercer paso: degradados
 c.non_uniform_strokes=true;        // T4.2, cuarto paso: trazos
 c.rounded_borders=true;            // T4.2, quinto paso: bordes por lado solidos con radios
 c.rounded_dashed_borders=true;     // T4.2, octavo paso: lados discontinuos con radios
 c.rounded_layered_borders=true;    // T4.4, tercer paso: doble, groove, ridge, inset y outset con radios
 c.rounded_dotted_borders=true;     // T4.4, cuarto paso: punteado con radios
 c.rounded_shadows=true;            // T4.2, septimo paso: sombras exteriores con radios
 c.nested_rounded_clips=true;       // T4.7, primer paso: recortes redondeados anidados
 c.borders_in_rounded_clip=true;    // T4.7, primer paso: bordes bajo recorte redondeado
 c.shadows_in_rounded_clip=true;    // T4.7, pasos segundo y tercero: sombras rectangulares y con radio bajo recorte redondeado
 c.border_styles=(1u<<AETHER_BORDER_STYLE_SOLID)|(1u<<AETHER_BORDER_STYLE_DASHED)|(1u<<AETHER_BORDER_STYLE_DOTTED)|
  (1u<<AETHER_BORDER_STYLE_DOUBLE)|(1u<<AETHER_BORDER_STYLE_GROOVE)|(1u<<AETHER_BORDER_STYLE_RIDGE)|
  (1u<<AETHER_BORDER_STYLE_INSET)|(1u<<AETHER_BORDER_STYLE_OUTSET);
 c.dashed_min_thickness=1.0/64;c.dashed_max_thickness=8192;c.dashed_max_segments=4096;
 c.shadow_max_extent=8192;c.shadow_max_blur=64;c.shadow_min_blur=0; // T4.2: desenfoque menor que 1 en forma cerrada (shadow_math.h)
 c.text_shadow_max_offset=8192;
 c.backdrop_filters=true;           // T4.9
 return c;
}();
// Lo que la CPU no pinta no puede aparecer como capacidad: si alguien lo
// activa sin escribir el rasterizado, la compilacion falla en vez de pintar
// una aproximacion.
static_assert(!cpu_capabilities.affine_transforms && !cpu_capabilities.non_uniform_radii &&
  !cpu_capabilities.inset_shadows &&
 !cpu_capabilities.blurred_text_shadows && !cpu_capabilities.spread_text_shadows,
 "capacidad declarada sin rasterizado en la CPU");
struct Rect { double l, t, r, b; };
// Radios por esquina (T4.2). Orden: arriba izquierda, arriba derecha, abajo
// derecha, abajo izquierda; x es el radio horizontal e y el vertical.
struct Corners { double x[4]{},y[4]{}; };
// Recorte curvo: radio circular unico (radius>0) o, desde T4.2, radios por
// esquina y elipticos (elliptic, corners). Nunca los dos a la vez.
// T4.7: un recorte redondeado dentro de otro guarda en outer el que lo
// contiene (con su propia cadena). El recorte efectivo es la interseccion de
// toda la cadena: un punto esta dentro si esta dentro de cada curva, y un
// pixel es central si lo es para cada una. outer apunta a FramePlan::curves,
// que no mueve sus elementos mientras viva el plan.
struct CurvedClip { Rect original{}; double radius{}; bool elliptic{}; Corners corners{}; const CurvedClip* outer{}; };
struct ClipState { Rect bounds; CurvedClip curve; };
template<class Mask,class Gradient> struct DrawData { Rect rect; Rect inner; prep::Color color; std::size_t index; Rect original{}; double radius{}; Rect inner_original{}; double inner_radius{}; CurvedClip clip{}; bool shadow{}; Rect source{}; Rect excluded{}; double sigma{}; const prep::BorderGroup* border{}; int layer_event{}; float layer_opacity{1}; double displacement_x{},displacement_y{}; std::shared_ptr<const Mask> mask{}; const Gradient* gradient{}; Rect gradient_rect{}; const prep::Image* image{}; Rect image_src{}; prep::Radii corners{}; bool elliptic{}; prep::Radii inner_corners{}; bool inner_elliptic{}; bool round_shadow{}; rounded_shadow::Radii shadow_radii{}; rounded_shadow::Radii hole_radii{}; const rounded_dash::Geometry* dash{}; const rounded_dot::Dots* dot_geo{}; bool dotted{}; int plain_box{}; int shadow_ox{},shadow_oy{},shadow_slot{-1}; bool shadow_local{},shadow_last{}; int layer_box[4]{}; const backdrop::Planned* backdrop{}; };
inline Rect intersect(Rect a, Rect b) noexcept {
 return {std::max(a.l,b.l),std::max(a.t,b.t),std::min(a.r,b.r),std::min(a.b,b.b)};
}
inline Rect rect(prep::Rect r) noexcept {return {r.x,r.y,double(r.x)+r.width,double(r.y)+r.height};}
inline bool empty(Rect r) noexcept {return r.r<=r.l || r.b<=r.t;}
inline bool uniform(prep::Radii r) noexcept {
 return r.top_left_x==r.top_left_y && r.top_left_x==r.top_right_x &&
 r.top_left_x==r.top_right_y && r.top_left_x==r.bottom_left_x &&
 r.top_left_x==r.bottom_left_y && r.top_left_x==r.bottom_right_x && r.top_left_x==r.bottom_right_y;
}
// Pruebas: vuelve al bucle de muestras de antes en rounded_area, corners_area
// y joint_area (T4.2, vigesimo primer paso) para comparar.
inline bool grid_coverage_off=false;
#ifdef AETHER_GRID_COVERAGE_COUNT
// Pruebas: pixeles que cuentan sus muestras con terminos por subcolumna y subfila.
inline unsigned long long grid_coverage_pixels=0;
#endif
// Shape centers always use original geometry, never its clipped bounding box.
inline double rounded_area(Rect clipped,Rect original,double radius,int x,int y,std::uint64_t& sampled) noexcept {
 const auto b=intersect(clipped,{double(x),double(y),double(x)+1,double(y)+1});
 if(empty(b)) return 0;
 const auto o=original;const double r=radius;
 // Entire clipped pixel inside either central band is exactly covered.
 if((b.l>=o.l+r && b.r<=o.r-r) || (b.t>=o.t+r && b.b<=o.b-r))
  return (b.r-b.l)*(b.b-b.t);
 ++sampled;
 unsigned inside=0;
 if(grid_coverage_off) {
  for(int sy=0;sy<16;++sy) for(int sx=0;sx<16;++sx) {
   const double px=b.l+(sx+.5)*(b.r-b.l)/16;
   const double py=b.t+(sy+.5)*(b.b-b.t)/16;
   const double cx=std::clamp(px,o.l+r,o.r-r),cy=std::clamp(py,o.t+r,o.b-r);
   const double dx=px-cx,dy=py-cy;
   if(dx*dx+dy*dy<=r*r) ++inside;
  }
  return (b.r-b.l)*(b.b-b.t)*inside/256;
 }
#ifdef AETHER_GRID_COVERAGE_COUNT
 ++grid_coverage_pixels;
#endif
 // T4.2, vigesimo primer paso: dx*dx solo depende de la subcolumna y dy*dy
 // solo de la subfila; se calculan una vez cada uno con las mismas
 // expresiones, y cada muestra suma y compara como antes (mismos bits).
 double ddx[16],ddy[16];
 for(int i=0;i<16;++i) {
  const double px=b.l+(i+.5)*(b.r-b.l)/16;
  const double py=b.t+(i+.5)*(b.b-b.t)/16;
  const double dx=px-std::clamp(px,o.l+r,o.r-r),dy=py-std::clamp(py,o.t+r,o.b-r);
  ddx[i]=dx*dx;ddy[i]=dy*dy;
 }
 const double rr=r*r;
 for(int sy=0;sy<16;++sy) for(int sx=0;sx<16;++sx) if(ddx[sx]+ddy[sy]<=rr) ++inside;
 return (b.r-b.l)*(b.b-b.t)*inside/256;
}
inline bool contains(Rect o,double r,double x,double y) noexcept {
 if(empty(o) || x<o.l || x>o.r || y<o.t || y>o.b) return false;
 if(r==0) return true;
 const double dx=x-std::clamp(x,o.l+r,o.r-r),dy=y-std::clamp(y,o.t+r,o.b-r);
 return dx*dx+dy*dy<=r*r;
}
// T4.2: radios por esquina y elipticos. Orden de las esquinas: arriba a la
// izquierda, arriba a la derecha, abajo a la derecha, abajo a la izquierda.
// Una esquina es la caja [rx x ry] pegada a su vertice; un punto del
// rectangulo esta dentro de la figura si, en cada esquina cuya caja lo
// contiene, cae dentro de la elipse de esa esquina. Fuera de las cajas el
// rectangulo esta entero. Con un solo radio circular este predicado coincide
// con contains(); la CPU sigue usando contains() en ese caso.
inline Corners corners_of(const prep::Radii& r) noexcept {
 return {{r.top_left_x,r.top_right_x,r.bottom_right_x,r.bottom_left_x},{r.top_left_y,r.top_right_y,r.bottom_right_y,r.bottom_left_y}};
}
AETHER_KERNEL_INLINE bool in_ellipse(double dx,double dy,double rx,double ry) noexcept {
 if(rx==ry) return dx*dx+dy*dy<=rx*rx;
 return dx*dx*(ry*ry)+dy*dy*(rx*rx)<=(rx*rx)*(ry*ry);
}
AETHER_KERNEL_INLINE bool corner_inside(Rect o,const Corners& c,double px,double py) noexcept {
 if(px<o.l+c.x[0] && py<o.t+c.y[0] && !in_ellipse(px-(o.l+c.x[0]),py-(o.t+c.y[0]),c.x[0],c.y[0])) return false;
 if(px>o.r-c.x[1] && py<o.t+c.y[1] && !in_ellipse(px-(o.r-c.x[1]),py-(o.t+c.y[1]),c.x[1],c.y[1])) return false;
 if(px>o.r-c.x[2] && py>o.b-c.y[2] && !in_ellipse(px-(o.r-c.x[2]),py-(o.b-c.y[2]),c.x[2],c.y[2])) return false;
 if(px<o.l+c.x[3] && py>o.b-c.y[3] && !in_ellipse(px-(o.l+c.x[3]),py-(o.b-c.y[3]),c.x[3],c.y[3])) return false;
 return true;
}
// Caja b (ya dentro del rectangulo) sin punto en ninguna caja de esquina: la
// cobertura es exactamente su area.
inline bool outside_corners(Rect b,Rect o,const Corners& c) noexcept {
 return !(b.l<o.l+c.x[0] && b.t<o.t+c.y[0]) && !(b.r>o.r-c.x[1] && b.t<o.t+c.y[1]) &&
        !(b.r>o.r-c.x[2] && b.b>o.b-c.y[2]) && !(b.l<o.l+c.x[3] && b.b>o.b-c.y[3]);
}
// Caja con lados positivos y radios finitos, no negativos y ya reducidos por la
// regla de CSS (lo hace el motor): se admite el error de redondeo de esa
// reduccion en float, nada mas.
inline bool radii_fit(const Corners& c,double w,double h) noexcept {
 if(!(w>0 && h>0)) return false;
 for(int k=0;k<4;++k) if(!(c.x[k]>=0 && c.y[k]>=0 && std::isfinite(c.x[k]) && std::isfinite(c.y[k]))) return false;
 const double slack=1+1e-5;
 return !(c.x[0]+c.x[1]>w*slack || c.x[3]+c.x[2]>w*slack || c.y[0]+c.y[3]>h*slack || c.y[1]+c.y[2]>h*slack);
}
// Lo que corner_inside prueba para la esquina k: el punto esta en su caja y
// fuera de su elipse. Mismas operaciones, en el mismo orden.
AETHER_KERNEL_INLINE bool corner_cut(Rect o,const Corners& c,int k,double px,double py) noexcept {
 switch(k) {
  case 0: return px<o.l+c.x[0] && py<o.t+c.y[0] && !in_ellipse(px-(o.l+c.x[0]),py-(o.t+c.y[0]),c.x[0],c.y[0]);
  case 1: return px>o.r-c.x[1] && py<o.t+c.y[1] && !in_ellipse(px-(o.r-c.x[1]),py-(o.t+c.y[1]),c.x[1],c.y[1]);
  case 2: return px>o.r-c.x[2] && py>o.b-c.y[2] && !in_ellipse(px-(o.r-c.x[2]),py-(o.b-c.y[2]),c.x[2],c.y[2]);
  default: return px<o.l+c.x[3] && py>o.b-c.y[3] && !in_ellipse(px-(o.l+c.x[3]),py-(o.b-c.y[3]),c.x[3],c.y[3]);
 }
}
// T4.2, vigesimo primer paso: contains() y corner_inside() sobre la rejilla de
// 16x16 muestras de la caja b. Lo que solo depende de la subcolumna (la
// muestra px, sus pruebas de limite y de caja de esquina, el termino en x)
// o de la subfila se calcula una vez, con las mismas expresiones; cada
// muestra solo suma y compara. inside(sx,sy) da lo mismo que la funcion
// original en esa muestra, bit a bit.
struct CircleGrid {
 bool none,any;unsigned col=0,row=0;double X[16]{},Y[16]{},T;
 CircleGrid(Rect o,double r,Rect b) noexcept : none(empty(o)),any(!(r==0)),T(r*r) {
  for(int i=0;i<16;++i) {
   const double px=b.l+(i+.5)*(b.r-b.l)/16,py=b.t+(i+.5)*(b.b-b.t)/16;
   if(!(px<o.l || px>o.r)){col|=1u<<i;if(any){const double dx=px-std::clamp(px,o.l+r,o.r-r);X[i]=dx*dx;}}
   if(!(py<o.t || py>o.b)){row|=1u<<i;if(any){const double dy=py-std::clamp(py,o.t+r,o.b-r);Y[i]=dy*dy;}}
  }
 }
 bool inside(int sx,int sy) const noexcept {
  if(none || !(col>>sx&1u) || !(row>>sy&1u)) return false;
  return !any || X[sx]+Y[sy]<=T;
 }
};
struct CornerGrid {
 unsigned col[4]{},row[4]{};double X[4][16]{},Y[4][16]{},T[4]{};
 CornerGrid(Rect o,const Corners& c,Rect b) noexcept {
  for(int k=0;k<4;++k){const double rx=c.x[k],ry=c.y[k];T[k]=rx==ry?rx*rx:(rx*rx)*(ry*ry);}
  for(int i=0;i<16;++i) {
   const double px=b.l+(i+.5)*(b.r-b.l)/16,py=b.t+(i+.5)*(b.b-b.t)/16;
   for(int k=0;k<4;++k) {
    const double rx=c.x[k],ry=c.y[k];
    const double ex=k==0||k==3?o.l+c.x[k]:o.r-c.x[k],ey=k<2?o.t+c.y[k]:o.b-c.y[k];
    if(k==0||k==3?px<ex:px>ex)col[k]|=1u<<i;
    if(k<2?py<ey:py>ey)row[k]|=1u<<i;
    const double dx=px-ex,dy=py-ey;
    if(rx==ry){X[k][i]=dx*dx;Y[k][i]=dy*dy;}
    else{X[k][i]=dx*dx*(ry*ry);Y[k][i]=dy*dy*(rx*rx);}
   }
  }
 }
 bool inside(int sx,int sy) const noexcept {
  for(int k=0;k<4;++k)
   if((col[k]>>sx&1u) && (row[k]>>sy&1u) && !(X[k][sx]+Y[k][sy]<=T[k])) return false;
  return true;
 }
};
// clip_contains() sobre la misma rejilla: cada nivel de la cadena, en el mismo
// orden, con CircleGrid (y CornerGrid si es eliptico). Hasta 4 niveles; con mas,
// ok es falso y quien llama usa clip_contains.
struct ClipGrid {
 int levels=0;bool ok=false;std::optional<CircleGrid> box[4];std::optional<CornerGrid> cut[4];
 ClipGrid(const CurvedClip& c,Rect b) noexcept {
  for(const CurvedClip* k=&c;k;k=k->outer)++levels;
  if(levels>4) return;
  ok=true;int i=0;
  for(const CurvedClip* k=&c;k;k=k->outer,++i) {
   if(!k->elliptic) box[i].emplace(k->original,k->radius,b);
   else {box[i].emplace(k->original,0,b);cut[i].emplace(k->original,k->corners,b);}
  }
 }
 bool inside(int sx,int sy) const noexcept {
  for(int i=0;i<levels;++i) {
   if(!box[i]->inside(sx,sy)) return false;
   if(cut[i] && !cut[i]->inside(sx,sy)) return false;
  }
  return true;
 }
};
inline double corners_area(Rect clipped,Rect original,const Corners& c,int x,int y,std::uint64_t& sampled) noexcept {
 const auto b=intersect(clipped,{double(x),double(y),double(x)+1,double(y)+1});
 if(empty(b)) return 0;
 if(outside_corners(b,original,c)) return (b.r-b.l)*(b.b-b.t);
 ++sampled;
 unsigned inside=0;
 // T4.4, septimo paso: pixel entero dentro o entero fuera sin las 256
 // muestras. Las coordenadas de las muestras crecen con sx y sy (suma y
 // producto redondeados son monotonos; /16 es exacto), y dentro de la caja de
 // la esquina k el valor de in_ellipse crece al alejarse del centro de la
 // elipse, que es acercarse al vertice. Por eso: (a) si la muestra extrema mas
 // cercana al vertice k no queda cortada, ninguna lo queda por k (o esta fuera
 // de la caja o su valor es menor); (b) si la muestra extrema mas lejana del
 // vertice k queda cortada, todas estan en la caja de k (sus coordenadas estan
 // aun mas hacia el vertice) y con valor mayor, asi que todas quedan cortadas.
 // Con (a) en las cuatro esquinas el conteo es 256; con (b) en una, 0. Mismo
 // resultado que el bucle, bit a bit.
 const double x0=b.l+(0+.5)*(b.r-b.l)/16,x1=b.l+(15+.5)*(b.r-b.l)/16;
 const double y0=b.t+(0+.5)*(b.b-b.t)/16,y1=b.t+(15+.5)*(b.b-b.t)/16;
 const double near_x[4]{x0,x1,x1,x0},near_y[4]{y0,y0,y1,y1},far_x[4]{x1,x0,x0,x1},far_y[4]{y1,y1,y0,y0};
 bool whole=true,none=false;
 for(int k=0;k<4;++k) {
  if(corner_cut(original,c,k,near_x[k],near_y[k]))whole=false;
  if(corner_cut(original,c,k,far_x[k],far_y[k]))none=true;
 }
 if(none) inside=0;
 else if(whole) inside=256;
 else if(!grid_coverage_off) {
#ifdef AETHER_GRID_COVERAGE_COUNT
  ++grid_coverage_pixels;
#endif
  const CornerGrid g(original,c,b);
  for(int sy=0;sy<16;++sy) for(int sx=0;sx<16;++sx) if(g.inside(sx,sy)) ++inside;
 }
 else for(int sy=0;sy<16;++sy) for(int sx=0;sx<16;++sx) {
  const double px=b.l+(sx+.5)*(b.r-b.l)/16;
  const double py=b.t+(sy+.5)*(b.b-b.t)/16;
  if(corner_inside(original,c,px,py)) ++inside;
 }
 return (b.r-b.l)*(b.b-b.t)*inside/256;
}
inline bool rounded(const CurvedClip& c) noexcept {return c.radius>0||c.elliptic||c.outer;}
inline bool clip_contains(const CurvedClip& c,double x,double y) noexcept {
 for(const CurvedClip* k=&c;k;k=k->outer) {
  if(!k->elliptic){if(!contains(k->original,k->radius,x,y))return false;}
  else if(!(contains(k->original,0,x,y) && corner_inside(k->original,k->corners,x,y)))return false;
 }
 return true;
}
// Pruebas: desactiva el atajo de caja entera (para comparar con la via larga).
inline bool gradient_no_whole=false;
// Pruebas: desactiva straight_styled_sums (T4.2, decimoquinto paso) para
// comparar con el bucle de muestras de render_frame.
inline bool straight_styled_off=false;
// Pruebas: desactiva rounded_styled_sums (T4.2, decimosexto paso).
inline bool rounded_styled_off=false;
// Pruebas: desactiva el recuerdo de layered_band_sums (T4.2, decimoctavo paso).
inline bool layered_band_memo_off=false;
// Pruebas: desactiva los bloques de 4x4 muestras de rounded_styled_sums (T4.2,
// decimonoveno paso).
inline bool rounded_styled_blocks_off=false;
// Pruebas: desactiva RampCursor en gradient_edge_sums (T4.2, vigesimo paso).
inline bool ramp_cursor_off=false;
#ifdef AETHER_RAMP_CURSOR_COUNT
// Pruebas: muestras oblicuas de RampCursor que reutilizan el tramo de la
// anterior y las que lo buscan con upper_bound.
inline unsigned long long ramp_cursor_hits=0,ramp_cursor_misses=0;
#endif
#ifdef AETHER_ROUNDED_BLOCK_COUNT
// Pruebas: muestras de rounded_styled_sums cuyo lado o cuyo tono decide su
// bloque, y las que lo buscan una a una.
inline unsigned long long rounded_block_owner_samples=0,rounded_block_owner_misses=0,rounded_block_tone_samples=0,rounded_block_tone_misses=0;
#endif
#ifdef AETHER_LAYERED_BAND_COUNT
// Pruebas: pixeles de interior de banda doble, groove, ridge, inset u outset y
// cuantos toman la suma recordada.
inline unsigned long long layered_band_pixels=0,layered_band_hits=0;
#endif
#ifdef AETHER_ROUNDED_STYLE_COUNT
// Pruebas: pixeles por rounded_styled_sums y muestras con contorno intermedio.
inline unsigned long long rounded_styled_pixels=0,rounded_styled_samples=0;
#endif
#ifdef AETHER_STRAIGHT_STYLE_COUNT
// Pruebas: pixeles por straight_styled_sums y muestras punteadas que resuelve.
inline unsigned long long straight_styled_pixels=0,straight_dotted_samples=0;
#endif
// T4.2, duodecimo paso: caja b entera dentro de la figura. Cada nivel es
// convexo cuando sus radios caben (un rectangulo redondeado, o el corte de
// cada esquina eliptica), y la interseccion de convexos tambien lo es: si los
// cuatro vertices de b estan dentro, toda b lo esta. Las muestras de la
// rejilla 16x16 quedan al menos a 1/32 del lado de b dentro de ella, asi que
// cada una pasaria clip_contains muy lejos del error de redondeo. Con lados
// menores de 1/64 o radios que no caben, no se afirma nada.
AETHER_KERNEL_NOINLINE inline bool box_within(const CurvedClip& c,Rect b) noexcept {
 if(!(b.r-b.l>=1.0/64 && b.b-b.t>=1.0/64)) return false;
 for(const CurvedClip* k=&c;k;k=k->outer) {
  const double w=k->original.r-k->original.l,h=k->original.b-k->original.t;
  if(!(w>0 && h>0)) return false;
  if(!k->elliptic){if(!(k->radius>=0 && 2*k->radius<=std::min(w,h)))return false;}
  else if(!radii_fit(k->corners,w,h)) return false;
 }
 return clip_contains(c,b.l,b.t)&&clip_contains(c,b.r,b.t)&&clip_contains(c,b.r,b.b)&&clip_contains(c,b.l,b.b);
}
// Figura de un trazo como CurvedClip: radio uniforme o radios por esquina.
template<class Draw> CurvedClip draw_shape(const Draw& d) noexcept {
 CurvedClip c{d.original,d.radius};
 if(d.elliptic){c.radius=0;c.elliptic=true;c.corners=corners_of(d.corners);}
 return c;
}
// Evaluate the immutable ramp in its own coordinate system, not the clipped
// coverage rectangle. upper_bound picks the LAST coincident stop at a hard edge.
#ifdef AETHER_GRADIENT_COUNT
// Pruebas: muestras de degradado evaluadas (T4.2, duodecimo paso).
inline unsigned long long gradient_samples=0;
#endif
template<class Gradient> void gradient_sample(const Gradient& g,Rect r,double x,double y,double* out) noexcept {
#ifdef AETHER_GRADIENT_COUNT
 ++gradient_samples;
#endif
 const double length=(r.r-r.l)*std::abs(g.direction_x)+(r.b-r.t)*std::abs(g.direction_y);
 const double t=.5+((x-(r.l+r.r)*.5)*g.direction_x+(y-(r.t+r.b)*.5)*g.direction_y)/length;
 const auto upper=std::upper_bound(g.stops.begin(),g.stops.end(),t,[](double t,const auto& stop){return t<stop.offset;});
 const auto& a=upper==g.stops.begin()?g.stops.front():*(upper-1);
 const auto& b=upper==g.stops.end()?g.stops.back():*upper;
 const double u=upper==g.stops.begin()||upper==g.stops.end()?0:(t-a.offset)/(b.offset-a.offset);
 const double aa=a.color.a,ba=b.color.a;
 out[0]=(a.color.b*aa+(b.color.b*ba-a.color.b*aa)*u)*g.opacity;
 out[1]=(a.color.g*aa+(b.color.g*ba-a.color.g*aa)*u)*g.opacity;
 out[2]=(a.color.r*aa+(b.color.r*ba-a.color.r*aa)*u)*g.opacity;
 out[3]=(aa+(ba-aa)*u)*g.opacity;
}
// T4.2, vigesimo paso: gradient_sample para muchas muestras del mismo
// degradado, con los mismos terminos en el mismo orden (los bytes no cambian):
//  - longitud y centro del eje, una vez (las mismas expresiones);
//  - (x-cx)*dx de cada subcolumna y (y-cy)*dy de cada subfila los calcula quien
//    llama, una vez, y t=.5+(xterm+yterm)/length como en gradient_sample;
//  - el tramo de la muestra anterior se reutiliza si sigue siendo el que daria
//    upper_bound (la primera parada con t<offset): parada i-1 sin t<offset y
//    parada i con t<offset; si no, upper_bound. Exige paradas finitas y
//    ordenadas; si no, valid es falso y se llama a gradient_sample.
//  - a.color*aa y b.color*ba-a.color*aa de cada tramo, una vez por tramo.
template<class Gradient> struct RampCursor {
 const Gradient& g; double length,cx,cy;
 bool valid=false; std::size_t i=~std::size_t(0);
 double base[4]{},delta[4]{},lo=0,span=1; bool ends=true;
 RampCursor(const Gradient& gradient,Rect r) noexcept : g(gradient),
  length((r.r-r.l)*std::abs(gradient.direction_x)+(r.b-r.t)*std::abs(gradient.direction_y)),
  cx((r.l+r.r)*.5),cy((r.t+r.b)*.5) {
  if(g.stops.empty()) return;
  for(std::size_t k=0;k<g.stops.size();++k) {
   if(!std::isfinite(g.stops[k].offset)) return;
   if(k && g.stops[k].offset<g.stops[k-1].offset) return;
  }
  valid=true;
 }
 double xterm(double x) const noexcept {return (x-cx)*g.direction_x;}
 double yterm(double y) const noexcept {return (y-cy)*g.direction_y;}
 void segment(std::size_t k) noexcept {
  i=k;
  const auto& a=k==0?g.stops.front():g.stops[k-1];
  const auto& b=k==g.stops.size()?g.stops.back():g.stops[k];
  ends=k==0||k==g.stops.size();
  lo=a.offset;span=b.offset-a.offset;
  const double aa=a.color.a,ba=b.color.a;
  base[0]=a.color.b*aa;delta[0]=b.color.b*ba-a.color.b*aa;
  base[1]=a.color.g*aa;delta[1]=b.color.g*ba-a.color.g*aa;
  base[2]=a.color.r*aa;delta[2]=b.color.r*ba-a.color.r*aa;
  base[3]=aa;delta[3]=ba-aa;
 }
 void sample(double xt,double yt,double* out) noexcept {
#ifdef AETHER_GRADIENT_COUNT
  ++gradient_samples;
#endif
  const double t=.5+(xt+yt)/length;
  const std::size_t n=g.stops.size();
  if(!(i<=n && (i==0||!(t<g.stops[i-1].offset)) && (i==n||t<g.stops[i].offset))) {
#ifdef AETHER_RAMP_CURSOR_COUNT
   ++ramp_cursor_misses;
#endif
   const auto upper=std::upper_bound(g.stops.begin(),g.stops.end(),t,[](double t,const auto& stop){return t<stop.offset;});
   segment(std::size_t(upper-g.stops.begin()));
  }
#ifdef AETHER_RAMP_CURSOR_COUNT
  else ++ramp_cursor_hits;
#endif
  const double u=ends?0:(t-lo)/span;
  for(int c=0;c<4;++c)out[c]=(base[c]+delta[c]*u)*g.opacity;
 }
};
inline bool central(Rect b,const CurvedClip& c) noexcept {
 for(const CurvedClip* k=&c;k;k=k->outer) {
  if(k->elliptic){if(!outside_corners(b,k->original,k->corners))return false;}
  else if(!((b.l>=k->original.l+k->radius && b.r<=k->original.r-k->radius) ||
            (b.t>=k->original.t+k->radius && b.b<=k->original.b-k->radius)))return false;
 }
 return true;
}
template<class Draw> double joint_area(const Draw& d,Rect b,std::uint64_t& sampled) noexcept {
 ++sampled;unsigned count=0;
 if(!grid_coverage_off) {
#ifdef AETHER_GRID_COVERAGE_COUNT
  ++grid_coverage_pixels;
#endif
  // T4.2, vigesimo primer paso: figura y hueco por rejilla (mismos bits); el
  // recorte, solo en las muestras dentro de la figura y fuera del hueco, como antes.
  const auto in_shape=[&](bool elliptic,Rect o,double r,const prep::Radii& corners,auto&& with)->decltype(auto){
   if(elliptic){const CircleGrid box(o,0,b);const CornerGrid cut(o,corners_of(corners),b);
    return with([&](int sx,int sy){return box.inside(sx,sy)&&cut.inside(sx,sy);});}
   const CircleGrid g(o,r,b);
   return with([&](int sx,int sy){return g.inside(sx,sy);});
  };
  // Recorte: tambien por rejilla (ClipGrid), si tiene hasta 4 niveles; si no,
  // clip_contains en cada muestra.
  const ClipGrid clip(d.clip,b);
  in_shape(d.elliptic,d.original,d.radius,d.corners,[&](auto shape){
   in_shape(d.inner_elliptic,d.inner_original,d.inner_radius,d.inner_corners,[&](auto hole){
    for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx) {
     if(!shape(sx,sy) || hole(sx,sy)) continue;
     if(clip.ok) {if(clip.inside(sx,sy)) ++count;continue;}
     const double x=b.l+(sx+.5)*(b.r-b.l)/16,y=b.t+(sy+.5)*(b.b-b.t)/16;
     if(clip_contains(d.clip,x,y)) ++count;
    }
    return 0;
   });
   return 0;
  });
  return (b.r-b.l)*(b.b-b.t)*count/256;
 }
 for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx){
  const double x=b.l+(sx+.5)*(b.r-b.l)/16,y=b.t+(sy+.5)*(b.b-b.t)/16;
  const bool shape=d.elliptic?contains(d.original,0,x,y)&&corner_inside(d.original,corners_of(d.corners),x,y):contains(d.original,d.radius,x,y);
  const bool hole=d.inner_elliptic?contains(d.inner_original,0,x,y)&&corner_inside(d.inner_original,corners_of(d.inner_corners),x,y):contains(d.inner_original,d.inner_radius,x,y);
  if(shape && !hole &&
     clip_contains(d.clip,x,y)) ++count;
 }
 return (b.r-b.l)*(b.b-b.t)*count/256;
}
// Parte (3) del predicado de gradiente: ninguna parada cae estrictamente dentro
// del rango-t del pixel. Unica fuente de verdad para el oraculo y para los tramos.
template<class Gradient> struct GradientAxis {
 const Gradient& g; double length,cx,cy; bool valid;
 GradientAxis(const Gradient& gradient,Rect gradient_rect) noexcept : g(gradient),
  length((gradient_rect.r-gradient_rect.l)*std::abs(gradient.direction_x)+(gradient_rect.b-gradient_rect.t)*std::abs(gradient.direction_y)),
  cx((gradient_rect.l+gradient_rect.r)*.5),cy((gradient_rect.t+gradient_rect.b)*.5),valid(length>0 && std::isfinite(length)) {}
 double t(double px,double py) const noexcept {return .5+((px-cx)*g.direction_x+(py-cy)*g.direction_y)/length;}
 double tmin(int x,int y) const noexcept {
  return t(g.direction_x>=0?double(x):double(x)+1,g.direction_y>=0?double(y):double(y)+1);
 }
 double tmax(int x,int y) const noexcept {
  return t(g.direction_x>=0?double(x)+1:double(x),g.direction_y>=0?double(y)+1:double(y));
 }
 bool stop_free(int x,int y) const noexcept {
  if(!valid)return false;
  const double lo=tmin(x,y),hi=tmax(x,y);
  for(const auto& stop:g.stops)
   if(stop.offset>lo && stop.offset<hi) return false;
  return true;
 }
};
// Ciclo 03 (§2.2, §2.6): clasificación interior/borde de un píxel de
// gradiente. Un SOLO predicado, usado por el pre-paso de cargo y por el
// bucle raster: si ambos divergieran, el presupuesto mentiría.
// Interior cuando (1) el píxel está totalmente dentro del rect recortado
// r, (2) radio 0, banda central del rect original o pixel entero dentro de
// su curva, y lo mismo para el clip, y (3) ninguna parada cae estrictamente dentro del
// rango-t del píxel. El color es afín sobre el píxel en ese caso, así que
// una muestra en el centro iguala la media de 256 (salvo ~1e-14).
template<class Gradient> bool gradient_pixel_interior(
    Rect r,const CurvedClip& shape,const CurvedClip& clip,
    const Gradient& g,Rect gradient_rect,int x,int y) noexcept {
 // (1) Píxel totalmente dentro de r.
 if(double(x)<r.l || double(x)+1>r.r || double(y)<r.t || double(y)+1>r.b) return false;
 // (2) Radio 0 o banda central de o; clip 0 o banda central del clip.
 // T4.2, duodecimo paso: o, en una caja de esquina, el pixel entero dentro
 // de la curva (box_within): ninguna de sus 256 muestras se cae.
 const Rect b{double(x),double(y),double(x)+1,double(y)+1};
 if(rounded(shape) && !central(b,shape) && (gradient_no_whole || !box_within(shape,b))) return false;
 if(rounded(clip) && !central(b,clip) && (gradient_no_whole || !box_within(clip,b))) return false;
 // (3) Ninguna parada estrictamente dentro del rango-t del píxel.
 // t es afín: el rango sobre el píxel está en dos esquinas opuestas.
 return GradientAxis<Gradient>(g,gradient_rect).stop_free(x,y);
}
// T4.2, decimoquinto paso: sumas de un pixel de degradado entero dentro de la
// figura y del recorte con eje vertical (la muestra solo depende de la
// subfila) u horizontal (de la subcolumna). Mismos terminos y mismo orden que
// el bucle de gradient_edge_sums.
template<class Draw> AETHER_KERNEL_NOINLINE void gradient_axis_sums(const Draw& draw,Rect b,bool vertical,double (*row_sample)[4],unsigned& row_known,double* sums) noexcept {
 double line[16][4];
 for(int i=0;i<16;++i) {
  const double px=b.l+(i+.5)*(b.r-b.l)/16,py=b.t+(i+.5)*(b.b-b.t)/16;
  if(vertical) {
   if(!(row_known>>i&1u)){gradient_sample(*draw.gradient,draw.gradient_rect,b.l+(0+.5)*(b.r-b.l)/16,py,row_sample[i]);row_known|=1u<<i;}
   for(int c=0;c<4;++c)line[i][c]=row_sample[i][c];
  } else gradient_sample(*draw.gradient,draw.gradient_rect,px,b.t+(0+.5)*(b.b-b.t)/16,line[i]);
 }
 double s0=sums[0],s1=sums[1],s2=sums[2],s3=sums[3];
 if(vertical) {
  for(int sy=0;sy<16;++sy){const double a=line[sy][0],g=line[sy][1],r=line[sy][2],o=line[sy][3];
   for(int sx=0;sx<16;++sx){s0+=a;s1+=g;s2+=r;s3+=o;}}
 } else {
  for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx){s0+=line[sx][0];s1+=line[sx][1];s2+=line[sx][2];s3+=line[sx][3];}
 }
 sums[0]=s0;sums[1]=s1;sums[2]=s2;sums[3]=s3;
}
// T4.2, duodecimo paso: sumas de un pixel de borde de un degradado en los
// tramos (fuera de linea: crecer el cuerpo del pintado costaba instrucciones
// a bordes y rellenos que no pintan degradados). El oraculo no cambia y la
// prueba compara los dos byte a byte.
//  - Pixel de caja de esquina entero dentro de la curva y sin parada dentro:
//    el mismo camino del oraculo, una muestra en el centro (es interior).
//  - Si no, las mismas 256 muestras en el mismo orden; si la caja entera esta
//    dentro de la figura y del recorte, sin probar cada una (no se salta
//    ninguna). Con el eje vertical la muestra solo depende de la subfila
//    (row_sample y row_known la guardan para toda la fila de pixeles) y con
//    el horizontal solo de la subcolumna; oblicuo, se calcula cada una.
template<class Draw> AETHER_KERNEL_NOINLINE void gradient_edge_sums(const Draw& draw,const CurvedClip& shape,Rect b,int ex,int y,
    bool vertical,bool horizontal,double (*row_sample)[4],unsigned& row_known,double* sums) noexcept {
 if(!gradient_no_whole && gradient_pixel_interior(draw.rect,shape,draw.clip,*draw.gradient,draw.gradient_rect,ex,y)) {
  double sample[4];gradient_sample(*draw.gradient,draw.gradient_rect,ex+.5,y+.5,sample);
  for(int c=0;c<4;++c)sums[c]=sample[c]*256;
  return;
 }
 double column_sample[16][4];unsigned column_known_bits=0;
 const bool whole=!gradient_no_whole && box_within(shape,b) && (!rounded(draw.clip)||box_within(draw.clip,b));
 // T4.2, decimoquinto paso: caja entera con eje vertical u horizontal. Las
 // mismas 256 sumas en el mismo orden (fila a fila, columna a columna), sin
 // las pruebas por muestra: las 16 muestras distintas se calculan antes.
 if(whole && (vertical || horizontal)) {
  gradient_axis_sums(draw,b,vertical,row_sample,row_known,sums);
  return;
 }
 // T4.2, vigesimo paso: eje oblicuo con RampCursor (mismos bytes que
 // gradient_sample).
 const bool oblique=!vertical && !horizontal;
 RampCursor<std::remove_cvref_t<decltype(*draw.gradient)>> ramp(*draw.gradient,draw.gradient_rect);
 const bool by_cursor=oblique && ramp.valid && !ramp_cursor_off;
 double xt[16];
 if(by_cursor) for(int sx=0;sx<16;++sx) xt[sx]=ramp.xterm(b.l+(sx+.5)*(b.r-b.l)/16);
 for(int sy=0;sy<16;++sy) {
  const double yt=by_cursor?ramp.yterm(b.t+(sy+.5)*(b.b-b.t)/16):0;
  for(int sx=0;sx<16;++sx) {
  const double px=b.l+(sx+.5)*(b.r-b.l)/16,py=b.t+(sy+.5)*(b.b-b.t)/16;
  if(!whole && (!clip_contains(shape,px,py) ||
     (rounded(draw.clip)&&!clip_contains(draw.clip,px,py))))continue;
  double own[4];
  const double* sample=own;
  if(by_cursor) {ramp.sample(xt[sx],yt,own);for(int c=0;c<4;++c)sums[c]+=sample[c];continue;}
  if(vertical) {
   if(!(row_known>>sy&1u)){gradient_sample(*draw.gradient,draw.gradient_rect,px,py,row_sample[sy]);row_known|=1u<<sy;}
   sample=row_sample[sy];
  } else if(horizontal) {
   if(!(column_known_bits>>sx&1u)){gradient_sample(*draw.gradient,draw.gradient_rect,px,py,column_sample[sx]);column_known_bits|=1u<<sx;}
   sample=column_sample[sx];
  } else gradient_sample(*draw.gradient,draw.gradient_rect,px,py,own);
  for(int c=0;c<4;++c)sums[c]+=sample[c];
  }
 }
}
// Inputs already clipped to the viewport, so integer products are <=8192^2.
inline std::uint64_t pixel_count(Rect r) noexcept {
 if(empty(r)) return 0;
 return std::uint64_t(std::ceil(r.r)-std::floor(r.l))*
        std::uint64_t(std::ceil(r.b)-std::floor(r.t));
}
// Pixeles enteros del rectangulo: lo que es central o no se decide por pixel
// entero, asi que un pixel cuyo trozo dentro del dibujo no llega a una caja de
// esquina pero el pixel si, tambien prueba el recorte y cuenta.
inline Rect whole_pixels(Rect r) noexcept {return {std::floor(r.l),std::floor(r.t),std::ceil(r.r),std::ceil(r.b)};}
inline std::uint64_t corner_bound(Rect original,Rect clipped,double radius) noexcept {
 const auto o=original; const double r=radius; const Rect grid=whole_pixels(clipped);
 const Rect corners[]{{o.l,o.t,o.l+r,o.t+r},{o.r-r,o.t,o.r,o.t+r},
                      {o.l,o.b-r,o.l+r,o.b},{o.r-r,o.b-r,o.r,o.b}};
 std::uint64_t sum=0;
 for(auto c:corners) sum+=pixel_count(intersect(grid,c));
 return std::min(sum,pixel_count(clipped));
}
inline std::uint64_t corners_bound(Rect o,Rect clipped,const Corners& c) noexcept {
 const Rect boxes[]{{o.l,o.t,o.l+c.x[0],o.t+c.y[0]},{o.r-c.x[1],o.t,o.r,o.t+c.y[1]},
                    {o.r-c.x[2],o.b-c.y[2],o.r,o.b},{o.l,o.b-c.y[3],o.l+c.x[3],o.b}};
 std::uint64_t sum=0;const Rect grid=whole_pixels(clipped);
 for(int k=0;k<4;++k) {
  if(c.x[k]>0&&c.y[k]>0){sum+=pixel_count(intersect(grid,boxes[k]));continue;}
  // Esquina sin radio con el vertice fraccionario en los dos ejes: su pixel no
  // es central (lo cortan los dos lados) y tambien prueba el recorte.
  const double vx=k==0||k==3?o.l:o.r,vy=k<2?o.t:o.b,px=std::floor(vx),py=std::floor(vy);
  if(vx!=px&&vy!=py&&px>=std::floor(clipped.l)&&px<std::ceil(clipped.r)&&py>=std::floor(clipped.t)&&py<std::ceil(clipped.b))++sum;
 }
 return std::min(sum,pixel_count(clipped));
}
inline bool charge(std::uint64_t& total,std::uint64_t count,std::uint64_t factor,std::uint64_t limit=max_work) noexcept {
 if(total>limit || count>(limit-total)/factor) return false;
 total+=count*factor;return true;
}
// Presupuesto de la CPU (T1.3): unidades de trabajo por unidad de coste neutral.
// Son los factores que el nucleo cobraba antes de separar el coste, asi que la
// CPU rechaza exactamente lo mismo. Otro backend tendra su propia tabla.
// Sombras repetidas (T4.2, undecimo paso): tablas compartidas vivas en un
// cuadro como mucho, y su memoria total (la de una sombra, max_doubles).
inline constexpr int max_shadow_slots=8;
inline constexpr std::uint64_t cpu_cost_factor(CostKind k) noexcept {
 switch(k) {
  case CostKind::target_pixels: return 1;
  case CostKind::layer_pixels: return 2;
  case CostKind::fill_pixels: return 1;
  case CostKind::rounded_fill_pixels: return 2;
  case CostKind::stroke_pixels: return 2;
  case CostKind::rounded_stroke_pixels: return 4;
  case CostKind::corner_samples: return 256;
  case CostKind::gradient_pixels: return 1;
  case CostKind::gradient_edge_pixels: return 256*8;
  case CostKind::border_pixels: return 1;
  case CostKind::border_edge_pixels: return 1024;
  case CostKind::shadow_lines: return 256;
  case CostKind::shadow_pixels: return 2;
  case CostKind::glyph_pixels: return 1;
  case CostKind::filtered_glyph_pixels: return 9;
  case CostKind::image_pixels: return 4;
  case CostKind::clip_pixels: return 2;
  case CostKind::clip_corner_samples: return 768;
  // Cuatro vertices por curva, probados en el plan, en work() y al pintar: 12
  // pruebas de 3 unidades, como las de clip_corner_samples.
  case CostKind::shadow_clip_tests: return 36;
  case CostKind::shadow_corner_evaluations: return 32;
  case CostKind::shadow_corner_terms: return 1;
  case CostKind::dash_arc_pixels: return 256*32;
  case CostKind::dash_band_pixels: return 16*4;
  case CostKind::shadow_clip_lines: return 16*256;
  case CostKind::shadow_clip_pixels: return 64;
  // Una biseccion de unos 55 pasos sobre la longitud de arco (cada uno, una
  // evaluacion de arc como las de dash_arc_pixels, 32 unidades).
  case CostKind::dot_centers: return 64*32;
  // T4.2, decimotercer paso: cada evaluacion de arc al buscar un corte o el
  // estado de un intervalo, 32 unidades como las de dash_arc_pixels.
  case CostKind::dash_cut_evaluations: return 32;
  // Busqueda de corte por muestra: dos productos por corte visitado, unas 4
  // unidades como una muestra de borde (medido: unas 100 instrucciones frente
  // a unas 790 de una evaluacion de arc, que vale 32).
  case CostKind::dash_cut_pixels: return 256*4;
  // Un pixel filtrado cuesta de 4 a 14 ns, varias unidades. Se cobra 1 porque un
  // velo sobre la ventana no puede dejar sin presupuesto a la pagina que tapa; lo
  // que acota los filtros es max_backdrop_windows.
  case CostKind::backdrop_pixels: return 1;
  case CostKind::count: break;
 }
 return 1;
}
// Cobra count unidades del tipo k: las anota en el coste neutral y las
// convierte al presupuesto de la CPU. Si no caben, anota el tipo y no cobra.
inline bool charge(std::uint64_t& total,FrameCost& cost,CostKind k,std::uint64_t count) noexcept {
 if(!charge(total,count,cpu_cost_factor(k),cost.limit)) {cost.exceeded=k;return false;}
 cost.counts[unsigned(k)]+=count;return true;
}
// T4.2, decimotercer paso: cobro de un grupo discontinuo con radios. Cada
// pixel de esquina se cobra como busqueda de corte (dash_cut_pixels) y, ademas,
// como evaluacion de arco los que pueden mandar alguna muestra a la regla
// exacta (ArcCharge::exact); mas las evaluaciones de arc al buscar los cortes.
// Fuera de linea para no cambiar el codigo del planificador en escenas sin
// bordes discontinuos con radios (en linea, sombras subia un 0,3 %).
AETHER_DASH_NOINLINE inline bool charge_rounded_dash(const prep::BorderGroup& group,Rect o,Rect in,Rect r,const rounded_dash::Geometry& geo,
                                                     double dx,double dy,std::uint64_t& work,FrameCost& cost) noexcept {
 const auto ac=rounded_dash::arc_charge(group,{o.l,o.t,o.r,o.b},{in.l,in.t,in.r,in.b});
 const auto per=ac.corners({r.l,r.t,r.r,r.b}),exact=ac.exact(geo,{r.l,r.t,r.r,r.b},dx,dy);
 const std::uint64_t cut_pixels=per[0]+per[1]+per[2]+per[3],arc_pixels=exact[0]+exact[1]+exact[2]+exact[3];
 return charge(work,cost,CostKind::dash_arc_pixels,arc_pixels) && charge(work,cost,CostKind::dash_cut_pixels,cut_pixels) &&
        charge(work,cost,CostKind::dash_cut_evaluations,geo.evaluations);
}
inline bool translation(prep::Matrix m) noexcept {return m.m11==1 && m.m12==0 && m.m21==0 && m.m22==1 && std::isfinite(m.dx) && std::isfinite(m.dy);}
inline bool bounded_offset(double n) noexcept {return std::isfinite(n) && std::abs(n)<=65536;}
inline bool cancelled(prep::Cancellation* c) noexcept {return c && c->cancelled();}
inline double area(Rect r, int x, int y) noexcept {
 const double w=std::max(0.0,std::min(r.r,double(x)+1)-std::max(r.l,double(x)));
 const double h=std::max(0.0,std::min(r.b,double(y)+1)-std::max(r.t,double(y)));
 return w*h;
}
inline unsigned byte(double v) noexcept {return unsigned(std::floor(v*255+0.5));}
// Igual que byte() para v en [0,1]: ahi floor(v*255+0.5) es truncar un valor >= 0.5.
inline unsigned unit_byte(double v) noexcept {return unsigned(v*255+0.5);}
inline unsigned mul(unsigned a,unsigned b) noexcept {return (a*b+127)/255;}
// Composicion de una capa sobre lo de debajo con opacidad o, pixel a pixel:
// alfa=mul(src[3],o) y cada canal mul(src,o)+mul(dst,255-alfa). Mismos bytes
// con tablas: mul(.,o) en una tabla de 256 y, para los pixeles opacos de la
// capa (alfa de origen 255, lo comun), mul(.,255-o) en otra; un pixel
// transparente de la capa (los cuatro canales a 0) deja el destino igual,
// porque mul(x,255)==x. El resto, con la cuenta directa.
struct LayerComposite {
 unsigned opacity;std::uint8_t by_opacity[256],by_rest[256];
 explicit LayerComposite(unsigned o) noexcept:opacity(o) {
  for(unsigned x=0;x<256;++x){by_opacity[x]=std::uint8_t(mul(x,o));by_rest[x]=std::uint8_t(mul(x,255-mul(255,o)));}
 }
 void row(const std::uint8_t* src,std::uint8_t* dst,int n) const noexcept {
  for(int i=0;i<n;++i,src+=4,dst+=4) {
   const unsigned a=src[3];
   if(a==255){for(int c=0;c<4;++c)dst[c]=std::uint8_t(by_opacity[src[c]]+by_rest[dst[c]]);continue;}
   if((a|src[0]|src[1]|src[2])==0)continue;
   const unsigned inv=255-by_opacity[a];
   for(int c=0;c<4;++c)dst[c]=std::uint8_t(by_opacity[src[c]]+mul(dst[c],inv));
  }
 }
};
inline Result failed(FrameStatus s) noexcept {
 return {s==FrameStatus::allocation_failed?Status::allocation_failed:Status::frame_failed,s};
}
// prep::Image solo existe en prep::Command: el kernel es una plantilla
// instanciada también para InteractionCommand (sin imágenes), y un
// std::get_if<prep::Image> incondicional no compila ahí. El acceso
// genérico devuelve nullptr en ese caso y la rama nunca se toma.
template<class T, class V> struct variant_contains : std::false_type {};
template<class T, class... Ts> struct variant_contains<T, std::variant<Ts...>> : std::bool_constant<(std::is_same_v<T, Ts> || ...)> {};
template<class T, class V> inline constexpr bool variant_contains_v = variant_contains<T, V>::value;
template<class Cmd> constexpr const prep::Image* image_command(const Cmd& cmd) {
 if constexpr (variant_contains_v<prep::Image, std::decay_t<Cmd>>) return std::get_if<prep::Image>(&cmd);
 else return nullptr;
}
// Ciclo 13 (Cambio 11, desviación D2): prep::TextShadow solo existe en
// prep::Command, igual que prep::Image (precedente image_command): el
// kernel es una plantilla instanciada también para InteractionCommand
// (sin sombra), y un std::get_if<prep::TextShadow> incondicional no
// compila ahí. El acceso genérico devuelve nullptr en ese caso y la
// rama nunca se toma. El cuerpo de la rama lleva además una guarda
// `if constexpr` (la nativa de prep::TextShadow es el ShapedRun legacy
// y su `run.font` es text::FontInstance*, mientras que `key()` espera
// Storage::Font*; sin la guarda el cuerpo no compilaría para
// InteractionCommand aunque nunca se ejecutara).
template<class Cmd> constexpr const prep::TextShadow* text_shadow_command(const Cmd& cmd) {
 if constexpr (variant_contains_v<prep::TextShadow, std::decay_t<Cmd>>) return std::get_if<prep::TextShadow>(&cmd);
 else return nullptr;
}
// Como image_command: el filtro de fondo (T4.9) solo existe en prep::Command.
template<class Cmd> constexpr const prep::BackdropFilter* backdrop_command(const Cmd& cmd) {
 if constexpr (variant_contains_v<prep::BackdropFilter, std::decay_t<Cmd>>) return std::get_if<prep::BackdropFilter>(&cmd);
 else return nullptr;
}
// Zona que pueden leer entre todos los filtros de fondo de un cuadro, en ventanas
// enteras (unos 10 ms de CPU cada una a 1920x1080). Mas da limit_exceeded.
inline constexpr std::uint64_t max_backdrop_windows=16;
// Ordenes que no pintan ni abren o cierran un grupo.
template<class Cmd> bool scope_command(const Cmd& cmd) noexcept {
 return std::visit([](const auto& c){using T=std::decay_t<decltype(c)>;
  return std::is_same_v<T,prep::PushClip>||std::is_same_v<T,prep::PopClip>||std::is_same_v<T,prep::PushTransform>||std::is_same_v<T,prep::PopTransform>||
   std::is_same_v<T,prep::PushScroll>||std::is_same_v<T,prep::PopScroll>||std::is_same_v<T,prep::BeginChunk>||std::is_same_v<T,prep::EndChunk>;},cmd);
}
template<class Store> struct Guard {
 Store& store; typename Store::Token token; bool active{true};
 ~Guard() {if(active) (void)store.discard(token);}
};
struct IntegerA8Clip {};
struct FractionalRectA8Clip {};
// Ruta general de display list (render propio): capacidad opt-in.
// Un Storage que declara `general_text` acepta lo que el contrato estricto
// rechaza: posiciones de texto fuera de la rejilla 1/64 (se redondean a la
// rejilla), texto bajo un recorte redondeado (la mascara se multiplica por la
// cobertura del recorte) y recortes redondeados con mascaras presentes.
// LegacyRenderStorage y el almacenamiento de interaccion no la declaran, asi
// que sus rutas quedan byte a byte como estaban.
template<class S> concept GeneralTextStorage = requires { typename S::general_text; };
inline bool integral_rect(Rect r) noexcept {return std::floor(r.l)==r.l&&std::floor(r.t)==r.t&&std::floor(r.r)==r.r&&std::floor(r.b)==r.b;}
// R3.1 opt-in: filter already aggregated A8, not a vector-contour intersection.
inline unsigned filtered_a8(unsigned mask,Rect pixel_intersection) noexcept {
 const double coverage=std::clamp((pixel_intersection.r-pixel_intersection.l)*(pixel_intersection.b-pixel_intersection.t),0.0,1.0);
 return static_cast<unsigned>(std::clamp(std::floor(mask*coverage+0.5),0.0,255.0));
}
// ---- Rasterizado por tramos (exacto) -----------------------------------------
// El bucle de composicion es un oraculo pixel a pixel: correcto, pero ~20 ns por
// pixel incluso en el interior de un rectangulo opaco. Estos ayudantes calculan,
// por fila, los tramos de pixeles cuyo resultado se conoce sin evaluar el cuerpo
// de referencia (cobertura exactamente 1, exactamente 0, o un color constante) y
// los pintan en bloque. Todo lo demas (bordes fraccionarios, esquinas, pixeles
// muestreados) sigue pasando por el cuerpo de referencia sin cambios, asi que el
// resultado es identico byte a byte y los contadores de muestreo no varian.
// Un Storage que declara reference_raster() puede pedir solo el oraculo.
template<class S> concept ReferenceRasterStorage = requires(const S& s){ {s.reference_raster()} -> std::convertible_to<bool>; };
template<class S> bool span_raster(const S& s) noexcept {
 if constexpr(ReferenceRasterStorage<S>) return !s.reference_raster(); else {(void)s;return true;}
}
struct Span { int a,b; };
inline bool some(Span s) noexcept {return s.a<s.b;}
inline Span meet(Span s,double a,double b) noexcept {
 const double lo=std::max(double(s.a),a),hi=std::min(double(s.b),b);
 if(!(lo<hi))return {0,0};
 return {int(lo),int(hi)};
}
// Pixeles [x,x+1) de la fila y contenidos por completo en r: para ellos
// intersect(r,pixel) es el pixel entero y area(r,x,y) es exactamente 1.
inline Span full_pixels(Rect r,int y,Span within) noexcept {
 if(!(double(y)>=r.t && double(y)+1<=r.b))return {0,0};
 return meet(within,std::ceil(r.l),std::floor(r.r));
}
// Pixeles enteros de la fila y para los que central(pixel,{o,radius}) es cierto
// (el mismo predicado de banda central que usa rounded_area).
inline Span central_pixels(Rect o,double radius,int y,Span within) noexcept {
 if(double(y)>=o.t+radius && double(y)+1<=o.b-radius)return within;
 return meet(within,std::ceil(o.l+radius),std::floor(o.r-radius));
}
// Pixeles enteros de la fila y para los que outside_corners(pixel) es cierto:
// el tramo entre las cajas de esquina que tocan la fila.
inline Span corners_central(Rect o,const Corners& c,int y,Span within) noexcept {
 const double top=double(y),bottom=double(y)+1;
 double left=o.l,right=o.r;
 if(top<o.t+c.y[0])left=std::max(left,o.l+c.x[0]);
 if(bottom>o.b-c.y[3])left=std::max(left,o.l+c.x[3]);
 if(top<o.t+c.y[1])right=std::min(right,o.r-c.x[1]);
 if(bottom>o.b-c.y[2])right=std::min(right,o.r-c.x[2]);
 return meet(within,std::ceil(left),std::floor(right));
}
inline Span clip_central_pixels(const CurvedClip& c,int y,Span within) noexcept {
 for(const CurvedClip* k=&c;k&&some(within);k=k->outer)
  within=k->elliptic?corners_central(k->original,k->corners,y,within):central_pixels(k->original,k->radius,y,within);
 return within;
}
// T4.7: sombra bajo recorte redondeado. En la fila y, los pixeles de [x0,x1) que
// no son centrales al recorte forman un prefijo [x0,a) y un sufijo [b,x1): el
// tramo central [a,b) es el de clip_central_pixels y, si no hay, a=b=x1.
// Solo cuentan las cajas de esquina: un pixel partido por un lado recto del
// recorte ya queda recortado exacto por el rectangulo pintado, que lo incluye.
inline Span shadow_clip_central(const CurvedClip& c,int y,int x0,int x1) noexcept {
 Span s{x0,x1};
 for(const CurvedClip* k=&c;k&&some(s);k=k->outer) {
  if(!k->elliptic){s=central_pixels(k->original,k->radius,y,s);continue;}
  const Rect& o=k->original;const Corners& q=k->corners;
  const double top=double(y),bottom=double(y)+1;
  double left=double(s.a),right=double(s.b);
  if(top<o.t+q.y[0])left=std::max(left,o.l+q.x[0]);
  if(bottom>o.b-q.y[3])left=std::max(left,o.l+q.x[3]);
  if(top<o.t+q.y[1])right=std::min(right,o.r-q.x[1]);
  if(bottom>o.b-q.y[2])right=std::min(right,o.r-q.x[2]);
  s=meet(s,std::ceil(left),std::floor(right));
 }
 return some(s)?s:Span{x1,x1};
}
// La cadena de recortes como la ve rounded_shadow (T4.7, sombras con radio bajo
// recorte redondeado): pertenencia de un punto y tramo central de una fila, las
// mismas funciones que usa el pintado.
struct ShadowClip {
 const CurvedClip* c;
 static constexpr bool active() noexcept {return true;}
 bool inside(double x,double y) const noexcept {return clip_contains(*c,x,y);}
 std::pair<int,int> central(int y,int x0,int x1) const noexcept {const Span s=shadow_clip_central(*c,y,x0,x1);return {s.a,s.b};}
 // Fila y de la cadena: interseccion de los tramos de cada curva, con el mismo
 // conjunto que clip_contains (radio uniforme como cuatro esquinas circulares).
 // Un radio uniforme mayor que media caja no sigue esa forma: se deja al predicado.
 rounded_shadow::Row row(double y) const noexcept {
  rounded_shadow::Row r=rounded_shadow::Row::all();
  for(const CurvedClip* k=c;k;k=k->outer){
   const rounded_shadow::Box o{k->original.l,k->original.t,k->original.r,k->original.b};
   if(!k->elliptic){
    const double q=k->radius;
    if(2*q>o.r-o.l||2*q>o.b-o.t)return rounded_shadow::Row::unsure();
    const double v[4]{q,q,q,q};
    r=r&rounded_shadow::shape_row(o,v,v,y);
   } else r=r&rounded_shadow::shape_row(o,k->corners.x,k->corners.y,y);
  }
  return r;
 }
};
// Lo que pinta una sombra bajo recorte redondeado fuera del tramo central: los
// pixeles, las columnas y las filas que tienen alguno. Cada columna y cada fila
// evalua 32 integrales (16 celdas, total y parte excluida); cada pixel, 16
// subfilas con dos restas cada una. El plan cobra esto y el pintado lo hace.
// Tramo [l,r] de la recta horizontal de altura y dentro del recorte (con su
// cadena): el rectangulo y, en cada esquina con radios cuya banda cruza y, el
// arco de su elipse. El recorte es convexo, asi que es un solo tramo; vacio si
// l>r. Una celda pertenece al recorte si su centro cae en el tramo de su subfila.
struct RowSpan { double l,r; };
inline RowSpan clip_row_span(const CurvedClip& c,double y) noexcept {
 RowSpan s{-1e300,1e300};
 const auto arc=[](double d,double rx,double ry){const double t=d/ry;return rx*std::sqrt(std::max(0.0,1-t*t));};
 for(const CurvedClip* k=&c;k;k=k->outer) {
  const Rect& o=k->original;
  if(empty(o) || y<o.t || y>o.b)return {1,0};
  double l=o.l,r=o.r;
  if(!k->elliptic) {
   const double R=k->radius;
   if(R>0) {
    const double d=y<o.t+R?o.t+R-y:y>o.b-R?y-(o.b-R):0;
    if(d>0){const double h=arc(d,R,R);l=o.l+R-h;r=o.r-R+h;}
   }
  } else {
   const Corners& q=k->corners;
   if(q.x[0]>0&&q.y[0]>0&&y<o.t+q.y[0])l=std::max(l,o.l+q.x[0]-arc(o.t+q.y[0]-y,q.x[0],q.y[0]));
   if(q.x[3]>0&&q.y[3]>0&&y>o.b-q.y[3])l=std::max(l,o.l+q.x[3]-arc(y-(o.b-q.y[3]),q.x[3],q.y[3]));
   if(q.x[1]>0&&q.y[1]>0&&y<o.t+q.y[1])r=std::min(r,o.r-q.x[1]+arc(o.t+q.y[1]-y,q.x[1],q.y[1]));
   if(q.x[2]>0&&q.y[2]>0&&y>o.b-q.y[2])r=std::min(r,o.r-q.x[2]+arc(y-(o.b-q.y[2]),q.x[2],q.y[2]));
  }
  s.l=std::max(s.l,l);s.r=std::min(s.r,r);
 }
 return s;
}
struct ShadowClipBand { std::uint64_t pixels{},columns{},rows{}; };
inline ShadowClipBand shadow_clip_band(const CurvedClip& c,int x0,int x1,int y0,int y1) noexcept {
 ShadowClipBand o;int lo=x0,hi=x1;
 for(int y=y0;y<y1;++y) {
  const Span s=shadow_clip_central(c,y,x0,x1);
  const auto n=std::uint64_t(x1-x0)-std::uint64_t(s.b-s.a);
  if(!n)continue;
  o.pixels+=n;++o.rows;lo=std::max(lo,s.a);hi=std::min(hi,s.b);
 }
 o.columns=lo>=hi?std::uint64_t(x1-x0):std::uint64_t(lo-x0)+std::uint64_t(x1-hi);
 return o;
}
// p = src + p*(255-sa), con src ya premultiplicado y src[c] <= sa.
inline void blend_pixel(std::uint8_t* p,unsigned c0,unsigned c1,unsigned c2,unsigned sa) noexcept {
 const unsigned inv=255-sa;
 p[0]=std::uint8_t(c0+mul(p[0],inv));p[1]=std::uint8_t(c1+mul(p[1],inv));
 p[2]=std::uint8_t(c2+mul(p[2],inv));p[3]=std::uint8_t(sa+mul(p[3],inv));
}
inline void blend_span(std::uint8_t* p,int n,unsigned c0,unsigned c1,unsigned c2,unsigned sa) noexcept {
 if(sa==0)return; // src <= sa == 0: p*255/255 == p
 if(sa==255) {
  const std::uint8_t px[4]{std::uint8_t(c0),std::uint8_t(c1),std::uint8_t(c2),255};
  for(int i=0;i<n;++i)std::memcpy(p+std::size_t(i)*4,px,4);
  return;
 }
 for(int i=0;i<n;++i)blend_pixel(p+std::size_t(i)*4,c0,c1,c2,sa);
}
// Tramos de la fila y dentro de `within` donde stop_free es FALSO. tmin y tmax
// son monotonas en x (cada operacion en coma flotante lo es), asi que para cada
// parada el conjunto {tmin<s} y el conjunto {tmax>s} son un prefijo y un sufijo
// de la fila, y sus fronteras se hallan por biseccion con las mismas funciones
// que evalua el oraculo. Devuelve -1 si no cabe en `capacity` (se usa el oraculo).
template<class Gradient> int gradient_blocked(const GradientAxis<Gradient>& axis,int y,Span within,Span* out,int capacity) noexcept {
 if(!axis.valid){if(capacity<1)return -1;out[0]=within;return 1;}
 const bool rising=axis.g.direction_x>=0;
 int n=0;
 for(const auto& stop:axis.g.stops) {
  const double s=stop.offset;
  // first: menor x en [a,b] tal que pred(x) deja de cumplirse (prefijo cierto).
  const auto prefix_end=[&](auto&& pred){int lo=within.a,hi=within.b;while(lo<hi){const int mid=lo+(hi-lo)/2;if(pred(mid))lo=mid+1;else hi=mid;}return lo;};
  int a,b;
  if(rising) {
   // tmin creciente: {tmin<s} es prefijo [within.a,u). tmax creciente: {tmax>s} es sufijo [v,within.b).
   const int u=prefix_end([&](int x){return axis.tmin(x,y)<s;});
   const int v=prefix_end([&](int x){return !(axis.tmax(x,y)>s);});
   a=v;b=u;
  } else {
   // decrecientes: {tmin<s} es sufijo [u,within.b), {tmax>s} es prefijo [within.a,v).
   const int u=prefix_end([&](int x){return !(axis.tmin(x,y)<s);});
   const int v=prefix_end([&](int x){return axis.tmax(x,y)>s;});
   a=u;b=v;
  }
  if(a>=b)continue;
  if(n==capacity)return -1;
  out[n++]={a,b};
 }
 // Orden por inicio y fusion (n pequeno).
 for(int i=1;i<n;++i){const Span k=out[i];int j=i-1;while(j>=0&&out[j].a>k.a){out[j+1]=out[j];--j;}out[j+1]=k;}
 int m=0;
 for(int i=0;i<n;++i){if(m&&out[i].a<=out[m-1].b)out[m-1].b=std::max(out[m-1].b,out[i].b);else out[m++]=out[i];}
 return m;
}
// Tramo de la fila y que cumple las partes (1) y (2) del predicado de gradiente.
// La figura del degradado va como un CurvedClip: radio uniforme o, con
// elliptic, radios por esquina (T4.2, tercer paso).
inline Span gradient_span(Rect r,const CurvedClip& shape,const CurvedClip& clip,int y,Span within) noexcept {
 Span s=full_pixels(r,y,within);
 if(some(s)&&rounded(shape))s=clip_central_pixels(shape,y,s);
 if(some(s)&&rounded(clip))s=clip_central_pixels(clip,y,s);
 return s;
}
// Lado unico que posee las 256 muestras de un pixel entero de un BorderGroup.
// Las funciones de arista son monotonas en x y en y por separado, asi que su
// minimo y su maximo sobre la rejilla de muestras se alcanzan en las 4 muestras
// extremas. Devuelve el lado (0..3), -1 si ninguna muestra pertenece a un lado, o
// -2 si el pixel es mixto (lo resuelve el oraculo).
inline int uniform_border_owner(const prep::BorderGroup& g,double x0,double x1,double y0,double y1) noexcept {
 const auto o=g.outer,i=g.inner;
 const border_math::Point a[]{ {o.x,o.y},{double(o.x)+o.width,o.y},{double(o.x)+o.width,double(o.y)+o.height},{o.x,double(o.y)+o.height} };
 const border_math::Point b[]{ {i.x,i.y},{double(i.x)+i.width,i.y},{double(i.x)+i.width,double(i.y)+i.height},{i.x,double(i.y)+i.height} };
 const double xs[]{x0,x1},ys[]{y0,y1};
 for(int s=0;s<4;++s) if(border_math::thickness(g,s)>0) {
  const std::array<border_math::Point,4> q{a[s],a[(s+1)%4],b[(s+1)%4],b[s]};
  bool all_in=true,all_out=false;
  for(unsigned e=0;e<4;++e) {
   const auto p0=q[e],p1=q[(e+1)%4];
   bool every=true,none=true; // every: >=0 en las 4 esquinas; none: <0 en las 4
   for(double py:ys)for(double px:xs){const bool neg=border_math::edge(p0,p1,px,py)<0;if(neg)every=false;else none=false;}
   if(!every)all_in=false;
   if(none)all_out=true;
  }
  if(all_in)return s;
  if(!all_out)return -2;
 }
 return -1;
}
// T4.2, quinto paso: bordes por lado con radios (solo lados solidos). El anillo
// es la figura exterior (radios exteriores) menos la interior (radios
// interiores). Un punto del anillo fuera de la caja interior lo reparte owner()
// como en los bordes rectos. Dentro de la caja interior solo quedan las cajas de
// esquina del hueco, que no se tocan porque los radios interiores caben; ahi
// decide la misma diagonal de esa esquina (de la esquina exterior a la interior),
// prolongada, con el mismo desempate (gana el lado de indice menor) y sin los
// lados de grosor 0. CSS deja libre la forma exacta de la transicion entre
// lados; esta es la de los bordes rectos llevada a la curva.
inline int rounded_border_owner(const prep::BorderGroup& g,const Corners& inner,double x,double y) noexcept {
 const auto o=g.outer,i=g.inner;
 const double il=i.x,it=i.y,ir=double(i.x)+i.width,ib=double(i.y)+i.height;
 if(!(x>il && x<ir && y>it && y<ib)) return border_math::owner(g,x,y);
 int k=-1;
 if(x<il+inner.x[0] && y<it+inner.y[0])k=0;
 else if(x>ir-inner.x[1] && y<it+inner.y[1])k=1;
 else if(x>ir-inner.x[2] && y>ib-inner.y[2])k=2;
 else if(x<il+inner.x[3] && y>ib-inner.y[3])k=3;
 if(k<0)return -1;
 const border_math::Point a[]{ {o.x,o.y},{double(o.x)+o.width,o.y},{double(o.x)+o.width,double(o.y)+o.height},{o.x,double(o.y)+o.height} };
 const border_math::Point b[]{ {il,it},{ir,it},{ir,ib},{il,ib} };
 const int next=k,previous=(k+3)%4;
 const bool has_next=border_math::thickness(g,next)>0,has_previous=border_math::thickness(g,previous)>0;
 if(!has_next && !has_previous)return -1;
 if(!has_previous)return next;
 if(!has_next)return previous;
 // Lado next: arista b[k]->a[k] de su cuadrilatero; lado previous: a[k]->b[k].
 if(next<previous)return border_math::edge(b[k],a[k],x,y)>=0?next:previous;
 return border_math::edge(a[k],b[k],x,y)>=0?previous:next;
}
// T4.4, octavo paso: lado unico de rounded_border_owner en las 256 muestras de
// un pixel, -1 si ninguna tiene lado, o -2 si no se puede asegurar (el bucle de
// muestras decide). x0,x1,y0,y1 son las muestras extremas, ya desplazadas como
// las pasa el bucle. Cada condicion de rounded_border_owner es monotona en x y
// en y por separado (comparaciones con constantes y funciones de arista), asi
// que sobre la rejilla basta mirar las 4 muestras extremas: (a) si la rejilla
// queda fuera de la caja interior abierta, todas van a border_math::owner y
// decide uniform_border_owner; (b) si las 4 extremas estan dentro de la caja
// abierta y eligen la misma esquina k, todas la eligen (cada caja de esquina es
// un cuadrante: una muestra dentro arrastra a una extrema, y las 4 extremas
// dentro arrastran a todas), y si la diagonal da el mismo signo en las 4, lo da
// en todas.
inline int rounded_uniform_owner(const prep::BorderGroup& g,const Corners& inner,double x0,double x1,double y0,double y1) noexcept {
 const auto o=g.outer,i=g.inner;
 const double il=i.x,it=i.y,ir=double(i.x)+i.width,ib=double(i.y)+i.height;
 if(x1<=il || x0>=ir || y1<=it || y0>=ib) return uniform_border_owner(g,x0,x1,y0,y1);
 const double xs[]{x0,x1},ys[]{y0,y1};
 int k=-3;
 for(double y:ys)for(double x:xs) {
  if(!(x>il && x<ir && y>it && y<ib)) return -2;
  int kk=-1;
  if(x<il+inner.x[0] && y<it+inner.y[0])kk=0;
  else if(x>ir-inner.x[1] && y<it+inner.y[1])kk=1;
  else if(x>ir-inner.x[2] && y>ib-inner.y[2])kk=2;
  else if(x<il+inner.x[3] && y>ib-inner.y[3])kk=3;
  if(k==-3)k=kk; else if(k!=kk) return -2;
 }
 if(k<0)return -1;
 const border_math::Point a[]{ {o.x,o.y},{double(o.x)+o.width,o.y},{double(o.x)+o.width,double(o.y)+o.height},{o.x,double(o.y)+o.height} };
 const border_math::Point b[]{ {il,it},{ir,it},{ir,ib},{il,ib} };
 const int next=k,previous=(k+3)%4;
 const bool has_next=border_math::thickness(g,next)>0,has_previous=border_math::thickness(g,previous)>0;
 if(!has_next && !has_previous)return -1;
 if(!has_previous)return next;
 if(!has_next)return previous;
 int side=-3;
 for(double y:ys)for(double x:xs) {
  const int here=next<previous?(border_math::edge(b[k],a[k],x,y)>=0?next:previous):(border_math::edge(a[k],b[k],x,y)>=0?previous:next);
  if(side==-3)side=here; else if(side!=here) return -2;
 }
 return side;
}
// Lado cuyo interior de banda contiene el pixel entero [x,x+1)x[y,y+1), o -1:
// banda superior o inferior entre las verticales de la caja interior, banda
// izquierda o derecha entre sus horizontales. Ahi las diagonales de las
// esquinas no cortan, asi que las 256 muestras son de ese lado.
inline int band_side(Rect o,Rect in,int x,int y) noexcept {
 const double l=x,r=double(x)+1,t=y,b=double(y)+1;
 if(l>=in.l && r<=in.r) {
  if(t>=o.t && b<=in.t)return 0;
  if(t>=in.b && b<=o.b)return 2;
 }
 if(t>=in.t && b<=in.b) {
  if(l>=o.l && r<=in.l)return 3;
  if(l>=in.r && r<=o.r)return 1;
 }
 return -1;
}
// Pixeles de r que la pasada de pintado de un BorderGroup resuelve sin el
// oraculo: los del hueco que salta y los del interior de la banda de un lado
// solido (o ausente). Interior de banda: fuera de la caja interior en sentido
// estricto, sin tocar las cajas de esquina exteriores si hay radios, y entre
// las prolongaciones de la caja interior, donde las diagonales de las
// esquinas no cortan; ahi uniform_border_owner da ese lado para las 256
// muestras. Cobrar solo el resto como border_edge_pixels mantiene la cota
// (el oraculo nunca ve un pixel que no se cobro) y deja de tratar el anillo
// entero como muestreado. El oraculo usa el mismo atajo (band_side), asi
// que el recuento no depende de la pasada.
// T4.7: bajo un recorte redondeado, el interior de banda cuenta solo donde el
// pixel es central al recorte (clip_central_pixels); el resto pasa al
// oraculo, que prueba el recorte en cada muestra.
inline std::uint64_t quick_border_pixels(const prep::BorderGroup& g,Rect o,Rect in,Rect r,bool curved,const CurvedClip& clip=CurvedClip{}) noexcept {
 if(empty(r))return 0;
 const auto oc=corners_of(g.outer_radii),ic=corners_of(g.inner_radii);
 const auto plain=[&](int s){const auto& d=g.sides[s];return !d.present || d.style==AETHER_BORDER_STYLE_SOLID;};
 const auto length=[](Span s){return some(s)?std::uint64_t(s.b-s.a):std::uint64_t(0);};
 const Span whole{int(std::floor(r.l)),int(std::ceil(r.r))};
 const double xl=std::ceil(in.l),xr=std::floor(in.r);
 std::uint64_t quick=0;
 for(int y=int(std::floor(r.t)),end=int(std::ceil(r.b));y<end;++y) {
  const Span f=full_pixels(r,y,whole);
  if(!some(f))continue;
  Span hole=full_pixels(in,y,f);
  if(curved && some(hole))hole=corners_central(in,ic,y,hole);
  quick+=length(hole);
  Span band=curved?corners_central(o,oc,y,f):f;
  if(some(band)&&rounded(clip))band=clip_central_pixels(clip,y,band);
  if(!some(band))continue;
  const double top=y,bottom=double(y)+1;
  if(top>=o.t && bottom<=in.t){if(plain(0))quick+=length(meet(band,xl,xr));}
  else if(top>=in.b && bottom<=o.b){if(plain(2))quick+=length(meet(band,xl,xr));}
  else if(top>=in.t && bottom<=in.b) {
   if(plain(3))quick+=length(meet(band,std::ceil(o.l),std::floor(in.l)));
   if(plain(1))quick+=length(meet(band,std::ceil(in.r),std::floor(o.r)));
  }
 }
 return quick;
}
// T4.2, noveno paso: interior de banda de un lado discontinuo. Ahi las 256
// muestras son de ese lado (band_side) y, en el tramo recto del lado, su
// posicion depende solo de la coordenada a lo largo: border_math::dash usa
// solo x (lados 0 y 2) o solo y (1 y 3), y rounded_dash::position fuera de las
// esquinas tambien. Asi que basta con 16 evaluaciones (una por columna o fila
// de muestras) y sumar el color 16 * encendidas veces: la misma suma, termino a
// termino iguales, que hace el oraculo muestra a muestra.
// dash_straight: las 16 coordenadas del pixel a lo largo del lado s, con la
// misma expresion que el oraculo (b.l + (i + .5) / 16 menos el desplazamiento),
// caen en el tramo recto (o el grupo no tiene radios).
inline bool dash_straight(const rounded_dash::Geometry* geo,int s,int x,int y,double dx,double dy) noexcept {
 if(!geo)return true;
 static constexpr int start[]{0,1,3,0},end[]{1,2,2,3};
 const auto& side=geo->sides[std::size_t(s)];
 const bool h=s%2==0;
 const double base=h?double(x):double(y),shift=h?dx:dy;
 const double first=(base+(0+.5)*1.0/16)-shift,last=(base+(15+.5)*1.0/16)-shift;
 return !(geo->corners[std::size_t(start[s])].round && first<side.straight_start) &&
        !(geo->corners[std::size_t(end[s])].round && last>side.straight_end);
}
// Cuantas de las 16 columnas (lados 0 y 2) o filas (1 y 3) del pixel caen en un trazo.
inline int dash_columns(const prep::BorderGroup& g,const rounded_dash::Geometry* geo,int s,int x,int y,double dx,double dy) noexcept {
 int on=0;
 for(int i=0;i<16;++i) {
  const double px=double(x)+(i+.5)*1.0/16,py=double(y)+(i+.5)*1.0/16;
  if(geo?rounded_dash::dash(*geo,s,px-dx,py-dy):border_math::dash(g,s,px-dx,py-dy))++on;
 }
 return on;
}
// Pixeles de r que el oraculo resuelve con ese atajo: interior de banda (el
// mismo recorrido que quick_border_pixels) de un lado discontinuo, dentro de
// su tramo recto. Se cobran como dash_band_pixels en vez de border_edge_pixels.
// T4.4, segundo paso: tambien el interior de banda de un lado doble, groove,
// ridge, inset u outset (border_math::layered), que el oraculo resuelve con 16
// tonos, uno por fila o columna de muestras (con radios tambien, T4.4 tercer
// paso: fuera de las cajas de esquina el contorno es el de lado recto). Cuarto
// paso: el punteado con radios cuenta con los discos de rounded_dot.
inline std::uint64_t dash_band_pixels(const prep::BorderGroup& g,Rect o,Rect in,Rect r,bool curved,const CurvedClip& clip,
                                      const rounded_dash::Geometry* geo,const rounded_dot::Dots* dots,double dx,double dy) noexcept {
 if(empty(r))return 0;
 const auto dashed=[&](int s){const auto& d=g.sides[s];return d.present && (d.style==AETHER_BORDER_STYLE_DASHED || d.style==AETHER_BORDER_STYLE_DOTTED || border_math::layered(d.style));};
 if(!dashed(0)&&!dashed(1)&&!dashed(2)&&!dashed(3))return 0;
 const auto oc=corners_of(g.outer_radii);
 const Span whole{int(std::floor(r.l)),int(std::ceil(r.r))};
 const double xl=std::ceil(in.l),xr=std::floor(in.r);
 std::uint64_t n=0;
 const auto count=[&](int s,Span band,double a,double b,int y){
  if(!dashed(s))return;
  const Span m=meet(band,a,b);
  if(!some(m))return;
  if(border_math::layered(g.sides[s].style)){n+=std::uint64_t(m.b-m.a);return;}
  if(g.sides[s].style==AETHER_BORDER_STYLE_DOTTED) {
   // Punteado: solo los pixeles que dot_block resuelve enteros (con las mismas
   // posiciones de muestra que el oraculo); el resto se cobra como muestreado.
   // Con radios, los discos de rounded_dot (rounded_dot::block).
   for(int x=m.a;x<m.b;++x) {
    const double x0=(double(x)+(0+.5)*1.0/16)-dx,x1=(double(x)+(15+.5)*1.0/16)-dx,y0=(double(y)+(0+.5)*1.0/16)-dy,y1=(double(y)+(15+.5)*1.0/16)-dy;
    if((dots?rounded_dot::block(*dots,g,s,x0,x1,y0,y1):border_math::dot_block(g,s,x0,x1,y0,y1))>=0)++n;
   }
   return;
  }
  for(int x=m.a;x<m.b;++x)if(dash_straight(geo,s,x,y,dx,dy))++n;
 };
 for(int y=int(std::floor(r.t)),end=int(std::ceil(r.b));y<end;++y) {
  const Span f=full_pixels(r,y,whole);
  if(!some(f))continue;
  Span band=curved?corners_central(o,oc,y,f):f;
  if(some(band)&&rounded(clip))band=clip_central_pixels(clip,y,band);
  if(!some(band))continue;
  const double top=y,bottom=double(y)+1;
  if(top>=o.t && bottom<=in.t)count(0,band,xl,xr,y);
  else if(top>=in.b && bottom<=o.b)count(2,band,xl,xr,y);
  else if(top>=in.t && bottom<=in.b) {
   count(3,band,std::ceil(o.l),std::floor(in.l),y);
   count(1,band,std::ceil(in.r),std::floor(o.r),y);
  }
 }
 return n;
}
// T4.4, sexto paso: pixel sin ningun disco cuando todos los lados que pueden
// poseer alguna de sus muestras son punteados. Lados posibles: los que
// border_math::owner puede dar (el cuadrilatero del lado no queda entero fuera
// de las muestras extremas: las funciones de arista son monotonas en x y en y,
// tambien en coma flotante) y, con radios, los dos de cada esquina del hueco
// que rounded_border_owner puede usar dentro de la caja interior. Exacto:
// dot_block y rounded_dot::block dan 0 solo si ninguna de las 256 muestras cae
// en un disco de ese lado, la muestra de un lado ausente no pinta, y ninguna
// muestra puede ser de otro lado.
// T4.4, octavo paso: lo que el bucle de muestras de un pixel con radios
// prueba en cada muestra, decidido una vez cuando es igual en las 256. Las
// muestras extremas (las mismas que corners_area) bastan porque corner_cut es
// monotona en cada coordenada dentro de la caja de su esquina:
// box_outer_whole, ninguna muestra cortada por las esquinas exteriores;
// box_inner_none, ninguna dentro de la figura interior; los 3 bits bajos son
// el lado comun mas 2 (0 si no hay uno, rounded_uniform_owner). box_no_side:
// ninguna muestra tiene lado. Fuera de render_frame para no cargar el bucle
// de los bordes rectos.
// Noveno paso: los bits desde box_shade_shift guardan el tono comun del lado
// (shade_rounded_block): 0 si no lo hay; si no, el indice en box_shade.
inline constexpr int box_plain=0,box_outer_whole=8,box_inner_none=16,box_no_side=-1,box_shade_shift=5;
inline constexpr double box_shade[5]{0,0.0,.65,1.0,1.35};
// Decimo paso: valor de los bits de tono que marca un lado comun punteado (sus
// discos los decide corner_dot_sums).
inline constexpr int box_dotted=5;
// T4.2, decimoquinto paso: borde recto con estilos (straight_styled_sums).
inline constexpr int box_straight=6;
// T4.2, decimosexto paso: borde con radios con algun lado doble, groove o
// ridge cuyo tono no es comun a las 256 muestras (rounded_styled_sums).
inline constexpr int box_rounded_styled=7;
// T4.2, decimocuarto paso: tono de un lado comun discontinuo con radios cuyos
// cortes dan el mismo estado a las 256 muestras (rounded_dash::box_state).
// Apagado (-1), ninguna muestra pinta; encendido, cada una suma el color del
// lado como un solido, que es el tono 1.0 de corner_uniform_sums (mismos
// terminos y orden que el bucle); 0 si los cortes no lo deciden. Fuera de
// corner_box para no alterar el codigo de render_frame.
AETHER_KERNEL_NOINLINE inline int dash_box_shade(const prep::BorderGroup& g,const rounded_dash::Geometry& dash,int side,double l,double t,double r,double b) noexcept {
 const int state=rounded_dash::box_state(dash,side,l,t,r,b);
 if(state==0)return -1;
 // El tono 1.0 recorta el color a [0, 1] y el bucle no: solo con color en rango.
 const auto& c=g.sides[std::size_t(side)].color;
 return state==1 && c.b>=0 && c.b<=1 && c.g>=0 && c.g<=1 && c.r>=0 && c.r<=1?3:0;
}
AETHER_KERNEL_NOINLINE inline int corner_box(const prep::BorderGroup& g,const Rect& original,const Rect& inner_original,const Corners& outer,const Corners& inner,
                                             double x0,double x1,double y0,double y1,double dx,double dy,
                                             const rounded_dash::Geometry* dash=nullptr) noexcept {
 const double near_x[4]{x0,x1,x1,x0},near_y[4]{y0,y0,y1,y1},far_x[4]{x1,x0,x0,x1},far_y[4]{y1,y1,y0,y0};
 const int uniform=rounded_uniform_owner(g,inner,x0-dx,x1-dx,y0-dy,y1-dy);
 if(uniform==-1)return box_no_side;
 bool outer_whole=true;
 for(int k=0;k<4;++k)if(corner_cut(original,outer,k,near_x[k],near_y[k]))outer_whole=false;
 bool inner_none=empty(inner_original) || x1<inner_original.l || x0>inner_original.r || y1<inner_original.t || y0>inner_original.b;
 for(int k=0;k<4 && !inner_none;++k)if(corner_cut(inner_original,inner,k,far_x[k],far_y[k]))inner_none=true;
 int shade=0;
 if(uniform>=0 && g.sides[uniform].present && border_math::layered_rounded(g.sides[uniform].style)) {
  const double f=border_math::shade_rounded_block(g,uniform,x0-dx,x1-dx,y0-dy,y1-dy);
  shade=f==0.0?1:f==.65?2:f==1.0?3:f==1.35?4:0;
 } else if(uniform>=0 && g.sides[uniform].present && g.sides[uniform].style==AETHER_BORDER_STYLE_DOTTED)shade=box_dotted;
 // T4.2, decimocuarto paso: lado comun discontinuo con radios (dash_box_shade).
 else if(uniform>=0 && dash && g.sides[uniform].present && g.sides[uniform].style==AETHER_BORDER_STYLE_DASHED) {
  shade=dash_box_shade(g,*dash,uniform,x0-dx,y0-dy,x1-dx,y1-dy);
  if(shade<0)return box_no_side;
 }
 // T4.2, decimosexto paso: si el tono no se decide por pixel y alguna muestra
 // puede ser de un lado doble, groove o ridge, el bucle va a
 // rounded_styled_sums, que calcula sus contornos intermedios una vez.
 if(shade==0 && !rounded_styled_off) {
  bool layered=false;
  for(int k=0;k<4;++k)if((uniform<0 || k==uniform) && g.sides[k].present && border_math::layered_rounded(g.sides[k].style))layered=true;
  if(layered)shade=box_rounded_styled;
 }
 return (uniform+2)|(outer_whole?box_outer_whole:0)|(inner_none?box_inner_none:0)|(shade<<box_shade_shift);
}

// T4.4, noveno paso: suma de las muestras de un pixel de caja de esquina
// cuyas 256 muestras son del mismo lado `s` con el mismo tono f (bits de tono
// de corner_box): las mismas pruebas de cobertura y los mismos terminos, en
// el mismo orden, que el bucle de muestras del oraculo.
AETHER_KERNEL_NOINLINE inline void corner_uniform_sums(Rect b,Rect original,const Corners& outer,Rect inner_original,const Corners& inner,int box,
                                                       const prep::BorderSide& s,double f,double* sums) noexcept {
 if(!(f>0))return;
 const double a=s.color.a;
 const double tb=std::clamp(double(s.color.b)*f,0.0,1.0)*a,tg=std::clamp(double(s.color.g)*f,0.0,1.0)*a,tr=std::clamp(double(s.color.r)*f,0.0,1.0)*a;
 for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx){
  const double px=b.l+(sx+.5)*(b.r-b.l)/16,py=b.t+(sy+.5)*(b.b-b.t)/16;
  if(!(box&box_outer_whole) && !corner_inside(original,outer,px,py))continue;
  if(!(box&box_inner_none) && contains(inner_original,0,px,py) && corner_inside(inner_original,inner,px,py))continue;
  sums[0]+=tb;sums[1]+=tg;sums[2]+=tr;sums[3]+=a;
 }
}

// T4.4, decimo paso: lo mismo para un lado comun punteado con discos de
// rounded_dot. Con las muestras extremas, rounded_dot::block decide si ninguna
// muestra cae en un disco (nada que sumar) o si caen todas en el mismo (tono 1
// en todas, corner_uniform_sums). Si no, y un solo disco es candidato para el
// intervalo de muestras (rounded_dot::only), la prueba de cada muestra es la
// de ese disco, con la distancia separada en columnas y filas como
// single_disk_sums; si hay mas, paints en cada muestra. Mismas pruebas de
// cobertura, mismos terminos y mismo orden de suma que el bucle de muestras.
AETHER_KERNEL_NOINLINE inline void corner_dot_sums(Rect b,Rect original,const Corners& outer,Rect inner_original,const Corners& inner,int box,
                                                   const rounded_dot::Dots& dots,const prep::BorderGroup& g,int side,double dx,double dy,double* sums) noexcept {
 const double x0=b.l+(0+.5)*(b.r-b.l)/16-dx,x1=b.l+(15+.5)*(b.r-b.l)/16-dx,y0=b.t+(0+.5)*(b.b-b.t)/16-dy,y1=b.t+(15+.5)*(b.b-b.t)/16-dy;
 const int whole=rounded_dot::block(dots,g,side,x0,x1,y0,y1);
 if(whole==0)return;
 const auto& s=g.sides[std::size_t(side)];
 if(whole==256){corner_uniform_sums(b,original,outer,inner_original,inner,box,s,1.0,sums);return;}
 const double a=s.color.a;
 const double tb=std::clamp(double(s.color.b)*1.0,0.0,1.0)*a,tg=std::clamp(double(s.color.g)*1.0,0.0,1.0)*a,tr=std::clamp(double(s.color.r)*1.0,0.0,1.0)*a;
 const auto& sd=dots.sides[std::size_t(side)];
 double cx=0,cy=0;
 if(sd.rounded && rounded_dot::only(dots,side,side%2==0?x0:y0,side%2==0?x1:y1,cx,cy)==1) {
  double ex2[16],ey2[16];
  for(int i=0;i<16;++i) {
   const double ex=(b.l+(i+.5)*(b.r-b.l)/16-dx)-cx,ey=(b.t+(i+.5)*(b.b-b.t)/16-dy)-cy;
   ex2[i]=ex*ex;ey2[i]=ey*ey;
  }
  for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx){
   const double px=b.l+(sx+.5)*(b.r-b.l)/16,py=b.t+(sy+.5)*(b.b-b.t)/16;
   if(!(box&box_outer_whole) && !corner_inside(original,outer,px,py))continue;
   if(!(box&box_inner_none) && contains(inner_original,0,px,py) && corner_inside(inner_original,inner,px,py))continue;
   if(!(ex2[sx]+ey2[sy]<=sd.r2))continue;
   sums[0]+=tb;sums[1]+=tg;sums[2]+=tr;sums[3]+=a;
  }
  return;
 }
 for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx){
  const double px=b.l+(sx+.5)*(b.r-b.l)/16,py=b.t+(sy+.5)*(b.b-b.t)/16;
  if(!(box&box_outer_whole) && !corner_inside(original,outer,px,py))continue;
  if(!(box&box_inner_none) && contains(inner_original,0,px,py) && corner_inside(inner_original,inner,px,py))continue;
  if(!rounded_dot::paints(dots,g,side,px-dx,py-dy))continue;
  sums[0]+=tb;sums[1]+=tg;sums[2]+=tr;sums[3]+=a;
 }
}

// T4.2, decimoquinto paso: bucle de muestras de un borde recto (sin radios)
// con algun lado punteado, doble, groove, ridge, inset u outset. Es el mismo
// bucle que el de render_frame, con las mismas pruebas por muestra y la misma
// suma en el mismo orden; solo cambia de donde sale el tono de esos estilos.
// En un lado recto, la profundidad de los lados 0 y 2 solo depende de y y la
// de 1 y 3 solo de x (border_math::depth); la posicion a lo largo, de la otra.
//  - Doble, groove, ridge, inset, outset: el tono depende del lado y de la
//    profundidad. Uno por lado y fila (o columna) de muestras.
//  - Punteado: dot() es e2 + v2 <= t*t/4, con e2 a lo largo y v2 en
//    profundidad (border_math::dot_terms). Cada termino una vez por lado y
//    columna o fila, y la misma suma y comparacion en cada muestra.
// Cada valor se calcula la primera vez que una muestra lo pide, con la misma
// llamada que haria el bucle.
template<class Draw> AETHER_KERNEL_NOINLINE void straight_styled_sums(const Draw& draw,Rect b,double* sums) noexcept {
 // Las mismas expresiones que render_frame para un borde recto: b.l == x solo
 // si b.l es entero, y entonces x es su suelo.
 const bool clipped=rounded(draw.clip) && !central(b,draw.clip);
 const double fx=std::floor(b.l),fy=std::floor(b.t);
 const int band=!clipped && b.l==fx && b.r==fx+1 && b.t==fy && b.b==fy+1?band_side(draw.original,draw.inner_original,int(fx),int(fy)):-1;
 const auto* const sides=draw.border->sides.data();
 double term[4][16][3];bool paints[4][16];unsigned known[4]{};
#ifdef AETHER_STRAIGHT_STYLE_COUNT
 ++straight_styled_pixels;
#endif
 double e2[4][16],v2[4][16];unsigned e_known[4]{},v_known[4]{};
 // Por lado punteado: el umbral de dot() y los terminos con tono 1.
 double limit[4]{},dot_term[4][3]{};
 if(!draw.dot_geo)for(int k=0;k<4;++k)if(sides[k].present && sides[k].style==AETHER_BORDER_STYLE_DOTTED) {
  const double t=border_math::thickness(*draw.border,k),a=sides[k].color.a,f=1.0;limit[k]=t*t/4;
  dot_term[k][0]=std::clamp(double(sides[k].color.b)*f,0.0,1.0)*a;dot_term[k][1]=std::clamp(double(sides[k].color.g)*f,0.0,1.0)*a;
  dot_term[k][2]=std::clamp(double(sides[k].color.r)*f,0.0,1.0)*a;
 }
 for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx){
  const double px=b.l+(sx+.5)*(b.r-b.l)/16,py=b.t+(sy+.5)*(b.b-b.t)/16;
  if(clipped && !clip_contains(draw.clip,px,py))continue;
  int side=band;
  if(side<0) {
   if(contains(draw.inner_original,0,px,py))continue;
   side=border_math::owner(*draw.border,px-draw.displacement_x,py-draw.displacement_y);
  }
  if(side<0 || !sides[side].present)continue;
  const auto& s=sides[side];
  if(s.style==AETHER_BORDER_STYLE_DASHED && !(draw.dash?rounded_dash::dash(*draw.dash,side,px-draw.displacement_x,py-draw.displacement_y):
     border_math::dash(*draw.border,side,px-draw.displacement_x,py-draw.displacement_y)))continue;
  const double a=s.color.a;
  if(border_math::layered(s.style)) {
   const int i=side%2==0?sy:sx;
   if(!(known[side]>>i&1u)) {
    const double f=border_math::shade(*draw.border,side,px-draw.displacement_x,py-draw.displacement_y);
    paints[side][i]=f>0;
    term[side][i][0]=std::clamp(double(s.color.b)*f,0.0,1.0)*a;term[side][i][1]=std::clamp(double(s.color.g)*f,0.0,1.0)*a;
    term[side][i][2]=std::clamp(double(s.color.r)*f,0.0,1.0)*a;
    known[side]|=1u<<i;
   }
   if(!paints[side][i])continue;
   sums[0]+=term[side][i][0];sums[1]+=term[side][i][1];sums[2]+=term[side][i][2];sums[3]+=a;continue;
  }
  if(s.style==AETHER_BORDER_STYLE_DOTTED && !draw.dot_geo) {
   const int along=side%2==0?sx:sy,across=side%2==0?sy:sx;
   const bool need_e=!(e_known[side]>>along&1u),need_v=!(v_known[side]>>across&1u);
   if(need_e || need_v) {
    double e,v;border_math::dot_terms(*draw.border,side,px-draw.displacement_x,py-draw.displacement_y,e,v);
    if(need_e){e2[side][along]=e;e_known[side]|=1u<<along;}
    if(need_v){v2[side][across]=v;v_known[side]|=1u<<across;}
   }
#ifdef AETHER_STRAIGHT_STYLE_COUNT
   ++straight_dotted_samples;
#endif
   if(!(e2[side][along]+v2[side][across]<=limit[side]))continue;
   sums[0]+=dot_term[side][0];sums[1]+=dot_term[side][1];sums[2]+=dot_term[side][2];sums[3]+=a;continue;
  }
  if(s.style!=AETHER_BORDER_STYLE_SOLID && s.style!=AETHER_BORDER_STYLE_DASHED) {
   const double f=s.style==AETHER_BORDER_STYLE_DOTTED && draw.dot_geo?
                    (rounded_dot::paints(*draw.dot_geo,*draw.border,side,px-draw.displacement_x,py-draw.displacement_y)?1.0:0.0):
                    border_math::shade(*draw.border,side,px-draw.displacement_x,py-draw.displacement_y);
   if(!(f>0))continue;
   sums[0]+=std::clamp(double(s.color.b)*f,0.0,1.0)*a;sums[1]+=std::clamp(double(s.color.g)*f,0.0,1.0)*a;
   sums[2]+=std::clamp(double(s.color.r)*f,0.0,1.0)*a;sums[3]+=a;continue;
  }
  sums[0]+=s.color.b*a;sums[1]+=s.color.g*a;sums[2]+=s.color.r*a;sums[3]+=a;
 }
}

// Reparto de los pixeles con bits de tono de corner_box: tono comun
// (corner_uniform_sums) o lado comun punteado con discos de rounded_dot
// (corner_dot_sums). Un punteado sin discos de rounded_dot hace lo que haria
// el bucle de muestras con su lado: cobertura y shade_rounded en cada una.
// Fuera de render_frame y con el dibujo entero como argumento, para no cargar
// el bucle de los bordes rectos.
// T4.2, decimosexto paso: el bucle de muestras de render_frame para un pixel
// de un borde con radios (corner_box, sin recorte redondeado que lo corte y
// fuera del interior de banda) con algun lado doble, groove o ridge. Mismas
// pruebas de cobertura, mismo lado, mismos terminos y mismo orden de suma; la
// unica diferencia es que los contornos intermedios de shade_rounded se
// calculan una vez por pixel (border_math::shade_rounded_with).
template<class Draw> AETHER_KERNEL_NOINLINE void rounded_styled_sums(const Draw& draw,Rect b,const Corners& outer_corners,const Corners& inner_corners,int box,double* sums) noexcept {
 const auto& g=*draw.border;
 const auto* const sides=g.sides.data();
 const border_math::RoundedInsets insets=border_math::rounded_insets(g);
#ifdef AETHER_ROUNDED_STYLE_COUNT
 ++rounded_styled_pixels;
#endif
 // T4.2, decimonoveno paso: el lado y el tono decididos por bloques de 4x4
 // muestras con las mismas pruebas que corner_box hace con el pixel entero
 // (rounded_uniform_owner y shade_rounded_block en las muestras extremas del
 // bloque, calculadas con la misma expresion que el bucle). Son exactas en
 // cualquier rejilla de muestras: cada condicion es monotona en x y en y. Un
 // bloque que no se decide (-2 de lado, -1 de tono) vuelve a la prueba de cada
 // muestra. Las sumas siguen en el mismo orden con los mismos terminos.
 int block_side[16];double block_tone[16];
 for(int q=0;q<16;++q){block_side[q]=-2;block_tone[q]=-1;}
 if(!rounded_styled_blocks_off) for(int by=0;by<4;++by)for(int bx=0;bx<4;++bx){
  const int sx0=4*bx,sx1=4*bx+3,sy0=4*by,sy1=4*by+3;
  const double x0=b.l+(sx0+.5)*(b.r-b.l)/16-draw.displacement_x,x1=b.l+(sx1+.5)*(b.r-b.l)/16-draw.displacement_x;
  const double y0=b.t+(sy0+.5)*(b.b-b.t)/16-draw.displacement_y,y1=b.t+(sy1+.5)*(b.b-b.t)/16-draw.displacement_y;
  const int side=(box&7)>=2?(box&7)-2:rounded_uniform_owner(g,inner_corners,x0,x1,y0,y1);
  block_side[by*4+bx]=side;
  if(side>=0 && sides[side].present && border_math::layered_rounded(sides[side].style))
   block_tone[by*4+bx]=border_math::shade_rounded_block(g,side,x0,x1,y0,y1);
 }
 for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx){
  const double px=b.l+(sx+.5)*(b.r-b.l)/16,py=b.t+(sy+.5)*(b.b-b.t)/16;
  if(!(box&box_outer_whole) && !corner_inside(draw.original,outer_corners,px,py))continue;
  if(!(box&box_inner_none) && contains(draw.inner_original,0,px,py) && corner_inside(draw.inner_original,inner_corners,px,py))continue;
  const int q=(sy>>2)*4+(sx>>2);
  int side=(box&7)>=2?(box&7)-2:block_side[q];
#ifdef AETHER_ROUNDED_BLOCK_COUNT
  if((box&7)<2)++(side==-2?rounded_block_owner_misses:rounded_block_owner_samples);
#endif
  if(side==-2)side=rounded_border_owner(g,inner_corners,px-draw.displacement_x,py-draw.displacement_y);
  if(side<0 || !sides[side].present)continue;
  const auto& s=sides[side];
  if(s.style==AETHER_BORDER_STYLE_DASHED && !(draw.dash?rounded_dash::dash(*draw.dash,side,px-draw.displacement_x,py-draw.displacement_y):
     border_math::dash(g,side,px-draw.displacement_x,py-draw.displacement_y)))continue;
  const double a=s.color.a;
  if(s.style!=AETHER_BORDER_STYLE_SOLID && s.style!=AETHER_BORDER_STYLE_DASHED) {
#ifdef AETHER_ROUNDED_STYLE_COUNT
   if(border_math::layered_rounded(s.style))++rounded_styled_samples;
#endif
   // El tono del bloque es el de su lado comun; una muestra de otro lado no
   // puede estar en un bloque con lado comun.
#ifdef AETHER_ROUNDED_BLOCK_COUNT
   if(border_math::layered_rounded(s.style))++(block_tone[q]>=0?rounded_block_tone_samples:rounded_block_tone_misses);
#endif
   const double f=block_tone[q]>=0?block_tone[q]:
                  s.style==AETHER_BORDER_STYLE_DOTTED && draw.dot_geo?
                    (rounded_dot::paints(*draw.dot_geo,g,side,px-draw.displacement_x,py-draw.displacement_y)?1.0:0.0):
                  border_math::shade_rounded_with(g,insets,side,px-draw.displacement_x,py-draw.displacement_y);
   if(!(f>0))continue;
   sums[0]+=std::clamp(double(s.color.b)*f,0.0,1.0)*a;sums[1]+=std::clamp(double(s.color.g)*f,0.0,1.0)*a;
   sums[2]+=std::clamp(double(s.color.r)*f,0.0,1.0)*a;sums[3]+=a;continue;
  }
  sums[0]+=s.color.b*a;sums[1]+=s.color.g*a;sums[2]+=s.color.r*a;sums[3]+=a;
 }
}
// T4.2, decimoctavo paso: pixel de interior de banda (dash_band_pixels) de un
// lado doble, groove, ridge, inset u outset. Con esos estilos, shade() de los
// lados 0 y 2 solo mira la fila de la muestra (depth usa y) y el de los lados 1
// y 3 solo la columna (depth usa x); la suma de las 256 muestras parte de 0 y
// sus terminos y su orden solo dependen de esas 16 posiciones. Asi que dos
// pixeles del mismo dibujo y la misma banda con los mismos bordes de fila
// (lados 0 y 2) o de columna (1 y 3), bit a bit, dan la misma suma: se recuerda
// la ultima de cada fila o columna (64 por eje, por la fila o la columna modulo
// 64) y se copia. La cuenta, cuando hace falta, es la de siempre.
struct LayeredBandMemo {
 std::size_t draw{std::size_t(-1)};int band{-1};std::uint64_t lo{},hi{};double sums[4]{};
};
template<class Draw> AETHER_KERNEL_NOINLINE void layered_band_sums(const Draw& draw,std::size_t draw_index,int band,Rect b,int x,int y,LayeredBandMemo* memo,double* sums) noexcept {
 const bool by_row=band%2==0;
 const std::uint64_t lo=std::bit_cast<std::uint64_t>(by_row?b.t:b.l),hi=std::bit_cast<std::uint64_t>(by_row?b.b:b.r);
 LayeredBandMemo& m=memo[(by_row?0:64)+((by_row?y:x)&63)];
#ifdef AETHER_LAYERED_BAND_COUNT
 ++layered_band_pixels;
#endif
 if(!layered_band_memo_off&&m.draw==draw_index&&m.band==band&&m.lo==lo&&m.hi==hi) {
#ifdef AETHER_LAYERED_BAND_COUNT
  ++layered_band_hits;
#endif
  for(int c=0;c<4;++c)sums[c]=m.sums[c];
  return;
 }
 const auto& s=draw.border->sides[band];
 const double a=s.color.a;
 double term[16][3];bool paints[16];
 for(int i=0;i<16;++i) {
  const double px=b.l+(i+.5)*(b.r-b.l)/16,py=b.t+(i+.5)*(b.b-b.t)/16;
  const double f=border_math::shade(*draw.border,band,px-draw.displacement_x,py-draw.displacement_y);
  paints[i]=f>0;
  term[i][0]=std::clamp(double(s.color.b)*f,0.0,1.0)*a;term[i][1]=std::clamp(double(s.color.g)*f,0.0,1.0)*a;
  term[i][2]=std::clamp(double(s.color.r)*f,0.0,1.0)*a;
 }
 for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx){
  const int i=by_row?sy:sx;
  if(!paints[i])continue;
  sums[0]+=term[i][0];sums[1]+=term[i][1];sums[2]+=term[i][2];sums[3]+=a;
 }
 if(!layered_band_memo_off){m.draw=draw_index;m.band=band;m.lo=lo;m.hi=hi;for(int c=0;c<4;++c)m.sums[c]=sums[c];}
}
template<class Draw> AETHER_KERNEL_NOINLINE void corner_sums(const Draw& draw,Rect b,const Corners& outer,const Corners& inner,int box,double* sums) noexcept {
 const int t=box>>box_shade_shift;
 if(t==box_straight){straight_styled_sums(draw,b,sums);return;}
 if(t==box_rounded_styled){rounded_styled_sums(draw,b,outer,inner,box,sums);return;}
 const int side=(box&7)-2;
 const auto& s=draw.border->sides[std::size_t(side)];
 if(t!=box_dotted) {corner_uniform_sums(b,draw.original,outer,draw.inner_original,inner,box,s,box_shade[t],sums);return;}
 if(draw.dot_geo) {
  corner_dot_sums(b,draw.original,outer,draw.inner_original,inner,box,*draw.dot_geo,*draw.border,side,draw.displacement_x,draw.displacement_y,sums);
  return;
 }
 const double a=s.color.a;
 for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx){
  const double px=b.l+(sx+.5)*(b.r-b.l)/16,py=b.t+(sy+.5)*(b.b-b.t)/16;
  if(!(box&box_outer_whole) && !corner_inside(draw.original,outer,px,py))continue;
  if(!(box&box_inner_none) && contains(draw.inner_original,0,px,py) && corner_inside(draw.inner_original,inner,px,py))continue;
  const double f=border_math::shade_rounded(*draw.border,side,px-draw.displacement_x,py-draw.displacement_y);
  if(!(f>0))continue;
  sums[0]+=std::clamp(double(s.color.b)*f,0.0,1.0)*a;sums[1]+=std::clamp(double(s.color.g)*f,0.0,1.0)*a;
  sums[2]+=std::clamp(double(s.color.r)*f,0.0,1.0)*a;sums[3]+=a;
 }
}

AETHER_KERNEL_NOINLINE inline bool dotted_gap(const prep::BorderGroup& g,const rounded_dot::Dots* dots,bool curved,const Corners& inner,
                       double x0,double x1,double y0,double y1) noexcept {
 // Grupos sin lados punteados: nada que mirar (el resto cuesta en cada pixel
 // muestreado de los demas estilos).
 bool dotted=false;
 for(const auto& side:g.sides)dotted=dotted || (side.present && side.style==AETHER_BORDER_STYLE_DOTTED);
 if(!dotted)return false;
 const auto o=g.outer,i=g.inner;
 const double il=i.x,it=i.y,ir=double(i.x)+i.width,ib=double(i.y)+i.height;
 const border_math::Point a[]{ {o.x,o.y},{double(o.x)+o.width,o.y},{double(o.x)+o.width,double(o.y)+o.height},{o.x,double(o.y)+o.height} };
 const border_math::Point b[]{ {i.x,i.y},{double(i.x)+i.width,i.y},{double(i.x)+i.width,double(i.y)+i.height},{i.x,double(i.y)+i.height} };
 bool corner_side[4]{};
 if(curved && x1>il && x0<ir && y1>it && y0<ib) {
  const bool region[4]{x0<il+inner.x[0] && y0<it+inner.y[0],x1>ir-inner.x[1] && y0<it+inner.y[1],
                       x1>ir-inner.x[2] && y1>ib-inner.y[2],x0<il+inner.x[3] && y1>ib-inner.y[3]};
  for(int k=0;k<4;++k)if(region[k])corner_side[k]=corner_side[(k+3)%4]=true;
 }
 const double xs[]{x0,x1},ys[]{y0,y1};
 bool any=false;
 for(int s=0;s<4;++s) {
  const auto& side=g.sides[s];
  if(!side.present)continue;
  bool possible=corner_side[s];
  if(!possible) {
   const std::array<border_math::Point,4> q{a[s],a[(s+1)%4],b[(s+1)%4],b[s]};
   bool outside=false;
   for(unsigned e=0;e<4 && !outside;++e) {
    bool none=true;
    for(double py:ys)for(double px:xs)if(border_math::edge(q[e],q[(e+1)%4],px,py)>=0)none=false;
    outside=none;
   }
   possible=!outside;
  }
  if(!possible)continue;
  if(side.style!=AETHER_BORDER_STYLE_DOTTED)return false;
  if((dots?rounded_dot::block(*dots,g,s,x0,x1,y0,y1):border_math::dot_block(g,s,x0,x1,y0,y1))!=0)return false;
  any=true;
 }
 return any;
}
// T4.4, sexto paso: suma de un pixel de banda punteado a caballo de un solo
// disco (centro cx, cy; rounded_dot::only). Las mismas operaciones y el mismo
// orden de suma que el bucle de muestras; fuera de linea por lo mismo.
AETHER_KERNEL_NOINLINE inline void single_disk_sums(const prep::Color& color,double r2,Rect b,double dx,double dy,double cx,double cy,double* sums) noexcept {
 const double a=color.a;
 const double tb=std::clamp(double(color.b)*1.0,0.0,1.0)*a,tg=std::clamp(double(color.g)*1.0,0.0,1.0)*a,tr=std::clamp(double(color.r)*1.0,0.0,1.0)*a;
 double ex2[16],ey2[16];
 for(int i=0;i<16;++i) {
  const double ex=(b.l+(i+.5)*(b.r-b.l)/16-dx)-cx,ey=(b.t+(i+.5)*(b.b-b.t)/16-dy)-cy;
  ex2[i]=ex*ex;ey2[i]=ey*ey;
 }
 for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx)
  if(ex2[sx]+ey2[sy]<=r2){sums[0]+=tb;sums[1]+=tg;sums[2]+=tr;sums[3]+=a;}
}
// Lo que la primera pasada deja listo para pintar. `draws` es la lista de
// dibujo del backend de software: geometria ya recortada, en pixeles de
// dispositivo y en orden de pintado. El resto son las cuentas del cuadro.
// Mascaras del cuadro por clave (fuente, glifo, banderas, fase x, fase y).
// Tabla plana ordenada en lugar de un arbol: una sola reserva por cuadro en
// vez de un nodo por mascara (T2.3). Se llena con `add`, se ordena con `seal`
// (que detecta claves repetidas) y despues solo se consulta.
template<class Vec> struct FlatMaskLookup {
 using value_type=typename Vec::value_type;
 Vec items;
 explicit FlatMaskLookup(Vec v):items(std::move(v)){}
 template<class K,class V> void add(const K& k,const V& m){items.emplace_back(k,m);}
 // Ordena y devuelve false si dos mascaras comparten clave.
 bool seal() {
  const auto by_key=[](const value_type& a,const value_type& b){return a.first<b.first;};
  std::sort(items.begin(),items.end(),by_key);
  return std::adjacent_find(items.begin(),items.end(),[](const value_type& a,const value_type& b){return a.first==b.first;})==items.end();
 }
 template<class K> const value_type* find(const K& k)const noexcept {
  const auto it=std::lower_bound(items.begin(),items.end(),k,[](const value_type& a,const K& b){return a.first<b;});
  return it!=items.end()&&it->first==k?&*it:nullptr;
 }
 std::size_t size()const noexcept{return items.size();}
};
template<class Storage> struct FramePlan {
 using Mask=typename Storage::Mask;
 using Draw=DrawData<Mask,typename Storage::Gradient>;
 using Key=std::tuple<std::uintptr_t,std::uint32_t,std::uint32_t,unsigned,unsigned>;
 FlatMaskLookup<decltype(std::declval<Storage&>().template vector<std::pair<Key,std::shared_ptr<const Mask>>>())> lookup;
 decltype(std::declval<Storage&>().template vector<Draw>()) draws;
 std::size_t max_layer_depth{};
 std::uint64_t surface_bytes{};
 // T5.3: bytes del bufer de cada profundidad de capa. Con tramos, cada capa
 // ocupa solo su caja (la union de los rectangulos de sus dibujos, dentro del
 // objetivo, guardada en layer_box de su evento de comienzo) y el bufer de una
 // profundidad es el de su caja mayor; el oraculo usa el objetivo entero.
 std::vector<std::uint64_t> layer_bytes;
 std::uint64_t mask_bytes{},glyph_uses{},mask_pixels{},image_bytes{},image_uses{};
 std::uint64_t corner_pixels{},inner_corner_pixels{},clip_corner_pixels{};
 // T4.7: los recortes redondeados que contienen a otro; CurvedClip::outer
 // apunta aqui. std::deque no mueve sus elementos al crecer ni al moverse el
 // plan (la cache y el plan anterior de T2.5 lo mueven, no lo copian).
 std::deque<CurvedClip> curves;
 // T4.2, octavo paso: geometria del discontinuo de cada grupo redondeado con
 // lados discontinuos; DrawData::dash apunta aqui (misma razon que curves).
 std::deque<rounded_dash::Geometry> dashes;
 // T4.4, cuarto paso: centros de los puntos de cada grupo redondeado con lados
 // punteados; DrawData::dot_geo apunta aqui.
 std::deque<rounded_dot::Dots> dots;
 // T4.9: filtros de fondo; DrawData::backdrop apunta aqui.
 std::deque<backdrop::Planned> backdrops;
 FrameCost cost{};
 explicit FramePlan(Storage& storage):lookup(storage.template vector<std::pair<Key,std::shared_ptr<const Mask>>>()),draws(storage.template vector<Draw>()){}
};
// En los eventos preparados el indice del comando es su posicion; el lector
// del cuadro resuelto trae el suyo (resolved_plan::sync_index).
template<class Event> inline void sync_index(const Event&,std::size_t&) noexcept {}
// Primera pasada (T1.2): admision, geometria y presupuesto. Recorre una
// secuencia de eventos (los del PreparedFrame o los que el lector rehace desde
// el cuadro resuelto), rechaza lo que este rasterizador no pinta, cobra el
// trabajo y deja en `plan` la lista de dibujo. No toca la superficie.
// Devuelve Status::ok, o el fallo con el indice del comando y el trabajo
// cobrado hasta ese punto. Puede lanzar: quien llama traduce la excepcion.
template<class ClipPolicy,class Storage,class Events> Result plan_events(Storage& storage,const Events& events,
 const std::span<const std::shared_ptr<const typename Storage::Mask>>* masks,prep::Cancellation* cancel,
 const Viewport& v,const bool spans,FramePlan<Storage>& plan,std::size_t& index,std::uint64_t& work,
 const resolved::BackendCapabilities& caps) {
 using Mask=typename Storage::Mask;using Font=typename Storage::Font;using Text=typename Storage::Text;using Gradient=typename Storage::Gradient;
 using Draw=DrawData<Mask,Gradient>;
 using Key=typename FramePlan<Storage>::Key;
 auto& lookup=plan.lookup;auto& draws=plan.draws;auto& max_layer_depth=plan.max_layer_depth;
 auto& mask_bytes=plan.mask_bytes;auto& glyph_uses=plan.glyph_uses;auto& mask_pixels=plan.mask_pixels;
 auto& image_bytes=plan.image_bytes;auto& image_uses=plan.image_uses;
 auto& corner_pixels=plan.corner_pixels;auto& inner_corner_pixels=plan.inner_corner_pixels;auto& clip_corner_pixels=plan.clip_corner_pixels;
 std::uint64_t metadata_bytes=0;
 // Rechazo por capacidad: mismo estado, indice y trabajo que antes, mas el motivo.
 const auto refuse=[&index,&work](Refusal why){Result r{Status::unsupported,FrameStatus::ok,index,work};r.refused=why;return r;};
 // El cuerpo conserva la sangria que tenia dentro de render_impl.
  const auto key=[](const Font* f,std::uint32_t id,std::uint32_t flags,unsigned x,unsigned y){return Key{reinterpret_cast<std::uintptr_t>(f),id,flags,x,y};};
  // Fuentes ya cobradas, en un vector ordenado: el conjunto en arbol reservaba
  // un nodo por fuente en cada cuadro (T2.3). Cada fuente nueva se cobra en el
  // presupuesto de metadatos, asi que el vector se queda pequeno.
  // La clave es el archivo de la fuente, no la instancia: cada tamano de
  // letra es una instancia distinta que comparte los mismos bytes, y cobrarlos
  // por tamano limitaba un cuadro a unos 88 tamanos con DejaVu (T1.6).
  auto fonts=storage.template vector<const void*>();
  const void* last_font=nullptr;
  const auto first_use=[&fonts,&last_font](const void* f) {
   if(f==last_font)return false;
   last_font=f;
   const auto at=std::lower_bound(fonts.begin(),fonts.end(),f,std::less<const void*>{});
   if(at!=fonts.end()&&*at==f)return false;
   fonts.insert(at,f);return true;
  };
  if(masks) {
   if(masks->size()>text::max_frame_glyphs) return {Status::limit_exceeded};
   lookup.items.reserve(masks->size());
   // Una clave repetida se detecta al ordenar. Si el bucle sale antes, se
   // mira si ya habia una repetida entre las anteriores, porque el arbol de
   // antes la rechazaba en cuanto aparecia: el estado devuelto no cambia.
   const auto stop=[&](Status s){return Result{lookup.seal()?s:Status::invalid_mask};};
   for(const auto& m:*masks) {
    if(cancelled(cancel))return stop(Status::cancelled);
    if(!m||!storage.valid_mask(*m)) return {Status::invalid_mask};
    if(m->bytes.size()>text::max_mask_bytes-mask_bytes) return stop(Status::limit_exceeded);
    mask_bytes+=m->bytes.size();
    // Conservative metadata reservation covers map nodes and shared ownership.
    metadata_bytes+=storage.mask_metadata();
    if(first_use(m->font->source.get()))metadata_bytes+=storage.font_bytes(*m->font);
    if(metadata_bytes>text::max_mask_bytes-mask_bytes) return stop(Status::limit_exceeded);
    lookup.add(key(m->font.get(),m->glyph_id,m->flags,m->phase_x,m->phase_y),m);
   }
   if(!lookup.seal()) return {Status::invalid_mask};
  }
  auto clips=storage.template vector<ClipState>();
  // Local ABI matrices retain fractions lost by the prepared float product.
  // Keep this state independent of clips and opacity; clips are device-space.
  auto transforms=storage.template vector<std::pair<double,double>>();
  double transform_x=0,transform_y=0;
  CurvedClip curve;
  std::size_t layer_depth=0;
  // T4.2, undecimo paso: sombras con radios ya planeadas en coordenadas locales.
  // Una sombra con la misma geometria local bit a bit pinta con las tablas de
  // la primera (que se quedan vivas hasta la ultima) y cobra solo lo que repite.
  struct ShadowMemo {std::array<double,31> key{};rounded_shadow::Work cost{};std::size_t first{},last{};int slot{-1};bool off{};};
  std::vector<ShadowMemo> shadow_memo;std::uint64_t shared_doubles=0;int shared_slots=0;
  const auto surface_bytes=std::uint64_t(v.width)*std::uint64_t(v.height)*4;plan.surface_bytes=surface_bytes;
  // Presupuesto combinado (m3): imágenes + máscaras + metadatos + superficie
  // ≤ 64 MiB. El pre-paso suma los bytes de imagen deduplicados por identidad
  // del shared_ptr; sin imágenes el comportamiento es exactamente el actual.
  {
   std::set<const prep::DecodedImage*> seen;
   for(const auto& event:events) {
    if(const auto* img=image_command(event.command)) {
     ++image_uses;
     if(img->image && seen.insert(img->image.get()).second) image_bytes+=img->image->pixels.size();
    }
   }
  }
  if((masks || image_bytes>0) && image_bytes+mask_bytes+metadata_bytes+surface_bytes>text::max_mask_bytes)return {Status::limit_exceeded};
  // Ruta general: la lista de dibujo tiene como mucho un elemento por evento
  // casi siempre; reservarla de una vez evita unas diez ampliaciones por cuadro
  // (T2.3). La ruta HTML directa cuenta su memoria con su propio asignador y
  // no se toca.
  if constexpr(requires{typename Storage::general_text;events.size();})draws.reserve(events.size());
  Rect current{0,0,double(v.width),double(v.height)};
  filters::GroupStart group_start;std::uint64_t backdrop_area=0; // T4.9
  for(const auto& event:events) {
   sync_index(event,index);
   if(cancelled(cancel)) return {Status::cancelled,FrameStatus::ok,index,work};
   const auto& command=event.command;
   if(std::holds_alternative<prep::BeginOpacity>(command)) group_start.begin();
   else if(const auto* s=std::get_if<prep::BoxShadow>(&command)) group_start.shadow(s->rect.x,s->rect.y,s->rect.width,s->rect.height);
   else if(!scope_command(command) && !backdrop_command(command)) group_start.other();
   if(const auto* push=std::get_if<prep::PushTransform>(&command)) {
    const auto& m=push->matrix;
    if(!translation(m)) return refuse(Refusal::transform);
    if(!bounded_offset(m.dx) || !bounded_offset(m.dy) ||
       !bounded_offset(transform_x+double(m.dx)) || !bounded_offset(transform_y+double(m.dy)))
     return refuse(Refusal::coordinates);
    transforms.emplace_back(transform_x,transform_y);
    transform_x+=double(m.dx);transform_y+=double(m.dy);
   } else if(std::holds_alternative<prep::PopTransform>(command)) {
    // PreparedFrame owns scope validation; local restore avoids float drift.
    transform_x=transforms.back().first;transform_y=transforms.back().second;transforms.pop_back();
   }
   const double displacement_x=transform_x+event.scroll_x,displacement_y=transform_y+event.scroll_y;
   if(!bounded_offset(displacement_x)||!bounded_offset(displacement_y))
    return refuse(Refusal::coordinates);
   const bool displaced=!transforms.empty()||event.scroll_depth>0||displacement_x!=0||displacement_y!=0;
   const auto translated=[&](prep::Rect r){auto v=rect(r);return Rect{v.l+displacement_x,v.t+displacement_y,v.r+displacement_x,v.b+displacement_y};};
   const auto bounded=[](Rect r){return std::isfinite(r.l)&&std::isfinite(r.t)&&std::isfinite(r.r)&&std::isfinite(r.b)&&std::abs(r.l)<=65536&&std::abs(r.t)<=65536&&std::abs(r.r)<=65536&&std::abs(r.b)<=65536;};
   const bool translated_ok=std::visit([&](const auto& c){using T=std::decay_t<decltype(c)>;
    if constexpr(std::is_same_v<T,prep::Fill>||std::is_same_v<T,prep::Stroke>||std::is_same_v<T,prep::BoxShadow>||std::is_same_v<T,prep::PushClip>||std::is_same_v<T,prep::BackdropFilter>)return bounded(translated(c.rect));
    else if constexpr(std::is_same_v<T,prep::Image>)return bounded(translated(c.destination));
    else if constexpr(std::is_same_v<T,Gradient>)return bounded(translated(c.rect))&&bounded(translated(c.gradient_rect));
    else if constexpr(std::is_same_v<T,prep::BorderGroup>)return bounded(translated(c.outer))&&bounded(translated(c.inner));
    else return true;
   },command);
   if(displaced && !translated_ok)return refuse(Refusal::coordinates);
   if(const auto* begin=std::get_if<prep::BeginOpacity>(&command)) {
    ++layer_depth;max_layer_depth=std::max(layer_depth,max_layer_depth);
    // Con tramos, la memoria de las capas se comprueba al final, con sus cajas.
    if(layer_depth>8 || (!spans&&surface_bytes*(layer_depth+(masks?1:0))+mask_bytes+metadata_bytes>64u*1024u*1024u) || !charge(work,plan.cost,CostKind::layer_pixels,surface_bytes/4))
     return {Status::limit_exceeded,FrameStatus::ok,index,work};
    Draw d{};d.index=index;d.layer_event=1;d.layer_opacity=begin->opacity;draws.push_back(d);
   } else if(std::holds_alternative<prep::EndOpacity>(command)) {
    --layer_depth;Draw d{};d.index=index;d.layer_event=-1;draws.push_back(d);
   } else if(const auto* fill=std::get_if<Gradient>(&command)) {
    const bool even=uniform(fill->radii);
    const double radius=even?fill->radii.top_left_x:0;
    if(!even) {
     // T4.2, tercer paso: degradado con radios por esquina o elipticos.
     if(!caps.non_uniform_gradients || !caps.rounded_shapes || !radii_fit(corners_of(fill->radii),fill->rect.width,fill->rect.height))
      return refuse(Refusal::radii);
    } else if(radius>0 &&
       (!caps.rounded_shapes || fill->rect.width<=0 || fill->rect.height<=0 || 2*radius>std::min(fill->rect.width,fill->rect.height)))
     return refuse(Refusal::radii);
    const auto original=translated(fill->rect),r=intersect(current,original);
    CurvedClip shape{original,radius};
    if(!even){shape.elliptic=true;shape.corners=corners_of(fill->radii);}
    // Ciclo 03 (§2.2, §2.6): interior 1 muestra, borde 256. El cargo usa
    // el mismo predicado que el bucle raster y se calcula antes de la
    // asignación del candidato, como hoy: interior×1 + borde×2048.
    const auto gradient_rect=translated(fill->gradient_rect);
    std::uint64_t interior=0,border=0;
    {
     const int x0=int(std::floor(r.l)),x1=int(std::ceil(r.r));
     const int y0=int(std::floor(r.t)),y1=int(std::ceil(r.b));
     if(!spans) {
      for(int y=y0;y<y1;++y) for(int x=x0;x<x1;++x)
       if(gradient_pixel_interior(r,shape,curve,*fill,gradient_rect,x,y))++interior;
       else ++border;
     } else {
      // Mismo recuento que el oraculo, por tramos: interior = tramo (1)(2) menos
      // los intervalos donde una parada cae dentro del pixel.
      const GradientAxis<Gradient> axis(*fill,gradient_rect);
      const std::uint64_t columns=x1>x0?std::uint64_t(x1-x0):0;
      for(int y=y0;y<y1;++y) {
       std::uint64_t row=0;
       const Span s=gradient_span(r,shape,curve,y,{x0,x1});
       if(some(s)) {
        Span blocked[16];const int n=gradient_blocked(axis,y,s,blocked,16);
        if(n<0){for(int x=s.a;x<s.b;++x)if(axis.stop_free(x,y))++row;}
        else {row=std::uint64_t(s.b-s.a);for(int i=0;i<n;++i)row-=std::uint64_t(blocked[i].b-blocked[i].a);}
       }
       // T4.2, duodecimo paso: fuera del tramo central, los pixeles de las cajas
       // de esquina enteros dentro de la curva tambien son interiores.
       if(!gradient_no_whole && (rounded(shape)||rounded(curve))) {
        const int a=some(s)?s.a:x1,b=some(s)?s.b:x1;
        for(int x=x0;x<a;++x)if(gradient_pixel_interior(r,shape,curve,*fill,gradient_rect,x,y))++row;
        for(int x=b;x<x1;++x)if(gradient_pixel_interior(r,shape,curve,*fill,gradient_rect,x,y))++row;
       }
       interior+=row;border+=columns-row;
      }
     }
    }
    if(!charge(work,plan.cost,CostKind::gradient_pixels,interior)||!charge(work,plan.cost,CostKind::gradient_edge_pixels,border))return {Status::limit_exceeded,FrameStatus::ok,index,work};
    if(!empty(r)) {
     Draw d{};d.rect=r;d.index=index;d.original=original;d.radius=radius;d.clip=curve;
     if(!even){d.corners=fill->radii;d.elliptic=true;}
     d.gradient=fill;d.gradient_rect=gradient_rect;draws.push_back(d);
    }
   } else if(const auto* fill=std::get_if<prep::Fill>(&command); fill && !uniform(fill->radii)) {
    // T4.2: relleno de color con radios por esquina o elipticos.
    if(!caps.non_uniform_fills || !caps.rounded_shapes) return refuse(Refusal::radii);
    // Bajo otro recorte curvo la cobertura combinada sale de joint_area.
    const auto& q=fill->radii;const Corners c=corners_of(q);
    if(!radii_fit(c,fill->rect.width,fill->rect.height)) return refuse(Refusal::radii);
    const auto original=translated(fill->rect);
    const auto r=intersect(current,original);
    if(!empty(r)) {
     const auto count=pixel_count(r);
     const auto corner_count=corners_bound(original,r,c);
     if(!charge(work,plan.cost,CostKind::rounded_fill_pixels,count) || !charge(work,plan.cost,CostKind::corner_samples,corner_count))
      return {Status::limit_exceeded,FrameStatus::ok,index,work};
     corner_pixels+=corner_count;
     Draw d{};d.rect=r;d.color=fill->color;d.index=index;d.original=original;d.clip=curve;d.corners=q;d.elliptic=true;
     draws.push_back(d);
    }
   } else if(const auto* fill=std::get_if<prep::Fill>(&command)) {
    const double radius=fill->radii.top_left_x;
    if(!uniform(fill->radii) || (radius>0 &&
       (!caps.rounded_shapes || fill->rect.width<=0 || fill->rect.height<=0 || 2*radius>std::min(fill->rect.width,fill->rect.height))))
     return refuse(Refusal::radii);
    auto r=intersect(current,translated(fill->rect));
    if(!empty(r)) {
     // All endpoints are bounded by viewport before integer conversion.
     const auto count=pixel_count(r);
     if(radius>0) {
      const auto corners=corner_bound(translated(fill->rect),r,radius);
      if(!charge(work,plan.cost,CostKind::rounded_fill_pixels,count) || !charge(work,plan.cost,CostKind::corner_samples,corners))
       return {Status::limit_exceeded,FrameStatus::ok,index,work};
      // Bounded by total charged work, so this addition cannot overflow.
      corner_pixels+=corners;
     } else if(!charge(work,plan.cost,CostKind::fill_pixels,count)) return {Status::limit_exceeded,FrameStatus::ok,index,work};
     draws.push_back({r,{},fill->color,index,translated(fill->rect),radius,{},0,curve});
    }
   } else if(const auto* stroke=std::get_if<prep::Stroke>(&command); stroke && !uniform(stroke->radii)) {
    // T4.2, cuarto paso: trazo con radios por esquina o elipticos. Como con un
    // radio uniforme, la esquina exterior es la de la linea central mas medio
    // grosor y la interior la de la linea central menos medio grosor (nunca
    // negativa); una esquina con un radio 0 es recta en los dos lados.
    const Corners c=corners_of(stroke->radii);
    if(!caps.non_uniform_strokes || !caps.rounded_shapes || !radii_fit(c,stroke->rect.width,stroke->rect.height))
     return refuse(Refusal::radii);
    if(stroke->stroke_width>0) {
     if(stroke->rect.width==0 || stroke->rect.height==0)
      return refuse(Refusal::degenerate_stroke);
     const auto center=translated(stroke->rect);
     const double half=double(stroke->stroke_width)/2;
     const Rect original{center.l-half,center.t-half,center.r+half,center.b+half};
     const Rect inner_original{center.l+half,center.t+half,center.r-half,center.b-half};
     if(displaced && (!bounded(original)||!bounded(inner_original)))
      return refuse(Refusal::coordinates);
     Corners out{},in{};
     for(int k=0;k<4;++k) if(c.x[k]>0 && c.y[k]>0) {
      out.x[k]=c.x[k]+half;out.y[k]=c.y[k]+half;
      in.x[k]=std::max(c.x[k]-half,0.0);in.y[k]=std::max(c.y[k]-half,0.0);
     }
     const bool hole=!empty(inner_original);
     // Las esquinas interiores tienen que caber en el hueco; si no, la figura
     // no es la de CSS y se rechaza en lugar de aproximarla.
     if(hole && !radii_fit(in,inner_original.r-inner_original.l,inner_original.b-inner_original.t))
      return refuse(Refusal::radii);
     const auto to_radii=[](const Corners& k){return prep::Radii{float(k.x[0]),float(k.y[0]),float(k.x[1]),float(k.y[1]),float(k.x[2]),float(k.y[2]),float(k.x[3]),float(k.y[3])};};
     auto outer=intersect(current,original);
     auto inner=intersect(current,inner_original);
     if(!empty(outer)) {
      const auto count=pixel_count(outer);
      const auto outer_corners=corners_bound(original,outer,out);
      const auto inner_corners=hole && !empty(inner)?corners_bound(inner_original,inner,in):0;
      if(!charge(work,plan.cost,CostKind::rounded_stroke_pixels,count) || !charge(work,plan.cost,CostKind::corner_samples,outer_corners) ||
         !charge(work,plan.cost,CostKind::corner_samples,inner_corners))
       return {Status::limit_exceeded,FrameStatus::ok,index,work};
      corner_pixels+=outer_corners;
      inner_corner_pixels+=inner_corners;
      Draw d{outer,inner,stroke->color,index,original,0,inner_original,0,curve};
      d.elliptic=true;d.corners=to_radii(out);
      d.inner_elliptic=true;d.inner_corners=to_radii(in);
      draws.push_back(d);
     }
    }
   } else if(const auto* stroke=std::get_if<prep::Stroke>(&command)) {
    const double radius=stroke->radii.top_left_x;
    if(!uniform(stroke->radii) || (radius>0 &&
       (!caps.rounded_shapes || stroke->rect.width<=0 || stroke->rect.height<=0 ||
        2*radius>std::min(stroke->rect.width,stroke->rect.height))))
     return refuse(Refusal::radii);
    if(stroke->stroke_width>0) {
     // A degenerate centerline may represent a visible thick CSS border.
     // Its original border-box cannot be reconstructed: reject, never omit.
     if(stroke->rect.width==0 || stroke->rect.height==0)
      return refuse(Refusal::degenerate_stroke);
     const auto center=translated(stroke->rect);
     const double half=double(stroke->stroke_width)/2;
     const Rect original{center.l-half,center.t-half,center.r+half,center.b+half};
     const Rect inner_original{center.l+half,center.t+half,center.r-half,center.b-half};
     if(displaced && (!bounded(original)||!bounded(inner_original)))
      return refuse(Refusal::coordinates);
     auto outer=intersect(current,original);
     auto inner=intersect(current,inner_original);
     if(!empty(outer)) {
      const auto count=pixel_count(outer);
      if(radius>0) {
       const double outer_radius=radius+half,inner_radius=std::max(radius-half,0.0);
       const auto outer_corners=corner_bound(original,outer,outer_radius);
       const auto inner_corners=inner_radius>0 && !empty(inner)?
        corner_bound(inner_original,inner,inner_radius):0;
       if(!charge(work,plan.cost,CostKind::rounded_stroke_pixels,count) || !charge(work,plan.cost,CostKind::corner_samples,outer_corners) ||
          !charge(work,plan.cost,CostKind::corner_samples,inner_corners))
        return {Status::limit_exceeded,FrameStatus::ok,index,work};
       corner_pixels+=outer_corners;
       inner_corner_pixels+=inner_corners;
       draws.push_back({outer,inner,stroke->color,index,original,outer_radius,inner_original,inner_radius,curve});
      } else {
       if(!charge(work,plan.cost,CostKind::stroke_pixels,count))
        return {Status::limit_exceeded,FrameStatus::ok,index,work};
       draws.push_back({outer,inner,stroke->color,index,original,0,inner_original,0,curve});
      }
     }
    }
   } else if(const auto* group=std::get_if<prep::BorderGroup>(&command)) {
    const auto o=translated(group->outer),in=translated(group->inner);
    const auto range=[](Rect r){return std::abs(r.l)<=65536 && std::abs(r.r)<=65536 && std::abs(r.t)<=65536 && std::abs(r.b)<=65536;};
    if(rounded(curve) && !caps.borders_in_rounded_clip) return refuse(Refusal::nested_rounded_clip);
    const bool curved=!uniform(group->outer_radii) || group->outer_radii.top_left_x!=0 ||
       !uniform(group->inner_radii) || group->inner_radii.top_left_x!=0;
    if(curved) {
     // Lados solidos y, con la capacidad, discontinuos repartidos por longitud
     // de arco sobre el contorno redondeado (rounded_dash.h).
     if(!caps.rounded_borders || !caps.rounded_shapes)return refuse(Refusal::border_radii);
     for(const auto& side:group->sides)if(side.present && side.style!=AETHER_BORDER_STYLE_SOLID &&
        !(side.style==AETHER_BORDER_STYLE_DASHED && caps.rounded_dashed_borders) &&
        !(border_math::layered(side.style) && caps.rounded_layered_borders) &&
        !(side.style==AETHER_BORDER_STYLE_DOTTED && caps.rounded_dotted_borders))return refuse(Refusal::border_radii);
     if(!radii_fit(corners_of(group->outer_radii),o.r-o.l,o.b-o.t))return refuse(Refusal::border_radii);
     if(!empty(in) && !radii_fit(corners_of(group->inner_radii),in.r-in.l,in.b-in.t))return refuse(Refusal::border_radii);
    }
    if(empty(o) || empty(in) || !range(o) || !range(in) ||
       in.l<o.l || in.r>o.r || in.t<o.t || in.b>o.b)
     return refuse(Refusal::coordinates);
    for(int side=0;side<4;++side) if(group->sides[side].present) {
     const auto style=group->sides[side].style;
     const double t=border_math::thickness(*group,side),length=side%2==0?group->outer.width:group->outer.height;
     if(!caps.admits_border_style(std::uint32_t(style)))
      return refuse(Refusal::border_style);
     if(style==AETHER_BORDER_STYLE_DASHED && t>0 &&
        (t<caps.dashed_min_thickness || t>caps.dashed_max_thickness || length/(6*t)>caps.dashed_max_segments))return refuse(Refusal::dashed_border);
    }
    const auto r=intersect(current,o);
    if(!empty(r)) {
     bool dashed=false;
     for(const auto& side:group->sides)if(side.present && side.style==AETHER_BORDER_STYLE_DASHED)dashed=true;
     // Con radios, un lado discontinuo mide su posicion en arco (rounded_dash.h).
     // Solo en grupos con radios y lados discontinuos: con los cortes, Geometry
     // tiene vectores y construirla en cada grupo de borde se notaba.
     std::optional<rounded_dash::Geometry> geo;
     if(curved && dashed) {
      geo=rounded_dash::make(*group);
      for(int s=0;s<4;++s) {
       const auto& side=group->sides[std::size_t(s)];
       const double w=border_math::thickness(*group,s);
       if(side.present && side.style==AETHER_BORDER_STYLE_DASHED && w>0 && geo->sides[std::size_t(s)].length/(6*w)>caps.dashed_max_segments)
        return refuse(Refusal::dashed_border);
      }
     }
     // T4.4, cuarto paso: con radios, los centros de los puntos de cada lado
     // punteado que toca una esquina redondeada (rounded_dot.h).
     bool dotted=false;
     for(const auto& side:group->sides)if(side.present && side.style==AETHER_BORDER_STYLE_DOTTED)dotted=true;
     rounded_dot::Dots dot_geo;
     if(curved && dotted) {
      switch(rounded_dot::make(*group,caps.dashed_max_segments,dot_geo)) {
       case rounded_dot::Build::radii: return refuse(Refusal::border_radii);
       case rounded_dot::Build::too_many: return refuse(Refusal::dashed_border);
       case rounded_dot::Build::ok: break;
      }
      for(int s=0;s<4;++s)if(dot_geo.sides[std::size_t(s)].rounded && 2*dot_geo.sides[std::size_t(s)].radius<caps.dashed_min_thickness)
       return refuse(Refusal::dashed_border);
     }
     const auto n=pixel_count(r),quick=quick_border_pixels(*group,o,in,r,curved,curve);
     const auto band=dash_band_pixels(*group,o,in,r,curved,curve,curved && dashed?&*geo:nullptr,curved && dotted?&dot_geo:nullptr,displacement_x,displacement_y);
     if(!charge(work,plan.cost,CostKind::border_pixels,n) || !charge(work,plan.cost,CostKind::border_edge_pixels,n-quick-band) ||
        !charge(work,plan.cost,CostKind::dash_band_pixels,band))return {Status::limit_exceeded,FrameStatus::ok,index,work};
     Draw d{r,intersect(current,in),{},index};d.original=o;d.inner_original=in;d.border=group;d.displacement_x=displacement_x;d.displacement_y=displacement_y;d.clip=curve;d.dotted=dotted;
     if(curved) {
      const auto outer_corners=corners_bound(o,r,corners_of(group->outer_radii));
      const auto inner_corners=empty(d.inner)?0:corners_bound(in,d.inner,corners_of(group->inner_radii));
      if(!charge(work,plan.cost,CostKind::corner_samples,outer_corners) || !charge(work,plan.cost,CostKind::corner_samples,inner_corners))
       return {Status::limit_exceeded,FrameStatus::ok,index,work};
      corner_pixels+=outer_corners;inner_corner_pixels+=inner_corners;
      d.elliptic=true;d.corners=group->outer_radii;d.inner_elliptic=true;d.inner_corners=group->inner_radii;
      if(dashed) {
       // Las muestras de las esquinas redondeadas de un lado discontinuo miden
       // su posicion en arco: se cobran los pixeles que pueden tener alguna
       // (rounded_dash::ArcCharge), una vez por esquina.
       // T4.2, decimotercer paso: cada pixel de esquina se cobra como busqueda
       // de corte (dash_cut_pixels) y, ademas, como evaluacion de arco los que
       // pueden mandar alguna muestra a la regla exacta (ArcCharge::exact).
       if(!charge_rounded_dash(*group,o,in,r,*geo,displacement_x,displacement_y,work,plan.cost))
        return {Status::limit_exceeded,FrameStatus::ok,index,work};
       plan.dashes.push_back(std::move(*geo));d.dash=&plan.dashes.back();
      }
      if(dotted) {
       if(!charge(work,plan.cost,CostKind::dot_centers,dot_geo.evaluations))return {Status::limit_exceeded,FrameStatus::ok,index,work};
       plan.dots.push_back(std::move(dot_geo));d.dot_geo=&plan.dots.back();
      }
     }
     // T4.2, decimoquinto paso: un borde recto con algun lado punteado o por
     // capas lleva a corner_sums (y de ahi a straight_styled_sums) los pixeles
     // del bucle de muestras, con box_straight como tono de su caja. Decidido
     // aqui y por la llamada que ya existia, para no cambiar como se compila
     // render_frame.
     if(!d.elliptic && !straight_styled_off)
      for(const auto& side:group->sides)if(side.present && (side.style==AETHER_BORDER_STYLE_DOTTED || border_math::layered(side.style)))d.plain_box=box_straight<<box_shade_shift;
     draws.push_back(d);
    }
   } else if(const auto* shadow=std::get_if<prep::BoxShadow>(&command)) {
    const auto& s=shadow->shadow;
    const auto box=translated(shadow->rect);
    const auto in_range=[](Rect r){return std::abs(r.l)<=65536 && std::abs(r.r)<=65536 && std::abs(r.t)<=65536 && std::abs(r.b)<=65536;};
    // T4.2: con radios, la figura de la sombra sigue la regla de CSS para la
    // extension y el hueco es la caja redondeada (rounded_shadow.h).
    const Corners box_corners=corners_of(shadow->radii);
    bool round_box=false;
    for(int k=0;k<4;++k)if(box_corners.x[k]!=0||box_corners.y[k]!=0)round_box=true;
    if(s.inset || (round_box && !caps.rounded_shadows)) return refuse(Refusal::shadow_shape);
    if(round_box && !radii_fit(box_corners,shadow->rect.width,shadow->rect.height)) return refuse(Refusal::shadow_shape);
    // T4.7: una sombra bajo un recorte redondeado se pinta; fuera del tramo
    // central, por celdas de 1/16 de pixel.
    if(rounded(curve) && !caps.shadows_in_rounded_clip) return refuse(Refusal::nested_rounded_clip);
    const double extent=caps.shadow_max_extent;
    if(shadow->rect.width>extent || shadow->rect.height>extent ||
       std::abs(s.offset_x)>extent || std::abs(s.offset_y)>extent || std::abs(s.spread_radius)>extent)
     return refuse(Refusal::shadow_extent);
    if(!in_range(box)) return refuse(Refusal::coordinates);
    if(s.blur_radius>caps.shadow_max_blur || (s.blur_radius>0 && s.blur_radius<caps.shadow_min_blur))
     return refuse(Refusal::shadow_blur);
    const double spread=s.spread_radius,sigma=double(s.blur_radius)/2;
    const Rect source{box.l-spread+s.offset_x,box.t-spread+s.offset_y,box.r+spread+s.offset_x,box.b+spread+s.offset_y};
    const Rect support{source.l-4*sigma,source.t-4*sigma,source.r+4*sigma,source.b+4*sigma};
    if(!in_range(source) || !in_range(support)) return refuse(Refusal::coordinates);
    if(!empty(source)) {
     const auto r=intersect(current,support);
     if(!empty(r)) {
      const auto columns=std::uint64_t(std::ceil(r.r)-std::floor(r.l));
      const auto rows=std::uint64_t(std::ceil(r.b)-std::floor(r.t));
      if(!charge(work,plan.cost,CostKind::shadow_lines,columns+rows) || !charge(work,plan.cost,CostKind::shadow_pixels,pixel_count(r)))
       return {Status::limit_exceeded,FrameStatus::ok,index,work};
      Draw d{r,{},s.color,index};d.shadow=true;d.source=source;d.excluded=box;d.sigma=sigma;
      if(rounded(curve))d.clip=curve;
      if(round_box) {
       rounded_shadow::Radii hole{};
       for(int k=0;k<4;++k)if(box_corners.x[k]>0&&box_corners.y[k]>0){hole.x[k]=box_corners.x[k];hole.y[k]=box_corners.y[k];}
       const auto figure=rounded_shadow::spread_radii(hole,spread,source.r-source.l,source.b-source.t);
       // Lo que cuesta: el plan cuenta exactamente lo que el pintado evalua.
       rounded_shadow::Tables<std::vector<double>,std::vector<int>> tables({},{},{},{},{},{});
       if(!rounded_shadow::shape_fits(figure,sigma))return refuse(Refusal::shadow_extent);
       const int tx0=int(std::floor(r.l)),tx1=int(std::ceil(r.r)),ty0=int(std::floor(r.t)),ty1=int(std::ceil(r.b));
       rounded_shadow::Work cost{};
       d.round_shadow=rounded_shadow::any_radius(hole)||rounded_shadow::any_radius(figure);
       d.shadow_radii=figure;d.hole_radii=hole;
       // T4.2, undecimo paso: si ningun pixel del dibujo suma celdas del recorte
       // (todas sus filas son centrales, o el calculo con el recorte no cuenta
       // ninguno), el recorte no cambia ninguna cobertura y la sombra se calcula
       // en coordenadas locales, con origen en su primer pixel. Asi la cobertura
       // depende solo de la geometria local: dos dibujos con la misma, bit a bit,
       // dan los mismos numeros, y el segundo usa las tablas del primero.
       bool local=d.round_shadow;
       if(local&&rounded(curve))
        for(int y=ty0;y<ty1&&local;++y){const Span c=shadow_clip_central(curve,y,tx0,tx1);local=c.a==tx0&&c.b==tx1;}
       if(!local){
        if(rounded(curve)){
         const ShadowClip clip{&d.clip};
         tables.shape({source.l,source.t,source.r,source.b},figure,{box.l,box.t,box.r,box.b},hole,sigma,{r.l,r.t,r.r,r.b},tx0,tx1,ty0,ty1,clip);
         cost=tables.work(clip);
         local=d.round_shadow&&cost.clipped==0;
        } else {
         tables.shape({source.l,source.t,source.r,source.b},figure,{box.l,box.t,box.r,box.b},hole,sigma,{r.l,r.t,r.r,r.b},tx0,tx1,ty0,ty1);
         cost=tables.work();
        }
       }
       bool reused=false;
       if(local){
        const double ox=double(tx0),oy=double(ty0);
        const rounded_shadow::Box ls{source.l-ox,source.t-oy,source.r-ox,source.b-oy},lb{box.l-ox,box.t-oy,box.r-ox,box.b-oy},lr{r.l-ox,r.t-oy,r.r-ox,r.b-oy};
        std::array<double,31> key{ls.l,ls.t,ls.r,ls.b,lb.l,lb.t,lb.r,lb.b,lr.l,lr.t,lr.r,lr.b,sigma,double(tx1-tx0),double(ty1-ty0)};
        for(int k=0;k<4;++k){key[15+k]=figure.x[k];key[19+k]=figure.y[k];key[23+k]=hole.x[k];key[27+k]=hole.y[k];}
        d.shadow_local=true;d.shadow_ox=tx0;d.shadow_oy=ty0;
        ShadowMemo* hit=nullptr;
        for(auto& m:shadow_memo)if(std::memcmp(m.key.data(),key.data(),sizeof key)==0){hit=&m;break;}
#ifdef RS_COUNT
        if(rounded_shadow::rs_no_reuse)hit=nullptr;
#endif
        if(hit&&!hit->off&&hit->slot<0){
         // Primera repeticion: la primera sombra deja sus tablas vivas si caben.
         const std::uint64_t need=std::uint64_t(hit->cost.doubles)+2*hit->cost.sampled;
         if(shared_slots<max_shadow_slots&&shared_doubles+need<=rounded_shadow::max_doubles){
          hit->slot=shared_slots++;shared_doubles+=need;draws[hit->first].shadow_slot=hit->slot;
         } else hit->off=true;
        }
        if(hit&&hit->slot>=0){
         // Las tablas ya estan llenas y cada pixel de arco ya pintado es una
         // busqueda: se repiten los terminos de cada pixel de zona (pixel_terms)
         // y, sin desenfoque, las muestras.
         cost=hit->cost;cost.entries=0;cost.terms=hit->cost.pixel_terms+hit->cost.sampled;cost.sampled=0;
         d.shadow_slot=hit->slot;d.shadow_last=true;draws[hit->last].shadow_last=false;hit->last=draws.size();
         reused=true;
        } else {
         tables.shape(ls,figure,lb,hole,sigma,lr,0,tx1-tx0,0,ty1-ty0);
         cost=tables.work();
         if(!hit)shadow_memo.push_back({key,cost,draws.size(),draws.size(),-1,false});
        }
       }
       if(cost.doubles>rounded_shadow::max_doubles)return refuse(Refusal::shadow_extent);
       if(!charge(work,plan.cost,CostKind::shadow_corner_evaluations,cost.entries) ||
          !charge(work,plan.cost,CostKind::shadow_corner_terms,cost.terms) ||
          !charge(work,plan.cost,CostKind::corner_samples,cost.sampled+cost.samples))
        return {Status::limit_exceeded,FrameStatus::ok,index,work};
       (void)reused;
       // Bajo recorte, cada pixel que suma subceldas prueba cada curva en, como
       // mucho, sus 256 centros (las filas con su intervalo dejan al predicado
       // solo los centros pegados al borde): clip_corner_samples por pixel y
       // curva; el arco y sus integrales, el calculo de work() de arriba.
       if(rounded(curve)){
        std::uint64_t depth=0;for(const CurvedClip* k=&d.clip;k;k=k->outer)++depth;
        if(!charge(work,plan.cost,CostKind::clip_corner_samples,cost.clipped*depth))
         return {Status::limit_exceeded,FrameStatus::ok,index,work};
       }
      }
      if(rounded(curve)&&!d.round_shadow) {
       const auto band=shadow_clip_band(curve,int(std::floor(r.l)),int(std::ceil(r.r)),int(std::floor(r.t)),int(std::ceil(r.b)));
       if(!charge(work,plan.cost,CostKind::shadow_clip_lines,band.columns+band.rows) ||
          !charge(work,plan.cost,CostKind::shadow_clip_pixels,band.pixels))
        return {Status::limit_exceeded,FrameStatus::ok,index,work};
      }
      draws.push_back(d);
     }
    }
   } else if(const auto* t=std::get_if<Text>(&command)) {
    if(!masks || !t->native || !t->native->run) return refuse(Refusal::resource);
    if((rounded(curve) && !GeneralTextStorage<Storage>) || (!std::is_same_v<ClipPolicy,FractionalRectA8Clip> && !integral_rect(current)))
     return refuse(Refusal::text_clip);
    const auto& run=*t->native->run;
    // Reject off-grid inputs instead of silently quantizing. This also bounds
    // the conversion before any integer cast. 26.6 pen uses checked int64.
    const auto grid=[](double n,std::int64_t& out){
     if(!std::isfinite(n)||std::abs(n)>65536)return false;
     if constexpr(GeneralTextStorage<Storage>){out=static_cast<std::int64_t>(std::llround(n*64));return true;}
     if(std::floor(n*64)!=n*64)return false;
     out=static_cast<std::int64_t>(n*64);return true;
    };
    std::int64_t bx,by;
    if(!grid(double(t->rect.x)+displacement_x,bx) || !grid(double(t->native->baseline)+displacement_y,by))
     return refuse(Refusal::text_position);
    std::int64_t pen_x=0,pen_y=0;
    for(const auto& g:run.glyphs) {
     if(cancelled(cancel))return {Status::cancelled,FrameStatus::ok,index,work};
     if(++glyph_uses>text::max_frame_glyphs)return {Status::limit_exceeded,FrameStatus::ok,index,work};
     metadata_bytes+=sizeof(Draw)*2; // vector growth and per-use ownership
     if(metadata_bytes+mask_bytes+surface_bytes*((spans?0:max_layer_depth)+1)>text::max_mask_bytes)
      return {Status::limit_exceeded,FrameStatus::ok,index,work};
     const auto x=bx+pen_x+g.offset_x,y=by-pen_y-g.offset_y;
     const auto floor64=[](std::int64_t n){return n/64-(n%64<0);};
     const auto ix=floor64(x),iy=floor64(y);
     const auto found=lookup.find(key(run.font.get(),g.id,run.font->raster_flags,unsigned(x-ix*64),unsigned(y-iy*64)));
     if(!found)return {Status::missing_mask,FrameStatus::ok,index,work};
     const auto& m=found->second;
     const auto left=ix+m->bearing_left,top=iy-m->bearing_top;
     // All sums are < 2^40: per-glyph components and glyph count are bounded
     // by immutable ShapedRun, and pen checked on every iteration below.
     const Rect original{double(left),double(top),double(left+m->width),double(top+m->height)};
     if(displaced && !bounded(original))return refuse(Refusal::coordinates);
     const auto r=intersect(current,original);
     const auto count=pixel_count(r);
     // Logical work model: old visit1 plus8 filter arithmetic units, not CPU time.
     const auto kind=std::is_same_v<ClipPolicy,FractionalRectA8Clip> && !integral_rect(r)?CostKind::filtered_glyph_pixels:CostKind::glyph_pixels;
     if(count>text::max_mask_operations-mask_pixels || !charge(work,plan.cost,kind,count))
      return {Status::limit_exceeded,FrameStatus::ok,index,work};
     mask_pixels+=count;
     if(!empty(r)){Draw d{r,{},t->color,index};d.original=original;d.mask=m;if constexpr(GeneralTextStorage<Storage>)d.clip=curve;draws.push_back(std::move(d));}
     pen_x+=g.advance_x;pen_y+=g.advance_y;
     if(std::abs(pen_x)>(std::int64_t(1)<<40)||std::abs(pen_y)>(std::int64_t(1)<<40))
      return {Status::limit_exceeded,FrameStatus::ok,index,work};
    }
   } else if(const auto* sh=text_shadow_command(command)) {
    // Ciclo 13 (Cambio 11): sombra blur 0 = el mismo texto pintado
    // con el color de sombra y el pen trasladado por el offset
    // (§1 Q1). Misma mascara, original trasladado, color de sombra.
    // d.shadow queda en false: la rama draw.mask no lo lee y las
    // ramas analiticas (:531, :609) no deben ver este Draw.
    // Desviación D2: la condición usa text_shadow_command (acceso
    // genérico, precedente image_command) y el cuerpo va tras una
    // guarda `if constexpr`: para InteractionCommand la rama nunca
    // se toma y el cuerpo se descarta en compilación.
    if constexpr (!variant_contains_v<prep::TextShadow, std::decay_t<decltype(command)>>) {
     return refuse(Refusal::command);
    } else {
    const auto& s=sh->shadow;
    if(!masks || !sh->native || !sh->native->run) return refuse(Refusal::resource);
    if((rounded(curve) && !GeneralTextStorage<Storage>) || (!std::is_same_v<ClipPolicy,FractionalRectA8Clip> && !integral_rect(current)))
     return refuse(Refusal::text_clip);
    if(s.inset || (s.spread_radius!=0 && !caps.spread_text_shadows) || (s.blur_radius!=0 && !caps.blurred_text_shadows) ||
       std::abs(s.offset_x)>caps.text_shadow_max_offset || std::abs(s.offset_y)>caps.text_shadow_max_offset)
     return refuse(Refusal::text_shadow);
    const auto& run=*sh->native->run;
    // grid() es el mismo ayudante local de la rama Text (rechaza fuera
    // de rejilla 1/64 y fuera de ±65536); alli es local de la rama, asi
    // que esta rama espejo lleva su propia copia identica.
    const auto grid=[](double n,std::int64_t& out){
     if(!std::isfinite(n)||std::abs(n)>65536)return false;
     if constexpr(GeneralTextStorage<Storage>){out=static_cast<std::int64_t>(std::llround(n*64));return true;}
     if(std::floor(n*64)!=n*64)return false;
     out=static_cast<std::int64_t>(n*64);return true;
    };
    std::int64_t bx,by;
    if(!grid(double(sh->rect.x)+displacement_x+double(s.offset_x),bx) ||
       !grid(double(sh->native->baseline)+displacement_y+double(s.offset_y),by))
     return refuse(Refusal::text_position);
    std::int64_t pen_x=0,pen_y=0;
    for(const auto& g:run.glyphs) {
     if(cancelled(cancel))return {Status::cancelled,FrameStatus::ok,index,work};
     if(++glyph_uses>text::max_frame_glyphs)return {Status::limit_exceeded,FrameStatus::ok,index,work};
     metadata_bytes+=sizeof(Draw)*2;
     if(metadata_bytes+mask_bytes+surface_bytes*((spans?0:max_layer_depth)+1)>text::max_mask_bytes)
      return {Status::limit_exceeded,FrameStatus::ok,index,work};
     const auto x=bx+pen_x+g.offset_x,y=by-pen_y-g.offset_y;
     const auto floor64=[](std::int64_t n){return n/64-(n%64<0);};
     const auto ix=floor64(x),iy=floor64(y);
     const auto found=lookup.find(key(run.font.get(),g.id,run.font->raster_flags,unsigned(x-ix*64),unsigned(y-iy*64)));
     if(!found)return {Status::missing_mask,FrameStatus::ok,index,work};
     const auto& m=found->second;
     const auto left=ix+m->bearing_left,top=iy-m->bearing_top;
     const Rect original{double(left),double(top),double(left+m->width),double(top+m->height)};
     if(displaced && !bounded(original))return refuse(Refusal::coordinates);
     const auto r=intersect(current,original);
     const auto count=pixel_count(r);
     const auto kind=std::is_same_v<ClipPolicy,FractionalRectA8Clip> && !integral_rect(r)?CostKind::filtered_glyph_pixels:CostKind::glyph_pixels;
     if(count>text::max_mask_operations-mask_pixels || !charge(work,plan.cost,kind,count))
      return {Status::limit_exceeded,FrameStatus::ok,index,work};
     mask_pixels+=count;
     if(!empty(r)){Draw d{r,{},s.color,index};d.original=original;d.mask=m;if constexpr(GeneralTextStorage<Storage>)d.clip=curve;draws.push_back(std::move(d));}
     pen_x+=g.advance_x;pen_y+=g.advance_y;
     if(std::abs(pen_x)>(std::int64_t(1)<<40)||std::abs(pen_y)>(std::int64_t(1)<<40))
      return {Status::limit_exceeded,FrameStatus::ok,index,work};
    }
    } // else de la guarda if constexpr (D2)
   } else if(const auto* img=image_command(command)) {
    if(!img->image) return refuse(Refusal::resource);
    // T6.10: una capa afín sin remuestrear es para la GPU; la ruta general
    // repite el cuadro con el remuestreo de la CPU si la GPU no la pinta.
    if(img->affine) return refuse(Refusal::transform);
    // El recorte por viewport/clip no toca el source: el muestreo mapea
    // desde original (sin recortar), así que un tile parcialmente visible
    // muestrea la porción correcta automáticamente.
    const auto original=translated(img->destination),r=intersect(current,original);
    if(!empty(r)) {
     if(!charge(work,plan.cost,CostKind::image_pixels,pixel_count(r)))return {Status::limit_exceeded,FrameStatus::ok,index,work};
     Draw d{};d.rect=r;d.index=index;d.original=original;d.radius=0;d.clip=curve;d.image=img;draws.push_back(d);
    }
   } else if(const auto* filter=backdrop_command(command)) {
    // T4.9: filtro de fondo. La forma se admite como la de un relleno.
    if(!caps.backdrop_filters) return refuse(Refusal::backdrop);
    const bool below_group=group_start.filter(filter->rect.x,filter->rect.y,filter->rect.width,filter->rect.height);
    const auto q=corners_of(filter->radii);
    const double w=filter->rect.width,h=filter->rect.height,radius=uniform(filter->radii)?filter->radii.top_left_x:0;
    const bool elliptic=!uniform(filter->radii);
    if(elliptic?(!caps.non_uniform_fills || !caps.rounded_shapes || !radii_fit(q,w,h)):
       (radius>0 && (!caps.rounded_shapes || w<=0 || h<=0 || 2*radius>std::min(w,h)))) return refuse(Refusal::radii);
    backdrop::Planned planned;
    if(filter->steps.size()>filters::max_steps) return refuse(Refusal::backdrop);
    for(const auto& s:filter->steps) {
     auto& to=planned.steps[std::size_t(planned.step_count++)];to.kind=filters::Kind(s.kind);
     to.amount=to.kind==filters::Kind::blur?filters::sigma_of_blur(double(s.amount)):double(s.amount);
    }
    if(!filters::make_plan(planned.steps.data(),planned.step_count,planned.plan)) return refuse(Refusal::backdrop);
    const Rect original=translated(filter->rect),r=intersect(current,original);
    if(!planned.plan.identity() && !empty(r)) {
     const auto box=damage::pixel_box(r.l,r.t,r.r,r.b,v.width,v.height);
     const auto read=filters::read_box(planned.plan,{box.l,box.t,box.r,box.b},v.width,v.height);
     planned.read=damage::join(box,{read.l,read.t,read.r,read.b});
     planned.below_layer=below_group;
     const auto corner_count=elliptic?corners_bound(original,r,q):radius>0?corner_bound(original,r,radius):0;
     backdrop_area+=damage::area(planned.read);
     if(backdrop_area>max_backdrop_windows*(surface_bytes/4) || !charge(work,plan.cost,CostKind::backdrop_pixels,damage::area(planned.read)) || !charge(work,plan.cost,CostKind::corner_samples,corner_count))
      return {Status::limit_exceeded,FrameStatus::ok,index,work};
     corner_pixels+=corner_count;
     plan.backdrops.push_back(std::move(planned));
     Draw d{};d.rect=r;d.index=index;d.original=original;d.radius=radius;d.clip=curve;d.backdrop=&plan.backdrops.back();
     if(elliptic){d.elliptic=true;d.corners=filter->radii;}
     draws.push_back(d);
    }
   } else if(const auto* clip=std::get_if<prep::PushClip>(&command)) {
    // T4.2, segundo paso: recorte con radios por esquina o elipticos.
    const bool even=uniform(clip->radii);
    const double radius=even?clip->radii.top_left_x:0;
    const bool curved=radius>0||!even;
    if(masks) {
     const auto r=translated(clip->rect);
     if(!even && !caps.non_uniform_clips) return refuse(Refusal::radii);
     if((curved && !GeneralTextStorage<Storage>) ||
        (!std::is_same_v<ClipPolicy,FractionalRectA8Clip> && !integral_rect(r)))
      return refuse(Refusal::text_clip);
    }
    if(curved && rounded(curve) && !caps.nested_rounded_clips) return refuse(Refusal::nested_rounded_clip);
    if(!even) {
     if(!caps.non_uniform_clips || !caps.rounded_clips || !radii_fit(corners_of(clip->radii),clip->rect.width,clip->rect.height))
      return refuse(Refusal::radii);
    } else if(radius>0 && (!caps.rounded_clips ||
       clip->rect.width<=0 || clip->rect.height<=0 ||
       2*radius>std::min(clip->rect.width,clip->rect.height)))
     return refuse(Refusal::radii);
    clips.push_back({current,curve}); current=intersect(current,translated(clip->rect));
    // T4.7: dentro de otro recorte redondeado, el nuevo guarda el anterior
    // (con su cadena) en outer; el plan conserva la copia.
    const CurvedClip* outer=nullptr;
    if(curved && rounded(curve)) {plan.curves.push_back(curve);outer=&plan.curves.back();}
    if(radius>0) {curve={translated(clip->rect),radius};curve.outer=outer;}
    else if(!even) {curve={};curve.original=translated(clip->rect);curve.elliptic=true;curve.corners=corners_of(clip->radii);curve.outer=outer;}
   } else if(std::holds_alternative<prep::PopClip>(command)) {
    // PreparedFrame guarantees balanced scopes and validated finite payloads.
    current=clips.back().bounds;curve=clips.back().curve;clips.pop_back();
   } else if(!std::holds_alternative<prep::PushTransform>(command) &&
             !std::holds_alternative<prep::PushScroll>(command) &&
             !std::holds_alternative<prep::PopScroll>(command) &&
             !std::holds_alternative<prep::PopTransform>(command) &&
             !std::holds_alternative<prep::BeginChunk>(command) &&
             !std::holds_alternative<prep::EndChunk>(command)) {
    return refuse(Refusal::command);
   }
   ++index;
  }
  // Charge clip work for each retained draw before any candidate is allocated.
  for(const auto& d:draws) if(rounded(d.clip)) {
   // T4.7: cada curva de la cadena cobra sus cajas de esquina; la suma acota
   // los pixeles que el oraculo muestrea y el coste de probar cada curva.
   // Una sombra no muestrea el recorte en 256 centros por pixel: la rectangular
   // integra el tramo de cada subfila (shadow_clip_pixels) y la de radio prueba
   // los cuatro vertices de cada pixel de esquina (shadow_clip_tests) y solo los
   // que cortan el recorte o la caja suman subceldas (cobrados al planificarla).
   std::uint64_t bound=0;
   for(const CurvedClip* k=&d.clip;k;k=k->outer)
    bound+=k->elliptic?corners_bound(k->original,d.rect,k->corners):corner_bound(k->original,d.rect,k->radius);
   if(!charge(work,plan.cost,CostKind::clip_pixels,pixel_count(d.rect)) ||
      !charge(work,plan.cost,d.shadow?CostKind::shadow_clip_tests:CostKind::clip_corner_samples,bound))
    return {Status::limit_exceeded,FrameStatus::ok,d.index,work};
   clip_corner_pixels+=bound;
  }
 // T5.3: caja de cada capa (union de los rectangulos de sus dibujos, [floor,
 // ceil), dentro del objetivo; la de una capa interior entra en la exterior) y
 // bufer de cada profundidad. Con tramos se comprueban aqui los mismos
 // presupuestos que con capas del tamano del objetivo, con los bytes de verdad.
 {
  struct Open {std::size_t draw;double l,t,r,b;};
  std::vector<Open> open;plan.layer_bytes.assign(max_layer_depth,0);
  std::size_t last_begin=0;
  for(std::size_t i=0;i<draws.size();++i) {
   auto& d=draws[i];
   if(d.layer_event==1){open.push_back({i,double(v.width),double(v.height),0,0});last_begin=i;continue;}
   if(d.layer_event==-1) {
    if(open.empty())continue;
    const Open o=open.back();open.pop_back();
    int* box=draws[o.draw].layer_box;
    if(spans) {
     box[0]=std::clamp(int(std::floor(o.l)),0,int(v.width));box[1]=std::clamp(int(std::floor(o.t)),0,int(v.height));
     box[2]=std::clamp(int(std::ceil(o.r)),box[0],int(v.width));box[3]=std::clamp(int(std::ceil(o.b)),box[1],int(v.height));
    } else {box[0]=0;box[1]=0;box[2]=int(v.width);box[3]=int(v.height);}
    const std::uint64_t bytes=std::uint64_t(box[2]-box[0])*std::uint64_t(box[3]-box[1])*4;
    auto& slot=plan.layer_bytes[std::min(open.size(),plan.layer_bytes.size()-1)];slot=std::max(slot,bytes);
    if(!open.empty()){auto& p=open.back();p.l=std::min(p.l,o.l);p.t=std::min(p.t,o.t);p.r=std::max(p.r,o.r);p.b=std::max(p.b,o.b);}
    continue;
   }
   if(open.empty())continue;
   auto& p=open.back();p.l=std::min(p.l,d.rect.l);p.t=std::min(p.t,d.rect.t);p.r=std::max(p.r,d.rect.r);p.b=std::max(p.b,d.rect.b);
  }
  if(spans&&max_layer_depth>0) {
   std::uint64_t layer_total=0;for(const auto b:plan.layer_bytes)layer_total+=b;
   if((masks?surface_bytes:0)+layer_total+mask_bytes+metadata_bytes>64u*1024u*1024u ||
      (glyph_uses>0&&metadata_bytes+mask_bytes+surface_bytes+layer_total>text::max_mask_bytes))
    return {Status::limit_exceeded,FrameStatus::ok,draws[last_begin].index,work};
  }
 }
 return {Status::ok};
}
// La primera pasada sobre los eventos del cuadro preparado.
template<class ClipPolicy,class Storage> Result plan_frame(Storage& storage,const typename Storage::PreparedFrame& frame,
 const std::span<const std::shared_ptr<const typename Storage::Mask>>* masks,prep::Cancellation* cancel,
 const Viewport& v,const bool spans,FramePlan<Storage>& plan,std::size_t& index,std::uint64_t& work,const resolved::BackendCapabilities& caps) {
 return plan_events<ClipPolicy,Storage>(storage,frame.events(),masks,cancel,v,spans,plan,index,work,caps);
}
// Segunda pasada: pinta la lista de dibujo sobre la superficie candidata,
// compone las capas de opacidad y confirma el cuadro.
// Valores por columna y por fila de una sombra (total y parte bajo la caja
// excluida) en scratch: [columnas, excluidas por columna, filas, excluidas por
// fila]. Con la cache, un eje con la misma geometria bit a bit que en el cuadro
// anterior copia sus valores; si no, los calcula y los guarda. Por tramos tambien
// deja en skip el tramo de columnas mas largo cuya parte excluida es igual, bit a
// bit, a su total: en una fila con la misma igualdad la cobertura de esas
// columnas es a*r-a*r = 0 exacto, y el pixel no se pinta. Fuera de linea para no
// cambiar como se compila el bucle de pintado.
AETHER_KERNEL_NOINLINE inline Status shadow_axes(Rect r,Rect source,Rect excl,double sigma,int x0,int x1,int y0,int y1,bool spans,
 prep::Cancellation* cancel,ShadowAxisCache* cache,double* scratch,int* skip) noexcept {
 const auto axis=[&](int first,int last,double low,double high,double a,double b,double el,double eh,double* values,double* excluded){
  for(int i=first;i<last;++i) {
   if(cancelled(cancel)) return Status::cancelled;
   const double lo=std::max(double(i),low),hi=std::min(double(i)+1,high);
   // Por tramos: muy dentro de la caja la integral vale lo mismo sin evaluar
   // erfc, y si el pixel cae entero bajo la caja excluida, part es all.
   const double plo=std::max(lo,el),phi=std::min(hi,eh);
   const double all=spans?shadow_math::integral_deep(lo,hi,a,b,sigma):shadow_math::integral(lo,hi,a,b,sigma);
   const double part=spans?(plo==lo&&phi==hi?all:shadow_math::integral_deep(plo,phi,a,b,sigma)):shadow_math::integral(plo,phi,a,b,sigma);
   if(!shadow_math::bounded(all,hi-lo) || !shadow_math::bounded(part,all)) return Status::numeric_error;
   values[i-first]=std::clamp(all,0.0,hi-lo);excluded[i-first]=std::clamp(part,0.0,values[i-first]);
  }
  return Status::ok;
 };
 const auto cached_axis=[&](int first,int last,double low,double high,double a,double b,double el,double eh,double* values,double* excluded){
  if(!cache)return axis(first,last,low,high,a,b,el,eh,values,excluded);
  const ShadowAxisKey key{first,last,low,high,a,b,el,eh,sigma};
  const auto n=std::size_t(last-first);
  if(const double* hit=cache->find(key)) {
   std::copy(hit,hit+n,values);std::copy(hit+n,hit+2*n,excluded);
   return Status::ok;
  }
  const Status s=axis(first,last,low,high,a,b,el,eh,values,excluded);
  if(s==Status::ok)cache->store(key,values,excluded,n);
  return s;
 };
 const auto nx=std::size_t(x1-x0),ny=std::size_t(y1-y0);
 auto status=cached_axis(x0,x1,r.l,r.r,source.l,source.r,excl.l,excl.r,scratch,scratch+nx);
 if(status==Status::ok)status=cached_axis(y0,y1,r.t,r.b,source.t,source.b,excl.t,excl.b,scratch+2*nx,scratch+2*nx+ny);
 if(status!=Status::ok)return status;
 if(spans) for(std::size_t i=0;i<nx;) {
  if(scratch[nx+i]!=scratch[i]){++i;continue;}
  std::size_t j=i;while(j<nx&&scratch[nx+j]==scratch[j])++j;
  if(j-i>std::size_t(skip[1]-skip[0])){skip[0]=x0+int(i);skip[1]=x0+int(j);}
  i=j;
 }
 return Status::ok;
}
// T2.2: el plan de dibujo del ultimo cuadro cuya identidad dio quien llama
// (ruta general: el cuadro preparado guardado de una lista igual). Vale
// mientras la identidad, las mascaras y el tamano y escala del objetivo sean los
// mismos; la lista de dibujo apunta a los comandos de ese cuadro, que sigue vivo
// porque quien llama lo conserva con la misma identidad. Con el plan del cuadro
// resuelto (AETHER_RESOLVED_PLAN) la lista apunta a eventos locales y no se guarda.
struct DamageKeys {
 std::vector<std::uint64_t> hashes,signatures;
 std::vector<std::uint8_t> classes; // T5.4: 0 igual, 1 desplazado, 2 cambiado
 std::vector<damage::Box> boxes;
 std::vector<std::size_t> open;
};
template<class ClipPolicy,class Storage> class PlanCache final : public RasterCacheSlot {
public:
 std::uint64_t identity{};
 int width{},height{};
 float dpi{};
 const void* masks{};
 std::size_t mask_count{},index{};
 std::uint64_t work{},hits{};
 std::optional<FramePlan<Storage>> plan;
 // Secuencia del cuadro confirmado que se pinto (o se repitio) con este plan, y
 // los contadores de ese pintado. 0: ninguno.
 std::uint64_t painted_sequence{},repeats{};
 Result painted{};
 // Capacidades con las que se admitio el plan: otras capacidades, otro plan.
 resolved::BackendCapabilities caps{};
 bool matches(std::uint64_t id,const Viewport& v,const void* m,std::size_t n,const resolved::BackendCapabilities& c)const noexcept {
  return plan&&id==identity&&v.width==width&&v.height==height&&std::memcmp(&v.dpi,&dpi,sizeof dpi)==0&&m==masks&&n==mask_count&&c==caps;
 }
 void drop() noexcept {plan.reset();identity=0;painted_sequence=0;}
 // T2.5, dano parcial: el plan del cuadro anterior, solo durante el render del
 // siguiente. Sus punteros (degradados, bordes, imagenes) apuntan al cuadro
 // preparado anterior, que quien llama garantiza vivo mientras dure la llamada
 // (previous_identity). Se suelta siempre al salir de render_frame.
 std::optional<FramePlan<Storage>> previous;
 std::uint64_t previous_sequence{};
 int previous_width{},previous_height{};
 float previous_dpi{};
 resolved::BackendCapabilities previous_caps{};
 // Memoria de trabajo del dano por rectangulos (T5.2), conservada entre cuadros.
 DamageKeys damage_before,damage_after;
 bool scroll_hint{}; // T5.4: el cuadro anterior se compuso; se prueba el scroll primero
 // T5.3, capas guardadas: el contenido pintado de una capa (sus dibujos sobre
 // transparente, antes de aplicar su opacidad) se guarda entre cuadros. Si el
 // cuadro siguiente trae la misma capa con los mismos dibujos dentro (same_draw
 // contra el plan anterior, que esta vivo), se compone lo guardado con la
 // opacidad nueva y no se pintan sus dibujos. begin y end son las posiciones de
 // los eventos de la capa en el plan con identidad kept_identity.
 // layer_spans son las capas del plan actual (por orden de comienzo) y span_of
 // da, para cada posicion de comienzo, su capa (-1 en el resto); kept es la
 // capa guardada que le corresponde (-1 si ninguna) y span, al reves.
 struct KeptLayer { std::size_t begin{},end{}; damage::Box box{}; std::vector<std::uint8_t> pixels; std::uint64_t used{}; int span{-1}; };
 struct LayerSpan { std::size_t begin{},end{}; double l{},t{},r{},b{}; damage::Box box{}; std::size_t content{}; int kept{-1}; bool reads_below{}; };
 std::vector<KeptLayer> kept_layers;std::vector<LayerSpan> layer_spans;std::vector<int> span_of;std::vector<std::size_t> span_stack;
 // Capas cuyo contenido cambia cuadro tras cuadro (un registro que se desplaza
 // dentro de una capa quieta): al soltar una guardada sin usarla, su caja no se
 // vuelve a guardar durante 2, 4, 8... cuadros (hasta 64), porque copiarla cada
 // cuadro para nada cuesta. Si vuelve a valer, se guarda de nuevo.
 struct Churn { damage::Box box{}; std::uint64_t until{}; unsigned misses{}; };
 std::vector<Churn> churn;
 void note_churn(const damage::Box& b) {
  for(auto& c:churn)if(c.box.l==b.l&&c.box.t==b.t&&c.box.r==b.r&&c.box.b==b.b){c.misses=std::min(c.misses+1,6u);c.until=kept_frame+(std::uint64_t(1)<<c.misses);return;}
  if(churn.size()>=32)churn.erase(churn.begin());
  churn.push_back({b,kept_frame+2,1});
 }
 bool churning(const damage::Box& b) const noexcept {
  for(const auto& c:churn)if(c.box.l==b.l&&c.box.t==b.t&&c.box.r==b.r&&c.box.b==b.b)return c.until>kept_frame;
  return false;
 }
 std::uint64_t kept_bytes{},kept_frame{},kept_identity{},previous_plan_identity{};
 std::uint64_t kept_hits{},kept_stores{},kept_evictions{};
 void drop_kept() noexcept {kept_layers.clear();kept_bytes=0;kept_identity=0;}
 // T4.9: resultados de filtros de fondo guardados, del plan kept_backdrop_identity.
 std::vector<backdrop::Kept> kept_backdrops;std::uint64_t kept_backdrop_identity{},kept_backdrop_bytes{};
 void drop_backdrops() noexcept {kept_backdrops.clear();kept_backdrop_bytes=0;kept_backdrop_identity=0;}
 const backdrop::Kept* find_backdrop(std::size_t index) const noexcept {
  for(const auto& k:kept_backdrops)if(k.index==index)return &k;
  return nullptr;
 }
 damage::Scratch damage_scratch;
 void keep_previous() noexcept {
  try {
   previous.emplace(std::move(*plan));previous_plan_identity=identity;previous_sequence=painted_sequence;previous_width=width;previous_height=height;previous_dpi=dpi;previous_caps=caps;
  } catch(...) {previous.reset();}
 }
 // T2.5, edad del bufer: dano del ultimo cuadro que este nucleo confirmo, de la
 // secuencia from a la secuencia to (full: cuadro entero o desconocido). Si el
 // candidato siguiente trae los pixeles de from y el confirmado es to, basta
 // repintar la union de este dano y el nuevo, sin copiar el confirmado.
 struct LastDamage {std::uint64_t from{},to{};bool full{true};int count{};damage::Box boxes[damage::max_boxes];} last_damage;
 void record_damage(std::uint64_t from,std::uint64_t to,bool full,const damage::Box* boxes,int count) noexcept {
  last_damage.from=from;last_damage.to=to;last_damage.full=full||!from||!to;last_damage.count=full?0:count;
  for(int k=0;k<last_damage.count;++k)last_damage.boxes[k]=boxes[k];
 }
 // Si un candidato que trae los pixeles de `holds` vale para pintar encima del
 // confirmado `confirmed`: el dano entre los dos.
 const LastDamage* age_damage(std::uint64_t holds,std::uint64_t confirmed) const noexcept {
  return holds&&confirmed&&!last_damage.full&&last_damage.from==holds&&last_damage.to==confirmed?&last_damage:nullptr;
 }
};
// Igualdad de dos dibujos a efectos de pixeles (T2.5). Conservadora: lo que no
// sabe comparar por contenido lo da por distinto, y eso solo agranda el dano.
// El indice del comando no cuenta: solo sirve para informar errores.
inline bool same_rect(const Rect& a,const Rect& b) noexcept {return a.l==b.l&&a.t==b.t&&a.r==b.r&&a.b==b.b;}
inline bool same_prep_rect(const prep::Rect& a,const prep::Rect& b) noexcept {return a.x==b.x&&a.y==b.y&&a.width==b.width&&a.height==b.height;}
inline bool same_corners(const Corners& a,const Corners& b) noexcept {
 for(int k=0;k<4;++k) if(a.x[k]!=b.x[k]||a.y[k]!=b.y[k]) return false;
 return true;
}
inline bool same_radii(const prep::Radii& a,const prep::Radii& b) noexcept {
 return a.top_left_x==b.top_left_x&&a.top_left_y==b.top_left_y&&a.top_right_x==b.top_right_x&&a.top_right_y==b.top_right_y&&
        a.bottom_left_x==b.bottom_left_x&&a.bottom_left_y==b.bottom_left_y&&a.bottom_right_x==b.bottom_right_x&&a.bottom_right_y==b.bottom_right_y;
}
inline bool same_color(const prep::Color& a,const prep::Color& b) noexcept {return a.r==b.r&&a.g==b.g&&a.b==b.b&&a.a==b.a;}
template<class G> bool same_gradient(const G* a,const G* b) noexcept {
 if(a==b)return true;
 if(!a||!b)return false;
 if constexpr(std::is_same_v<G,prep::LinearGradientFill>) {
  if(!same_prep_rect(a->rect,b->rect)||!same_prep_rect(a->gradient_rect,b->gradient_rect)||!same_radii(a->radii,b->radii)||
     a->direction_x!=b->direction_x||a->direction_y!=b->direction_y||a->opacity!=b->opacity||a->stops.size()!=b->stops.size())return false;
  for(std::size_t k=0;k<a->stops.size();++k)if(a->stops[k].offset!=b->stops[k].offset||!same_color(a->stops[k].color,b->stops[k].color))return false;
  return true;
 } else return false;
}
// Mismo contenido: la imagen compartida, su recorte de origen y su opacidad. El
// comando vive en su cuadro preparado, asi que su direccion cambia en cada uno.
inline bool same_image(const prep::Image* a,const prep::Image* b) noexcept {
 return a==b||(a&&b&&a->image==b->image&&a->opacity==b->opacity&&same_prep_rect(a->source,b->source));
}
// Imagen entera pintada 1:1 en pixeles enteros y opaca: cada centro de pixel cae
// en un centro de texel y el pintado no interpola nada.
template<class Draw> bool aligned_image(const Draw& d) noexcept {
 const auto& o=d.original;const auto& i=*d.image;
 return integral_rect(o)&&i.opacity==1&&i.source.x==0&&i.source.y==0&&double(i.source.width)==i.image->width&&double(i.source.height)==i.image->height&&
  o.r-o.l==i.image->width&&o.b-o.t==i.image->height;
}
inline bool same_border(const prep::BorderGroup* a,const prep::BorderGroup* b) noexcept {
 if(a==b)return true;
 if(!a||!b)return false;
 if(!same_prep_rect(a->outer,b->outer)||!same_prep_rect(a->inner,b->inner)||!same_radii(a->outer_radii,b->outer_radii)||!same_radii(a->inner_radii,b->inner_radii))return false;
 for(std::size_t k=0;k<4;++k)if(a->sides[k].present!=b->sides[k].present||a->sides[k].style!=b->sides[k].style||!same_color(a->sides[k].color,b->sides[k].color))return false;
 return true;
}
// T4.7: dos recortes iguales si lo son a lo largo de toda la cadena.
inline bool same_clip(const CurvedClip* a,const CurvedClip* b) noexcept {
 for(;a&&b;a=a->outer,b=b->outer)
  if(!same_rect(a->original,b->original)||a->radius!=b->radius||a->elliptic!=b->elliptic||(a->elliptic&&!same_corners(a->corners,b->corners)))return false;
 return !a&&!b;
}
inline bool same_shadow_radii(const rounded_shadow::Radii& a,const rounded_shadow::Radii& b) noexcept {
 for(int k=0;k<4;++k)if(a.x[k]!=b.x[k]||a.y[k]!=b.y[k])return false;
 return true;
}
template<class Mask,class Gradient> bool same_draw(const DrawData<Mask,Gradient>& a,const DrawData<Mask,Gradient>& b) noexcept {
 return same_rect(a.rect,b.rect)&&same_rect(a.inner,b.inner)&&same_color(a.color,b.color)&&same_rect(a.original,b.original)&&a.radius==b.radius&&
  same_rect(a.inner_original,b.inner_original)&&a.inner_radius==b.inner_radius&&same_clip(&a.clip,&b.clip)&&
  a.shadow==b.shadow&&same_rect(a.source,b.source)&&same_rect(a.excluded,b.excluded)&&a.sigma==b.sigma&&same_border(a.border,b.border)&&
  a.layer_event==b.layer_event&&a.layer_opacity==b.layer_opacity&&a.displacement_x==b.displacement_x&&a.displacement_y==b.displacement_y&&
  a.mask==b.mask&&same_gradient(a.gradient,b.gradient)&&same_rect(a.gradient_rect,b.gradient_rect)&&same_image(a.image,b.image)&&same_rect(a.image_src,b.image_src)&&
  a.elliptic==b.elliptic&&(!a.elliptic||same_radii(a.corners,b.corners))&&
  a.inner_elliptic==b.inner_elliptic&&(!a.inner_elliptic||same_radii(a.inner_corners,b.inner_corners))&&
  a.round_shadow==b.round_shadow&&(!a.round_shadow||(same_shadow_radii(a.shadow_radii,b.shadow_radii)&&same_shadow_radii(a.hole_radii,b.hole_radii)))&&
  (a.dash==nullptr)==(b.dash==nullptr)&&(a.dot_geo==nullptr)==(b.dot_geo==nullptr)&&backdrop::same(a.backdrop,b.backdrop);
}
// Dano por rectangulos (T2.5 tercer paso, T5.2): claves de cada elemento de
// una lista de dibujo para damage::compare. La caja de un dibujo es la de
// pixeles que su bucle recorre, [floor, ceil) de su rectangulo; la de un evento
// de capa, la extension de su capa (union de su contenido). El hash coincide en
// dibujos iguales para same_draw y lleva la firma de las capas que los envuelven.
template<class Mask,class Gradient> std::uint64_t draw_hash(const DrawData<Mask,Gradient>& d) noexcept {
 using damage::mix;using damage::bits;
 std::uint64_t h=mix(0x5d1e5ull,std::uint64_t(std::int64_t(d.layer_event)));
 h=mix(h,bits(d.rect.l));h=mix(h,bits(d.rect.t));h=mix(h,bits(d.rect.r));h=mix(h,bits(d.rect.b));
 h=mix(h,bits(double(d.color.r)));h=mix(h,bits(double(d.color.g)));h=mix(h,bits(double(d.color.b)));h=mix(h,bits(double(d.color.a)));
 h=mix(h,bits(d.radius));h=mix(h,bits(d.layer_opacity));
 h=mix(h,std::uint64_t(reinterpret_cast<std::uintptr_t>(d.mask.get())));
 h=mix(h,std::uint64_t(reinterpret_cast<std::uintptr_t>(d.image?d.image->image.get():nullptr)));
 h=mix(h,(d.shadow?1u:0u)|(d.gradient?2u:0u)|(d.border?4u:0u)|(d.elliptic?8u:0u));
 return backdrop::hash(d.backdrop,h);
}
template<class Draws> void damage_keys(const Draws& draws,int width,int height,DamageKeys& k) {
 const std::size_t n=draws.size();
 k.hashes.resize(n);k.boxes.resize(n);k.open.clear();
 for(std::size_t i=0;i<n;++i) {
  const auto& d=draws[i];
  if(d.layer_event==1){k.boxes[i]={};k.open.push_back(i);continue;}
  if(d.layer_event==-1) {
   if(k.open.empty()){k.boxes[i]={};continue;}
   const std::size_t begin=k.open.back();k.open.pop_back();
   k.boxes[i]=k.boxes[begin];
   if(!k.open.empty())k.boxes[k.open.back()]=damage::join(k.boxes[k.open.back()],k.boxes[begin]);
   continue;
  }
  k.boxes[i]=damage::pixel_box(d.rect.l,d.rect.t,d.rect.r,d.rect.b,width,height);
  if(!k.open.empty())k.boxes[k.open.back()]=damage::join(k.boxes[k.open.back()],k.boxes[i]);
 }
 // Una capa sin cerrar (no deberia pasar): su contenido hasta el final.
 while(!k.open.empty()){const std::size_t b=k.open.back();k.open.pop_back();if(!k.open.empty())k.boxes[k.open.back()]=damage::join(k.boxes[k.open.back()],k.boxes[b]);}
 std::uint64_t signature=0;k.signatures.clear();
 for(std::size_t i=0;i<n;++i) {
  const auto& d=draws[i];
  std::uint64_t h=damage::mix(draw_hash(d),signature);
  if(d.layer_event!=0){const auto& b=k.boxes[i];h=damage::mix(damage::mix(damage::mix(damage::mix(h,std::uint64_t(b.l)),std::uint64_t(b.t)),std::uint64_t(b.r)),std::uint64_t(b.b));}
  k.hashes[i]=h;
  if(d.layer_event==1){k.signatures.push_back(signature);signature=h;}
  else if(d.layer_event==-1&&!k.signatures.empty()){signature=k.signatures.back();k.signatures.pop_back();}
 }
}
inline bool same_box(const damage::Box& a,const damage::Box& b) noexcept {return a.l==b.l&&a.t==b.t&&a.r==b.r&&a.b==b.b;}
// Dano entre la lista anterior y la nueva (T2.5, T5.2).
// Compara con las claves ya calculadas (damage_keys de las dos listas).
template<class Draws> void damage_compare(const Draws& before,const Draws& after,int width,int height,DamageKeys& ka,DamageKeys& kb,damage::Scratch& s,damage::Region& out) {
 damage::compare(before.size(),after.size(),
  [&](std::size_t i){return ka.boxes[i];},[&](std::size_t j){return kb.boxes[j];},
  [&](std::size_t i){return ka.hashes[i];},[&](std::size_t j){return kb.hashes[j];},
  [&](std::size_t i,std::size_t j){return same_draw(before[i],after[j])&&(before[i].layer_event==0||same_box(ka.boxes[i],kb.boxes[j]));},
  width,height,s,out);
}
template<class Draws> void damage_between(const Draws& before,const Draws& after,int width,int height,DamageKeys& ka,DamageKeys& kb,damage::Scratch& s,damage::Region& out) {
 damage_keys(before,width,height,ka);damage_keys(after,width,height,kb);
 damage_compare(before,after,width,height,ka,kb,s,out);
}
// Scroll por composicion (T5.4). Si un bloque de dibujos se movio entero d
// pixeles enteros (su desplazamiento de scroll cambio en d y todo lo demas de
// cada dibujo es igual o esta movido d exactamente), las dos listas se alinean
// (Myers) tomando por iguales los dibujos iguales y los movidos d; los que
// entran o salen del contenedor quedan sin pareja y se repintan. Los pixeles de
// una caja de copia C se toman del cuadro
// confirmado en p-d, y solo se repinta donde no se puede probar que el pixel
// nuevo en p es el viejo en p-d. Un pixel es el pliegue ordenado de los dibujos
// que lo tocan, asi que basta con que cada dibujo de la lista de en p lo mismo
// que su pareja en p-d:
//  - dibujo movido: da lo mismo si sus campos son los de antes mas d, con la
//    suma exacta en coma flotante (las diferencias pixel menos geometria, que es
//    lo que el nucleo calcula, quedan iguales bit a bit). El rectangulo recortado
//    puede no moverse (lo recorta el contenedor, que no se mueve): donde no
//    coincide con el de antes movido, se repinta.
//  - dibujo fijo: no toca ni p ni p-d, o es un relleno liso sin radios y ambos
//    pixeles estan enteros dentro de el; si no, se repinta.
//  - dibujo cambiado: se repinta su caja nueva, la vieja y la vieja movida.
// Fuera de C se copia sin mover, asi que ahi se repinta lo que tocan los dibujos
// movidos y los cambiados.
inline bool exact_shift(double a,double b,double d) noexcept {
 const double s=a+d;
 if(!(s==b))return false;
 const double bb=s-a;
 return (a-(s-bb))+(d-bb)==0; // TwoSum: a+d es exacta
}
inline bool unused_rect(const Rect& r) noexcept {return r.l==0&&r.t==0&&r.r==0&&r.b==0;}
inline bool shifted_rect(const Rect& a,const Rect& b,double dx,double dy) noexcept {
 if(unused_rect(a)&&unused_rect(b))return true;
 return exact_shift(a.l,b.l,dx)&&exact_shift(a.t,b.t,dy)&&exact_shift(a.r,b.r,dx)&&exact_shift(a.b,b.b,dy);
}
inline bool shifted_clip(const CurvedClip* a,const CurvedClip* b,double dx,double dy) noexcept {
 for(;a&&b;a=a->outer,b=b->outer)
  if(!shifted_rect(a->original,b->original,dx,dy)||a->radius!=b->radius||a->elliptic!=b->elliptic||(a->elliptic&&!same_corners(a->corners,b->corners)))return false;
 return !a&&!b;
}
template<class Mask,class Gradient> bool same_draw_shifted(const DrawData<Mask,Gradient>& a,const DrawData<Mask,Gradient>& b,double dx,double dy) noexcept {
 // Eventos de capa (T5.4, segundo paso): iguales si son del mismo tipo con la
 // misma opacidad. La caja de la capa solo acota el trabajo (fuera de ella la
 // capa vale 0 y componerla no cambia nada); lo que pinta lo deciden sus
 // dibujos, que la alineacion empareja (movidos o no) uno a uno.
 if(a.layer_event||b.layer_event)return a.layer_event==b.layer_event&&a.layer_opacity==b.layer_opacity;
 // Fuera: imagenes que no van 1:1 en pixeles enteros y bordes discontinuos o punteados (su geometria se calcula
 // en coordenadas absolutas), y sombras con radio sin tablas locales.
 // Y los filtros de fondo, que dependen de lo que tienen alrededor (T4.9).
 if(a.backdrop||b.backdrop)return false;
 if((a.image||b.image)&&!(same_image(a.image,b.image)&&aligned_image(a)&&aligned_image(b)))return false;
 if(a.dash||b.dash||a.dot_geo||b.dot_geo||a.dotted||b.dotted)return false;
 if(a.round_shadow!=b.round_shadow||(a.round_shadow&&!(a.shadow_local&&b.shadow_local)))return false;
 return same_color(a.color,b.color)&&a.radius==b.radius&&a.inner_radius==b.inner_radius&&a.shadow==b.shadow&&a.sigma==b.sigma&&
  same_border(a.border,b.border)&&a.layer_opacity==b.layer_opacity&&a.mask==b.mask&&same_gradient(a.gradient,b.gradient)&&
  a.elliptic==b.elliptic&&(!a.elliptic||same_radii(a.corners,b.corners))&&
  a.inner_elliptic==b.inner_elliptic&&(!a.inner_elliptic||same_radii(a.inner_corners,b.inner_corners))&&
  (!a.round_shadow||(same_shadow_radii(a.shadow_radii,b.shadow_radii)&&same_shadow_radii(a.hole_radii,b.hole_radii)))&&
  a.plain_box==b.plain_box&&
  shifted_rect(a.original,b.original,dx,dy)&&shifted_rect(a.inner_original,b.inner_original,dx,dy)&&
  shifted_rect(a.source,b.source,dx,dy)&&shifted_rect(a.excluded,b.excluded,dx,dy)&&shifted_rect(a.gradient_rect,b.gradient_rect,dx,dy)&&
  // El desplazamiento solo lo guardan algunos dibujos (bordes); en los demas es 0.
  ((a.displacement_x==0&&b.displacement_x==0)||exact_shift(a.displacement_x,b.displacement_x,dx))&&
  ((a.displacement_y==0&&b.displacement_y==0)||exact_shift(a.displacement_y,b.displacement_y,dy))&&
  shifted_clip(&a.clip,&b.clip,dx,dy);
}
// Relleno liso sin radios ni recorte curvo: en los pixeles enteros dentro de su
// rectangulo escribe el mismo color con cobertura entera, sea cual sea el pixel.
template<class D> bool flat_fill(const D& d) noexcept {
 return d.layer_event==0&&!d.gradient&&!d.mask&&!d.border&&!d.shadow&&!d.image&&!d.backdrop&&d.radius==0&&!d.elliptic&&!rounded(d.clip)&&
  !(d.inner.r>d.inner.l&&d.inner.b>d.inner.t);
}
struct ScrollPlan { int dx{},dy{}; damage::Box copy{}; damage::Region region; };
template<class Draws> bool scroll_between(const Draws& before,const Draws& after,int width,int height,DamageKeys& ka,DamageKeys& kb,damage::Scratch& s,ScrollPlan& out) {
 using damage::Box;
 const std::size_t n=before.size(),m=after.size();
 if(n==0||m==0||n+m>std::size_t(1)<<20)return false;
 const auto same=[&](std::size_t i,std::size_t j){return same_draw(before[i],after[j])&&(before[i].layer_event==0||same_box(ka.boxes[i],kb.boxes[j]));};
 // Desplazamiento candidato: el de la geometria sin recortar de un dibujo.
 const auto geometry=[](const auto& d)->const Rect&{return !unused_rect(d.original)?d.original:!unused_rect(d.source)?d.source:d.gradient_rect;};
 const auto candidate=[&](std::size_t i,std::size_t j,double& ddx,double& ddy) {
  const auto& a=before[i];const auto& b=after[j];
  if(a.layer_event||b.layer_event)return false;
  const Rect& ga=geometry(a);const Rect& gb=geometry(b);
  if(unused_rect(ga)||unused_rect(gb))return false;
  ddx=gb.l-ga.l;ddy=gb.t-ga.t;
  if(!(ddx!=0||ddy!=0)||ddx!=std::trunc(ddx)||ddy!=std::trunc(ddy)||std::abs(ddx)>=double(width)||std::abs(ddy)>=double(height))return false;
  return same_draw_shifted(a,b,ddx,ddy);
 };
 // Tras el prefijo igual, un dibujo de cada lista entre los siguientes: los que
 // salen o entran del contenedor (una linea a medias son varios) no se emiten.
 std::size_t head=0;
 while(head<n&&head<m&&same(head,head))++head;
 if(head==n&&head==m)return false;
 constexpr std::size_t window=48;
 bool have=false;double dx=0,dy=0;
 for(std::size_t b=0;b<window&&head+b<m&&!have;++b) {
  const Rect& gb=geometry(after[head+b]);
  for(std::size_t a=0;a<window&&head+a<n&&!have;++a) {
   const Rect& ga=geometry(before[head+a]);
   if(ga.r-ga.l==gb.r-gb.l&&ga.b-ga.t==gb.b-gb.t&&candidate(head+a,head+b,dx,dy)) {
    // Un bloque que se mueve trae varios dibujos seguidos con el mismo
    // desplazamiento; en una lista larga uno suelto (dos letras iguales) no
    // basta, porque alinear para nada cuesta. En una corta se prueba igual.
    std::size_t run=1;
    while(run<4&&head+a+run<n&&head+b+run<m&&same_draw_shifted(before[head+a+run],after[head+b+run],dx,dy))++run;
    have=run==4||head+a+run==n||head+b+run==m||n+m<256;
   }
  }
 }
 if(!have)return false;
 const auto shifted=[&](std::size_t i,std::size_t j){return same_draw_shifted(before[i],after[j],dx,dy);};
 if(!damage::align(int(n),int(m),[&](int i,int j){return same(std::size_t(i),std::size_t(j))||shifted(std::size_t(i),std::size_t(j));},s))return false;
 const int ix=int(dx),iy=int(dy);
 const Box frame{0,0,width,height};
 const auto mv=[&](const Box& b){return damage::moved(b,ix,iy,width,height);};
 // Parejas en orden: la k-esima conservada de antes con la k-esima de ahora.
 auto& pairs=kb.classes;pairs.clear(); // 0 igual, 1 movido, por pareja
 auto& match=ka.open;match.clear();   // indice de antes de cada pareja
 auto& matched_after=kb.open;matched_after.clear();
 {
  std::size_t i=0,j=0;
  for(;;) {
   while(i<n&&!s.keep_a[i])++i;
   while(j<m&&!s.keep_b[j])++j;
   if(i>=n||j>=m)break;
   match.push_back(i);matched_after.push_back(j);pairs.push_back(same(i,j)?0:1);
   ++i;++j;
  }
 }
 Box hull_new{},hull_old{};bool any=false;
 for(std::size_t k=0;k<pairs.size();++k)if(pairs[k]==1){any=true;hull_new=damage::join(hull_new,kb.boxes[matched_after[k]]);hull_old=damage::join(hull_old,mv(ka.boxes[match[k]]));}
 if(!any)return false;
 const Box copy=damage::meet(damage::meet(hull_new,hull_old),mv(frame));
 if(damage::empty(copy))return false;
 auto& pending=s.pending;pending.clear();
 Box parts[4];
 const auto add=[&](const Box& b){if(!damage::empty(b))damage::add_box(pending,b,true);};
 const auto add_minus=[&](const Box& b,const Box& keep){const int c=damage::minus(b,keep,parts);for(int q=0;q<c;++q)add(parts[q]);};
 const auto moved_rect=[&](const Rect& r){return Rect{r.l+dx,r.t+dy,r.r+dx,r.b+dy};};
 for(std::size_t k=0;k<pairs.size();++k) {
  const auto& a=before[match[k]];const auto& b=after[matched_after[k]];
  const Box bo=ka.boxes[match[k]],bn=kb.boxes[matched_after[k]];
  if(pairs[k]==0) {
   // Un evento de capa igual (misma opacidad) no pinta nada por si mismo: lo que
   // queda en un pixel lo deciden sus dibujos y lo de debajo, emparejados aparte.
   if(b.layer_event)continue;
   if(damage::empty(bn))continue;
   const Box bn_moved=mv(bn);
   if(damage::empty(damage::meet(damage::join(bn,bn_moved),copy)))continue;
   Box keep{};
   if(flat_fill(b)){const Box in=damage::inner_box(b.rect.l,b.rect.t,b.rect.r,b.rect.b,width,height);keep=damage::meet(in,mv(in));}
   add_minus(damage::meet(bn,copy),keep);add_minus(damage::meet(bn_moved,copy),keep);
  } else {
   add_minus(bo,copy);add_minus(bn,copy);
   const auto check=[&](const Rect& ra,const Rect& rb) {
    if(shifted_rect(ra,rb,dx,dy))return;
    const Rect ma=moved_rect(ra);
    const Box pa=damage::pixel_box(ma.l,ma.t,ma.r,ma.b,width,height),pb=damage::pixel_box(rb.l,rb.t,rb.r,rb.b,width,height);
    const Rect both=intersect(ma,rb);
    add_minus(damage::meet(damage::join(pa,pb),copy),damage::inner_box(both.l,both.t,both.r,both.b,width,height));
   };
   check(a.rect,b.rect);check(a.inner,b.inner);
  }
 }
 // Sin pareja: lo que tocaba antes (en su sitio y movido) y lo que toca ahora.
 for(std::size_t i=0;i<n;++i)if(!s.keep_a[i]){add(ka.boxes[i]);add(damage::meet(mv(ka.boxes[i]),copy));}
 for(std::size_t j=0;j<m;++j)if(!s.keep_b[j])add(kb.boxes[j]);
 damage::finish(pending,out.region,width,height);
 if(out.region.full)return false;
 out.dx=ix;out.dy=iy;out.copy=copy;
 return true;
}
// Solo pruebas: no intentar el scroll por composicion.
inline bool damage_no_scroll=false;
// AETHER_NO_SCROLL_COMPOSE (distinta de vacio y de 0) apaga la composicion, para
// medir sin ella.
inline bool scroll_disabled_by_env() noexcept {
 static const bool off=[]{const char* e=std::getenv("AETHER_NO_SCROLL_COMPOSE");return e&&*e&&!(e[0]=='0'&&e[1]==0);}();
 return off;
}
// T5.3: presupuesto de memoria de las capas guardadas (las pruebas lo bajan), y
// AETHER_NO_KEPT_LAYERS (distinta de vacio y de 0) las apaga, para medir sin ellas.
inline std::uint64_t kept_layer_budget=std::uint64_t(64)<<20;
inline bool kept_layers_off=false; // solo pruebas
inline bool kept_layers_disabled() noexcept {
 static const bool off=[]{const char* e=std::getenv("AETHER_NO_KEPT_LAYERS");return e&&*e&&!(e[0]=='0'&&e[1]==0);}();
 return off||kept_layers_off;
}
// Una capa se guarda si pinta al menos min_kept_content dibujos y su caja tiene
// al menos min_kept_area pixeles: guardar una capa barata cuesta mas que pintarla.
// Las pruebas los bajan para ejercitar capas pequenas.
inline std::size_t min_kept_content=4;inline std::uint64_t min_kept_area=4096;
// Cuentas de todo el proceso (pruebas y medidas).
inline unsigned long long kept_layer_hits=0,kept_layer_stores=0,kept_layer_evictions=0,kept_layer_moved=0;
// Solo pruebas: elegir la composicion siempre que sea posible, para probar su exactitud.
inline bool damage_force_scroll=false;
// Modo de verificacion del dano (T2.5): tras un repintado parcial, el nucleo
// repinta el cuadro entero en memoria aparte y compara byte a byte. Si difiere,
// cuenta el fallo y publica el repintado entero. Lo encienden las pruebas o la
// variable de entorno AETHER_DAMAGE_VERIFY (distinta de vacio y de 0); con la
// variable, cada fallo se avisa tambien por la salida de errores.
inline bool damage_verify=false;
inline unsigned long long damage_verified_frames=0,damage_verify_mismatches=0;
inline bool damage_verify_from_env() noexcept {
 static const bool from_env=[]{const char* e=std::getenv("AETHER_DAMAGE_VERIFY");return e&&*e&&!(e[0]=='0'&&e[1]==0);}();
 return from_env;
}
inline bool damage_verify_enabled() noexcept {return damage_verify||damage_verify_from_env();}
// Solo pruebas del modo de verificacion: tirar las cajas de dano (no se repinta
// nada); la verificacion tiene que verlo y publicar el cuadro entero.
inline bool damage_drop_boxes=false;
// Solo pruebas: no usar la edad del bufer (copiar siempre el confirmado).
inline bool damage_ignore_age=false;
template<class ClipPolicy,class Storage> AETHER_KERNEL_NOINLINE PlanCache<ClipPolicy,Storage>* begin_plan_cache(FrameStore& store) noexcept {
 if(!store.raster_cache(CacheSlot::frame_plan)) {
  try {store.set_raster_cache(CacheSlot::frame_plan,std::make_unique<PlanCache<ClipPolicy,Storage>>());} catch(...) {return nullptr;}
 }
 return dynamic_cast<PlanCache<ClipPolicy,Storage>*>(store.raster_cache(CacheSlot::frame_plan));
}
// Publica como cuadro nuevo una copia exacta del confirmado, que se pinto con
// el mismo plan. Devuelve los contadores de aquel pintado.
template<class ClipPolicy,class Storage> AETHER_KERNEL_NOINLINE Result repeat_confirmed(FrameStore& store,PlanCache<ClipPolicy,Storage>& cache,std::chrono::steady_clock::time_point started) noexcept {
 FrameStore::Token token;std::uint64_t holds=0;
 if(auto s=store.prepare_for_overwrite(token,holds);s!=FrameStatus::ok) return failed(s);
 std::span<std::uint8_t> pixels;std::span<const std::uint8_t> view;Viewport cv;std::uint64_t seq=0;
 if(store.candidate(token,pixels)!=FrameStatus::ok||store.confirmed_view(view,cv,seq)!=FrameStatus::ok||view.size()!=pixels.size()) {
  (void)store.discard(token);cache.painted_sequence=0;cache.record_damage(0,0,true,nullptr,0);return failed(FrameStatus::stale_token);
 }
 // Si el candidato trae el cuadro anterior al confirmado, solo difieren en el
 // dano entre los dos: se copian esas cajas y no el cuadro entero.
 if(const auto* aged=cache.age_damage(holds,seq)) {
  const std::size_t stride=std::size_t(cv.width)*4;
  for(int k=0;k<aged->count;++k) {
   const auto& b=aged->boxes[k];
   for(int y=b.t;y<b.b;++y)std::memcpy(pixels.data()+std::size_t(y)*stride+std::size_t(b.l)*4,view.data()+std::size_t(y)*stride+std::size_t(b.l)*4,std::size_t(b.r-b.l)*4);
  }
 } else std::memcpy(pixels.data(),view.data(),pixels.size());
 const std::uint64_t from=seq;
 if(auto s=store.commit(token);s!=FrameStatus::ok) {(void)store.discard(token);cache.record_damage(0,0,true,nullptr,0);return failed(s);}
 Result r=cache.painted;
 if(store.confirmed_view(view,cv,seq)==FrameStatus::ok) cache.painted_sequence=seq; else cache.painted_sequence=0;
 cache.record_damage(from,cache.painted_sequence,false,nullptr,0);
 ++cache.repeats;
 const auto now=std::chrono::steady_clock::now();
 r.preparation_ns=std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now-started).count());r.composition_ns=0;
 r.plan_reused=true;r.paint_repeated=true;r.partial_paint=false;r.damage_left=r.damage_top=r.damage_right=r.damage_bottom=0;
 r.damage_boxes=0;r.damage_pixels=0;r.damage_verified=false;r.damage_mismatch=false;r.damage_aged=false;
 return r;
}
// T4.9: memoria de los filtros de fondo guardados entre cuadros.
inline std::uint64_t kept_backdrop_budget=std::uint64_t(64)<<20;
inline unsigned long long kept_backdrop_hits=0; // para pruebas
// Pinta un filtro de fondo en la parte de su caja que cae en la ventana: lee de
// `here` (y de `below` si es el del propio elemento) o de lo guardado, y
// sustituye el destino segun la cobertura de su forma y sus recortes, que es la
// de un relleno (sin tramos, pixel a pixel, en el oraculo). Con `store`, deja en el los pixeles filtrados. Falso si se cancelo.
template<class Draw> AETHER_KERNEL_NOINLINE bool paint_backdrop(const Draw& draw,const backdrop::View& here,const backdrop::View& below,std::uint8_t* target,
 int width,int height,const damage::Box& own,const damage::Box& window,bool spans,const backdrop::Kept* kept,backdrop::Kept* store,prep::Cancellation* cancel,
 std::uint64_t& sampled,std::uint64_t& joint) {
 const Rect r=draw.rect;
 const damage::Box box=damage::meet(own,window);
 const auto covered=[&](int x,int y) {
  const auto b=intersect(r,{double(x),double(y),double(x)+1,double(y)+1});
  const double a=rounded(draw.clip)&&!central(b,draw.clip)?joint_area(draw,b,joint):
   draw.elliptic?corners_area(r,draw.original,corners_of(draw.corners),x,y,sampled):
   draw.radius>0?rounded_area(r,draw.original,draw.radius,x,y,sampled):area(r,x,y);
  return byte(std::clamp(a,0.0,1.0));
 };
 // Fila y del resultado: `row` tiene los pixeles de las columnas de `own`.
 const auto blend=[&](int y,const std::uint8_t* row) {
  if(y<box.t||y>=box.b)return;
  auto* to=target+std::size_t(y-here.box.t)*here.stride;
  const auto put=[&](int x){const unsigned c=covered(x,y);if(c)backdrop::replace(to+std::size_t(x-here.box.l)*4,row+std::size_t(x-own.l)*4,c);};
  Span f=spans?full_pixels(r,y,{box.l,box.r}):Span{};
  if(some(f)&&rounded(draw.clip))f=clip_central_pixels(draw.clip,y,f);
  if(some(f)&&draw.radius>0)f=central_pixels(draw.original,draw.radius,y,f);
  if(some(f)&&draw.elliptic)f=corners_central(draw.original,corners_of(draw.corners),y,f);
  if(!some(f))f={box.r,box.r};
  for(int x=box.l;x<f.a;++x)put(x);
  if(some(f))std::memcpy(to+std::size_t(f.a-here.box.l)*4,row+std::size_t(f.a-own.l)*4,std::size_t(f.b-f.a)*4);
  for(int x=f.b;x<box.r;++x)put(x);
 };
 const std::size_t row_bytes=std::size_t(own.r-own.l)*4;
 if(kept) {
  for(int y=box.t;y<box.b;++y){if(cancelled(cancel))return false;blend(y,kept->pixels.data()+std::size_t(y-own.t)*row_bytes);}
  return true;
 }
 if(store)store->pixels.resize(row_bytes*std::size_t(own.b-own.t));
 std::vector<std::uint8_t> scratch;
 const auto read=[&](int y,int a,int b,std::uint8_t* to) {
  if(draw.backdrop->below_layer)backdrop::read_over(here,below,y,a,b,to,scratch);
  else backdrop::read_row(here,y,a,b,to);
 };
 return backdrop::run(draw.backdrop->plan,width,height,{own.l,own.t,own.r,own.b},read,[&](int y,const std::uint8_t* row) {
  if(cancelled(cancel))return false;
  if(store)std::memcpy(store->pixels.data()+std::size_t(y-own.t)*row_bytes,row,row_bytes);
  blend(y,row);return true;
 });
}
template<class ClipPolicy,class Storage> Result render_frame(Storage storage,typename Storage::Store& store,const typename Storage::PreparedFrame& frame,
 const std::span<const std::shared_ptr<const typename Storage::Mask>>* masks, prep::Cancellation* cancel,
 const resolved::BackendCapabilities* requested) noexcept {
 // Capacidades de este cuadro: las de la CPU, o mas estrechas si quien llama lo pide.
 const resolved::BackendCapabilities caps=requested?resolved::narrow(cpu_capabilities,*requested):cpu_capabilities;
 using Gradient=typename Storage::Gradient;
 const auto started=std::chrono::steady_clock::now();
 const bool spans=span_raster(storage);
 Viewport v;
 if(auto s=store.current_viewport(v);s!=FrameStatus::ok) return failed(s);
 if(!caps.admits_dpi(double(v.dpi))) {Result r{Status::unsupported};r.refused=Refusal::dpi;return r;}
 if(!v.width || !v.height) return failed(FrameStatus::suspended);
 // FrameStore owns validation of viewport and its 64 MiB per-surface limit.
 std::uint64_t work=std::uint64_t(v.width)*std::uint64_t(v.height);
 const std::uint64_t limit=work_limit(work);
 if(work>limit) {Result r{Status::limit_exceeded};r.cost.exceeded=CostKind::target_pixels;r.cost.limit=limit;return r;}
 // Integrales de borde de sombras guardadas entre cuadros (solo por tramos).
 ShadowAxisCache* shadow_cache=nullptr;
 if constexpr(std::is_same_v<std::remove_cvref_t<decltype(store)>,FrameStore>) if(spans) shadow_cache=begin_shadow_cache(store);
 std::size_t index=0;
 std::uint64_t sampled_pixels=0,inner_sampled_pixels=0,joint_sampled_pixels=0;
 try {
  if(cancelled(cancel)) return {Status::cancelled};
  FramePlan<Storage> plan_local(storage);
  plan_local.cost.counts[unsigned(CostKind::target_pixels)]=work; // borrar el objetivo: un pixel, una unidad
  plan_local.cost.limit=limit;
  FramePlan<Storage>* plan_ptr=&plan_local;
  Result planned{};
  bool from_resolved=false,reused_plan=false;
  PlanCache<ClipPolicy,Storage>* plan_cache=nullptr;
  // El plan anterior (T2.5) no sobrevive a esta llamada: sus punteros apuntan a
  // un cuadro preparado que quien llama solo garantiza durante ella.
  struct ReleasePrevious {PlanCache<ClipPolicy,Storage>** cache;~ReleasePrevious(){if(*cache)(*cache)->previous.reset();}} release_previous{&plan_cache};
  const void* mask_data=masks?static_cast<const void*>(masks->data()):nullptr;
  const std::size_t mask_count=masks?masks->size():0;
  std::uint64_t identity=0;
#ifndef AETHER_RESOLVED_PLAN
  if constexpr(requires(const Storage& st){st.frame_identity();} && std::is_same_v<std::remove_cvref_t<decltype(store)>,FrameStore>) {
   identity=storage.frame_identity();
   if(spans&&identity) {
    plan_cache=begin_plan_cache<ClipPolicy,Storage>(store);
    if(plan_cache&&plan_cache->matches(identity,v,mask_data,mask_count,caps)) {
     plan_ptr=&*plan_cache->plan;index=plan_cache->index;work=plan_cache->work;reused_plan=true;++plan_cache->hits;
    } else if(plan_cache) {
     // T2.5: el plan anterior se guarda para comparar si su cuadro preparado
     // sigue vivo (quien llama lo dice con previous_identity) y se pinto.
     std::uint64_t previous_identity=0;
     if constexpr(requires(const Storage& st){st.previous_identity();}) previous_identity=storage.previous_identity();
     if(previous_identity&&plan_cache->plan&&plan_cache->identity==previous_identity&&plan_cache->painted_sequence)plan_cache->keep_previous();
     plan_cache->drop();
    }
   }
  }
#endif
#ifdef AETHER_RESOLVED_PLAN
  // El plan sale del cuadro resuelto. `lowered` vive hasta el final: la lista
  // de dibujo apunta a sus comandos. Si el cuadro no se resuelve o no se
  // puede leer, decide la via de eventos.
  resolved_plan::Lowered lowered;
  if constexpr(std::is_same_v<typename Storage::PreparedFrame,preparation::PreparedFrame>) {
   if(resolved_plan::build(frame,std::uint32_t(v.width),std::uint32_t(v.height),double(v.dpi),lowered)) {
    from_resolved=true;
#ifdef AETHER_RESOLVED_SHADOW
    resolved_shadow::check_lowered(frame,lowered);
#endif
    planned=plan_events<ClipPolicy,Storage>(storage,lowered.events,masks,cancel,v,spans,plan_local,index,work,caps);
    if(planned.status==Status::ok) index=frame.events().size();
   }
  }
#endif
  if(!from_resolved&&!reused_plan) planned=plan_frame<ClipPolicy,Storage>(storage,frame,masks,cancel,v,spans,plan_local,index,work,caps);
#ifdef AETHER_RESOLVED_SHADOW
  resolved_shadow::note_plan(frame,plan_local,planned,index,work,from_resolved);
#endif
  if(planned.status!=Status::ok) {planned.cost=plan_local.cost;return planned;}
  if(plan_cache&&!reused_plan) {
   // Se guarda antes de pintar: el plan no depende de como acabe el pintado.
   try {
    plan_cache->plan.emplace(std::move(plan_local));
    plan_cache->identity=identity;plan_cache->width=v.width;plan_cache->height=v.height;plan_cache->dpi=v.dpi;
    plan_cache->masks=mask_data;plan_cache->mask_count=mask_count;plan_cache->caps=caps;plan_cache->index=index;plan_cache->work=work;plan_cache->painted_sequence=0;
    plan_ptr=&*plan_cache->plan;
   } catch(...) {plan_cache->drop();plan_ptr=&plan_local;}
  }
  auto& plan=*plan_ptr;
  auto& draws=plan.draws;const auto& lookup=plan.lookup;
  const auto max_layer_depth=plan.max_layer_depth;const auto surface_bytes=plan.surface_bytes;
  const auto mask_bytes=plan.mask_bytes,glyph_uses=plan.glyph_uses,mask_pixels=plan.mask_pixels,image_bytes=plan.image_bytes,image_uses=plan.image_uses;
  const auto corner_pixels=plan.corner_pixels,inner_corner_pixels=plan.inner_corner_pixels,clip_corner_pixels=plan.clip_corner_pixels;
  if(cancelled(cancel)) return {Status::cancelled,FrameStatus::ok,index,work};
  // Cuadro igual al confirmado (T2.5, dano vacio): el plan es el mismo y el
  // cuadro confirmado es el que se pinto con el. Pintar es determinista dado el
  // plan, asi que se copian sus pixeles en lugar de repintar.
  if constexpr(requires(std::span<const std::uint8_t> view,Viewport cv,std::uint64_t seq){store.confirmed_view(view,cv,seq);}) {
   if(reused_plan&&plan_cache&&plan_cache->painted_sequence) {
    std::span<const std::uint8_t> view;Viewport cv;std::uint64_t seq=0;
    const std::size_t bytes=std::size_t(v.width)*4*std::size_t(v.height);
    if(store.confirmed_view(view,cv,seq)==FrameStatus::ok&&seq==plan_cache->painted_sequence&&cv.width==v.width&&cv.height==v.height
       &&std::memcmp(&cv.dpi,&v.dpi,sizeof v.dpi)==0&&view.size()==bytes)
     return repeat_confirmed(store,*plan_cache,started);
   }
  }
  // T2.5 y T5.2, dano parcial: si el cuadro confirmado es el que se pinto con el
  // plan anterior, mismo objetivo y mismas capacidades, se alinean las dos listas
  // de dibujo y solo se repintan las cajas de los dibujos sin pareja (damage.h);
  // el resto se copia del confirmado.
  std::span<const std::uint8_t> confirmed_pixels;std::uint64_t confirmed_sequence=0;
  damage::Region region;
  bool scrolled=false;ScrollPlan scroll;
  // T4.9: filtros de fondo guardados que siguen valiendo: los del mismo plan, o
  // los del anterior si las dos listas son iguales hasta el filtro incluido.
  // Solo se guarda uno cuyo fondo ya era igual en el cuadro anterior: en una
  // animacion por debajo del filtro guardarlo es trabajo perdido.
  std::size_t steady=0;
  if(plan_cache&&!(plan.backdrops.empty()&&plan_cache->kept_backdrops.empty())) {
   auto& kc=*plan_cache;
   std::size_t head=0;
   if(reused_plan)head=draws.size();
   else if(identity&&kc.previous&&kc.previous_width==v.width&&kc.previous_height==v.height&&
           std::memcmp(&kc.previous_dpi,&v.dpi,sizeof v.dpi)==0&&kc.previous_caps==caps) {
    const auto& before=kc.previous->draws;
    while(head<before.size()&&head<draws.size()&&same_draw(before[head],draws[head]))++head;
   }
   steady=head;
   if(kc.kept_backdrop_identity!=(reused_plan?identity:kc.previous_plan_identity))head=0;
   for(std::size_t e=0;e<kc.kept_backdrops.size();) {
    if(kc.kept_backdrops[e].index<head){++e;continue;}
    kc.kept_backdrop_bytes-=kc.kept_backdrops[e].pixels.size();
    if(e+1!=kc.kept_backdrops.size())kc.kept_backdrops[e]=std::move(kc.kept_backdrops.back());
    kc.kept_backdrops.pop_back();
   }
  }
  if(plan_cache)plan_cache->kept_backdrop_identity=identity;
  const auto ready=[&](std::size_t i){return plan_cache&&plan_cache->find_backdrop(i)!=nullptr;};
  const auto extend=[&](damage::Region& to,const damage::Box* copied){if(!plan.backdrops.empty())backdrop::extend_damage(draws,ready,copied,plan_cache->damage_scratch,to,v.width,v.height);};
  // El scroll por composicion no compensa si los filtros piden el cuadro entero.
  const auto scroll_fits=[&]{extend(scroll.region,&scroll.copy);return !scroll.region.full;};
  if constexpr(requires(std::span<const std::uint8_t> view,Viewport cv,std::uint64_t seq){store.confirmed_view(view,cv,seq);}) {
   if(spans&&!reused_plan&&plan_cache&&plan_cache->previous&&plan_cache->previous_width==v.width&&plan_cache->previous_height==v.height&&
      std::memcmp(&plan_cache->previous_dpi,&v.dpi,sizeof v.dpi)==0&&plan_cache->previous_caps==caps) {
    std::span<const std::uint8_t> view;Viewport cv;std::uint64_t seq=0;
    const std::size_t bytes=std::size_t(v.width)*4*std::size_t(v.height);
    if(store.confirmed_view(view,cv,seq)==FrameStatus::ok&&seq==plan_cache->previous_sequence&&cv.width==v.width&&cv.height==v.height&&
       std::memcmp(&cv.dpi,&v.dpi,sizeof v.dpi)==0&&view.size()==bytes) {
     const auto& before=plan_cache->previous->draws;
     auto& ka=plan_cache->damage_before;auto& kb=plan_cache->damage_after;auto& scratch=plan_cache->damage_scratch;
     damage_keys(before,v.width,v.height,ka);damage_keys(draws,v.width,v.height,kb);
     const std::uint64_t frame_pixels=std::uint64_t(v.width)*std::uint64_t(v.height);
     const bool may_scroll=!damage_no_scroll&&!scroll_disabled_by_env();
     // T5.4: si un bloque se movio entero, copiarlo movido puede repintar menos.
     // Si el cuadro anterior se compuso, se prueba primero y, si repinta menos de
     // 1/16 del cuadro, no se calcula el dano normal (en una lista larga que se
     // mueve entera, ese calculo cuesta mas que el repintado que queda).
     bool tried=false;
     if(may_scroll&&plan_cache->scroll_hint&&!damage_force_scroll) {
      tried=true;
      if(scroll_between(before,draws,v.width,v.height,ka,kb,scratch,scroll)&&scroll_fits()&&scroll.region.pixels*16<frame_pixels){region=scroll.region;scrolled=true;}
     }
     if(!scrolled) {
      damage_compare(before,draws,v.width,v.height,ka,kb,scratch,region);
      extend(region,nullptr);
      // Si no, solo merece la pena si el dano normal es grande (1/16 del cuadro o mas).
      if(may_scroll&&!tried&&(region.full||region.pixels*16>=frame_pixels||(damage_force_scroll&&region.pixels>0))&&
         scroll_between(before,draws,v.width,v.height,ka,kb,scratch,scroll)&&scroll_fits()) {
       const std::uint64_t normal=region.full?frame_pixels:region.pixels;
       if(damage_force_scroll||scroll.region.pixels+damage::area(scroll.copy)/8<normal){region=scroll.region;scrolled=true;}
      }
     }
     plan_cache->scroll_hint=scrolled;
     if(!region.full){confirmed_pixels=view;confirmed_sequence=seq;if(damage_drop_boxes)region.count=0;}
    }
   }
  }
  const bool partial=!confirmed_pixels.empty();
  // T5.3: tabla de capas del plan nuevo y capas guardadas que siguen valiendo.
  bool keep_layers=false;bool kept_used=false;
  if(spans&&plan_cache) {
   auto& kc=*plan_cache;
   if(!(kc.plan&&plan_ptr==&*kc.plan&&identity!=0)||kept_layers_disabled())kc.drop_kept();
   else {
    keep_layers=true;++kc.kept_frame;
    // Capas con su fin, su caja (la que el pintado calcula: union de los
    // rectangulos de sus dibujos, [floor, ceil), dentro del objetivo) y cuantos
    // dibujos pintan dentro. La union se hereda de las capas interiores.
    auto& ls=kc.layer_spans;ls.clear();kc.span_of.assign(draws.size(),-1);kc.span_stack.clear();
    for(std::size_t i=0;i<draws.size();++i) {
     const auto& d=draws[i];
     if(d.layer_event==1) {
      kc.span_of[i]=int(ls.size());kc.span_stack.push_back(ls.size());
      typename PlanCache<ClipPolicy,Storage>::LayerSpan span{};span.begin=i;span.end=i;span.l=v.width;span.t=v.height;ls.push_back(span);continue;
     }
     if(d.layer_event==-1) {
      if(kc.span_stack.empty())continue;
      auto& c=ls[kc.span_stack.back()];kc.span_stack.pop_back();c.end=i;
      const int* lb=draws[c.begin].layer_box;c.box={lb[0],lb[1],lb[2],lb[3]};
      if(!kc.span_stack.empty()) {
       auto& p=ls[kc.span_stack.back()];
       p.l=std::min(p.l,c.l);p.t=std::min(p.t,c.t);p.r=std::max(p.r,c.r);p.b=std::max(p.b,c.b);p.content+=c.content;
      }
      continue;
     }
     if(kc.span_stack.empty())continue;
     auto& p=ls[kc.span_stack.back()];
     p.l=std::min(p.l,d.rect.l);p.t=std::min(p.t,d.rect.t);p.r=std::max(p.r,d.rect.r);p.b=std::max(p.b,d.rect.b);++p.content;
     if(d.backdrop&&d.backdrop->below_layer)p.reads_below=true; // T4.9: su contenido depende de lo de debajo
    }
    // Capa sin cierre: no se guarda ni se usa.
    for(const auto open:kc.span_stack)kc.span_of[ls[open].begin]=-1;
    // Las guardadas siguen valiendo si el plan es el mismo, o si el plan
    // anterior (vivo) es el suyo y el nuevo trae una capa con los mismos
    // dibujos dentro (la opacidad de la propia capa puede cambiar).
    const auto unclosed=[&](std::size_t begin){return kc.span_of[begin]<0;};
    if(reused_plan&&kc.kept_identity==identity) {
     for(std::size_t e=0;e<kc.kept_layers.size();) {
      auto& entry=kc.kept_layers[e];
      if(entry.begin<draws.size()&&!unclosed(entry.begin)&&ls[std::size_t(kc.span_of[entry.begin])].end==entry.end) {
       entry.span=kc.span_of[entry.begin];ls[std::size_t(entry.span)].kept=int(e);++e;
      } else {kc.kept_bytes-=entry.pixels.size();entry=std::move(kc.kept_layers.back());kc.kept_layers.pop_back();}
     }
    } else if(!kc.kept_layers.empty()&&kc.previous&&kc.kept_identity==kc.previous_plan_identity&&kc.previous_width==v.width&&kc.previous_height==v.height&&
              std::memcmp(&kc.previous_dpi,&v.dpi,sizeof v.dpi)==0&&kc.previous_caps==caps) {
     const auto& before=kc.previous->draws;
     for(std::size_t e=0;e<kc.kept_layers.size();) {
      auto& entry=kc.kept_layers[e];
      const std::size_t length=entry.end-entry.begin;
      int found=-1;
      if(entry.end<before.size())
       for(std::size_t s=0;s<ls.size()&&found<0;++s) {
        const auto& span=ls[s];
        if(span.kept>=0||span.end-span.begin!=length||unclosed(span.begin)||!(span.box.l==entry.box.l&&span.box.t==entry.box.t&&span.box.r==entry.box.r&&span.box.b==entry.box.b))continue;
        bool same=true;
        for(std::size_t k=1;k<length&&same;++k)same=same_draw(before[entry.begin+k],draws[span.begin+k]);
        if(same)found=int(s);
       }
      // T5.4, segundo paso: la misma capa movida un numero entero de pixeles
      // (scroll), con sus dibujos movidos igual (same_draw_shifted pinta los
      // mismos pixeles movidos) y la caja entera dentro del objetivo en los dos
      // cuadros (sin recortar, el contenido guardado es el de la caja entera).
      const auto inside=[&](const damage::Box& b){return b.l>0&&b.t>0&&b.r<int(v.width)&&b.b<int(v.height);};
      if(found<0&&entry.end<before.size()&&inside(entry.box))
       for(std::size_t s=0;s<ls.size()&&found<0;++s) {
        const auto& span=ls[s];
        if(span.kept>=0||span.end-span.begin!=length||unclosed(span.begin)||!inside(span.box)||
           span.box.r-span.box.l!=entry.box.r-entry.box.l||span.box.b-span.box.t!=entry.box.b-entry.box.t)continue;
        const double dx=double(span.box.l-entry.box.l),dy=double(span.box.t-entry.box.t);
        if(dx==0&&dy==0)continue;
        bool same=true;
        // Tambien la parte visible: un contenedor con borde fraccionario puede cortar
        // el dibujo en su sitio nuevo sin que la caja en pixeles cambie de tamano.
        for(std::size_t k=1;k<length&&same;++k){const auto& a=before[entry.begin+k];const auto& b=draws[span.begin+k];
         same=same_draw_shifted(a,b,dx,dy)&&(a.layer_event!=0||shifted_rect(a.rect,b.rect,dx,dy));}
        if(same){found=int(s);entry.box=span.box;++kept_layer_moved;}
       }
      if(found>=0){entry.begin=ls[std::size_t(found)].begin;entry.end=ls[std::size_t(found)].end;entry.span=found;ls[std::size_t(found)].kept=int(e);++e;}
      else {try{kc.note_churn(entry.box);}catch(...){}kc.kept_bytes-=entry.pixels.size();entry=std::move(kc.kept_layers.back());kc.kept_layers.pop_back();}
     }
    } else kc.drop_kept();
    for(auto& span:ls)span.kept=-1;
    for(std::size_t e=0;e<kc.kept_layers.size();++e)ls[std::size_t(kc.kept_layers[e].span)].kept=int(e);
    kc.kept_identity=identity;
   }
  }
  // Ventanas de pintado: las cajas de dano, o el objetivo entero.
  damage::Box windows[damage::max_boxes];int window_count=0;
  if(partial){for(int k=0;k<region.count;++k)windows[window_count++]=region.boxes[k];}
  else windows[window_count++]={0,0,v.width,v.height};
  bool damage_checked=false,damage_mismatch=false,damage_aged=false;
  auto layers=storage.layers(max_layer_depth);
  for(std::size_t d=0;d<layers.size();++d) {
   if(cancelled(cancel))return {Status::cancelled,FrameStatus::ok,index,work};
   layers[d].resize(std::size_t(d<plan.layer_bytes.size()?plan.layer_bytes[d]:surface_bytes));
  }
  const auto prepared_at=std::chrono::steady_clock::now();
  typename Storage::Store::Token token;
  // La superficie se borra entera justo debajo, asi que si el almacen puede
  // reutilizar los pixeles de un cuadro anterior no hace falta que los borre.
  FrameStatus prepared_status;std::uint64_t holds=0;
  if constexpr(requires(std::uint64_t h){ store.prepare_for_overwrite(token,h); }) prepared_status=store.prepare_for_overwrite(token,holds);
  else if constexpr(requires { store.prepare_for_overwrite(token); }) prepared_status=store.prepare_for_overwrite(token);
  else prepared_status=store.prepare(token);
  if(auto s=prepared_status;s!=FrameStatus::ok) return failed(s);
  Guard<typename Storage::Store> guard{store,token};
  {
   std::span<std::uint8_t> pixels;
   if(auto s=store.candidate(token,pixels);s!=FrameStatus::ok) return failed(s);
   const auto stride=std::size_t(v.width)*4;
   // Caja de pixeles que no hace falta borrar: la de un relleno opaco de la
   // superficie raiz (fuera de toda capa) que el camino por tramos escribe con
   // blend_span y sa=255, es decir, con un valor que no depende del pixel previo.
   // Todo lo que pasa despues sobre un pixel raiz es funcion de su valor (mezcla
   // o composicion de capa), asi que tras esa escritura el resultado es el mismo
   // tanto si el pixel se borro como si no. Son las filas y columnas enteras que
   // full_pixels da para ese rectangulo. Se elige la caja mayor; el oraculo
   // (spans falso) borra siempre la superficie entera.
   int keep[4]{0,0,0,0};
   if(spans) {
    std::uint64_t best=0;int depth=0;
    for(const auto& d:draws) {
     if(d.layer_event==1){++depth;continue;}
     if(d.layer_event==-1){--depth;continue;}
     if(d.backdrop)break; // T4.9: lee lo de debajo, que tiene que estar borrado
     if(depth!=0||d.gradient||d.mask||d.border||d.shadow||d.image||d.radius>0||d.elliptic||rounded(d.clip)||byte(d.color.a)!=255)continue;
     if(d.inner.r>d.inner.l&&d.inner.b>d.inner.t)continue;
     const Rect r=d.rect;
     if(!(r.l<r.r&&r.t<r.b))continue;
     const int bx0=int(std::clamp(std::ceil(r.l),0.0,double(v.width))),bx1=int(std::clamp(std::floor(r.r),0.0,double(v.width)));
     const int by0=int(std::clamp(std::ceil(r.t),0.0,double(v.height))),by1=int(std::clamp(std::floor(r.b),0.0,double(v.height)));
     if(bx1<=bx0||by1<=by0)continue;
     const std::uint64_t area=std::uint64_t(bx1-bx0)*std::uint64_t(by1-by0);
     if(area>best){best=area;keep[0]=bx0;keep[1]=by0;keep[2]=bx1;keep[3]=by1;}
    }
   }
   // Dano parcial: se parte del cuadro confirmado (otro bufer del FrameStore) y
   // cada ventana se borra y se repinta entera, recortando filas y columnas.
   // Edad del bufer: si el candidato trae el cuadro anterior al confirmado y se
   // sabe su dano, se repinta la union de los dos danos y no se copia nada.
   bool aged=false;
   if(partial&&plan_cache&&!damage_ignore_age&&!scrolled) {
    if(const auto* last=plan_cache->age_damage(holds,confirmed_sequence)) {
     auto& pending=plan_cache->damage_scratch.pending;pending.clear();
     for(int k=0;k<region.count;++k)damage::add_box(pending,region.boxes[k]);
     for(int k=0;k<last->count;++k)damage::add_box(pending,last->boxes[k]);
     damage::Region both;damage::finish(pending,both,v.width,v.height);
     extend(both,nullptr);
     window_count=0;
     if(both.full)windows[window_count++]={0,0,v.width,v.height};
     else for(int k=0;k<both.count;++k)windows[window_count++]=both.boxes[k];
     aged=true;damage_aged=true;
    }
   }
   if(partial&&!aged)std::memcpy(pixels.data(),confirmed_pixels.data(),pixels.size());
   // T5.4: la caja de copia viene del confirmado desplazado (otro bufer, sin solape).
   if(partial&&scrolled) {
    const auto& c=scroll.copy;
    const std::size_t row_bytes=std::size_t(c.r-c.l)*4;
    for(int y=c.t;y<c.b;++y)
     std::memcpy(pixels.data()+std::size_t(y)*stride+std::size_t(c.l)*4,confirmed_pixels.data()+std::size_t(y-scroll.dy)*stride+std::size_t(c.l-scroll.dx)*4,row_bytes);
   }
   // Una pasada de pintado sobre la ventana [l,r)x[t,b) de target. Fuera de la
   // ventana no escribe nada; dentro, el resultado es el del cuadro entero,
   // porque cada pixel es el pliegue ordenado de las operaciones que lo tocan.
   // T5.3: guarda la capa que empieza en begin si merece la pena (contenido y
   // area minimos), su caja de pintado no quedo recortada por la ventana y cabe
   // en el presupuesto; si no cabe, se sueltan antes las guardadas menos usadas
   // que no se usaron en este cuadro. Sin memoria, simplemente no se guarda.
   const auto keep_layer=[&](std::size_t begin,const int* box,std::span<const std::uint8_t> source) {
    auto& kc=*plan_cache;const int s=kc.span_of[begin];
    if(s<0)return;
    auto& span=kc.layer_spans[std::size_t(s)];
    if(span.kept>=0||span.content<min_kept_content||span.reads_below)return;
    if(box[0]!=span.box.l||box[1]!=span.box.t||box[2]!=span.box.r||box[3]!=span.box.b)return;
    const std::uint64_t area=damage::area(span.box);
    if(area<min_kept_area||kc.churning(span.box))return;
    const std::uint64_t bytes=area*4;
    if(bytes>kept_layer_budget/2)return;
    while(kc.kept_bytes+bytes>kept_layer_budget) {
     std::size_t oldest=kc.kept_layers.size();
     for(std::size_t e=0;e<kc.kept_layers.size();++e)
      if(kc.kept_layers[e].used<kc.kept_frame&&(oldest==kc.kept_layers.size()||kc.kept_layers[e].used<kc.kept_layers[oldest].used))oldest=e;
     if(oldest==kc.kept_layers.size())return;
     kc.layer_spans[std::size_t(kc.kept_layers[oldest].span)].kept=-1;kc.kept_bytes-=kc.kept_layers[oldest].pixels.size();
     if(oldest+1!=kc.kept_layers.size()) {
      kc.kept_layers[oldest]=std::move(kc.kept_layers.back());
      kc.layer_spans[std::size_t(kc.kept_layers[oldest].span)].kept=int(oldest);
     }
     kc.kept_layers.pop_back();++kc.kept_evictions;++kept_layer_evictions;
    }
    try {
     typename PlanCache<ClipPolicy,Storage>::KeptLayer entry;
     entry.begin=span.begin;entry.end=span.end;entry.box=span.box;entry.used=kc.kept_frame;entry.span=s;
     entry.pixels.resize(std::size_t(bytes));
     // El bufer de la capa tiene su origen en la caja (span.box), con paso row.
     std::memcpy(entry.pixels.data(),source.data(),std::size_t(bytes));
     kc.kept_layers.push_back(std::move(entry));
    } catch(...) {return;}
    span.kept=int(kc.kept_layers.size()-1);kc.kept_bytes+=bytes;++kc.kept_stores;++kept_layer_stores;
   };
   // use_kept: usar y guardar capas (T5.3); la pasada de verificacion no lo hace.
   const auto paint_pass=[&](std::span<std::uint8_t> target,const damage::Box& window,bool use_kept)->Result {
   std::span<std::uint8_t> pixels=target;
   const int window_left=window.l,window_top=window.t,window_right=window.r,window_bottom=window.b;
   for(int y=window_top;y<window_bottom;++y) {
    if(cancelled(cancel)) return {Status::cancelled,FrameStatus::ok,index,work};
    auto* const row=pixels.data()+std::size_t(y)*stride;
    const auto clear=[&](int a,int b){if(b>a)std::fill_n(row+std::size_t(a)*4,std::size_t(b-a)*4,std::uint8_t(0));};
    if(y>=keep[1]&&y<keep[3]) {
     clear(window_left,std::min(keep[0],window_right));
     clear(std::max(keep[2],window_left),window_right);
    } else clear(window_left,window_right);
   }
   const auto root_pixels=pixels;
   auto alphas=storage.template vector<unsigned>();alphas.reserve(max_layer_depth);
   // Caja de lo que se pinta dentro de cada capa de opacidad. Fuera de ella la
   // capa vale 0 y componerla es la identidad, asi que basta limpiar y componer
   // la caja. El oraculo limpia y compone la superficie entera.
   int layer_boxes[9][4]{};
   std::size_t layer_begin[9]{};
   // T5.3: el bufer en el que se pinta tiene origen (tx0, ty0) y paso tstride:
   // el objetivo entero, o la caja de la capa abierta (layer_box de su comienzo).
   int tx0=0,ty0=0;std::size_t tstride=stride;
   int origins[9][2]{};std::size_t strides[9]{};
   // Tintas de glifo: para un color (alfa y canales) y cada valor de mascara,
   // sa=mul(alfa,mascara) y los canales mul(canal,sa) que blend_pixel recibe.
   // Se calculan una vez por color y se reutilizan entre glifos del cuadro; los
   // bytes que salen son los mismos que con el calculo por pixel.
   struct GlyphInk {bool ready{};unsigned key{};std::uint8_t sa[256],c0[256],c1[256],c2[256];};
   GlyphInk inks[4];unsigned next_ink=0;
   const auto ink_for=[&](unsigned a,const unsigned* ch)->const GlyphInk& {
    const unsigned key=(a<<24)|(ch[0]<<16)|(ch[1]<<8)|ch[2];
    for(auto& k:inks)if(k.ready&&k.key==key)return k;
    auto& k=inks[next_ink++%4];k.ready=true;k.key=key;
    for(unsigned m=0;m<256;++m){const unsigned sa=mul(a,m);k.sa[m]=std::uint8_t(sa);k.c0[m]=std::uint8_t(mul(ch[0],sa));k.c1[m]=std::uint8_t(mul(ch[1],sa));k.c2[m]=std::uint8_t(mul(ch[2],sa));}
    return k;
   };
   // T4.2, undecimo paso: tablas de sombra compartidas por dibujos iguales en
   // coordenadas locales; las de la ultima que las usa se sueltan al pasar al
   // siguiente dibujo.
   using SharedTables=rounded_shadow::Tables<decltype(storage.template vector<double>()),decltype(storage.template vector<int>())>;
   std::optional<SharedTables> shared_tables[max_shadow_slots];int release_slot=-1;
   // T4.2, decimoctavo paso: sumas recordadas de interior de banda con capas.
   LayeredBandMemo layered_memo[128];
   for(std::size_t draw_index=0;draw_index<draws.size();++draw_index) {
    if(release_slot>=0){shared_tables[release_slot].reset();release_slot=-1;}
    const auto& draw=draws[draw_index];
    index=draw.index;
    if(cancelled(cancel)) return {Status::cancelled,FrameStatus::ok,index,work};
    if(draw.layer_event==1) {
     // T5.3: capa guardada con los mismos dibujos dentro: se compone lo guardado
     // con la opacidad de este cuadro, en la parte de su caja dentro de la ventana,
     // con la misma cuenta que el cierre de capa, y se salta su contenido.
     if(use_kept&&keep_layers) {
      auto& kc=*plan_cache;const int s=kc.span_of[draw_index];
      if(s>=0&&kc.layer_spans[std::size_t(s)].kept>=0) {
       auto& entry=kc.kept_layers[std::size_t(kc.layer_spans[std::size_t(s)].kept)];
       const int l=std::max(entry.box.l,window_left),r=std::min(entry.box.r,window_right),t=std::max(entry.box.t,window_top),b=std::min(entry.box.b,window_bottom);
       const std::size_t kept_stride=std::size_t(entry.box.r-entry.box.l)*4;
       const LayerComposite composite(byte(draw.layer_opacity));
       for(int y=t;y<b;++y){
        if(cancelled(cancel))return {Status::cancelled,FrameStatus::ok,index,work};
        const std::uint8_t* src=entry.pixels.data()+std::size_t(y-entry.box.t)*kept_stride+std::size_t(l-entry.box.l)*4;
        std::uint8_t* dst=pixels.data()+std::size_t(y-ty0)*tstride+std::size_t(l-tx0)*4;
        if(r>l)composite.row(src,dst,r-l);
       }
       entry.used=kc.kept_frame;++kc.kept_hits;++kept_layer_hits;kept_used=true;
       draw_index=entry.end;continue;
      }
     }
     layer_begin[std::min<std::size_t>(alphas.size(),8)]=draw_index;
     int* box=layer_boxes[std::min<std::size_t>(alphas.size(),8)];
     // Caja de la capa en el objetivo: la que el plan guarda (union de sus
     // dibujos con tramos, el objetivo entero en el oraculo). Su bufer la cubre.
     const int* full=draw.layer_box;
     for(int k=0;k<4;++k)box[k]=full[k];
     // Fuera de la ventana de pintado no se pinta nada, asi que la capa tampoco.
     box[0]=std::clamp(box[0],window_left,window_right);box[2]=std::clamp(box[2],box[0],window_right);
     box[1]=std::clamp(box[1],window_top,window_bottom);box[3]=std::clamp(box[3],box[1],window_bottom);
     {auto* o=origins[std::min<std::size_t>(alphas.size(),8)];o[0]=tx0;o[1]=ty0;strides[std::min<std::size_t>(alphas.size(),8)]=tstride;}
     pixels=layers[alphas.size()];alphas.push_back(byte(draw.layer_opacity));
     tx0=full[0];ty0=full[1];tstride=std::size_t(full[2]-full[0])*4;
     for(int y=box[1];y<box[3];++y){
      if(cancelled(cancel))return {Status::cancelled,FrameStatus::ok,index,work};
      std::fill_n(pixels.data()+std::size_t(y-ty0)*tstride+std::size_t(box[0]-tx0)*4,std::size_t(box[2]-box[0])*4,std::uint8_t(0));
     }
     continue;
    }
    if(draw.layer_event==-1) {
     const auto source=pixels;const auto opacity=alphas.back();alphas.pop_back();
     const int sx0=tx0,sy0=ty0;const std::size_t sstride=tstride;
     const int* box=layer_boxes[std::min<std::size_t>(alphas.size(),8)];
     // T5.3: guardar el contenido de la capa si se pinto entero en esta ventana.
     if(use_kept&&keep_layers&&alphas.size()<8)keep_layer(layer_begin[alphas.size()],box,source);
     pixels=alphas.empty()?root_pixels:std::span<std::uint8_t>(layers[alphas.size()-1]);
     {const auto* o=origins[std::min<std::size_t>(alphas.size(),8)];tx0=o[0];ty0=o[1];tstride=strides[std::min<std::size_t>(alphas.size(),8)];}
     const LayerComposite composite(opacity);
     for(int y=box[1];y<box[3];++y){
      if(cancelled(cancel))return {Status::cancelled,FrameStatus::ok,index,work};
      const std::uint8_t* src=source.data()+std::size_t(y-sy0)*sstride+std::size_t(box[0]-sx0)*4;
      std::uint8_t* dst=pixels.data()+std::size_t(y-ty0)*tstride+std::size_t(box[0]-tx0)*4;
      if(box[2]>box[0])composite.row(src,dst,box[2]-box[0]);
     }
     continue;
    }
    const auto r=draw.rect;
    const int x0=int(std::floor(r.l)),x1=int(std::ceil(r.r));
    const int y0=int(std::floor(r.t)),y1=int(std::ceil(r.b));
    // Dibujo fuera de la ventana: no toca ningun pixel de esta pasada.
    if(x1<=window_left||x0>=window_right||y1<=window_top||y0>=window_bottom||x1<=x0||y1<=y0)continue;
    if(draw.backdrop) {
     // T4.9: filtro de fondo. La ventana contiene su zona de lectura (extend_damage)
     // o su resultado esta guardado.
     const std::size_t depth=alphas.size();
     const auto view_of=[&](std::size_t d)->backdrop::View {
      if(d==0)return {root_pixels.data(),{0,0,v.width,v.height},stride};
      const int* b=draws[layer_begin[d-1]].layer_box;
      return {layers[d-1].data(),{b[0],b[1],b[2],b[3]},std::size_t(b[2]-b[0])*4};
     };
     const backdrop::View here=view_of(depth),below=draw.backdrop->below_layer?view_of(depth-1):backdrop::View{};
     const damage::Box own{x0,y0,x1,y1};
     const backdrop::Kept* kept=use_kept&&plan_cache?plan_cache->find_backdrop(draw_index):nullptr;
     backdrop::Kept fresh;
     const std::uint64_t kept_size=damage::area(own)*4;
     const bool keep_it=!kept&&use_kept&&plan_cache&&identity!=0&&draw_index<steady&&!kept_layers_disabled()&&plan_cache->kept_backdrop_bytes+kept_size<=kept_backdrop_budget;
     const bool ok=paint_backdrop(draw,here,below,pixels.data(),v.width,v.height,own,window,span_raster(storage),kept,keep_it?&fresh:nullptr,cancel,sampled_pixels,joint_sampled_pixels);
     if(!ok)return {Status::cancelled,FrameStatus::ok,index,work};
     if(keep_it) {
      fresh.index=draw_index;fresh.box=own;
      try {plan_cache->kept_backdrops.push_back(std::move(fresh));plan_cache->kept_backdrop_bytes+=kept_size;} catch(...) {}
     }
     if(kept){kept_used=true;++kept_backdrop_hits;}
     continue;
    }
    // Columnas de la pasada; las tablas por columna siguen relativas a x0.
    const int cx0=std::max(x0,window_left),cx1=std::min(x1,window_right);
    // One reusable-per-draw scratch allocation: <=2*(8192+8192)*8 =256KiB.
    auto scratch=storage.template vector<double>();
    int shadow_skip[2]{0,0};
    const auto nx=std::size_t(x1-x0),ny=std::size_t(y1-y0);
    using RoundTables=rounded_shadow::Tables<decltype(storage.template vector<double>()),decltype(storage.template vector<int>())>;
    std::optional<RoundTables> round;
    RoundTables* rt=nullptr;
    // Origen de las tablas locales (0 si son absolutas).
    const int ox=draw.shadow_local?draw.shadow_ox:0,oy=draw.shadow_local?draw.shadow_oy:0;
    // T4.7: celdas de 1/16 de pixel por columna y por fila (total y parte bajo la
    // caja) y, por fila, el tramo del recorte en cada una de sus 16 subfilas;
    // todo se calcula al primer pixel no central que lo pide.
    auto clip_columns=storage.template vector<double>();auto clip_rows=storage.template vector<double>();
    auto clip_spans=storage.template vector<double>();auto clip_ready=storage.template vector<int>();
    const bool shadow_clipped=draw.shadow && rounded(draw.clip);
    const ShadowClip shadow_clip{&draw.clip};
    if(shadow_clipped&&!draw.round_shadow){clip_columns.resize(34*nx);clip_rows.resize(32*ny);clip_spans.resize(32*ny);clip_ready.assign(nx+ny,0);}
    const auto cell_axis=[&](int i,double low,double high,double a,double b,double el,double eh,double* out)->Status {
     if(cancelled(cancel))return Status::cancelled;
     for(int k=0;k<16;++k) {
      const double lo=std::max(double(i)+double(k)/16,low),hi=std::min(double(i)+double(k+1)/16,high);
      double all=0,part=0;
      if(lo<hi) {
       all=shadow_math::integral_deep(lo,hi,a,b,draw.sigma);
       part=shadow_math::integral_deep(std::max(lo,el),std::min(hi,eh),a,b,draw.sigma);
       if(!shadow_math::bounded(all,hi-lo) || !shadow_math::bounded(part,all))return Status::numeric_error;
       all=std::clamp(all,0.0,hi-lo);part=std::clamp(part,0.0,all);
      }
      out[k]=all;out[16+k]=part;
     }
     return Status::ok;
    };
    // Cobertura del pixel (x,y) no central: suma, sobre las 256 celdas cuyo centro
    // cae en el tramo del recorte de su subfila, de la integral exacta de la
    // sombra en la celda (separable: columna por fila, menos la parte bajo la
    // caja). Por columna se guardan las sumas acumuladas de sus 16 celdas, asi
    // cada subfila suma su tramo con dos restas.
    const auto clipped_shadow=[&](int x,int y,double& covered)->Status {
     const auto cx=std::size_t(x-x0),cy=std::size_t(y-y0);
     double* col=clip_columns.data()+34*cx;double* row=clip_rows.data()+32*cy;double* span=clip_spans.data()+32*cy;
     if(!clip_ready[cx]) {
      double cells[32];
      const Status s=cell_axis(x,r.l,r.r,draw.source.l,draw.source.r,draw.excluded.l,draw.excluded.r,cells);
      if(s!=Status::ok)return s;
      col[0]=0;col[17]=0;
      for(int k=0;k<16;++k){col[k+1]=col[k]+cells[k];col[18+k]=col[17+k]+cells[16+k];}
      clip_ready[cx]=1;
     }
     if(!clip_ready[nx+cy]) {
      const Status s=cell_axis(y,r.t,r.b,draw.source.t,draw.source.b,draw.excluded.t,draw.excluded.b,row);
      if(s!=Status::ok)return s;
      for(int j=0;j<16;++j){const auto t=clip_row_span(draw.clip,double(y)+(j+.5)/16);span[2*j]=t.l;span[2*j+1]=t.r;}
      clip_ready[nx+cy]=1;
     }
     double total=0;
     for(int j=0;j<16;++j) {
      // Celdas i con centro x+(i+.5)/16 dentro de [l,r]: de a hasta b-1.
      const int a=int(std::clamp(std::ceil((span[2*j]-double(x))*16-.5),0.0,16.0));
      const int b=int(std::clamp(std::floor((span[2*j+1]-double(x))*16-.5)+1,0.0,16.0));
      if(a>=b)continue;
      total+=row[j]*(col[b]-col[a])-row[16+j]*(col[17+b]-col[17+a]);
     }
     if(!shadow_math::bounded(total,1))return Status::numeric_error;
     covered=std::clamp(total,0.0,1.0);
     return Status::ok;
    };
    if(draw.shadow) {
     scratch.resize(2*(nx+ny));
     const Status status=shadow_axes(draw.rect,draw.source,draw.excluded,draw.sigma,x0,x1,y0,y1,spans,cancel,shadow_cache,scratch.data(),shadow_skip);
     if(status!=Status::ok)return {status,FrameStatus::ok,index,work};
     if(draw.round_shadow) {
      const bool shared=draw.shadow_slot>=0;
      std::optional<RoundTables>& holder=shared?shared_tables[draw.shadow_slot]:round;
      if(!holder) {
       holder.emplace(storage.template vector<double>(),storage.template vector<double>(),storage.template vector<double>(),
                      storage.template vector<double>(),storage.template vector<double>(),storage.template vector<int>());
       if(draw.shadow_local) {
        // La misma resta que el plan: coordenadas locales con origen (ox,oy).
        const double lx=double(ox),ly=double(oy);
        holder->shape({draw.source.l-lx,draw.source.t-ly,draw.source.r-lx,draw.source.b-ly},draw.shadow_radii,
                      {draw.excluded.l-lx,draw.excluded.t-ly,draw.excluded.r-lx,draw.excluded.b-ly},draw.hole_radii,draw.sigma,
                      {r.l-lx,r.t-ly,r.r-lx,r.b-ly},x0-ox,x1-ox,y0-oy,y1-oy);
       } else if(shadow_clipped)
        holder->shape({draw.source.l,draw.source.t,draw.source.r,draw.source.b},draw.shadow_radii,
                      {draw.excluded.l,draw.excluded.t,draw.excluded.r,draw.excluded.b},draw.hole_radii,draw.sigma,{r.l,r.t,r.r,r.b},x0,x1,y0,y1,shadow_clip);
       else
        holder->shape({draw.source.l,draw.source.t,draw.source.r,draw.source.b},draw.shadow_radii,
                      {draw.excluded.l,draw.excluded.t,draw.excluded.r,draw.excluded.b},draw.hole_radii,draw.sigma,{r.l,r.t,r.r,r.b},x0,x1,y0,y1);
       holder->fill();
       if(shared)holder->remember(storage.template vector<double>(),storage.template vector<int>());
      }
      rt=&*holder;
      if(shared&&draw.shadow_last)release_slot=draw.shadow_slot;
     }
    }
    const bool fractional_mask=std::is_same_v<ClipPolicy,FractionalRectA8Clip> && draw.mask && !integral_rect(draw.rect);
    const unsigned alpha=byte(draw.color.a);
    const unsigned channels[]{byte(draw.color.b),byte(draw.color.g),byte(draw.color.r)};
    // Cuerpo de referencia (oraculo): un pixel, exactamente como siempre.
    const auto pixel=[&](int x,int y)->Status {
      const auto b=intersect(r,{double(x),double(y),double(x)+1,double(y)+1});
      if(draw.gradient) {
       double sums[4]{};
       // Ciclo 03 (§2.2, §2.6): píxel interior — el color es afín sobre el
       // píxel, así que una muestra en el centro iguala la media de 256.
       // El mismo predicado que el pre-paso de cargo. El píxel interior
       // es 1x1 completo, así que scale es 1/256 y sums*scale es la muestra.
       const CurvedClip shape=draw_shape(draw);
       if(gradient_pixel_interior(draw.rect,shape,draw.clip,
                                  *draw.gradient,draw.gradient_rect,x,y)) {
        double sample[4];gradient_sample(*draw.gradient,draw.gradient_rect,x+.5,y+.5,sample);
        for(int c=0;c<4;++c)sums[c]=sample[c]*256;
       } else for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx) {
        const double px=b.l+(sx+.5)*(b.r-b.l)/16,py=b.t+(sy+.5)*(b.b-b.t)/16;
        if(!clip_contains(shape,px,py) ||
           (rounded(draw.clip)&&!clip_contains(draw.clip,px,py)))continue;
        double sample[4];gradient_sample(*draw.gradient,draw.gradient_rect,px,py,sample);
        for(int c=0;c<4;++c)sums[c]+=sample[c];
       }
       const double scale=(b.r-b.l)*(b.b-b.t)/256;
       const unsigned sa=byte(std::clamp(sums[3]*scale,0.0,1.0)),inv=255-sa;
       auto* p=pixels.data()+std::size_t(y-ty0)*tstride+std::size_t(x-tx0)*4;
       for(int c=0;c<3;++c)p[c]=std::uint8_t(std::min(sa,byte(std::clamp(sums[c]*scale,0.0,1.0)))+mul(p[c],inv));
       p[3]=std::uint8_t(sa+mul(p[3],inv));return Status::ok;
      }
      if(draw.mask) {
       const auto& m=*draw.mask;
       const auto mx=std::size_t(double(x)-draw.original.l),my=std::size_t(double(y)-draw.original.t);
       unsigned mask=m.bytes[my*m.stride+mx];
       if constexpr(std::is_same_v<ClipPolicy,FractionalRectA8Clip>) {
        if(fractional_mask)mask=filtered_a8(mask,b);
       }
       if constexpr(GeneralTextStorage<Storage>) {
        // Texto bajo recorte redondeado: misma rejilla 16x16 que joint_area.
        if(rounded(draw.clip) && !central(b,draw.clip)) {
         ++joint_sampled_pixels;unsigned inside=0;
         for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx)
          if(clip_contains(draw.clip,b.l+(sx+.5)*(b.r-b.l)/16,b.t+(sy+.5)*(b.b-b.t)/16))++inside;
         mask=(mask*inside+128)/256;
        }
       }
       const unsigned sa=mul(alpha,mask),inv=255-sa;
       auto* p=pixels.data()+std::size_t(y-ty0)*tstride+std::size_t(x-tx0)*4;
       for(int c=0;c<3;++c)p[c]=std::uint8_t(mul(channels[c],sa)+mul(p[c],inv));
       p[3]=std::uint8_t(sa+mul(p[3],inv));return Status::ok;
      }
      if(draw.border) {
       const bool curved=draw.elliptic;
       const Corners outer_corners=curved?corners_of(draw.corners):Corners{},inner_corners=curved?corners_of(draw.inner_corners):Corners{};
       if(b.l>=draw.inner_original.l && b.r<=draw.inner_original.r && b.t>=draw.inner_original.t && b.b<=draw.inner_original.b &&
          (!curved || outside_corners(b,draw.inner_original,inner_corners)))return Status::ok;
       double sums[4]{};
       // Interior de banda de un lado solido (el mismo predicado que cobra
       // quick_border_pixels): las 256 muestras son de ese lado, asi que se suma
       // su color 256 veces sin buscar el lado de cada muestra.
       // T4.7: un pixel que no es central al recorte redondeado se muestrea
       // entero y cada muestra prueba el recorte.
       const bool clipped=rounded(draw.clip) && !central(b,draw.clip);
       const int band=!clipped && b.l==x && b.r==double(x)+1 && b.t==y && b.b==double(y)+1 &&
          (!curved || some(corners_central(draw.original,outer_corners,y,{x,x+1})))?band_side(draw.original,draw.inner_original,x,y):-1;
       int dots=0; // punteado: lo que da border_math::dot_block en el atajo de banda
       if(band>=0 && (!draw.border->sides[band].present || draw.border->sides[band].style==AETHER_BORDER_STYLE_SOLID)) {
        if(!draw.border->sides[band].present)return Status::ok;
        const auto& s=draw.border->sides[band];
        for(int k=0;k<256;++k){const double a=s.color.a;sums[0]+=s.color.b*a;sums[1]+=s.color.g*a;sums[2]+=s.color.r*a;sums[3]+=a;}
       } else if(band>=0 && draw.border->sides[band].style==AETHER_BORDER_STYLE_DASHED &&
                 dash_straight(draw.dash,band,x,y,draw.displacement_x,draw.displacement_y)) {
        // Lado discontinuo en su tramo recto (dash_band_pixels): 16 columnas
        // o filas encendidas o apagadas, cada una 16 muestras del color.
        const auto& s=draw.border->sides[band];
        const int k=16*dash_columns(*draw.border,draw.dash,band,x,y,draw.displacement_x,draw.displacement_y);
        for(int i=0;i<k;++i){const double a=s.color.a;sums[0]+=s.color.b*a;sums[1]+=s.color.g*a;sums[2]+=s.color.r*a;sums[3]+=a;}
       } else if(band>=0 && draw.border->sides[band].style==AETHER_BORDER_STYLE_DOTTED &&
                 (dots=draw.dot_geo?rounded_dot::block(*draw.dot_geo,*draw.border,band,b.l+(0+.5)*(b.r-b.l)/16-draw.displacement_x,b.l+(15+.5)*(b.r-b.l)/16-draw.displacement_x,
                                                       b.t+(0+.5)*(b.b-b.t)/16-draw.displacement_y,b.t+(15+.5)*(b.b-b.t)/16-draw.displacement_y):
                                   border_math::dot_block(*draw.border,band,b.l+(0+.5)*(b.r-b.l)/16-draw.displacement_x,b.l+(15+.5)*(b.r-b.l)/16-draw.displacement_x,
                                              b.t+(0+.5)*(b.b-b.t)/16-draw.displacement_y,b.t+(15+.5)*(b.b-b.t)/16-draw.displacement_y))>=0) {
        // T4.4, segundo paso: pixel de banda punteado entero dentro de un punto
        // o entero fuera (dash_band_pixels); la misma suma que el oraculo.
        const auto& s=draw.border->sides[band];
        const double a=s.color.a;
        const double tb=std::clamp(double(s.color.b)*1.0,0.0,1.0)*a,tg=std::clamp(double(s.color.g)*1.0,0.0,1.0)*a,tr=std::clamp(double(s.color.r)*1.0,0.0,1.0)*a;
        for(int k=0;k<dots;++k){sums[0]+=tb;sums[1]+=tg;sums[2]+=tr;sums[3]+=a;}
       } else if(band>=0 && border_math::layered(draw.border->sides[band].style)) {
        // T4.4, segundo paso: doble, groove, ridge, inset y outset en interior de
        // banda (dash_band_pixels). El tono de una muestra solo depende de su
        // fila (lados 0 y 2) o de su columna (1 y 3): 16 tonos con la misma
        // posicion que el bucle de muestras y la misma suma, en el mismo orden.
        // T4.2, decimoctavo paso: la suma, recordada por fila o columna, en
        // layered_band_sums.
        layered_band_sums(draw,draw_index,band,b,x,y,layered_memo,sums);
       } else if(draw.dotted && dotted_gap(*draw.border,draw.dot_geo,curved,inner_corners,b.l+(0+.5)*(b.r-b.l)/16-draw.displacement_x,b.l+(15+.5)*(b.r-b.l)/16-draw.displacement_x,
                            b.t+(0+.5)*(b.b-b.t)/16-draw.displacement_y,b.t+(15+.5)*(b.b-b.t)/16-draw.displacement_y)) {
        // T4.4, sexto paso: todos los lados que pueden poseer alguna muestra
        // son punteados y ningun disco de ninguno llega a las muestras del
        // pixel. Ninguna muestra pinta: el pixel queda igual (mul(p,255) == p).
        return Status::ok;
       } else if(double cx=0,cy=0;band>=0 && draw.dot_geo && draw.border->sides[band].present &&
                 draw.border->sides[band].style==AETHER_BORDER_STYLE_DOTTED && draw.dot_geo->sides[std::size_t(band)].rounded &&
                 rounded_dot::only(*draw.dot_geo,band,band%2==0?b.l+(0+.5)*(b.r-b.l)/16-draw.displacement_x:b.t+(0+.5)*(b.b-b.t)/16-draw.displacement_y,
                                   band%2==0?b.l+(15+.5)*(b.r-b.l)/16-draw.displacement_x:b.t+(15+.5)*(b.b-b.t)/16-draw.displacement_y,cx,cy)==1) {
        // T4.4, sexto paso: pixel de banda punteado a caballo de un solo disco.
        // Todas las muestras son del lado band y su prueba es la de ese disco
        // (rounded_dot::only): la distancia al centro se separa en columnas y
        // filas, con las mismas operaciones y el mismo orden de suma que el
        // bucle de muestras.
        single_disk_sums(draw.border->sides[band].color,draw.dot_geo->sides[std::size_t(band)].r2,b,draw.displacement_x,draw.displacement_y,cx,cy,sums);
       } else {
       // T4.4, octavo paso: con radios y fuera del interior de banda, lo que el
       // bucle prueba en cada muestra se decide una vez por pixel cuando es
       // igual en las 256 (mismas muestras extremas que corners_area y
       // rounded_uniform_owner): ninguna muestra cortada por las esquinas
       // exteriores (outer_whole), ninguna dentro de la figura interior
       // (inner_none) y un mismo lado para todas (uniform, -2 si no).
       int box=draw.plain_box;
       if(curved && band<0 && !clipped) {
        box=corner_box(*draw.border,draw.original,draw.inner_original,outer_corners,inner_corners,b.l+(0+.5)*(b.r-b.l)/16,b.l+(15+.5)*(b.r-b.l)/16,
                    b.t+(0+.5)*(b.b-b.t)/16,b.t+(15+.5)*(b.b-b.t)/16,draw.displacement_x,draw.displacement_y,draw.dash);
        // Sin lado en ninguna muestra: el pixel queda igual (mul(p,255) == p).
        if(box==box_no_side)return Status::ok;
       }
       const auto* const sides=draw.border->sides.data();
       // Noveno paso: lado y tono comunes a las 256 muestras; solo queda la
       // cobertura de cada una, fuera de render_frame.
       // Decimo paso: con un lado comun punteado, sus discos (corner_sums).
       if(box>>box_shade_shift)
        corner_sums(draw,b,outer_corners,inner_corners,box,sums);
       else for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx){
        const double px=b.l+(sx+.5)*(b.r-b.l)/16,py=b.t+(sy+.5)*(b.b-b.t)/16;
        if(clipped && !clip_contains(draw.clip,px,py))continue;
        // T4.4, sexto paso: en el interior de banda (band_side) las 256
        // muestras estan dentro del anillo y son del lado band (el mismo
        // argumento que el atajo de banda): sin buscar el lado ni probar las
        // esquinas en cada muestra.
        int side=band;
        if(side<0) {
         if(curved) {
          if(!(box&box_outer_whole) && !corner_inside(draw.original,outer_corners,px,py))continue;
          if(!(box&box_inner_none) && contains(draw.inner_original,0,px,py) && corner_inside(draw.inner_original,inner_corners,px,py))continue;
          side=(box&7)>=2?(box&7)-2:rounded_border_owner(*draw.border,inner_corners,px-draw.displacement_x,py-draw.displacement_y);
         } else {
          if(contains(draw.inner_original,0,px,py))continue;
          side=border_math::owner(*draw.border,px-draw.displacement_x,py-draw.displacement_y);
         }
        }
        if(side<0 || !sides[side].present)continue;
        const auto& s=sides[side];
        if(s.style==AETHER_BORDER_STYLE_DASHED && !(draw.dash?rounded_dash::dash(*draw.dash,side,px-draw.displacement_x,py-draw.displacement_y):
           border_math::dash(*draw.border,side,px-draw.displacement_x,py-draw.displacement_y)))continue;
        const double a=s.color.a;
        if(s.style!=AETHER_BORDER_STYLE_SOLID && s.style!=AETHER_BORDER_STYLE_DASHED) {
         // T4.4: punteado, doble, groove, ridge, inset y outset. Cada muestra
         // pinta o no y lleva su tono. Con radios (tercer paso) el doble y el
         // relieve se parten por contornos redondeados intermedios
         // (border_math::shade_rounded) y (cuarto paso) el punteado son los
         // discos de rounded_dot.
         const double f=s.style==AETHER_BORDER_STYLE_DOTTED && draw.dot_geo?
                          (rounded_dot::paints(*draw.dot_geo,*draw.border,side,px-draw.displacement_x,py-draw.displacement_y)?1.0:0.0):
                        curved?border_math::shade_rounded(*draw.border,side,px-draw.displacement_x,py-draw.displacement_y):
                               border_math::shade(*draw.border,side,px-draw.displacement_x,py-draw.displacement_y);
         if(!(f>0))continue;
         sums[0]+=std::clamp(double(s.color.b)*f,0.0,1.0)*a;sums[1]+=std::clamp(double(s.color.g)*f,0.0,1.0)*a;
         sums[2]+=std::clamp(double(s.color.r)*f,0.0,1.0)*a;sums[3]+=a;continue;
        }
        sums[0]+=s.color.b*a;sums[1]+=s.color.g*a;sums[2]+=s.color.r*a;sums[3]+=a;
       }
       }
       const double scale=(b.r-b.l)*(b.b-b.t)/256;
       const unsigned sa=byte(std::clamp(sums[3]*scale,0.0,1.0)),inv=255-sa;
       auto* p=pixels.data()+std::size_t(y-ty0)*tstride+std::size_t(x-tx0)*4;
       for(int c=0;c<3;++c)p[c]=std::uint8_t(std::min(sa,byte(std::clamp(sums[c]*scale,0.0,1.0)))+mul(p[c],inv));
       p[3]=std::uint8_t(sa+mul(p[3],inv));return Status::ok;
      }
      double covered;
      if(draw.shadow) {
       covered=shadow_math::cover(scratch[x-x0],scratch[2*nx+y-y0],scratch[nx+x-x0],scratch[2*nx+ny+y-y0]);
       bool off=false;
       if(shadow_clipped){const Span c=shadow_clip_central(draw.clip,y,x0,x1);off=x<c.a||x>=c.b;}
       // Tablas locales: el plan comprobo que ningun pixel suma celdas del recorte.
       if(rt && draw.shadow_local)off=false;
       if(rt && off && !rt->needs_cells(x,y,shadow_clip))off=false;
       if(rt && off)covered=rt->clipped_cover(x,y,shadow_clip);
       else if(rt && rt->special_row(y-oy)){
        // Pixel entero dentro de B: cobertura 0 exacta (inside_hole), sin cover.
        const auto in=rt->inside_hole(y-oy);
        covered=x-ox>=in.first&&x-ox<in.second?0.0:rt->cover(x-ox,y-oy,covered,scratch[x-x0],scratch[2*nx+y-y0]);
       }
       if(!shadow_math::bounded(covered,1))return Status::numeric_error;
       if(off && !rt){const Status s=clipped_shadow(x,y,covered);if(s!=Status::ok)return s;}
      } else if(rounded(draw.clip) && !central(b,draw.clip)) {
       covered=joint_area(draw,b,joint_sampled_pixels);
      } else {
      const double outer_area=draw.elliptic?corners_area(r,draw.original,corners_of(draw.corners),x,y,sampled_pixels):
       draw.radius>0?rounded_area(r,draw.original,draw.radius,x,y,sampled_pixels):area(r,x,y);
      const double inner_area=draw.inner_elliptic?corners_area(draw.inner,draw.inner_original,corners_of(draw.inner_corners),x,y,inner_sampled_pixels):
       draw.inner_radius>0?rounded_area(draw.inner,draw.inner_original,draw.inner_radius,x,y,inner_sampled_pixels):area(draw.inner,x,y);
      // Subtract unquantized coverage; only one source-over for the ring.
      covered=outer_area-inner_area;
      }
      if(draw.image) {
       // Muestreo bilineal (S2) sobre texels premultiplicados; el blend es
       // source-over idéntico a la rama de gradiente. La repetición la da el
       // tile siguiente, pero el muestreo en el borde del tile NO se funde
       // con el texel (0) del tile siguiente: costura documentada (m1),
       // fijada por el caso K9 (escalón duro, no fusión entre tiles).
       const auto& img=*draw.image;
       const auto& decoded=*img.image;
       const double orig_w=draw.original.r-draw.original.l,orig_h=draw.original.b-draw.original.t;
       const double src_w=double(img.source.width),src_h=double(img.source.height);
       const double u=double(img.source.x)+(double(x)+0.5-draw.original.l)*src_w/orig_w;
       const double v=double(img.source.y)+(double(y)+0.5-draw.original.t)*src_h/orig_h;
       const double fx=u-0.5,fy=v-0.5;
       int i0=int(std::floor(fx)),j0=int(std::floor(fy));
       const double t=fx-i0,s=fy-j0;
       int i1=i0+1,j1=j0+1;
       i0=std::clamp(i0,0,int(decoded.width)-1);i1=std::clamp(i1,0,int(decoded.width)-1);
       j0=std::clamp(j0,0,int(decoded.height)-1);j1=std::clamp(j1,0,int(decoded.height)-1);
       const auto texel=[&](int ix,int iy){return decoded.pixels.data()+(std::size_t(iy)*std::size_t(decoded.width)+std::size_t(ix))*4;};
       const auto* p00=texel(i0,j0);const auto* p10=texel(i1,j0);
       const auto* p01=texel(i0,j1);const auto* p11=texel(i1,j1);
       double sample[4]{};
       for(int c=0;c<4;++c)
        sample[c]=(1-t)*(1-s)*p00[c]+t*(1-s)*p10[c]+(1-t)*s*p01[c]+t*s*p11[c];
       const double cov=std::clamp(covered,0.0,1.0);
       const double op=double(img.opacity);
       const unsigned sA=byte(sample[3]/255.0*op*cov),inv=255-sA;
       auto* p=pixels.data()+std::size_t(y-ty0)*tstride+std::size_t(x-tx0)*4;
       for(int c=0;c<3;++c)p[c]=std::uint8_t(std::min(sA,byte(sample[c]/255.0*op*cov))+mul(p[c],inv));
       p[3]=std::uint8_t(sA+mul(p[3],inv));
       return Status::ok;
      }
      const unsigned coverage=byte(std::clamp(covered,0.0,1.0));
      const unsigned sa=mul(alpha,coverage),inv=255-sa;
      auto* p=pixels.data()+std::size_t(y-ty0)*tstride+std::size_t(x-tx0)*4;
      for(int c=0;c<3;++c) p[c]=std::uint8_t(mul(channels[c],sa)+mul(p[c],inv));
      p[3]=std::uint8_t(sa+mul(p[3],inv));
      return Status::ok;
    };
    const Span whole{cx0,cx1},row_whole{x0,x1};
    const bool coverage_draw=!draw.gradient&&!draw.mask&&!draw.border&&!draw.shadow&&!draw.image;
    // Cobertura 255: sa=mul(alpha,255) y los canales premultiplicados por sa.
    const unsigned full_sa=mul(alpha,255u);
    const GlyphInk* glyph_ink=nullptr;
    const unsigned full[]{mul(channels[0],full_sa),mul(channels[1],full_sa),mul(channels[2],full_sa)};
    // Color por lado y por columnas encendidas (16 = lado solido); side_ready
    // marca los ya calculados, asi el resto de dibujos no inicializa la tabla.
    struct SideColor {unsigned c[3],sa;} side_colors[4][17];std::uint32_t side_ready[4]{};
    constexpr std::size_t column_capacity=1024;
    unsigned column_color[column_capacity][4];unsigned char column_known[column_capacity];
    const bool by_column=spans&&draw.gradient&&draw.gradient->direction_y==0;
    if(by_column)std::memset(column_known,0,sizeof column_known);
    for(int y=std::max(y0,window_top),y_end=std::min(y1,window_bottom);y<y_end;++y) {
     if(cancelled(cancel)) return {Status::cancelled,FrameStatus::ok,index,work};
     int x=cx0;
     // Fila y del bufer actual; sus columnas cuentan desde tx0.
     auto* const row=pixels.data()+std::size_t(y-ty0)*tstride;
     Status failure=Status::ok;
     // Pixeles [x,end) por el oraculo.
     const auto until=[&](int end){for(;x<end;++x){failure=pixel(x,y);if(failure!=Status::ok)return false;}return true;};
     if(spans) {
      if(coverage_draw) {
       // Relleno o trazo. Pixel entero, fuera de esquinas: area exterior 1.
       Span f=full_pixels(r,y,whole);
       if(some(f)&&rounded(draw.clip))f=clip_central_pixels(draw.clip,y,f);
       if(some(f)&&draw.radius>0)f=central_pixels(draw.original,draw.radius,y,f);
       if(some(f)&&draw.elliptic)f=corners_central(draw.original,corners_of(draw.corners),y,f);
       if(some(f)) {
        const Rect in=draw.inner;
        Span segments[3];bool solid[3];int count=0;
        const auto add=[&](Span s,bool is_solid){if(some(s)){segments[count]=s;solid[count]=is_solid;++count;}};
        if(!(in.r>in.l && in.b>in.t && in.b>double(y) && in.t<double(y)+1)) add(f,true); // el hueco no toca la fila: area interior 0
        else {
         add(meet(f,double(f.a),std::floor(in.l)),true);          // a la izquierda del hueco
         Span hole=full_pixels(in,y,f);                           // dentro del hueco: 1-1=0, no pinta
         if(some(hole)&&draw.inner_radius>0)hole=central_pixels(draw.inner_original,draw.inner_radius,y,hole);
         if(some(hole)&&draw.inner_elliptic)hole=corners_central(draw.inner_original,corners_of(draw.inner_corners),y,hole);
         add(hole,false);
         add(meet(f,std::ceil(in.r),double(f.b)),true);           // a la derecha del hueco
        }
        for(int k=0;k<count;++k) {
         if(!until(segments[k].a))break;
         if(solid[k])blend_span(row+std::size_t((segments[k].a)-tx0)*4,segments[k].b-segments[k].a,full[0],full[1],full[2],full_sa);
         x=segments[k].b;
        }
       }
      } else if(draw.image) {
       // Imagen 1:1: el muestreo da el texel exacto y la cobertura es 1, asi que
       // el pixel es source-over de sus bytes, como en el oraculo.
       Span f=aligned_image(draw)?full_pixels(r,y,whole):Span{0,0};
       if(some(f)&&rounded(draw.clip))f=clip_central_pixels(draw.clip,y,f);
       if(some(f)&&until(f.a)) {
        const auto& decoded=*draw.image->image;
        const std::uint8_t* s=decoded.pixels.data()+(std::size_t(double(y)-draw.original.t)*std::size_t(decoded.width)+std::size_t(double(f.a)-draw.original.l))*4;
        auto* p=row+std::size_t(f.a-tx0)*4;
        for(int i=0;i<f.b-f.a;++i,p+=4,s+=4) {
         const unsigned sa=s[3];
         if(sa)blend_pixel(p,std::min<unsigned>(s[0],sa),std::min<unsigned>(s[1],sa),std::min<unsigned>(s[2],sa),sa);
        }
        x=f.b;
       }
      } else if(draw.mask) {
       // Glifo. En pixeles enteros el filtro fraccionario es la identidad.
       Span f=full_pixels(r,y,whole);
       if(some(f)&&rounded(draw.clip))f=clip_central_pixels(draw.clip,y,f);
       if(some(f)&&until(f.a)) {
        const auto& m=*draw.mask;
        const std::size_t base=std::size_t(double(y)-draw.original.t)*m.stride+std::size_t(double(f.a)-draw.original.l);
        auto* p=row+std::size_t((f.a)-tx0)*4;
        if(!glyph_ink)glyph_ink=&ink_for(alpha,channels);
        const GlyphInk& ink=*glyph_ink;
        const std::uint8_t* bytes=m.bytes.data()+base;
        for(int i=0;i<f.b-f.a;++i,p+=4) {
         const unsigned mask=bytes[i];
         if(!mask)continue;
         // blend_pixel(p,c0,c1,c2,sa) con los valores de la tabla; con sa=255
         // mul(p,0)=0 y el pixel queda en (c0,c1,c2,255).
         const unsigned sa=ink.sa[mask];
         if(!sa)continue;
         if(sa==255){p[0]=ink.c0[mask];p[1]=ink.c1[mask];p[2]=ink.c2[mask];p[3]=255;continue;}
         const unsigned inv=255-sa;
         p[0]=std::uint8_t(ink.c0[mask]+mul(p[0],inv));p[1]=std::uint8_t(ink.c1[mask]+mul(p[1],inv));
         p[2]=std::uint8_t(ink.c2[mask]+mul(p[2],inv));p[3]=std::uint8_t(sa+mul(p[3],inv));
        }
        x=f.b;
       }
      } else if(draw.shadow) {
       // Sombra separable: la misma aritmetica, sin el recorte por pixel.
       const double row_all=scratch[2*nx+std::size_t(y-y0)],row_excluded=scratch[2*nx+ny+std::size_t(y-y0)];
       auto* p=row+std::size_t((x)-tx0)*4;
       // Cada columna y fila guardada es finita, esta en [0,1] y su parte excluida
       // no pasa de su total (se comprobo y se acoto al calcularlas). Con redondeo
       // monotono y sin contraccion (-ffp-contract=off), a*r >= e*q da
       // 0 <= cover <= 1, asi que la comprobacion por pixel del oraculo se cumple
       // siempre y aqui no se repite.
       // El byte de cobertura u pasa por la tabla de tinta de este color, la misma
       // de los glifos: sa=mul(alpha,u) y los canales premultiplicados.
       if(!glyph_ink)glyph_ink=&ink_for(alpha,channels);
       const GlyphInk& ink=*glyph_ink;
       // Con radios, las filas que tocan una esquina (de la figura o del hueco)
       // piden la cobertura de cada pixel, la misma funcion del oraculo y la misma
       // comprobacion; ahi no se salta lo que queda bajo la caja, porque bajo una
       // esquina redondeada el rectangulo de la caja no es la caja.
       const bool special=rt && rt->special_row(y-oy);
       // Pixeles de la fila enteros dentro de B: cobertura 0 exacta sin cover.
       std::pair<int,int> inside{x1,x1};
       if(special){inside=rt->inside_hole(y-oy);inside.first+=ox;inside.second+=ox;}
       // Bajo recorte redondeado, fuera del tramo central [c.a,c.b) cada pixel suma
       // sus celdas (la misma funcion del oraculo); en esas filas no se salta nada.
       const Span central_clip=shadow_clipped?shadow_clip_central(draw.clip,y,x0,x1):row_whole;
       const bool clip_row=central_clip.a!=x0||central_clip.b!=x1;
       // Con tablas locales ningun pixel suma celdas del recorte (lo comprobo el plan).
       const bool cells_row=clip_row&&!(rt&&draw.shadow_local);
       // Sin esquina se salta lo que queda bajo la caja; en una fila especial se
       // salta lo entero dentro de B que cae en el tramo central del recorte
       // (ahi no hay celdas que sumar y la cobertura es 0 exacta).
       const bool plain_skip=!special&&!clip_row&&row_excluded==row_all;
       const int in_a=std::max(inside.first,central_clip.a),in_b=std::min(inside.second,central_clip.b);
       const int skip_a=plain_skip?shadow_skip[0]:(in_a<in_b?in_a:x1),skip_b=plain_skip?shadow_skip[1]:(in_a<in_b?in_b:x1);
       for(;x<cx1;++x,p+=4) {
        if(x>=skip_a&&x<skip_b){p+=std::size_t(skip_b-x)*4;x=skip_b;if(x>=cx1)break;}
        double covered=shadow_math::cover(scratch[std::size_t(x-x0)],row_all,scratch[nx+std::size_t(x-x0)],row_excluded);
        const bool off=cells_row&&(x<central_clip.a||x>=central_clip.b)&&(!rt||rt->needs_cells(x,y,shadow_clip));
        if(rt&&off) {
         covered=rt->clipped_cover(x,y,shadow_clip);
         if(!shadow_math::bounded(covered,1)){failure=Status::numeric_error;break;}
        } else if(special) {
         if(x>=inside.first&&x<inside.second) covered=0;
         else {
          covered=rt->cover(x-ox,y-oy,covered,scratch[std::size_t(x-x0)],row_all);
          if(!shadow_math::bounded(covered,1)){failure=Status::numeric_error;break;}
         }
        }
        if(off&&!rt) {
         failure=clipped_shadow(x,y,covered);
         if(failure!=Status::ok)break;
        }
        if(!(covered>0))continue; // cobertura 0: sa=0, no pinta
        const unsigned u=unit_byte(std::min(covered,1.0));
        const unsigned sa=ink.sa[u];
        if(!sa)continue;
        if(sa==255){p[0]=ink.c0[u];p[1]=ink.c1[u];p[2]=ink.c2[u];p[3]=255;continue;}
        const unsigned inv=255-sa;
        p[0]=std::uint8_t(ink.c0[u]+mul(p[0],inv));p[1]=std::uint8_t(ink.c1[u]+mul(p[1],inv));
        p[2]=std::uint8_t(ink.c2[u]+mul(p[2],inv));p[3]=std::uint8_t(sa+mul(p[3],inv));
       }
      } else if(draw.gradient) {
       // Gradiente: pixeles interiores (una muestra en el centro) por tramos.
       const CurvedClip shape=draw_shape(draw);
       const Span s=gradient_span(r,shape,draw.clip,y,whole);
       const GradientAxis<Gradient> axis(*draw.gradient,draw.gradient_rect);
       Span blocked[17];const int n=some(s)?gradient_blocked(axis,y,s,blocked,16):0;
       // Pixel de borde (esquina, canto fraccionario o parada dentro del pixel):
       // gradient_edge_sums, que da lo mismo que el oraculo.
       const bool vertical=draw.gradient->direction_x==0,horizontal=draw.gradient->direction_y==0;
       double row_sample[16][4];unsigned row_known=0;
       const auto edge=[&](int ex) {
        const auto b=intersect(r,{double(ex),double(y),double(ex)+1,double(y)+1});
        double sums[4]{};
        gradient_edge_sums(draw,shape,b,ex,y,vertical,horizontal,row_sample,row_known,sums);
        const double scale=(b.r-b.l)*(b.b-b.t)/256;
        const unsigned sa=byte(std::clamp(sums[3]*scale,0.0,1.0)),inv=255-sa;
        auto* p=row+std::size_t((ex)-tx0)*4;
        for(int c=0;c<3;++c)p[c]=std::uint8_t(std::min(sa,byte(std::clamp(sums[c]*scale,0.0,1.0)))+mul(p[c],inv));
        p[3]=std::uint8_t(sa+mul(p[3],inv));
       };
       // Pixeles de borde [x,end): por gradient_edge_sums (T4.2, duodecimo paso:
       // tambien con el eje oblicuo).
       const auto edges=[&](int end){if(n<0)return until(end);for(;x<end;++x)edge(x);return true;};
       if(some(s)) {
        if(n>=0) {
         blocked[n]={s.b,s.b};
         const auto color=[&](int gx,unsigned* out) {
          // Con direccion horizontal pura el color solo depende de la columna.
          const std::size_t slot=std::size_t(gx-x0);
          if(by_column&&slot<column_capacity&&column_known[slot]){std::memcpy(out,column_color[slot],sizeof column_color[slot]);return;}
          double sample[4],sums[4];gradient_sample(*draw.gradient,draw.gradient_rect,gx+.5,y+.5,sample);
          for(int c=0;c<4;++c)sums[c]=sample[c]*256;
          const double scale=1.0*1.0/256;
          out[3]=unit_byte(std::clamp(sums[3]*scale,0.0,1.0));
          for(int c=0;c<3;++c)out[c]=std::min(out[3],unit_byte(std::clamp(sums[c]*scale,0.0,1.0)));
          if(by_column&&slot<column_capacity){std::memcpy(column_color[slot],out,sizeof column_color[slot]);column_known[slot]=1;}
         };
         int from=s.a;
         for(int k=0;k<=n;++k) {
          const Span run{from,blocked[k].a};
          from=blocked[k].b;
          if(!some(run))continue;
          if(!edges(run.a))break;
          unsigned c[4];
          if(draw.gradient->direction_x==0) {
           // t no depende de x: un color para todo el tramo.
           color(run.a,c);blend_span(row+std::size_t((run.a)-tx0)*4,run.b-run.a,c[0],c[1],c[2],c[3]);
          } else {
           auto* p=row+std::size_t((run.a)-tx0)*4;
           for(int gx=run.a;gx<run.b;++gx,p+=4){color(gx,c);blend_pixel(p,c[0],c[1],c[2],c[3]);}
          }
          x=run.b;
         }
        }
       }
       if(failure==Status::ok)edges(cx1);
      } else if(draw.border) {
       // Bordes por lado: se salta el hueco y, donde las 256 muestras son de un
       // mismo lado solido, se pinta su color (la misma suma de 256 terminos).
       const Span f=full_pixels(r,y,whole);
       if(some(f)&&until(f.a)) {
        const bool curved=draw.elliptic;
        Span hole=full_pixels(draw.inner_original,y,f);
        if(curved && some(hole))hole=corners_central(draw.inner_original,corners_of(draw.inner_corners),y,hole);
        const auto& io=draw.inner_original;
        const double sy0=double(y)+(0+.5)*1.0/16,sy1=double(y)+(15+.5)*1.0/16;
        // T4.7: fuera del tramo central del recorte redondeado, el oraculo.
        const Span inside=rounded(draw.clip)?clip_central_pixels(draw.clip,y,f):f;
        while(x<f.b) {
         if(some(hole)&&x>=hole.a&&x<hole.b){x=hole.b;continue;}
         if(!(some(inside)&&x>=inside.a&&x<inside.b)){failure=pixel(x,y);if(failure!=Status::ok)break;++x;continue;}
         const double sx0=double(x)+(0+.5)*1.0/16,sx1=double(x)+(15+.5)*1.0/16;
         int side=-2;
         if((empty(io)||sx1<io.l||sx0>io.r||sy1<io.t||sy0>io.b) &&
            (!curved || outside_corners({sx0,sy0,sx1,sy1},draw.original,corners_of(draw.corners))))
          side=uniform_border_owner(*draw.border,sx0-draw.displacement_x,sx1-draw.displacement_x,sy0-draw.displacement_y,sy1-draw.displacement_y);
         // Discontinuo en su tramo recto: 16 columnas o filas encendidas o
         // apagadas (dash_columns), como el oraculo; si no, el oraculo.
         int on=16;
         if(side>=0&&draw.border->sides[side].present&&draw.border->sides[side].style!=AETHER_BORDER_STYLE_SOLID) {
          if(draw.border->sides[side].style==AETHER_BORDER_STYLE_DASHED &&
             dash_straight(draw.dash,side,x,y,draw.displacement_x,draw.displacement_y))
           on=dash_columns(*draw.border,draw.dash,side,x,y,draw.displacement_x,draw.displacement_y);
          else side=-2;
         }
         if(side==-2){failure=pixel(x,y);if(failure!=Status::ok)break;++x;continue;}
         if(side>=0&&draw.border->sides[side].present) {
          auto& memo=side_colors[side][on];
          if(!(side_ready[side]>>on&1u)) {
           const auto& sd=draw.border->sides[side];
           double sums[4]{};
           for(int k=0;k<16*on;++k){const double a=sd.color.a;sums[0]+=sd.color.b*a;sums[1]+=sd.color.g*a;sums[2]+=sd.color.r*a;sums[3]+=a;}
           const double scale=1.0*1.0/256;
           memo.sa=byte(std::clamp(sums[3]*scale,0.0,1.0));
           for(int c=0;c<3;++c)memo.c[c]=std::min(memo.sa,byte(std::clamp(sums[c]*scale,0.0,1.0)));
           side_ready[side]|=1u<<on;
          }
          if(memo.sa)blend_pixel(row+std::size_t((x)-tx0)*4,memo.c[0],memo.c[1],memo.c[2],memo.sa);
         }
         ++x;
        }
       }
      }
     }
     if(failure==Status::ok)until(cx1);
     if(failure!=Status::ok)return {failure,FrameStatus::ok,index,work};
    }
   }
   return {Status::ok,FrameStatus::ok,index,work};
   };
   for(int k=0;k<window_count;++k) {
    const Result pass=paint_pass(pixels,windows[k],true);
    if(pass.status!=Status::ok)return pass;
   }
   if((partial||kept_used)&&damage_verify_enabled()) {
    // Verificacion: el cuadro entero en memoria aparte, byte a byte.
    auto whole_frame=storage.template vector<std::uint8_t>();whole_frame.resize(pixels.size());
    const Result pass=paint_pass(std::span<std::uint8_t>(whole_frame.data(),whole_frame.size()),{0,0,v.width,v.height},false);
    if(pass.status!=Status::ok)return pass;
    ++damage_verified_frames;damage_checked=true;
    if(std::memcmp(whole_frame.data(),pixels.data(),pixels.size())!=0) {
     ++damage_verify_mismatches;damage_mismatch=true;
     if(damage_verify_from_env())std::fprintf(stderr,"aether: dano parcial distinto del repintado entero (%dx%d, compuesto=%d)\n",v.width,v.height,int(scrolled));
     std::memcpy(pixels.data(),whole_frame.data(),pixels.size());
     if(plan_cache)plan_cache->drop_kept();
    }
   }
  } // No borrowed view survives commit/discard, including exception unwinding.
  if(cancelled(cancel)) return {Status::cancelled,FrameStatus::ok,index,work};
  if(auto s=store.commit(token);s!=FrameStatus::ok) return failed(s);
  guard.active=false;
  Result painted{Status::ok,FrameStatus::ok,0,work,corner_pixels,sampled_pixels,inner_corner_pixels,inner_sampled_pixels,clip_corner_pixels,joint_sampled_pixels,lookup.size(),mask_bytes,glyph_uses,mask_pixels,
   std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(prepared_at-started).count()),
   std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-prepared_at).count()),image_uses,image_bytes,reused_plan};
  painted.cost=plan.cost;
  painted.partial_paint=partial;
  if(partial&&region.count>0){painted.damage_left=region.bounds.l;painted.damage_top=region.bounds.t;painted.damage_right=region.bounds.r;painted.damage_bottom=region.bounds.b;}
  painted.damage_boxes=partial?region.count:0;painted.damage_pixels=partial?region.pixels:std::uint64_t(v.width)*std::uint64_t(v.height);
  painted.damage_verified=damage_checked;painted.damage_mismatch=damage_mismatch;painted.damage_aged=damage_aged;
  if(partial&&scrolled){painted.scroll_composed=true;painted.scroll_dx=scroll.dx;painted.scroll_dy=scroll.dy;painted.scroll_copy_pixels=damage::area(scroll.copy);}
  if constexpr(requires(std::span<const std::uint8_t> view,Viewport cv,std::uint64_t seq){store.confirmed_view(view,cv,seq);}) {
   if(plan_cache&&plan_cache->plan&&plan_ptr==&*plan_cache->plan) {
    std::span<const std::uint8_t> view;Viewport cv;std::uint64_t seq=0;
    plan_cache->painted_sequence=store.confirmed_view(view,cv,seq)==FrameStatus::ok?seq:0;
    plan_cache->painted=painted;
    if(partial&&scrolled&&!damage_mismatch) {
     // Lo que cambio frente al confirmado: las cajas repintadas y la copia movida.
     auto& pending=plan_cache->damage_scratch.pending;pending.clear();
     for(int k=0;k<region.count;++k)damage::add_box(pending,region.boxes[k]);
     damage::add_box(pending,scroll.copy);
     damage::Region changed;damage::finish(pending,changed,v.width,v.height);
     plan_cache->record_damage(confirmed_sequence,plan_cache->painted_sequence,changed.full,changed.boxes,changed.count);
    } else plan_cache->record_damage(confirmed_sequence,plan_cache->painted_sequence,!partial||damage_mismatch,region.boxes,region.count);
   }
  }
  return painted;
 } catch(const std::bad_alloc&) {return {Status::allocation_failed,FrameStatus::ok,index,work};} catch(...) {return storage.unexpected(index,work);}
}
// Entrada unica del nucleo para todas las rutas.
template<class ClipPolicy=IntegerA8Clip,class Storage> Result render_impl(Storage storage,typename Storage::Store& store,const typename Storage::PreparedFrame& frame,
 const std::span<const std::shared_ptr<const typename Storage::Mask>>* masks, prep::Cancellation* cancel,
 const resolved::BackendCapabilities* requested=nullptr) noexcept {
 const Result result=render_frame<ClipPolicy,Storage>(std::move(storage),store,frame,masks,cancel,requested);
#ifdef AETHER_RESOLVED_SHADOW
 resolved_shadow::check(store,frame,result);
#endif
 return result;
}
}
