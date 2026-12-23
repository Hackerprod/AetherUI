#pragma once
// Efectos de texto de la ruta general: sombra con desenfoque (T4.8) y texto con
// degradado (la parte de texto de T4.5).
//
// Los dos parten de la tinta de una línea ya colocada: las máscaras A8 de sus
// glifos, en píxeles enteros de dispositivo, y sus líneas de decoración. El
// resultado se calcula aquí, una vez, en la fase de resolución, y entra en el
// cuadro como algo que los dos backends ya pintan igual:
//  - la sombra, como baldosas A8 que son los «glifos» de una fuente fabricada
//    para ella, con el color de la sombra: el mismo camino que una sombra de
//    texto sin desenfoque (CPU) y que el atlas de glifos (GPU);
//  - el degradado, como baldosas BGRA8 premultiplicadas alineadas a píxel: el
//    mismo camino que una imagen 1:1 (CPU) y que el atlas de imágenes (GPU).
// Así la CPU y la GPU componen los mismos bytes y no hay un desenfoque ni un
// degradado escritos dos veces.
//
// Definición de cada uno, en píxeles de dispositivo:
//  - Tinta: la unión de glifos y decoraciones, 1-(1-a)(1-b) donde se pisan.
//  - Sombra: la tinta, constante en cada píxel, por la gaussiana de
//    sigma = desenfoque/2 (CSS), promediada en cada píxel. Es la definición de
//    la sombra de caja (shadow_math.h): la sombra de un bloque de tinta llena da
//    lo mismo que la de una caja de ese tamaño.
//  - Degradado: el promedio del degradado en el píxel (una muestra en el centro
//    si ninguna parada cae dentro, 16x16 si cae) por la tinta. Interpola en
//    color premultiplicado, como los rellenos.
#include <aether/rendering/preparation/paint_snapshot.hpp>
#include "../software/shadow_math.h"
#include "../text/glyph_mask_a8.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aether::rendering::general::text_effects {
namespace p = aether::rendering::preparation;

// Caja de píxeles [l,r) x [t,b).
struct PixelBox {
 int l{},t{},r{},b{};
 bool empty()const noexcept{return r<=l||b<=t;}
 std::int64_t area()const noexcept{return empty()?0:std::int64_t(r-l)*(b-t);}
 PixelBox intersect(PixelBox o)const noexcept{return {std::max(l,o.l),std::max(t,o.t),std::min(r,o.r),std::min(b,o.b)};}
 PixelBox inflate(int n)const noexcept{return {l-n,t-n,r+n,b+n};}
 void add(PixelBox o)noexcept{if(o.empty())return;if(empty()){*this=o;return;}l=std::min(l,o.l);t=std::min(t,o.t);r=std::max(r,o.r);b=std::max(b,o.b);}
};
// Un glifo: su máscara y el píxel de su esquina superior izquierda.
struct InkGlyph { const text::GlyphMaskA8* mask{}; int x{},y{}; };
// Un trozo de decoración, en píxeles enteros; round: disco inscrito (punteado).
struct InkPiece { PixelBox box; bool round{}; };
struct Ink {
 std::vector<InkGlyph> glyphs;
 std::vector<InkPiece> pieces;
 PixelBox bounds()const noexcept {
  PixelBox out;
  for(const auto& g:glyphs)out.add({g.x,g.y,g.x+int(g.mask->width),g.y+int(g.mask->height)});
  for(const auto& q:pieces)out.add(q.box);
  return out;
 }
};

// Hasta esta área el resultado se calcula entero, aunque parte quede fuera de
// la superficie: así desplazar la página no lo cambia y sale de la caché. Uno
// mayor se recorta a lo que se ve.
inline constexpr std::int64_t whole_area=std::int64_t(4)<<20;
// Baldosas. Las de sombra caben varias en una página del atlas de glifos de la
// GPU (1024 px); las de degradado, en una del de imágenes (2048 px).
inline constexpr int shadow_tile_width=512,shadow_tile_height=256;
inline constexpr int gradient_tile_width=1024,gradient_tile_height=512;

// Tinta de `ink` en `box`, en [0,1], por filas.
inline std::vector<float> coverage(const Ink& ink,PixelBox box) {
 const std::size_t w=std::size_t(box.r-box.l);
 std::vector<float> out(w*std::size_t(box.b-box.t));
 for(const auto& g:ink.glyphs) {
  const auto& m=*g.mask;
  const PixelBox b=PixelBox{g.x,g.y,g.x+int(m.width),g.y+int(m.height)}.intersect(box);
  for(int y=b.t;y<b.b;++y) {
   const auto* src=m.bytes.data()+std::size_t(y-g.y)*m.stride+std::size_t(b.l-g.x);
   float* dst=out.data()+std::size_t(y-box.t)*w+std::size_t(b.l-box.l);
   for(int x=0;x<b.r-b.l;++x)if(src[x]){const float a=float(src[x])/255.f;dst[x]+=a*(1.f-dst[x]);}
  }
 }
 for(const auto& q:ink.pieces) {
  const PixelBox b=q.box.intersect(box);
  const double cx=(double(q.box.l)+q.box.r)/2,cy=(double(q.box.t)+q.box.b)/2,radius=double(q.box.b-q.box.t)/2;
  for(int y=b.t;y<b.b;++y)for(int x=b.l;x<b.r;++x) {
   float a=1;
   if(q.round) {
    int inside=0;
    for(int j=0;j<16;++j)for(int i=0;i<16;++i){const double dx=x+(i+.5)/16-cx,dy=y+(j+.5)/16-cy;inside+=dx*dx+dy*dy<=radius*radius;}
    a=float(inside)/256.f;
   }
   float& d=out[std::size_t(y-box.t)*w+std::size_t(x-box.l)];d+=a*(1.f-d);
  }
 }
 return out;
}

// ---- Desenfoque -----------------------------------------------------------------
// Alcance de la gaussiana a cada lado, en píxeles: fuera de 4 sigma queda menos
// de 1/15000 de la masa, muy por debajo de medio nivel de 8 bits.
inline int blur_reach(double sigma) noexcept {return int(std::ceil(4*sigma))+1;}

// Pesos w[0..reach] (simétricos) de un píxel de tinta a distancia k, promediada
// la gaussiana sobre el píxel de tinta y sobre el de destino: la segunda
// diferencia de sigma*Psi(x/sigma), con Psi'' = phi. Suman 1.
inline std::vector<double> pixel_weights(double sigma,int reach) {
 namespace sm=software::shadow_math;
 std::vector<double> w(std::size_t(reach)+1);
 const auto f=[&](int k){return sigma*sm::psi(-double(k)/sigma);}; // Psi(t)=t+Psi(-t): la recta se anula en la diferencia
 double sum=0;
 for(int k=0;k<=reach;++k) {
  w[std::size_t(k)]=k?std::max(0.0,f(k+1)-2*f(k)+f(k-1)):std::max(0.0,1+2*f(1)-2*f(0));
  sum+=k?2*w[std::size_t(k)]:w[0];
 }
 for(double& v:w)v/=sum;
 return w;
}
// Convolución separable de `in` (iw x ih, esquina en (0,0)) con w: devuelve
// (iw+2r) x (ih+2r) con la esquina en (-r,-r). Solo recorre la tinta no nula.
inline std::vector<float> convolve(const std::vector<float>& in,int iw,int ih,const std::vector<double>& w) {
 const int r=int(w.size())-1,n=2*r+1,ow=iw+2*r,oh=ih+2*r;
 std::vector<float> kernel(std::size_t(n),0.f);
 for(int k=-r;k<=r;++k)kernel[std::size_t(k+r)]=float(w[std::size_t(std::abs(k))]);
 std::vector<float> rows(std::size_t(ow)*std::size_t(ih)),out(std::size_t(ow)*std::size_t(oh));
 for(int y=0;y<ih;++y) {
  const float* src=in.data()+std::size_t(y)*std::size_t(iw);float* dst=rows.data()+std::size_t(y)*std::size_t(ow);
  for(int x=0;x<iw;++x) {
   const float a=src[x];if(a==0)continue;
   float* d=dst+x;const float* k=kernel.data();
   for(int i=0;i<n;++i)d[i]+=a*k[i];
  }
 }
 // Bandas de columnas para que las filas de destino quepan en la caché.
 constexpr int band=1024;
 for(int c0=0;c0<ow;c0+=band) {
  const int m=std::min(band,ow-c0);
  for(int y=0;y<ih;++y) {
   const float* src=rows.data()+std::size_t(y)*std::size_t(ow)+c0;
   for(int i=0;i<n;++i) {
    const float a=kernel[std::size_t(i)];
    float* d=out.data()+std::size_t(y+i)*std::size_t(ow)+c0;
    for(int x=0;x<m;++x)d[x]+=a*src[x];
   }
  }
 }
 return out;
}
struct Blurred { PixelBox box; std::vector<float> values; };
// Desenfoque de la tinta en `wanted` (o en lo que alcance, si es menos).
//
// Hasta sigma 8 es la convolución directa. Por encima, la tinta se reparte en
// una rejilla de paso d con sigma/d entre 4 y 8 (cada píxel entre sus dos
// nodos vecinos por eje, lineal, así que no se desplaza), se desenfoca esa
// rejilla y se interpola con cúbicas: la gaussiana ya no tiene detalle a esa
// escala y el error queda por debajo de 1/4000 (lo mide la prueba). La varianza
// que añade el reparto se resta de la gaussiana.
inline constexpr double direct_sigma=8;
inline Blurred blur(const Ink& ink,double sigma,PixelBox wanted) {
 const int reach=blur_reach(sigma);
 const PixelBox extent=ink.bounds();
 Blurred result;result.box=wanted.intersect(extent.inflate(reach));
 if(result.box.empty())return result;
 PixelBox source=extent.intersect(result.box.inflate(reach));
 if(source.empty()){result.box={};return result;}
 const int ow=result.box.r-result.box.l,oh=result.box.b-result.box.t;
 int d=1;while(sigma/d>direct_sigma)d*=2;
 if(d==1) {
  const auto full=convolve(coverage(ink,source),source.r-source.l,source.b-source.t,pixel_weights(sigma,reach));
  const PixelBox got=source.inflate(reach);const std::size_t gw=std::size_t(got.r-got.l);
  if(got.l==result.box.l&&got.t==result.box.t&&got.r==result.box.r&&got.b==result.box.b){result.values=std::move(full);return result;}
  result.values.assign(std::size_t(ow)*std::size_t(oh),0.f);
  const PixelBox common=got.intersect(result.box);
  for(int y=common.t;y<common.b;++y)
   std::copy_n(full.data()+std::size_t(y-got.t)*gw+std::size_t(common.l-got.l),std::size_t(common.r-common.l),
               result.values.data()+std::size_t(y-result.box.t)*std::size_t(ow)+std::size_t(common.l-result.box.l));
  return result;
 }
 // Rejilla con origen en la esquina de la tinta (no en la de lo que se ve), para
 // que recortar no la cambie. El nodo k está en el centro del bloque k de d
 // píxeles; hay uno más a cada lado para el reparto de los bordes.
 const auto floor_div=[](int a,int b){return a>=0?a/b:-((-a+b-1)/b);};
 const int bx0=floor_div(source.l-extent.l,d),by0=floor_div(source.t-extent.t,d);
 const int bx1=floor_div(source.r-1-extent.l,d)+1,by1=floor_div(source.b-1-extent.t,d)+1;
 source={extent.l+bx0*d,extent.t+by0*d,extent.l+bx1*d,extent.t+by1*d};
 const int cw=bx1-bx0+2,ch=by1-by0+2;
 std::vector<float> blocks(std::size_t(cw)*std::size_t(ch));
 double spread=0; // varianza media del reparto lineal, en px^2
 {
  // Por fase del píxel en su bloque: nodo de la izquierda (con el margen) y peso del de la derecha.
  std::vector<int> node(std::size_t(d),0);std::vector<float> right(std::size_t(d),0.f);
  for(int i=0;i<d;++i){const double at=(i-(d-1)/2.0)/d+1;const int k=int(std::floor(at));const double t=at-k;node[std::size_t(i)]=k;right[std::size_t(i)]=float(t);spread+=t*(1-t)*d;}
  const auto fine=coverage(ink,source);const int fw=source.r-source.l;const float unit=1.f/float(d*d);
  std::vector<float> line(std::size_t(cw),0.f);
  for(int y=0;y<source.b-source.t;++y) {
   const float* s=fine.data()+std::size_t(y)*std::size_t(fw);
   std::fill(line.begin(),line.end(),0.f);
   for(int x=0;x<fw;++x){const float a=s[x];if(a==0)continue;const auto i=std::size_t(x%d);float* o=line.data()+x/d+node[i];o[0]+=a*(1-right[i]);o[1]+=a*right[i];}
   const auto j=std::size_t(y%d);float* up=blocks.data()+std::size_t(y/d+node[j])*std::size_t(cw);float* down=up+cw;
   const float v=right[j]*unit,u=unit-v;
   for(int c=0;c<cw;++c){up[c]+=line[std::size_t(c)]*u;down[c]+=line[std::size_t(c)]*v;}
  }
 }
 // Varianza pedida: sigma^2 más la del píxel de tinta y la del de destino.
 const double coarse=std::sqrt(sigma*sigma+2.0/12-spread)/d;
 const int reach_c=int(std::ceil(4*coarse))+3; // con lo que piden las cúbicas
 std::vector<double> w(std::size_t(reach_c)+1);
 {double sum=0;for(int k=0;k<=reach_c;++k){w[std::size_t(k)]=std::exp(-.5*k*k/(coarse*coarse));sum+=k?2*w[std::size_t(k)]:w[0];}for(double& v:w)v/=sum;}
 const auto soft=convolve(blocks,cw,ch,w);
 const int sw=cw+2*reach_c,sh=ch+2*reach_c;
 // Cúbica de Lagrange de 4 puntos en cada una de las d fases del bloque.
 struct Tap { int first; float w[4]; };
 const auto taps=[&](int from,int count,int origin,int limit) {
  std::vector<Tap> out;out.resize(std::size_t(count));
  for(int i=0;i<count;++i) {
   const double at=(double(from+i-origin)-(d-1)/2.0)/d+1+reach_c; // índice en la rejilla
   const int k=int(std::floor(at));const double t=at-k;
   Tap& q=out[std::size_t(i)];q.first=k-1;
   q.w[0]=float(-t*(t-1)*(t-2)/6);q.w[1]=float((t+1)*(t-1)*(t-2)/2);q.w[2]=float(-(t+1)*t*(t-2)/2);q.w[3]=float((t+1)*t*(t-1)/6);
   if(q.first<0||q.first+3>=limit){q.first=std::clamp(q.first,0,std::max(0,limit-4));for(float& v:q.w)v=0;} // fuera del alcance: cero
  }
  return out;
 };
 const auto tx=taps(result.box.l,ow,source.l,sw),ty=taps(result.box.t,oh,source.t,sh);
 // Primero en horizontal las filas de la rejilla, después en vertical.
 std::vector<float> wide(std::size_t(ow)*std::size_t(sh));
 for(int y=0;y<sh;++y){const float* s=soft.data()+std::size_t(y)*std::size_t(sw);float* o=wide.data()+std::size_t(y)*std::size_t(ow);
  for(int x=0;x<ow;++x){const Tap& q=tx[std::size_t(x)];const float* v=s+q.first;o[x]=q.w[0]*v[0]+q.w[1]*v[1]+q.w[2]*v[2]+q.w[3]*v[3];}}
 result.values.resize(std::size_t(ow)*std::size_t(oh));
 for(int y=0;y<oh;++y) {
  const Tap& q=ty[std::size_t(y)];float* o=result.values.data()+std::size_t(y)*std::size_t(ow);
  const float* v[4];for(int k=0;k<4;++k)v[k]=wide.data()+std::size_t(q.first+k)*std::size_t(ow);
  for(int x=0;x<ow;++x)o[x]=q.w[0]*v[0][x]+q.w[1]*v[1][x]+q.w[2]*v[2][x]+q.w[3]*v[3][x];
 }
 return result;
}

// ---- Degradado ------------------------------------------------------------------
// Evaluación del degradado con la misma parametrización que los rellenos
// (gradient_sample y GradientAxis de render_kernel.h): t=0..1 a lo largo de
// |ancho*dx|+|alto*dy| por el centro de la caja, la última parada que coincide
// en un salto y mezcla en color premultiplicado (orden BGRA).
struct GradientField {
 const p::LinearGradientFill& g;double cx,cy,length;
 // left, top: esquina de la caja del degradado en las coordenadas de `average`.
 GradientField(const p::LinearGradientFill& gradient,double left,double top) noexcept : g(gradient),
  cx(left+double(gradient.gradient_rect.width)*.5),cy(top+double(gradient.gradient_rect.height)*.5),
  length(double(gradient.gradient_rect.width)*std::abs(double(gradient.direction_x))+double(gradient.gradient_rect.height)*std::abs(double(gradient.direction_y))) {}
 double t(double x,double y)const noexcept{return .5+((x-cx)*g.direction_x+(y-cy)*g.direction_y)/length;}
 void color(double at,double* out)const noexcept {
  const auto upper=std::upper_bound(g.stops.begin(),g.stops.end(),at,[](double v,const p::GradientStop& s){return v<double(s.offset);});
  const auto& a=upper==g.stops.begin()?g.stops.front():*(upper-1);const auto& b=upper==g.stops.end()?g.stops.back():*upper;
  const double u=upper==g.stops.begin()||upper==g.stops.end()?0:(at-a.offset)/(double(b.offset)-a.offset);
  const double aa=a.color.a,ba=b.color.a,o=g.opacity;
  out[0]=(a.color.b*aa+(b.color.b*ba-a.color.b*aa)*u)*o;out[1]=(a.color.g*aa+(b.color.g*ba-a.color.g*aa)*u)*o;
  out[2]=(a.color.r*aa+(b.color.r*ba-a.color.r*aa)*u)*o;out[3]=(aa+(ba-aa)*u)*o;
 }
 // Promedio en el píxel [x,x+1) x [y,y+1).
 void average(int x,int y,double* out)const noexcept {
  const double lo=t(g.direction_x>=0?x:x+1.0,g.direction_y>=0?y:y+1.0),hi=t(g.direction_x>=0?x+1.0:x,g.direction_y>=0?y+1.0:y);
  bool inside=false;for(const auto& s:g.stops)inside|=s.offset>lo&&s.offset<hi;
  if(!inside){color(t(x+.5,y+.5),out);return;}
  double sum[4]{};
  for(int j=0;j<16;++j)for(int i=0;i<16;++i){double c[4];color(t(x+(i+.5)/16,y+(j+.5)/16),c);for(int k=0;k<4;++k)sum[k]+=c[k];}
  for(int k=0;k<4;++k)out[k]=sum[k]/256;
 }
};

// ---- Resultados y caché ------------------------------------------------------------
// Un efecto calculado, relativo a su origen (el píxel de la esquina de la tinta).
struct Effect {
 struct ShadowTile { int x{},y{}; std::shared_ptr<const text::GlyphMaskA8> mask; };
 struct GradientTile { int x{},y{}; std::shared_ptr<const p::DecodedImage> image; };
 std::shared_ptr<const text::FontInstance> font; // de las baldosas de sombra
 std::vector<ShadowTile> shadow;
 std::vector<GradientTile> gradient;
 std::uint64_t work{},bytes{},used{};
};
// Efectos por contenido, conservados entre cuadros en la superficie. La clave
// dice qué glifos (fuente por su resumen, tamaño, opciones, glifo y fase) en
// qué píxeles respecto del origen, qué decoraciones, qué desenfoque o degradado
// y qué parte se calculó; el mismo efecto movido píxeles enteros da la misma.
// Lo que no se usó en el cuadro anterior se retira.
class Cache {
 std::unordered_map<std::string,std::shared_ptr<Effect>> entries_;
 std::uint64_t frame_{},bytes_{},hits_{},stores_{};
public:
 static constexpr std::uint64_t byte_budget=std::uint64_t(64)<<20;
 void begin_frame() {
  ++frame_;
  std::erase_if(entries_,[&](const auto& e){if(e.second->used+1<frame_){bytes_-=e.second->bytes;return true;}return false;});
 }
 std::shared_ptr<const Effect> find(const std::string& key) noexcept {
  const auto it=entries_.find(key);if(it==entries_.end())return nullptr;
  it->second->used=frame_;++hits_;return it->second;
 }
 void store(const std::string& key,const std::shared_ptr<Effect>& effect) {
  if(effect->bytes+bytes_>byte_budget)return; // lo de este cuadro y el anterior ya llena la caché
  effect->used=frame_;
  if(entries_.emplace(key,effect).second){bytes_+=effect->bytes;++stores_;}
 }
 std::uint64_t hits()const noexcept{return hits_;}
 std::uint64_t stores()const noexcept{return stores_;}
 std::uint64_t bytes()const noexcept{return bytes_;}
};

namespace detail {
template<class T> void pod(std::string& out,const T& v){static_assert(std::is_trivially_copyable_v<T>);out.append(reinterpret_cast<const char*>(&v),sizeof v);}
inline void ink_key(std::string& out,const Ink& ink,int ox,int oy) {
 const text::FontInstance* font=nullptr;
 pod(out,std::uint64_t(ink.glyphs.size()));
 for(const auto& g:ink.glyphs) {
  if(g.mask->font.get()!=font) {
   font=g.mask->font.get();
   out.push_back('F');out.append(font->source_hash);pod(out,font->face_index);pod(out,font->size_26_6);pod(out,font->raster_flags);
  }
  out.push_back('G');pod(out,g.mask->glyph_id);pod(out,g.mask->flags);pod(out,g.mask->phase_x);pod(out,g.mask->phase_y);pod(out,g.x-ox);pod(out,g.y-oy);
 }
 pod(out,std::uint64_t(ink.pieces.size()));
 for(const auto& q:ink.pieces){pod(out,q.box.l-ox);pod(out,q.box.t-oy);pod(out,q.box.r-ox);pod(out,q.box.b-oy);out.push_back(q.round?'o':'-');}
}
inline std::uint8_t level(double v) noexcept {return std::uint8_t(std::clamp(std::floor(v*255+.5),0.0,255.0));}
}

// Qué parte del efecto se calcula: entera si no es enorme; si lo es, lo que se ve.
inline PixelBox painted_part(PixelBox full,PixelBox surface) noexcept {return full.area()<=whole_area?full:full.intersect(surface);}

// Sombra con desenfoque `sigma` (px de dispositivo, > 0). `surface`: lo que se
// ve, en las coordenadas de la tinta. nullptr: no hay nada que pintar en ella.
// Las baldosas van respecto de la esquina de la tinta (ink.bounds()).
inline std::shared_ptr<const Effect> shadow(const Ink& ink,double sigma,std::int32_t size_26_6,PixelBox surface,Cache* cache) {
 const PixelBox extent=ink.bounds();
 if(extent.empty())return nullptr;
 const PixelBox full=extent.inflate(blur_reach(sigma));
 if(full.intersect(surface).empty())return nullptr;
 const PixelBox part=painted_part(full,surface);
 std::string key="aether text shadow 1\n";
 detail::pod(key,sigma);detail::pod(key,size_26_6);
 detail::pod(key,part.l-extent.l);detail::pod(key,part.t-extent.t);detail::pod(key,part.r-extent.l);detail::pod(key,part.b-extent.t);
 detail::ink_key(key,ink,extent.l,extent.t);
 if(cache)if(auto hit=cache->find(key))return hit;
 auto effect=std::make_shared<Effect>();
 // La fuente fabricada se identifica por la clave (SHA-256 en FontSource), así
 // que el atlas de la GPU reconoce las mismas baldosas en otro cuadro.
 effect->font=std::make_shared<const text::FontInstance>(
  std::make_shared<const text::FontSource>(std::vector<std::uint8_t>(key.begin(),key.end()),"text-shadow"),0,size_26_6,0);
 const auto soft=blur(ink,sigma,part);
 const int w=soft.box.r-soft.box.l,h=soft.box.b-soft.box.t;
 std::uint32_t id=1;
 for(int y0=0;y0<h;y0+=shadow_tile_height)for(int x0=0;x0<w;x0+=shadow_tile_width) {
  const int tw=std::min(shadow_tile_width,w-x0),th=std::min(shadow_tile_height,h-y0);
  std::vector<std::uint8_t> bytes(std::size_t(tw)*std::size_t(th));
  int l=tw,r=0,t=th,b=0; // lo que no es cero
  for(int y=0;y<th;++y) {
   const float* src=soft.values.data()+std::size_t(y0+y)*std::size_t(w)+std::size_t(x0);auto* dst=bytes.data()+std::size_t(y)*std::size_t(tw);
   for(int x=0;x<tw;++x)dst[x]=std::uint8_t(int(std::clamp(src[x]*255.f+.5f,0.f,255.f)));
   int a=0,z=tw;while(a<tw&&!dst[a])++a;while(z>a&&!dst[z-1])--z;
   if(a<z){l=std::min(l,a);r=std::max(r,z);t=std::min(t,y);b=y+1;}
  }
  if(l>=r)continue;
  const int cw=r-l,ch=b-t;
  std::vector<std::uint8_t> tight(std::size_t(cw)*std::size_t(ch));
  for(int y=0;y<ch;++y)std::memcpy(tight.data()+std::size_t(y)*std::size_t(cw),bytes.data()+std::size_t(t+y)*std::size_t(tw)+std::size_t(l),std::size_t(cw));
  effect->bytes+=tight.size();
  effect->shadow.push_back({soft.box.l+x0+l-extent.l,soft.box.t+y0+t-extent.t,
   std::make_shared<const text::GlyphMaskA8>(effect->font,id++,0,0,0,std::uint32_t(cw),std::uint32_t(ch),std::uint32_t(cw),0,0,std::move(tight))});
 }
 effect->work=std::uint64_t(part.area());effect->bytes+=2*key.size()+256;
 if(cache)cache->store(key,effect);
 return effect;
}

// La tinta pintada con el degradado. left, top: esquina de su caja en las
// coordenadas de la tinta (píxeles de dispositivo). Lo demás, como shadow().
inline std::shared_ptr<const Effect> gradient(const Ink& ink,const p::LinearGradientFill& g,double left,double top,PixelBox surface,Cache* cache) {
 const PixelBox full=ink.bounds();
 if(full.intersect(surface).empty())return nullptr;
 const PixelBox part=painted_part(full,surface);
 std::string key="aether text gradient 1\n";
 detail::pod(key,left-full.l);detail::pod(key,top-full.t);detail::pod(key,g.gradient_rect.width);detail::pod(key,g.gradient_rect.height);
 detail::pod(key,g.direction_x);detail::pod(key,g.direction_y);detail::pod(key,g.opacity);detail::pod(key,std::uint64_t(g.stops.size()));
 for(const auto& s:g.stops){detail::pod(key,s.offset);detail::pod(key,s.color);}
 detail::pod(key,part.l-full.l);detail::pod(key,part.t-full.t);detail::pod(key,part.r-full.l);detail::pod(key,part.b-full.t);
 detail::ink_key(key,ink,full.l,full.t);
 if(cache)if(auto hit=cache->find(key))return hit;
 auto effect=std::make_shared<Effect>();
 const GradientField field(g,left-full.l,top-full.t);
 const auto ink_values=coverage(ink,part);const int w=part.r-part.l,h=part.b-part.t;
 // Con el eje horizontal el color solo depende de la columna; con el vertical, de la fila.
 const bool by_column=g.direction_y==0,by_row=g.direction_x==0;
 std::vector<double> columns;
 if(by_column){columns.resize(std::size_t(w)*4);for(int x=0;x<w;++x)field.average(part.l-full.l+x,part.t-full.t,columns.data()+std::size_t(x)*4);}
 for(int y0=0;y0<h;y0+=gradient_tile_height)for(int x0=0;x0<w;x0+=gradient_tile_width) {
  const int tw=std::min(gradient_tile_width,w-x0),th=std::min(gradient_tile_height,h-y0);
  auto image=std::make_shared<p::DecodedImage>();image->width=tw;image->height=th;image->pixels.assign(std::size_t(tw)*std::size_t(th)*4,0);
  bool any=false;
  for(int y=0;y<th;++y) {
   const float* a=ink_values.data()+std::size_t(y0+y)*std::size_t(w)+std::size_t(x0);auto* dst=image->pixels.data()+std::size_t(y)*std::size_t(tw)*4;
   double row[4];if(by_row&&!by_column)field.average(part.l-full.l+x0,part.t-full.t+y0+y,row);
   for(int x=0;x<tw;++x) {
    if(a[x]==0)continue;
    double own[4];const double* c=by_column?columns.data()+std::size_t(x0+x)*4:by_row?row:own;
    if(c==own)field.average(part.l-full.l+x0+x,part.t-full.t+y0+y,own);
    const double k=a[x];const std::uint8_t alpha=detail::level(c[3]*k);
    if(!alpha)continue;
    for(int i=0;i<3;++i)dst[4*x+i]=std::min(alpha,detail::level(c[i]*k));
    dst[4*x+3]=alpha;any=true;
   }
  }
  if(!any)continue;
  // Identidad de la baldosa sin recorrer sus pixeles: el resumen de la clave y su numero.
  const auto id=text::detail::sha256(key+'#'+std::to_string(effect->gradient.size()));
  image->content_high=std::strtoull(id.substr(0,16).c_str(),nullptr,16);image->content_low=std::strtoull(id.substr(16,16).c_str(),nullptr,16)|1;
  effect->bytes+=image->pixels.size();
  effect->gradient.push_back({part.l-full.l+x0,part.t-full.t+y0,std::move(image)});
 }
 effect->work=std::uint64_t(part.area());effect->bytes+=key.size()+256;
 if(cache)cache->store(key,effect);
 return effect;
}
}
