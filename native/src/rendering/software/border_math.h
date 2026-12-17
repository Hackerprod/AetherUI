#pragma once
#include <aether/rendering/preparation/paint_snapshot.hpp>
#include <algorithm>
#include <array>
#include <cmath>
// AETHER_KERNEL_NOINLINE deja fuera de linea los caminos poco frecuentes para
// no cambiar como se compila el bucle de pintado. AETHER_KERNEL_INLINE fuerza
// en linea los predicados que el bucle llama por muestra (corner_inside y
// border_math::owner): al crecer render_frame, GCC dejo de ponerlos en linea y
// otras escenas de bordes subieron cerca de un 4% de instrucciones
// (trigesima septima medida).
#ifndef AETHER_KERNEL_INLINE
#if defined(_MSC_VER)
#define AETHER_KERNEL_NOINLINE __declspec(noinline)
#define AETHER_KERNEL_INLINE __forceinline
#elif defined(__GNUC__) || defined(__clang__)
#define AETHER_KERNEL_NOINLINE __attribute__((noinline))
#define AETHER_KERNEL_INLINE inline __attribute__((always_inline))
#else
#define AETHER_KERNEL_NOINLINE
#define AETHER_KERNEL_INLINE inline
#endif
#endif
namespace aether::rendering::software::border_math {
namespace p=aether::rendering::preparation;
struct Point {double x,y;};
// Funcion de arista compartida por el oraculo (quad) y por el rasterizado por tramos.
inline double edge(Point a,Point b,double x,double y) noexcept {return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x);}
inline bool quad(const std::array<Point,4>& q,double x,double y) noexcept {
 for(unsigned i=0;i<4;++i)if(edge(q[i],q[(i+1)%4],x,y)<0)return false;
 return true;
}
AETHER_KERNEL_INLINE double thickness(const p::BorderGroup& g,int side) noexcept {
 const auto o=g.outer,i=g.inner;
 switch(side){case 0:return double(i.y)-o.y;case 1:return double(o.x)+o.width-i.x-i.width;case 2:return double(o.y)+o.height-i.y-i.height;default:return double(i.x)-o.x;}
}
AETHER_KERNEL_INLINE int owner(const p::BorderGroup& g,double x,double y) noexcept {
 const auto o=g.outer,i=g.inner;
 const Point a[]{ {o.x,o.y},{double(o.x)+o.width,o.y},{double(o.x)+o.width,double(o.y)+o.height},{o.x,double(o.y)+o.height} };
 const Point b[]{ {i.x,i.y},{double(i.x)+i.width,i.y},{double(i.x)+i.width,double(i.y)+i.height},{i.x,double(i.y)+i.height} };
 // Fixed top,right,bottom,left tie precedence, including absent sides.
 for(int s=0;s<4;++s)if(thickness(g,s)>0 && quad({a[s],a[(s+1)%4],b[(s+1)%4],b[s]},x,y))return s;
 return -1;
}
// T4.4: estilos de un lado recto que no son solido ni discontinuo.
// Profundidad de un punto en el lado: distancia desde el borde exterior de ese
// lado hacia dentro (0 en el borde exterior, el grosor en el interior).
inline double depth(const p::BorderGroup& g,int side,double x,double y) noexcept {
 const auto o=g.outer;
 switch(side){case 0:return y-o.y;case 1:return double(o.x)+o.width-x;case 2:return double(o.y)+o.height-y;default:return x-o.x;}
}
// Punteado: puntos redondos de diametro igual al grosor, centrados en la linea
// media del lado. El primero y el ultimo tienen el centro a medio grosor de los
// extremos (en la esquina se juntan con el del lado vecino) y los demas se
// reparten igual entre ellos, a unos dos grosores de distancia.
// T4.4 (decimoquinto paso de T4.2): los dos terminos de la prueba de dot(),
// e*e a lo largo del lado y v*v en profundidad. e solo depende de la
// coordenada a lo largo (x en los lados 0 y 2, y en 1 y 3) y v solo de la
// profundidad (la otra); dot() es e2 + v2 <= t*t/4 con estos mismos valores
// (las mismas operaciones; dot() las repite en linea para no cambiar como se
// compila shade(), y aether.straight-border-styles compara las dos).
inline void dot_terms(const p::BorderGroup& g,int side,double x,double y,double& e2,double& v2) noexcept {
 const double t=thickness(g,side),length=side%2==0?g.outer.width:g.outer.height;
 const double u=side%2==0?x-g.outer.x:y-g.outer.y,v=depth(g,side,x,y)-t/2;
 double c=length/2;
 if(length>t) {
  const double n=std::max(1.0,std::floor((length-t)/(2*t)+.5)),q=(length-t)/n;
  c=t/2+q*std::clamp(std::floor((u-t/2)/q+.5),0.0,n);
 }
 const double e=u-c;
 e2=e*e;v2=v*v;
}
inline bool dot(const p::BorderGroup& g,int side,double x,double y) noexcept {
 const double t=thickness(g,side),length=side%2==0?g.outer.width:g.outer.height;
 const double u=side%2==0?x-g.outer.x:y-g.outer.y,v=depth(g,side,x,y)-t/2;
 double c=length/2;
 if(length>t) {
  const double n=std::max(1.0,std::floor((length-t)/(2*t)+.5)),q=(length-t)/n;
  c=t/2+q*std::clamp(std::floor((u-t/2)/q+.5),0.0,n);
 }
 const double e=u-c;
 return e*e+v*v<=t*t/4;
}
// Tono de una muestra del lado: 0 si no pinta; si pinta, el factor por el que se
// multiplican r, g y b del color del lado (acotados a [0,1], el alfa no cambia).
// double: dos franjas de un tercio del grosor junto a los bordes exterior e
// interior del lado. groove y ridge: dos mitades, una oscura (.65) y otra clara
// (1.35). inset y outset: el lado entero oscuro o claro. Arriba e izquierda son
// los lados oscuros de inset y la mitad exterior oscura de groove. Factores y
// umbrales (double desde 3 px de grosor, groove y ridge desde 2; por debajo,
// el color sin tono) son los de los backends de Direct2D y Cairo.
// T4.4, segundo paso: un pixel de interior de banda de un lado punteado, dado
// por la primera y la ultima posicion de sus muestras (x0..x1, y0..y1, con las
// mismas expresiones que el bucle de muestras). Devuelve 256 si las 256 caen
// dentro de un mismo punto, 0 si ninguna cae en un punto, y -1 si hay que
// mirarlas una a una. Es exacto, no una aproximacion: el indice del punto es
// monotono en la coordenada a lo largo, asi que si la primera y la ultima
// columna eligen el mismo punto lo eligen todas; e = u - c y v son monotonos
// en la posicion, y cuadrado, suma y comparacion con redondeo correcto tambien
// lo son, de modo que el maximo (o el minimo) de e*e + v*v sobre las 256
// muestras, calculado como dot(), esta acotado por el de los extremos.
inline int dot_block(const p::BorderGroup& g,int side,double x0,double x1,double y0,double y1) noexcept {
 const double t=thickness(g,side),length=side%2==0?g.outer.width:g.outer.height;
 const bool along_x=side%2==0;
 const double ua=along_x?x0-g.outer.x:y0-g.outer.y,ub=along_x?x1-g.outer.x:y1-g.outer.y;
 const double va=depth(g,side,x0,y0)-t/2,vb=depth(g,side,x1,y1)-t/2;
 double c=length/2;
 if(length>t) {
  const double n=std::max(1.0,std::floor((length-t)/(2*t)+.5)),q=(length-t)/n;
  const double ka=std::clamp(std::floor((ua-t/2)/q+.5),0.0,n),kb=std::clamp(std::floor((ub-t/2)/q+.5),0.0,n);
  if(ka!=kb)return -1;
  c=t/2+q*ka;
 }
 const double ea=ua-c,eb=ub-c;
 const double e_max=std::max(ea*ea,eb*eb),v_max=std::max(va*va,vb*vb);
 const double e_min=ea<=0&&eb>=0?0.0:std::min(ea*ea,eb*eb),v_min=(va<=0&&vb>=0)||(vb<=0&&va>=0)?0.0:std::min(va*va,vb*vb);
 const double r=t*t/4;
 if(e_max+v_max<=r)return 256;
 if(e_min+v_min>r)return 0;
 return -1;
}
// T4.4, segundo paso: estilos cuyo tono solo depende de la profundidad de la
// muestra en su lado (doble, groove, ridge) o de nada (inset, outset). En lados
// rectos la profundidad de los lados 0 y 2 solo depende de y, y la de 1 y 3
// solo de x, asi que en un pixel de interior de banda basta un tono por fila o
// por columna de muestras.
inline bool layered(int style) noexcept {
 return style==AETHER_BORDER_STYLE_DOUBLE||style==AETHER_BORDER_STYLE_GROOVE||style==AETHER_BORDER_STYLE_RIDGE||
        style==AETHER_BORDER_STYLE_INSET||style==AETHER_BORDER_STYLE_OUTSET;
}
inline double shade(const p::BorderGroup& g,int side,double x,double y) noexcept {
 const int style=g.sides[side].style;
 const double t=thickness(g,side);
 const bool top_left=side==0||side==3;
 switch(style) {
 case AETHER_BORDER_STYLE_DOTTED: return dot(g,side,x,y)?1.0:0.0;
 case AETHER_BORDER_STYLE_DOUBLE: {
  if(!(t>=3))return 1;
  const double d=depth(g,side,x,y),b=t/3;
  return d<b||d>=t-b?1.0:0.0;
 }
 case AETHER_BORDER_STYLE_GROOVE: case AETHER_BORDER_STYLE_RIDGE: {
  if(!(t>=2))return 1;
  const bool dark=style==AETHER_BORDER_STYLE_GROOVE?top_left:!top_left;
  return (depth(g,side,x,y)<t/2)==dark?.65:1.35;
 }
 case AETHER_BORDER_STYLE_INSET: return top_left?.65:1.35;
 case AETHER_BORDER_STYLE_OUTSET: return top_left?1.35:.65;
 default: return 1;
 }
}
// T4.4, tercer paso: con radios, el doble y el relieve parten el anillo por
// contornos redondeados intermedios, como los navegadores: la caja exterior
// encogida en cada lado lo que da amount(lado), y cada radio exterior menos lo
// que encoge el lado que lo acorta, sin bajar de 0 (la regla de CSS que da el
// contorno interior cuando amount es el grosor entero). Cerrado: en un lado
// recto, dentro es profundidad >= amount, la misma comparacion que shade(),
// asi que en el interior de banda (fuera de las cajas de esquina) los dos dan
// lo mismo.
template<class Amount>
inline bool inside_inset(const p::BorderGroup& g,Amount amount,double x,double y) noexcept {
 const double wt=amount(0),wr=amount(1),wb=amount(2),wl=amount(3);
 if(!(depth(g,0,x,y)>=wt && depth(g,1,x,y)>=wr && depth(g,2,x,y)>=wb && depth(g,3,x,y)>=wl))return false;
 const auto& R=g.outer_radii;
 const double l=double(g.outer.x)+wl,t=double(g.outer.y)+wt,r=double(g.outer.x)+g.outer.width-wr,b=double(g.outer.y)+g.outer.height-wb;
 const double rx[4]{std::max(0.0,double(R.top_left_x)-wl),std::max(0.0,double(R.top_right_x)-wr),
                    std::max(0.0,double(R.bottom_right_x)-wr),std::max(0.0,double(R.bottom_left_x)-wl)};
 const double ry[4]{std::max(0.0,double(R.top_left_y)-wt),std::max(0.0,double(R.top_right_y)-wt),
                    std::max(0.0,double(R.bottom_right_y)-wb),std::max(0.0,double(R.bottom_left_y)-wb)};
 const double cx[4]{l+rx[0],r-rx[1],r-rx[2],l+rx[3]},cy[4]{t+ry[0],t+ry[1],b-ry[2],b-ry[3]};
 const bool box[4]{x<cx[0]&&y<cy[0],x>cx[1]&&y<cy[1],x>cx[2]&&y>cy[2],x<cx[3]&&y>cy[3]};
 for(int k=0;k<4;++k)if(box[k]) {
  const double dx=x-cx[k],dy=y-cy[k];
  if(dx*dx*(ry[k]*ry[k])+dy*dy*(rx[k]*rx[k])>(rx[k]*rx[k])*(ry[k]*ry[k]))return false;
 }
 return true;
}
// T4.4, noveno paso: inside_inset en las 256 muestras de un pixel, cuyas
// coordenadas extremas son x0 <= x1 e y0 <= y1. 1: todas dentro; 0: todas
// fuera; -1: no se sabe sin muestrear. Exacto en coma flotante: la
// profundidad de cada lado es monotona en una coordenada, y en la caja de
// cada esquina el termino de la elipse es monotono en |dx| y |dy|. Si una
// muestra queda fuera por un lado, tambien la extrema menos profunda; si
// queda fuera por una esquina, la extrema mas cercana al vertice esta en esa
// caja y mas lejos del centro. Por eso, las cuatro extremas dentro implican
// todas dentro. Todas fuera solo se afirma cuando una misma condicion falla
// en la extrema mas favorable. Mismas expresiones que inside_inset.
template<class Amount>
inline int inset_block(const p::BorderGroup& g,Amount amount,double x0,double x1,double y0,double y1) noexcept {
 if(inside_inset(g,amount,x0,y0) && inside_inset(g,amount,x1,y0) && inside_inset(g,amount,x0,y1) && inside_inset(g,amount,x1,y1))return 1;
 const double wt=amount(0),wr=amount(1),wb=amount(2),wl=amount(3);
 if(!(depth(g,0,x0,y1)>=wt) || !(depth(g,1,x0,y0)>=wr) || !(depth(g,2,x0,y0)>=wb) || !(depth(g,3,x1,y0)>=wl))return 0;
 const auto& R=g.outer_radii;
 const double l=double(g.outer.x)+wl,t=double(g.outer.y)+wt,r=double(g.outer.x)+g.outer.width-wr,b=double(g.outer.y)+g.outer.height-wb;
 const double rx[4]{std::max(0.0,double(R.top_left_x)-wl),std::max(0.0,double(R.top_right_x)-wr),
                    std::max(0.0,double(R.bottom_right_x)-wr),std::max(0.0,double(R.bottom_left_x)-wl)};
 const double ry[4]{std::max(0.0,double(R.top_left_y)-wt),std::max(0.0,double(R.top_right_y)-wt),
                    std::max(0.0,double(R.bottom_right_y)-wb),std::max(0.0,double(R.bottom_left_y)-wb)};
 const double cx[4]{l+rx[0],r-rx[1],r-rx[2],l+rx[3]},cy[4]{t+ry[0],t+ry[1],b-ry[2],b-ry[3]};
 // Muestra extrema mas cercana al centro de cada esquina y caja entera.
 const double fx[4]{x1,x0,x0,x1},fy[4]{y1,y1,y0,y0};
 const bool whole[4]{x1<cx[0]&&y1<cy[0],x0>cx[1]&&y1<cy[1],x0>cx[2]&&y0>cy[2],x1<cx[3]&&y0>cy[3]};
 for(int k=0;k<4;++k)if(whole[k]) {
  const double dx=fx[k]-cx[k],dy=fy[k]-cy[k];
  if(dx*dx*(ry[k]*ry[k])+dy*dy*(rx[k]*rx[k])>(rx[k]*rx[k])*(ry[k]*ry[k]))return 0;
 }
 return -1;
}
// Tono de una muestra del lado `side` en un grupo con radios. El doble pinta
// fuera del contorno a un tercio y dentro del de dos tercios; groove y ridge
// oscurecen o aclaran la parte de fuera del contorno a la mitad; inset y outset
// solo dependen del lado, como en shade(). Los umbrales de grosor son los del
// lado de la muestra, como en shade().
inline double shade_rounded(const p::BorderGroup& g,int side,double x,double y) noexcept {
 const int style=g.sides[side].style;
 const double t=thickness(g,side);
 const bool top_left=side==0||side==3;
 switch(style) {
 case AETHER_BORDER_STYLE_DOUBLE: {
  if(!(t>=3))return 1;
  const auto outer=[&](int s){return thickness(g,s)/3;};
  const auto inner=[&](int s){const double w=thickness(g,s);return w-w/3;};
  return !inside_inset(g,outer,x,y)||inside_inset(g,inner,x,y)?1.0:0.0;
 }
 case AETHER_BORDER_STYLE_GROOVE: case AETHER_BORDER_STYLE_RIDGE: {
  if(!(t>=2))return 1;
  const bool dark=style==AETHER_BORDER_STYLE_GROOVE?top_left:!top_left;
  const auto half=[&](int s){return thickness(g,s)/2;};
  return (!inside_inset(g,half,x,y))==dark?.65:1.35;
 }
 default: return shade(g,side,x,y);
 }
}
// Estilos cuyo tono con radios depende de contornos intermedios.
inline bool layered_rounded(int style) noexcept {
 return style==AETHER_BORDER_STYLE_DOUBLE || style==AETHER_BORDER_STYLE_GROOVE || style==AETHER_BORDER_STYLE_RIDGE;
}
// T4.4, noveno paso: el tono que shade_rounded da a todas las muestras del
// lado `side` de un pixel (extremas x0 <= x1, y0 <= y1), o -1 si no es el
// mismo en todas o no se sabe. Solo doble, groove y ridge; los mismos valores
// que shade_rounded, bit a bit.
inline double shade_rounded_block(const p::BorderGroup& g,int side,double x0,double x1,double y0,double y1) noexcept {
 const int style=g.sides[side].style;
 const double t=thickness(g,side);
 const bool top_left=side==0||side==3;
 switch(style) {
 case AETHER_BORDER_STYLE_DOUBLE: {
  if(!(t>=3))return 1;
  const auto outer=[&](int s){return thickness(g,s)/3;};
  const auto inner=[&](int s){const double w=thickness(g,s);return w-w/3;};
  const int o=inset_block(g,outer,x0,x1,y0,y1);
  if(o==0)return 1;
  const int i=inset_block(g,inner,x0,x1,y0,y1);
  if(i==1)return 1;
  return o==1 && i==0?0.0:-1.0;
 }
 case AETHER_BORDER_STYLE_GROOVE: case AETHER_BORDER_STYLE_RIDGE: {
  if(!(t>=2))return 1;
  const bool dark=style==AETHER_BORDER_STYLE_GROOVE?top_left:!top_left;
  const auto half=[&](int s){return thickness(g,s)/2;};
  const int h=inset_block(g,half,x0,x1,y0,y1);
  if(h<0)return -1;
  return (h==0)==dark?.65:1.35;
 }
 default: return -1;
 }
}
// T4.2, decimosexto paso: el contorno intermedio de inside_inset calculado
// una vez (Inset) y la misma prueba con esos numeros (inside). Mismas
// expresiones en el mismo orden: inside(g,make_inset(g,amount),x,y) da lo
// mismo que inside_inset(g,amount,x,y) (con -ffp-contract=off los productos
// guardados son los mismos numeros). aether.rounded-border-styles las compara.
struct Inset { double w[4]; double cx[4],cy[4],rx2[4],ry2[4],prod[4]; };
template<class Amount>
inline Inset make_inset(const p::BorderGroup& g,Amount amount) noexcept {
 Inset s{};
 const double wt=amount(0),wr=amount(1),wb=amount(2),wl=amount(3);
 s.w[0]=wt;s.w[1]=wr;s.w[2]=wb;s.w[3]=wl;
 const auto& R=g.outer_radii;
 const double l=double(g.outer.x)+wl,t=double(g.outer.y)+wt,r=double(g.outer.x)+g.outer.width-wr,b=double(g.outer.y)+g.outer.height-wb;
 const double rx[4]{std::max(0.0,double(R.top_left_x)-wl),std::max(0.0,double(R.top_right_x)-wr),
                    std::max(0.0,double(R.bottom_right_x)-wr),std::max(0.0,double(R.bottom_left_x)-wl)};
 const double ry[4]{std::max(0.0,double(R.top_left_y)-wt),std::max(0.0,double(R.top_right_y)-wt),
                    std::max(0.0,double(R.bottom_right_y)-wb),std::max(0.0,double(R.bottom_left_y)-wb)};
 const double cx[4]{l+rx[0],r-rx[1],r-rx[2],l+rx[3]},cy[4]{t+ry[0],t+ry[1],b-ry[2],b-ry[3]};
 for(int k=0;k<4;++k){s.cx[k]=cx[k];s.cy[k]=cy[k];s.rx2[k]=rx[k]*rx[k];s.ry2[k]=ry[k]*ry[k];s.prod[k]=(rx[k]*rx[k])*(ry[k]*ry[k]);}
 return s;
}
inline bool inside(const p::BorderGroup& g,const Inset& s,double x,double y) noexcept {
 if(!(depth(g,0,x,y)>=s.w[0] && depth(g,1,x,y)>=s.w[1] && depth(g,2,x,y)>=s.w[2] && depth(g,3,x,y)>=s.w[3]))return false;
 const bool box[4]{x<s.cx[0]&&y<s.cy[0],x>s.cx[1]&&y<s.cy[1],x>s.cx[2]&&y>s.cy[2],x<s.cx[3]&&y>s.cy[3]};
 for(int k=0;k<4;++k)if(box[k]) {
  const double dx=x-s.cx[k],dy=y-s.cy[k];
  if(dx*dx*s.ry2[k]+dy*dy*s.rx2[k]>s.prod[k])return false;
 }
 return true;
}
// Los tres contornos que usa shade_rounded: a un tercio y a dos tercios del
// grosor (doble) y a la mitad (groove y ridge), con las mismas lambdas.
struct RoundedInsets { Inset outer,inner,half; };
inline RoundedInsets rounded_insets(const p::BorderGroup& g) noexcept {
 RoundedInsets r;
 r.outer=make_inset(g,[&](int s){return thickness(g,s)/3;});
 r.inner=make_inset(g,[&](int s){const double w=thickness(g,s);return w-w/3;});
 r.half=make_inset(g,[&](int s){return thickness(g,s)/2;});
 return r;
}
// shade_rounded con los contornos ya calculados: el mismo tono, bit a bit.
inline double shade_rounded_with(const p::BorderGroup& g,const RoundedInsets& c,int side,double x,double y) noexcept {
 const int style=g.sides[side].style;
 const double t=thickness(g,side);
 const bool top_left=side==0||side==3;
 switch(style) {
 case AETHER_BORDER_STYLE_DOUBLE:
  if(!(t>=3))return 1;
  return !inside(g,c.outer,x,y)||inside(g,c.inner,x,y)?1.0:0.0;
 case AETHER_BORDER_STYLE_GROOVE: case AETHER_BORDER_STYLE_RIDGE: {
  if(!(t>=2))return 1;
  const bool dark=style==AETHER_BORDER_STYLE_GROOVE?top_left:!top_left;
  return (!inside(g,c.half,x,y))==dark?.65:1.35;
 }
 default: return shade(g,side,x,y);
 }
}
inline bool dash(const p::BorderGroup& g,int side,double x,double y) noexcept {
 const double t=thickness(g,side),length=(side%2==0?g.outer.width:g.outer.height);
 const double n=std::max(1.0,std::floor(length/(6*t)+.5));
 const double period=length/n;
 const double u=side%2==0?x-g.outer.x:y-g.outer.y;
 const double phase=u/period;
 return std::abs(phase-std::floor(phase+.5))<.25;
}
}
