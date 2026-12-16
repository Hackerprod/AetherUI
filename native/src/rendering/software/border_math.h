#pragma once
#include <aether/rendering/preparation/paint_snapshot.hpp>
#include <algorithm>
#include <array>
#include <cmath>
namespace aether::rendering::software::border_math {
namespace p=aether::rendering::preparation;
struct Point {double x,y;};
// Funcion de arista compartida por el oraculo (quad) y por el rasterizado por tramos.
inline double edge(Point a,Point b,double x,double y) noexcept {return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x);}
inline bool quad(const std::array<Point,4>& q,double x,double y) noexcept {
 for(unsigned i=0;i<4;++i)if(edge(q[i],q[(i+1)%4],x,y)<0)return false;
 return true;
}
inline double thickness(const p::BorderGroup& g,int side) noexcept {
 const auto o=g.outer,i=g.inner;
 switch(side){case 0:return double(i.y)-o.y;case 1:return double(o.x)+o.width-i.x-i.width;case 2:return double(o.y)+o.height-i.y-i.height;default:return double(i.x)-o.x;}
}
inline int owner(const p::BorderGroup& g,double x,double y) noexcept {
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
inline bool dash(const p::BorderGroup& g,int side,double x,double y) noexcept {
 const double t=thickness(g,side),length=(side%2==0?g.outer.width:g.outer.height);
 const double n=std::max(1.0,std::floor(length/(6*t)+.5));
 const double period=length/n;
 const double u=side%2==0?x-g.outer.x:y-g.outer.y;
 const double phase=u/period;
 return std::abs(phase-std::floor(phase+.5))<.25;
}
}
