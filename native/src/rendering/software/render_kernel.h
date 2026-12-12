#pragma once
#include "software_renderer.h"
#include "shadow_math.h"
#include "border_math.h"
#include <algorithm>
#include <cmath>
#include <new>
#include <vector>
#include <map>
#include <set>
#include <tuple>
#include <chrono>
namespace aether::rendering::software::render_kernel {
constexpr std::uint64_t max_work = 50000000;
struct Rect { double l, t, r, b; };
struct CurvedClip { Rect original{}; double radius{}; };
struct ClipState { Rect bounds; CurvedClip curve; };
template<class Mask,class Gradient> struct DrawData { Rect rect; Rect inner; prep::Color color; std::size_t index; Rect original{}; double radius{}; Rect inner_original{}; double inner_radius{}; CurvedClip clip{}; bool shadow{}; Rect source{}; Rect excluded{}; double sigma{}; const prep::BorderGroup* border{}; int layer_event{}; float layer_opacity{1}; double displacement_x{},displacement_y{}; std::shared_ptr<const Mask> mask{}; const Gradient* gradient{}; Rect gradient_rect{}; const prep::Image* image{}; Rect image_src{}; };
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
 for(int sy=0;sy<16;++sy) for(int sx=0;sx<16;++sx) {
  const double px=b.l+(sx+.5)*(b.r-b.l)/16;
  const double py=b.t+(sy+.5)*(b.b-b.t)/16;
  const double cx=std::clamp(px,o.l+r,o.r-r),cy=std::clamp(py,o.t+r,o.b-r);
  const double dx=px-cx,dy=py-cy;
  if(dx*dx+dy*dy<=r*r) ++inside;
 }
 return (b.r-b.l)*(b.b-b.t)*inside/256;
}
inline bool contains(Rect o,double r,double x,double y) noexcept {
 if(empty(o) || x<o.l || x>o.r || y<o.t || y>o.b) return false;
 if(r==0) return true;
 const double dx=x-std::clamp(x,o.l+r,o.r-r),dy=y-std::clamp(y,o.t+r,o.b-r);
 return dx*dx+dy*dy<=r*r;
}
// Evaluate the immutable ramp in its own coordinate system, not the clipped
// coverage rectangle. upper_bound picks the LAST coincident stop at a hard edge.
template<class Gradient> void gradient_sample(const Gradient& g,Rect r,double x,double y,double* out) noexcept {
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
inline bool central(Rect b,CurvedClip c) noexcept {
 return (b.l>=c.original.l+c.radius && b.r<=c.original.r-c.radius) ||
        (b.t>=c.original.t+c.radius && b.b<=c.original.b-c.radius);
}
template<class Draw> double joint_area(const Draw& d,Rect b,std::uint64_t& sampled) noexcept {
 ++sampled;unsigned count=0;
 for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx){
  const double x=b.l+(sx+.5)*(b.r-b.l)/16,y=b.t+(sy+.5)*(b.b-b.t)/16;
  if(contains(d.original,d.radius,x,y) && !contains(d.inner_original,d.inner_radius,x,y) &&
     contains(d.clip.original,d.clip.radius,x,y)) ++count;
 }
 return (b.r-b.l)*(b.b-b.t)*count/256;
}
// Ciclo 03 (§2.2, §2.6): clasificación interior/borde de un píxel de
// gradiente. Un SOLO predicado, usado por el pre-paso de cargo y por el
// bucle raster: si ambos divergieran, el presupuesto mentiría.
// Interior cuando (1) el píxel está totalmente dentro del rect recortado
// r, (2) radio 0 o banda central del rect original, y clip 0 o banda
// central del clip, y (3) ninguna parada cae estrictamente dentro del
// rango-t del píxel. El color es afín sobre el píxel en ese caso, así que
// una muestra en el centro iguala la media de 256 (salvo ~1e-14).
template<class Gradient> bool gradient_pixel_interior(
    Rect r,Rect original,double radius,CurvedClip clip,
    const Gradient& g,Rect gradient_rect,int x,int y) noexcept {
 // (1) Píxel totalmente dentro de r.
 if(double(x)<r.l || double(x)+1>r.r || double(y)<r.t || double(y)+1>r.b) return false;
 // (2) Radio 0 o banda central de o; clip 0 o banda central del clip.
 const Rect b{double(x),double(y),double(x)+1,double(y)+1};
 if(radius!=0 && !central(b,CurvedClip{original,radius})) return false;
 if(clip.radius!=0 && !central(b,clip)) return false;
 // (3) Ninguna parada estrictamente dentro del rango-t del píxel.
 // t es afín: el rango sobre el píxel está en dos esquinas opuestas.
 const double length=(gradient_rect.r-gradient_rect.l)*std::abs(g.direction_x)+
                     (gradient_rect.b-gradient_rect.t)*std::abs(g.direction_y);
 if(!(length>0) || !std::isfinite(length)) return false;
 const double cx=(gradient_rect.l+gradient_rect.r)*.5,cy=(gradient_rect.t+gradient_rect.b)*.5;
 const auto t=[&](double px,double py) {
  return .5+((px-cx)*g.direction_x+(py-cy)*g.direction_y)/length;
 };
 const double xlo=g.direction_x>=0?double(x):double(x)+1;
 const double xhi=g.direction_x>=0?double(x)+1:double(x);
 const double ylo=g.direction_y>=0?double(y):double(y)+1;
 const double yhi=g.direction_y>=0?double(y)+1:double(y);
 const double tmin=t(xlo,ylo),tmax=t(xhi,yhi);
 for(const auto& stop:g.stops)
  if(stop.offset>tmin && stop.offset<tmax) return false;
 return true;
}
// Inputs already clipped to the viewport, so integer products are <=8192^2.
inline std::uint64_t pixel_count(Rect r) noexcept {
 if(empty(r)) return 0;
 return std::uint64_t(std::ceil(r.r)-std::floor(r.l))*
        std::uint64_t(std::ceil(r.b)-std::floor(r.t));
}
inline std::uint64_t corner_bound(Rect original,Rect clipped,double radius) noexcept {
 const auto o=original; const double r=radius;
 const Rect corners[]{{o.l,o.t,o.l+r,o.t+r},{o.r-r,o.t,o.r,o.t+r},
                      {o.l,o.b-r,o.l+r,o.b},{o.r-r,o.b-r,o.r,o.b}};
 std::uint64_t sum=0;
 for(auto c:corners) sum+=pixel_count(intersect(clipped,c));
 return std::min(sum,pixel_count(clipped));
}
inline bool charge(std::uint64_t& total,std::uint64_t count,std::uint64_t factor) noexcept {
 if(count>(max_work-total)/factor) return false;
 total+=count*factor;return true;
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
inline unsigned mul(unsigned a,unsigned b) noexcept {return (a*b+127)/255;}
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
template<class ClipPolicy=IntegerA8Clip,class Storage> Result render_impl(Storage storage,typename Storage::Store& store,const typename Storage::PreparedFrame& frame,
 const std::span<const std::shared_ptr<const typename Storage::Mask>>* masks, prep::Cancellation* cancel) noexcept {
 using Mask=typename Storage::Mask;using Font=typename Storage::Font;using Text=typename Storage::Text;using Gradient=typename Storage::Gradient;
 using Draw=DrawData<Mask,Gradient>;
 const auto started=std::chrono::steady_clock::now();
 Viewport v;
 if(auto s=store.current_viewport(v);s!=FrameStatus::ok) return failed(s);
 if(v.dpi!=1 && v.dpi!=1.25 && v.dpi!=1.5 && v.dpi!=2) return {Status::unsupported};
 if(!v.width || !v.height) return failed(FrameStatus::suspended);
 // FrameStore owns validation of viewport and its 64 MiB per-surface limit.
 std::uint64_t work=std::uint64_t(v.width)*std::uint64_t(v.height);
 if(work>max_work) return {Status::limit_exceeded};
 std::size_t index=0;
 std::uint64_t mask_bytes=0,glyph_uses=0,mask_pixels=0,metadata_bytes=0,image_bytes=0,image_uses=0;
 std::uint64_t corner_pixels=0,sampled_pixels=0,inner_corner_pixels=0,inner_sampled_pixels=0,clip_corner_pixels=0,joint_sampled_pixels=0;
 try {
  if(cancelled(cancel)) return {Status::cancelled};
  using Key=std::tuple<std::uintptr_t,std::uint32_t,std::uint32_t,unsigned,unsigned>;
  const auto key=[](const Font* f,std::uint32_t id,std::uint32_t flags,unsigned x,unsigned y){return Key{reinterpret_cast<std::uintptr_t>(f),id,flags,x,y};};
  auto lookup=storage.template map<Key,std::shared_ptr<const Mask>>();
  auto fonts=storage.template set<const Font*>();
  if(masks) {
   if(masks->size()>text::max_frame_glyphs) return {Status::limit_exceeded};
   for(const auto& m:*masks) {
    if(cancelled(cancel))return {Status::cancelled};
    if(!m||!storage.valid_mask(*m)) return {Status::invalid_mask};
    if(m->bytes.size()>text::max_mask_bytes-mask_bytes) return {Status::limit_exceeded};
    mask_bytes+=m->bytes.size();
    // Conservative metadata reservation covers map nodes and shared ownership.
    metadata_bytes+=storage.mask_metadata();
    if(fonts.insert(m->font.get()).second)metadata_bytes+=storage.font_bytes(*m->font);
    if(metadata_bytes>text::max_mask_bytes-mask_bytes) return {Status::limit_exceeded};
    if(!lookup.emplace(key(m->font.get(),m->glyph_id,m->flags,m->phase_x,m->phase_y),m).second)
     return {Status::invalid_mask};
   }
  }
  auto draws=storage.template vector<Draw>();
  auto clips=storage.template vector<ClipState>();
  // Local ABI matrices retain fractions lost by the prepared float product.
  // Keep this state independent of clips and opacity; clips are device-space.
  auto transforms=storage.template vector<std::pair<double,double>>();
  double transform_x=0,transform_y=0;
  CurvedClip curve;
  std::size_t layer_depth=0,max_layer_depth=0;
  const auto surface_bytes=std::uint64_t(v.width)*std::uint64_t(v.height)*4;
  // Presupuesto combinado (m3): imágenes + máscaras + metadatos + superficie
  // ≤ 64 MiB. El pre-paso suma los bytes de imagen deduplicados por identidad
  // del shared_ptr; sin imágenes el comportamiento es exactamente el actual.
  {
   std::set<const prep::DecodedImage*> seen;
   for(const auto& event:frame.events()) {
    if(const auto* img=image_command(event.command)) {
     ++image_uses;
     if(img->image && seen.insert(img->image.get()).second) image_bytes+=img->image->pixels.size();
    }
   }
  }
  if((masks || image_bytes>0) && image_bytes+mask_bytes+metadata_bytes+surface_bytes>text::max_mask_bytes)return {Status::limit_exceeded};
  Rect current{0,0,double(v.width),double(v.height)};
  for(const auto& event:frame.events()) {
   if(cancelled(cancel)) return {Status::cancelled,FrameStatus::ok,index,work};
   const auto& command=event.command;
   if(const auto* push=std::get_if<prep::PushTransform>(&command)) {
    const auto& m=push->matrix;
    if(!translation(m) || !bounded_offset(m.dx) || !bounded_offset(m.dy) ||
       !bounded_offset(transform_x+double(m.dx)) || !bounded_offset(transform_y+double(m.dy)))
     return {Status::unsupported,FrameStatus::ok,index,work};
    transforms.emplace_back(transform_x,transform_y);
    transform_x+=double(m.dx);transform_y+=double(m.dy);
   } else if(std::holds_alternative<prep::PopTransform>(command)) {
    // PreparedFrame owns scope validation; local restore avoids float drift.
    transform_x=transforms.back().first;transform_y=transforms.back().second;transforms.pop_back();
   }
   const double displacement_x=transform_x+event.scroll_x,displacement_y=transform_y+event.scroll_y;
   if(!bounded_offset(displacement_x)||!bounded_offset(displacement_y))
    return {Status::unsupported,FrameStatus::ok,index,work};
   const bool displaced=!transforms.empty()||event.scroll_depth>0||displacement_x!=0||displacement_y!=0;
   const auto translated=[&](prep::Rect r){auto v=rect(r);return Rect{v.l+displacement_x,v.t+displacement_y,v.r+displacement_x,v.b+displacement_y};};
   const auto bounded=[](Rect r){return std::isfinite(r.l)&&std::isfinite(r.t)&&std::isfinite(r.r)&&std::isfinite(r.b)&&std::abs(r.l)<=65536&&std::abs(r.t)<=65536&&std::abs(r.r)<=65536&&std::abs(r.b)<=65536;};
   const bool translated_ok=std::visit([&](const auto& c){using T=std::decay_t<decltype(c)>;
    if constexpr(std::is_same_v<T,prep::Fill>||std::is_same_v<T,prep::Stroke>||std::is_same_v<T,prep::BoxShadow>||std::is_same_v<T,prep::PushClip>)return bounded(translated(c.rect));
    else if constexpr(std::is_same_v<T,prep::Image>)return bounded(translated(c.destination));
    else if constexpr(std::is_same_v<T,Gradient>)return bounded(translated(c.rect))&&bounded(translated(c.gradient_rect));
    else if constexpr(std::is_same_v<T,prep::BorderGroup>)return bounded(translated(c.outer))&&bounded(translated(c.inner));
    else return true;
   },command);
   if(displaced && !translated_ok)return {Status::unsupported,FrameStatus::ok,index,work};
   if(const auto* begin=std::get_if<prep::BeginOpacity>(&command)) {
    ++layer_depth;max_layer_depth=std::max(layer_depth,max_layer_depth);
    if(layer_depth>8 || surface_bytes*(layer_depth+(masks?1:0))+mask_bytes+metadata_bytes>64u*1024u*1024u || !charge(work,surface_bytes/4,2))
     return {Status::limit_exceeded,FrameStatus::ok,index,work};
    Draw d{};d.index=index;d.layer_event=1;d.layer_opacity=begin->opacity;draws.push_back(d);
   } else if(std::holds_alternative<prep::EndOpacity>(command)) {
    --layer_depth;Draw d{};d.index=index;d.layer_event=-1;draws.push_back(d);
   } else if(const auto* fill=std::get_if<Gradient>(&command)) {
    const double radius=fill->radii.top_left_x;
    if(!uniform(fill->radii) || (radius>0 &&
       (fill->rect.width<=0 || fill->rect.height<=0 || 2*radius>std::min(fill->rect.width,fill->rect.height))))
     return {Status::unsupported,FrameStatus::ok,index,work};
    const auto original=translated(fill->rect),r=intersect(current,original);
    // Ciclo 03 (§2.2, §2.6): interior 1 muestra, borde 256. El cargo usa
    // el mismo predicado que el bucle raster y se calcula antes de la
    // asignación del candidato, como hoy: interior×1 + borde×2048.
    const auto gradient_rect=translated(fill->gradient_rect);
    std::uint64_t interior=0,border=0;
    {
     const int x0=int(std::floor(r.l)),x1=int(std::ceil(r.r));
     const int y0=int(std::floor(r.t)),y1=int(std::ceil(r.b));
     for(int y=y0;y<y1;++y) for(int x=x0;x<x1;++x)
      if(gradient_pixel_interior(r,original,radius,curve,*fill,gradient_rect,x,y))++interior;
      else ++border;
    }
    if(!charge(work,interior,1)||!charge(work,border,256*8))return {Status::limit_exceeded,FrameStatus::ok,index,work};
    if(!empty(r)) {
     Draw d{};d.rect=r;d.index=index;d.original=original;d.radius=radius;d.clip=curve;
     d.gradient=fill;d.gradient_rect=gradient_rect;draws.push_back(d);
    }
   } else if(const auto* fill=std::get_if<prep::Fill>(&command)) {
    const double radius=fill->radii.top_left_x;
    if(!uniform(fill->radii) || (radius>0 &&
       (fill->rect.width<=0 || fill->rect.height<=0 || 2*radius>std::min(fill->rect.width,fill->rect.height))))
     return {Status::unsupported,FrameStatus::ok,index,work};
    auto r=intersect(current,translated(fill->rect));
    if(!empty(r)) {
     // All endpoints are bounded by viewport before integer conversion.
     const auto count=pixel_count(r);
     if(radius>0) {
      const auto corners=corner_bound(translated(fill->rect),r,radius);
      if(!charge(work,count,2) || !charge(work,corners,256))
       return {Status::limit_exceeded,FrameStatus::ok,index,work};
      // Bounded by total charged work, so this addition cannot overflow.
      corner_pixels+=corners;
     } else if(!charge(work,count,1)) return {Status::limit_exceeded,FrameStatus::ok,index,work};
     draws.push_back({r,{},fill->color,index,translated(fill->rect),radius,{},0,curve});
    }
   } else if(const auto* stroke=std::get_if<prep::Stroke>(&command)) {
    const double radius=stroke->radii.top_left_x;
    if(!uniform(stroke->radii) || (radius>0 &&
       (stroke->rect.width<=0 || stroke->rect.height<=0 ||
        2*radius>std::min(stroke->rect.width,stroke->rect.height))))
     return {Status::unsupported,FrameStatus::ok,index,work};
    if(stroke->stroke_width>0) {
     // A degenerate centerline may represent a visible thick CSS border.
     // Its original border-box cannot be reconstructed: reject, never omit.
     if(stroke->rect.width==0 || stroke->rect.height==0)
      return {Status::unsupported,FrameStatus::ok,index,work};
     const auto center=translated(stroke->rect);
     const double half=double(stroke->stroke_width)/2;
     const Rect original{center.l-half,center.t-half,center.r+half,center.b+half};
     const Rect inner_original{center.l+half,center.t+half,center.r-half,center.b-half};
     if(displaced && (!bounded(original)||!bounded(inner_original)))
      return {Status::unsupported,FrameStatus::ok,index,work};
     auto outer=intersect(current,original);
     auto inner=intersect(current,inner_original);
     if(!empty(outer)) {
      const auto count=pixel_count(outer);
      if(radius>0) {
       const double outer_radius=radius+half,inner_radius=std::max(radius-half,0.0);
       const auto outer_corners=corner_bound(original,outer,outer_radius);
       const auto inner_corners=inner_radius>0 && !empty(inner)?
        corner_bound(inner_original,inner,inner_radius):0;
       if(!charge(work,count,4) || !charge(work,outer_corners,256) ||
          !charge(work,inner_corners,256))
        return {Status::limit_exceeded,FrameStatus::ok,index,work};
       corner_pixels+=outer_corners;
       inner_corner_pixels+=inner_corners;
       draws.push_back({outer,inner,stroke->color,index,original,outer_radius,inner_original,inner_radius,curve});
      } else {
       if(!charge(work,count,2))
        return {Status::limit_exceeded,FrameStatus::ok,index,work};
       draws.push_back({outer,inner,stroke->color,index,original,0,inner_original,0,curve});
      }
     }
    }
   } else if(const auto* group=std::get_if<prep::BorderGroup>(&command)) {
    const auto o=translated(group->outer),in=translated(group->inner);
    const auto range=[](Rect r){return std::abs(r.l)<=65536 && std::abs(r.r)<=65536 && std::abs(r.t)<=65536 && std::abs(r.b)<=65536;};
    if(curve.radius>0 || !uniform(group->outer_radii) || group->outer_radii.top_left_x!=0 ||
       !uniform(group->inner_radii) || group->inner_radii.top_left_x!=0 ||
       empty(o) || empty(in) || !range(o) || !range(in) ||
       in.l<o.l || in.r>o.r || in.t<o.t || in.b>o.b)
     return {Status::unsupported,FrameStatus::ok,index,work};
    for(int side=0;side<4;++side) if(group->sides[side].present) {
     const auto style=group->sides[side].style;
     const double t=border_math::thickness(*group,side),length=side%2==0?group->outer.width:group->outer.height;
     if(style!=AETHER_BORDER_STYLE_SOLID && style!=AETHER_BORDER_STYLE_DASHED)
      return {Status::unsupported,FrameStatus::ok,index,work};
     if(style==AETHER_BORDER_STYLE_DASHED && t>0 &&
        (t<1.0/64 || t>8192 || length/(6*t)>4096))return {Status::unsupported,FrameStatus::ok,index,work};
    }
    const auto r=intersect(current,o);
    if(!empty(r)) {
     const auto clipped_inner=intersect(r,in);
     const auto whole_width=std::max(0.0,std::floor(clipped_inner.r)-std::ceil(clipped_inner.l));
     const auto whole_height=std::max(0.0,std::floor(clipped_inner.b)-std::ceil(clipped_inner.t));
     const auto n=pixel_count(r),inside=std::uint64_t(whole_width)*std::uint64_t(whole_height);
     if(!charge(work,n,1) || !charge(work,n-inside,1024))return {Status::limit_exceeded,FrameStatus::ok,index,work};
     Draw d{r,intersect(current,in),{},index};d.original=o;d.inner_original=in;d.border=group;d.displacement_x=displacement_x;d.displacement_y=displacement_y;draws.push_back(d);
    }
   } else if(const auto* shadow=std::get_if<prep::BoxShadow>(&command)) {
    const auto& s=shadow->shadow;
    const auto box=translated(shadow->rect);
    const auto in_range=[](Rect r){return std::abs(r.l)<=65536 && std::abs(r.r)<=65536 && std::abs(r.t)<=65536 && std::abs(r.b)<=65536;};
    if(!uniform(shadow->radii) || shadow->radii.top_left_x!=0 || curve.radius>0 || s.inset ||
       shadow->rect.width>8192 || shadow->rect.height>8192 || !in_range(box) ||
       std::abs(s.offset_x)>8192 || std::abs(s.offset_y)>8192 || std::abs(s.spread_radius)>8192 ||
       s.blur_radius>64 || (s.blur_radius>0 && s.blur_radius<1))
     return {Status::unsupported,FrameStatus::ok,index,work};
    const double spread=s.spread_radius,sigma=double(s.blur_radius)/2;
    const Rect source{box.l-spread+s.offset_x,box.t-spread+s.offset_y,box.r+spread+s.offset_x,box.b+spread+s.offset_y};
    const Rect support{source.l-4*sigma,source.t-4*sigma,source.r+4*sigma,source.b+4*sigma};
    if(!in_range(source) || !in_range(support)) return {Status::unsupported,FrameStatus::ok,index,work};
    if(!empty(source)) {
     const auto r=intersect(current,support);
     if(!empty(r)) {
      const auto columns=std::uint64_t(std::ceil(r.r)-std::floor(r.l));
      const auto rows=std::uint64_t(std::ceil(r.b)-std::floor(r.t));
      if(!charge(work,columns+rows,256) || !charge(work,pixel_count(r),2))
       return {Status::limit_exceeded,FrameStatus::ok,index,work};
      Draw d{r,{},s.color,index};d.shadow=true;d.source=source;d.excluded=box;d.sigma=sigma;draws.push_back(d);
     }
    }
   } else if(const auto* t=std::get_if<Text>(&command)) {
    if(!masks || !t->native || !t->native->run) return {Status::unsupported,FrameStatus::ok,index,work};
    if((curve.radius!=0 && !GeneralTextStorage<Storage>) || (!std::is_same_v<ClipPolicy,FractionalRectA8Clip> && !integral_rect(current)))
     return {Status::unsupported,FrameStatus::ok,index,work};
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
     return {Status::unsupported,FrameStatus::ok,index,work};
    std::int64_t pen_x=0,pen_y=0;
    for(const auto& g:run.glyphs) {
     if(cancelled(cancel))return {Status::cancelled,FrameStatus::ok,index,work};
     if(++glyph_uses>text::max_frame_glyphs)return {Status::limit_exceeded,FrameStatus::ok,index,work};
     metadata_bytes+=sizeof(Draw)*2; // vector growth and per-use ownership
     if(metadata_bytes+mask_bytes+surface_bytes*(max_layer_depth+1)>text::max_mask_bytes)
      return {Status::limit_exceeded,FrameStatus::ok,index,work};
     const auto x=bx+pen_x+g.offset_x,y=by-pen_y-g.offset_y;
     const auto floor64=[](std::int64_t n){return n/64-(n%64<0);};
     const auto ix=floor64(x),iy=floor64(y);
     const auto found=lookup.find(key(run.font.get(),g.id,run.font->raster_flags,unsigned(x-ix*64),unsigned(y-iy*64)));
     if(found==lookup.end())return {Status::missing_mask,FrameStatus::ok,index,work};
     const auto& m=found->second;
     const auto left=ix+m->bearing_left,top=iy-m->bearing_top;
     // All sums are < 2^40: per-glyph components and glyph count are bounded
     // by immutable ShapedRun, and pen checked on every iteration below.
     const Rect original{double(left),double(top),double(left+m->width),double(top+m->height)};
     if(displaced && !bounded(original))return {Status::unsupported,FrameStatus::ok,index,work};
     const auto r=intersect(current,original);
     const auto count=pixel_count(r);
     // Logical work model: old visit1 plus8 filter arithmetic units, not CPU time.
     const auto cost=std::is_same_v<ClipPolicy,FractionalRectA8Clip> && !integral_rect(r)?9u:1u;
     if(count>text::max_mask_operations-mask_pixels || !charge(work,count,cost))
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
     return {Status::unsupported,FrameStatus::ok,index,work};
    } else {
    const auto& s=sh->shadow;
    if(!masks || !sh->native || !sh->native->run) return {Status::unsupported,FrameStatus::ok,index,work};
    if((curve.radius!=0 && !GeneralTextStorage<Storage>) || (!std::is_same_v<ClipPolicy,FractionalRectA8Clip> && !integral_rect(current)))
     return {Status::unsupported,FrameStatus::ok,index,work};
    if(s.inset || s.spread_radius!=0 || s.blur_radius!=0 ||
       std::abs(s.offset_x)>8192 || std::abs(s.offset_y)>8192)
     return {Status::unsupported,FrameStatus::ok,index,work};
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
     return {Status::unsupported,FrameStatus::ok,index,work};
    std::int64_t pen_x=0,pen_y=0;
    for(const auto& g:run.glyphs) {
     if(cancelled(cancel))return {Status::cancelled,FrameStatus::ok,index,work};
     if(++glyph_uses>text::max_frame_glyphs)return {Status::limit_exceeded,FrameStatus::ok,index,work};
     metadata_bytes+=sizeof(Draw)*2;
     if(metadata_bytes+mask_bytes+surface_bytes*(max_layer_depth+1)>text::max_mask_bytes)
      return {Status::limit_exceeded,FrameStatus::ok,index,work};
     const auto x=bx+pen_x+g.offset_x,y=by-pen_y-g.offset_y;
     const auto floor64=[](std::int64_t n){return n/64-(n%64<0);};
     const auto ix=floor64(x),iy=floor64(y);
     const auto found=lookup.find(key(run.font.get(),g.id,run.font->raster_flags,unsigned(x-ix*64),unsigned(y-iy*64)));
     if(found==lookup.end())return {Status::missing_mask,FrameStatus::ok,index,work};
     const auto& m=found->second;
     const auto left=ix+m->bearing_left,top=iy-m->bearing_top;
     const Rect original{double(left),double(top),double(left+m->width),double(top+m->height)};
     if(displaced && !bounded(original))return {Status::unsupported,FrameStatus::ok,index,work};
     const auto r=intersect(current,original);
     const auto count=pixel_count(r);
     const auto cost=std::is_same_v<ClipPolicy,FractionalRectA8Clip> && !integral_rect(r)?9u:1u;
     if(count>text::max_mask_operations-mask_pixels || !charge(work,count,cost))
      return {Status::limit_exceeded,FrameStatus::ok,index,work};
     mask_pixels+=count;
     if(!empty(r)){Draw d{r,{},s.color,index};d.original=original;d.mask=m;if constexpr(GeneralTextStorage<Storage>)d.clip=curve;draws.push_back(std::move(d));}
     pen_x+=g.advance_x;pen_y+=g.advance_y;
     if(std::abs(pen_x)>(std::int64_t(1)<<40)||std::abs(pen_y)>(std::int64_t(1)<<40))
      return {Status::limit_exceeded,FrameStatus::ok,index,work};
    }
    } // else de la guarda if constexpr (D2)
   } else if(const auto* img=image_command(command)) {
    if(!img->image) return {Status::unsupported,FrameStatus::ok,index,work};
    // El recorte por viewport/clip no toca el source: el muestreo mapea
    // desde original (sin recortar), así que un tile parcialmente visible
    // muestrea la porción correcta automáticamente.
    const auto original=translated(img->destination),r=intersect(current,original);
    if(!empty(r)) {
     if(!charge(work,pixel_count(r),4))return {Status::limit_exceeded,FrameStatus::ok,index,work};
     Draw d{};d.rect=r;d.index=index;d.original=original;d.radius=0;d.clip=curve;d.image=img;draws.push_back(d);
    }
   } else if(const auto* clip=std::get_if<prep::PushClip>(&command)) {
    const double radius=clip->radii.top_left_x;
    if(masks) {
     const auto r=translated(clip->rect);
     if((radius!=0 && !GeneralTextStorage<Storage>) || !uniform(clip->radii) ||
        (!std::is_same_v<ClipPolicy,FractionalRectA8Clip> && !integral_rect(r)))
      return {Status::unsupported,FrameStatus::ok,index,work};
    }
    if(!uniform(clip->radii) || (radius>0 && (curve.radius>0 ||
       clip->rect.width<=0 || clip->rect.height<=0 ||
       2*radius>std::min(clip->rect.width,clip->rect.height))))
     return {Status::unsupported,FrameStatus::ok,index,work};
    clips.push_back({current,curve}); current=intersect(current,translated(clip->rect));
    if(radius>0) curve={translated(clip->rect),radius};
   } else if(std::holds_alternative<prep::PopClip>(command)) {
    // PreparedFrame guarantees balanced scopes and validated finite payloads.
    current=clips.back().bounds;curve=clips.back().curve;clips.pop_back();
   } else if(!std::holds_alternative<prep::PushTransform>(command) &&
             !std::holds_alternative<prep::PushScroll>(command) &&
             !std::holds_alternative<prep::PopScroll>(command) &&
             !std::holds_alternative<prep::PopTransform>(command) &&
             !std::holds_alternative<prep::BeginChunk>(command) &&
             !std::holds_alternative<prep::EndChunk>(command)) {
    return {Status::unsupported,FrameStatus::ok,index,work};
   }
   ++index;
  }
  // Charge clip work for each retained draw before any candidate is allocated.
  for(const auto& d:draws) if(d.clip.radius>0) {
   const auto bound=corner_bound(d.clip.original,d.rect,d.clip.radius);
   if(!charge(work,pixel_count(d.rect),2) || !charge(work,bound,768))
    return {Status::limit_exceeded,FrameStatus::ok,d.index,work};
   clip_corner_pixels+=bound;
  }
  if(cancelled(cancel)) return {Status::cancelled,FrameStatus::ok,index,work};
  auto layers=storage.layers(max_layer_depth);
  for(auto& layer:layers) {
   if(cancelled(cancel))return {Status::cancelled,FrameStatus::ok,index,work};
   layer.resize(std::size_t(surface_bytes));
  }
  const auto prepared_at=std::chrono::steady_clock::now();
  typename Storage::Store::Token token;
  if(auto s=store.prepare(token);s!=FrameStatus::ok) return failed(s);
  Guard<typename Storage::Store> guard{store,token};
  {
   std::span<std::uint8_t> pixels;
   if(auto s=store.candidate(token,pixels);s!=FrameStatus::ok) return failed(s);
   const auto stride=std::size_t(v.width)*4;
   for(int y=0;y<v.height;++y) {
    if(cancelled(cancel)) return {Status::cancelled,FrameStatus::ok,index,work};
    std::fill_n(pixels.data()+std::size_t(y)*stride,stride,std::uint8_t(0));
   }
   const auto root_pixels=pixels;
   auto alphas=storage.template vector<unsigned>();alphas.reserve(max_layer_depth);
   for(const auto& draw:draws) {
    index=draw.index;
    if(cancelled(cancel)) return {Status::cancelled,FrameStatus::ok,index,work};
    if(draw.layer_event==1) {
     pixels=layers[alphas.size()];alphas.push_back(byte(draw.layer_opacity));
     for(int y=0;y<v.height;++y){
      if(cancelled(cancel))return {Status::cancelled,FrameStatus::ok,index,work};
      std::fill_n(pixels.data()+std::size_t(y)*stride,stride,std::uint8_t(0));
     }
     continue;
    }
    if(draw.layer_event==-1) {
     const auto source=pixels;const auto opacity=alphas.back();alphas.pop_back();
     pixels=alphas.empty()?root_pixels:std::span<std::uint8_t>(layers[alphas.size()-1]);
     for(int y=0;y<v.height;++y){
      if(cancelled(cancel))return {Status::cancelled,FrameStatus::ok,index,work};
      for(int x=0;x<v.width;++x){
       const auto offset=std::size_t(y)*stride+std::size_t(x)*4;
       const unsigned alpha=mul(source[offset+3],opacity),inv=255-alpha;
       for(int c=0;c<4;++c)pixels[offset+c]=std::uint8_t(mul(source[offset+c],opacity)+mul(pixels[offset+c],inv));
      }
     }
     continue;
    }
    const auto r=draw.rect;
    const int x0=int(std::floor(r.l)),x1=int(std::ceil(r.r));
    const int y0=int(std::floor(r.t)),y1=int(std::ceil(r.b));
    // One reusable-per-draw scratch allocation: <=2*(8192+8192)*8 =256KiB.
    auto scratch=storage.template vector<double>();
    const auto nx=std::size_t(x1-x0),ny=std::size_t(y1-y0);
    if(draw.shadow) {
     scratch.resize(2*(nx+ny));
     const auto axis=[&](int first,int last,double low,double high,double a,double b,double el,double eh,double* values,double* excluded){
      for(int i=first;i<last;++i) {
       if(cancelled(cancel)) return Status::cancelled;
       const double lo=std::max(double(i),low),hi=std::min(double(i)+1,high);
       const double all=shadow_math::integral(lo,hi,a,b,draw.sigma);
       const double part=shadow_math::integral(std::max(lo,el),std::min(hi,eh),a,b,draw.sigma);
       if(!shadow_math::bounded(all,hi-lo) || !shadow_math::bounded(part,all)) return Status::numeric_error;
       values[i-first]=std::clamp(all,0.0,hi-lo);excluded[i-first]=std::clamp(part,0.0,values[i-first]);
      }
      return Status::ok;
     };
     auto status=axis(x0,x1,r.l,r.r,draw.source.l,draw.source.r,draw.excluded.l,draw.excluded.r,scratch.data(),scratch.data()+nx);
     if(status==Status::ok)status=axis(y0,y1,r.t,r.b,draw.source.t,draw.source.b,draw.excluded.t,draw.excluded.b,scratch.data()+2*nx,scratch.data()+2*nx+ny);
     if(status!=Status::ok)return {status,FrameStatus::ok,index,work};
    }
    const bool fractional_mask=std::is_same_v<ClipPolicy,FractionalRectA8Clip> && draw.mask && !integral_rect(draw.rect);
    const unsigned alpha=byte(draw.color.a);
    const unsigned channels[]{byte(draw.color.b),byte(draw.color.g),byte(draw.color.r)};
    for(int y=y0;y<y1;++y) {
     if(cancelled(cancel)) return {Status::cancelled,FrameStatus::ok,index,work};
     for(int x=x0;x<x1;++x) {
      const auto b=intersect(r,{double(x),double(y),double(x)+1,double(y)+1});
      if(draw.gradient) {
       double sums[4]{};
       // Ciclo 03 (§2.2, §2.6): píxel interior — el color es afín sobre el
       // píxel, así que una muestra en el centro iguala la media de 256.
       // El mismo predicado que el pre-paso de cargo. El píxel interior
       // es 1x1 completo, así que scale es 1/256 y sums*scale es la muestra.
       if(gradient_pixel_interior(draw.rect,draw.original,draw.radius,draw.clip,
                                  *draw.gradient,draw.gradient_rect,x,y)) {
        double sample[4];gradient_sample(*draw.gradient,draw.gradient_rect,x+.5,y+.5,sample);
        for(int c=0;c<4;++c)sums[c]=sample[c]*256;
       } else for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx) {
        const double px=b.l+(sx+.5)*(b.r-b.l)/16,py=b.t+(sy+.5)*(b.b-b.t)/16;
        if(!contains(draw.original,draw.radius,px,py) ||
           (draw.clip.radius>0&&!contains(draw.clip.original,draw.clip.radius,px,py)))continue;
        double sample[4];gradient_sample(*draw.gradient,draw.gradient_rect,px,py,sample);
        for(int c=0;c<4;++c)sums[c]+=sample[c];
       }
       const double scale=(b.r-b.l)*(b.b-b.t)/256;
       const unsigned sa=byte(std::clamp(sums[3]*scale,0.0,1.0)),inv=255-sa;
       auto* p=pixels.data()+std::size_t(y)*stride+std::size_t(x)*4;
       for(int c=0;c<3;++c)p[c]=std::uint8_t(std::min(sa,byte(std::clamp(sums[c]*scale,0.0,1.0)))+mul(p[c],inv));
       p[3]=std::uint8_t(sa+mul(p[3],inv));continue;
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
        if(draw.clip.radius>0 && !central(b,draw.clip)) {
         ++joint_sampled_pixels;unsigned inside=0;
         for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx)
          if(contains(draw.clip.original,draw.clip.radius,b.l+(sx+.5)*(b.r-b.l)/16,b.t+(sy+.5)*(b.b-b.t)/16))++inside;
         mask=(mask*inside+128)/256;
        }
       }
       const unsigned sa=mul(alpha,mask),inv=255-sa;
       auto* p=pixels.data()+std::size_t(y)*stride+std::size_t(x)*4;
       for(int c=0;c<3;++c)p[c]=std::uint8_t(mul(channels[c],sa)+mul(p[c],inv));
       p[3]=std::uint8_t(sa+mul(p[3],inv));continue;
      }
      if(draw.border) {
       if(b.l>=draw.inner_original.l && b.r<=draw.inner_original.r && b.t>=draw.inner_original.t && b.b<=draw.inner_original.b)continue;
       double sums[4]{};
       for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx){
        const double px=b.l+(sx+.5)*(b.r-b.l)/16,py=b.t+(sy+.5)*(b.b-b.t)/16;
        if(contains(draw.inner_original,0,px,py))continue;
        const auto side=border_math::owner(*draw.border,px-draw.displacement_x,py-draw.displacement_y);
        if(side<0 || !draw.border->sides[side].present)continue;
        const auto& s=draw.border->sides[side];
        if(s.style==AETHER_BORDER_STYLE_DASHED && !border_math::dash(*draw.border,side,px-draw.displacement_x,py-draw.displacement_y))continue;
        const double a=s.color.a;sums[0]+=s.color.b*a;sums[1]+=s.color.g*a;sums[2]+=s.color.r*a;sums[3]+=a;
       }
       const double scale=(b.r-b.l)*(b.b-b.t)/256;
       const unsigned sa=byte(std::clamp(sums[3]*scale,0.0,1.0)),inv=255-sa;
       auto* p=pixels.data()+std::size_t(y)*stride+std::size_t(x)*4;
       for(int c=0;c<3;++c)p[c]=std::uint8_t(std::min(sa,byte(std::clamp(sums[c]*scale,0.0,1.0)))+mul(p[c],inv));
       p[3]=std::uint8_t(sa+mul(p[3],inv));continue;
      }
      double covered;
      if(draw.shadow) {
       covered=scratch[x-x0]*scratch[2*nx+y-y0]-scratch[nx+x-x0]*scratch[2*nx+ny+y-y0];
       if(!shadow_math::bounded(covered,1))return {Status::numeric_error,FrameStatus::ok,index,work};
      } else if(draw.clip.radius>0 && !central(b,draw.clip)) {
       covered=joint_area(draw,b,joint_sampled_pixels);
      } else {
      const double outer_area=draw.radius>0?
       rounded_area(r,draw.original,draw.radius,x,y,sampled_pixels):area(r,x,y);
      const double inner_area=draw.inner_radius>0?
       rounded_area(draw.inner,draw.inner_original,draw.inner_radius,x,y,inner_sampled_pixels):area(draw.inner,x,y);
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
       auto* p=pixels.data()+std::size_t(y)*stride+std::size_t(x)*4;
       for(int c=0;c<3;++c)p[c]=std::uint8_t(std::min(sA,byte(sample[c]/255.0*op*cov))+mul(p[c],inv));
       p[3]=std::uint8_t(sA+mul(p[3],inv));
       continue;
      }
      const unsigned coverage=byte(std::clamp(covered,0.0,1.0));
      const unsigned sa=mul(alpha,coverage),inv=255-sa;
      auto* p=pixels.data()+std::size_t(y)*stride+std::size_t(x)*4;
      for(int c=0;c<3;++c) p[c]=std::uint8_t(mul(channels[c],sa)+mul(p[c],inv));
      p[3]=std::uint8_t(sa+mul(p[3],inv));
     }
    }
   }
  } // No borrowed view survives commit/discard, including exception unwinding.
  if(cancelled(cancel)) return {Status::cancelled,FrameStatus::ok,index,work};
  if(auto s=store.commit(token);s!=FrameStatus::ok) return failed(s);
  guard.active=false;
  return {Status::ok,FrameStatus::ok,0,work,corner_pixels,sampled_pixels,inner_corner_pixels,inner_sampled_pixels,clip_corner_pixels,joint_sampled_pixels,lookup.size(),mask_bytes,glyph_uses,mask_pixels,
   std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(prepared_at-started).count()),
   std::uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-prepared_at).count()),image_uses,image_bytes};
 } catch(const std::bad_alloc&) {return {Status::allocation_failed,FrameStatus::ok,index,work};} catch(...) {return storage.unexpected(index,work);}
}
}
