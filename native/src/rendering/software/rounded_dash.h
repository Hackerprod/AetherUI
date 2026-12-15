#pragma once
// T4.2, octavo paso: discontinuo de un lado de borde cuyo contorno exterior
// tiene esquinas redondeadas (radios por esquina o elipticos).
//
// Con esquinas rectas, el lado superior mide su posicion u = x - outer.x a lo
// largo de la anchura exterior W, reparte n = max(1, redondeo(W / (6 t)))
// periodos y pinta las muestras con |u / periodo - redondeo| < 1/4: un trazo
// centrado en cada esquina (medio de cada lado) y n - 1 trazos entre ellas
// (border_math::dash). Aqui la misma regla se aplica a lo largo del contorno
// exterior redondeado, medido en longitud de arco:
//
// - Cada esquina es un cuarto de elipse de radios rx (horizontal) y ry
//   (vertical). El corte entre los dos lados que se reparten la esquina es la
//   recta del vertice exterior de la caja al vertice de la caja interior, la
//   misma que usa rounded_border_owner para decidir de que lado es cada
//   muestra. El punto donde esa recta corta la elipse divide el cuarto en la
//   parte de cada lado.
// - El lado mide u desde ese punto de corte de su esquina inicial: dentro de
//   la esquina, la longitud de arco hasta la proyeccion radial de la muestra
//   (en coordenadas normalizadas por los radios, que es el angulo parametrico
//   de la elipse); en el tramo recto, la distancia a lo largo del lado; en la
//   esquina final, otra vez arco. La longitud total del lado L es la parte de
//   su esquina inicial, el tramo recto y la parte de su esquina final.
// - n = max(1, redondeo(L / (6 t))), periodo = L / n y la misma prueba de
//   cuarto de periodo. Con radios cero las partes de esquina valen cero y u y
//   L son los de border_math::dash (aun asi el nucleo solo usa esta ruta con
//   esquinas redondeadas).
//
// Una muestra del lado superior que queda por debajo del centro de la elipse
// de su esquina (solo pasa si el lado es mas grueso que el radio vertical) se
// proyecta al extremo del cuarto; ahi u puede saltar en la linea del centro.
// Queda escrito, es determinista y las dos rutas lo comparten.
//
// Longitud de arco: integral de sqrt(rx^2 sin^2 + ry^2 cos^2) en el angulo
// parametrico. Se tabula en 33 nodos por esquina, apretados hacia el extremo
// donde la velocidad cambia deprisa cuando la elipse es muy alargada, con
// Gauss-Legendre de 8 puntos por intervalo; cada muestra suma Gauss-Legendre de
// 4 puntos desde el nodo anterior. La prueba aether.rounded-dash compara con
// una integral densa independiente.
#include "border_math.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
namespace aether::rendering::software::rounded_dash {
namespace p=aether::rendering::preparation;
inline constexpr int nodes=32;
inline constexpr double quarter_turn=1.5707963267948966;
struct Corner {
 bool round{};
 double rx{},ry{},cx{},cy{},sx{},sy{};
 double split{},at_split{},quarter{};
 std::array<double,nodes+1> theta{},length{};
};
struct Side {
 double length{},period{1},start_part{},straight_start{},straight_end{},end_part{};
};
struct Geometry {
 std::array<Corner,4> corners;   // 0 arriba izquierda, 1 arriba derecha, 2 abajo derecha, 3 abajo izquierda
 std::array<Side,4> sides;       // 0 arriba, 1 derecha, 2 abajo, 3 izquierda
};
inline double speed(const Corner& c,double u) noexcept {
 const double a=c.rx*std::sin(u),b=c.ry*std::cos(u);
 return std::sqrt(a*a+b*b);
}
inline double gauss4(const Corner& c,double lo,double hi) noexcept {
 static constexpr double x[]{-0.8611363115940526,-0.3399810435848563,0.3399810435848563,0.8611363115940526};
 static constexpr double w[]{0.3478548451374538,0.6521451548625461,0.6521451548625461,0.3478548451374538};
 const double m=(lo+hi)/2,h=(hi-lo)/2;double s=0;
 for(int i=0;i<4;++i)s+=w[i]*speed(c,m+h*x[i]);
 return s*h;
}
inline double gauss8(const Corner& c,double lo,double hi) noexcept {
 static constexpr double x[]{-0.9602898564975363,-0.7966664774136267,-0.5255324099163290,-0.1834346424956498,
                             0.1834346424956498,0.5255324099163290,0.7966664774136267,0.9602898564975363};
 static constexpr double w[]{0.1012285362903763,0.2223810344533745,0.3137066458778873,0.3626837833783620,
                             0.3626837833783620,0.3137066458778873,0.2223810344533745,0.1012285362903763};
 const double m=(lo+hi)/2,h=(hi-lo)/2;double s=0;
 for(int i=0;i<8;++i)s+=w[i]*speed(c,m+h*x[i]);
 return s*h;
}
// Longitud de arco del angulo parametrico 0 (punto del lado vertical) a t.
inline double arc(const Corner& c,double t) noexcept {
 const auto it=std::upper_bound(c.theta.begin(),c.theta.end(),t);
 const std::size_t i=std::size_t(std::clamp<std::ptrdiff_t>((it-c.theta.begin())-1,0,nodes-1));
 return c.length[i]+gauss4(c,c.theta[i],t);
}
inline double angle(const Corner& c,double x,double y) noexcept {
 const double qx=c.sx*(x-c.cx)/c.rx,qy=c.sy*(y-c.cy)/c.ry;
 return std::atan2(std::max(qy,0.0),std::max(qx,0.0));
}
// tv: grosor del lado vertical de la esquina (medido en x); th: del horizontal.
inline Corner corner(double rx,double ry,double cx,double cy,double sx,double sy,double tv,double th) noexcept {
 Corner c;
 if(!(rx>0 && ry>0))return c;
 c.round=true;c.rx=rx;c.ry=ry;c.cx=cx;c.cy=cy;c.sx=sx;c.sy=sy;
 const double e=std::min(rx,ry)/std::max(rx,ry);
 for(int j=0;j<=nodes;++j) {
  double v=double(j)/nodes;
  if(e<.2){const double k=std::log(1/e);v=std::expm1(k*v)/std::expm1(k);}
  c.theta[std::size_t(j)]=quarter_turn*v;
 }
 if(ry>rx){std::array<double,nodes+1> m{};for(int j=0;j<=nodes;++j)m[std::size_t(j)]=quarter_turn-c.theta[std::size_t(nodes-j)];c.theta=m;}
 c.theta[0]=0;c.theta[nodes]=quarter_turn;
 c.length[0]=0;
 for(int j=0;j<nodes;++j)c.length[std::size_t(j+1)]=c.length[std::size_t(j)]+gauss8(c,c.theta[std::size_t(j)],c.theta[std::size_t(j+1)]);
 c.quarter=c.length[nodes];
 // Corte: recta del vertice exterior (1, 1) hacia el interior (1 - tv/rx, 1 - th/ry),
 // en coordenadas normalizadas, donde la elipse es la circunferencia unidad.
 const double dx=-tv/rx,dy=-th/ry,aa=dx*dx+dy*dy;
 if(aa>0) {
  const double s=(-(dx+dy)-std::sqrt(std::max(0.0,2*dx*dy)))/aa;
  c.split=std::clamp(std::atan2(1+s*dy,1+s*dx),0.0,quarter_turn);
 }
 c.at_split=arc(c,c.split);
 return c;
}
using border_math::thickness;
inline Geometry make(const p::BorderGroup& g) noexcept {
 Geometry geo;
 const double l=g.outer.x,t=g.outer.y,r=double(g.outer.x)+g.outer.width,b=double(g.outer.y)+g.outer.height;
 const auto& q=g.outer_radii;
 const double rx[]{q.top_left_x,q.top_right_x,q.bottom_right_x,q.bottom_left_x};
 const double ry[]{q.top_left_y,q.top_right_y,q.bottom_right_y,q.bottom_left_y};
 for(int k=0;k<4;++k) {
  const double sx=(k==0||k==3)?-1:1,sy=k<2?-1:1;
  const double cx=sx<0?l+rx[k]:r-rx[k],cy=sy<0?t+ry[k]:b-ry[k];
  const int vertical=sx<0?3:1,horizontal=sy<0?0:2;
  geo.corners[std::size_t(k)]=corner(rx[k],ry[k],cx,cy,sx,sy,std::max(0.0,thickness(g,vertical)),std::max(0.0,thickness(g,horizontal)));
 }
 static constexpr int start[]{0,1,3,0},end[]{1,2,2,3};
 for(int s=0;s<4;++s) {
  auto& side=geo.sides[std::size_t(s)];
  const bool horizontal=s%2==0;
  const auto& a=geo.corners[std::size_t(start[s])];const auto& z=geo.corners[std::size_t(end[s])];
  side.start_part=!a.round?0:horizontal?a.quarter-a.at_split:a.at_split;
  side.end_part=!z.round?0:horizontal?z.quarter-z.at_split:z.at_split;
  side.straight_start=horizontal?l+(a.round?a.rx:0):t+(a.round?a.ry:0);
  side.straight_end=horizontal?r-(z.round?z.rx:0):b-(z.round?z.ry:0);
  side.length=side.start_part+(side.straight_end-side.straight_start)+side.end_part;
  const double w=thickness(g,s);
  const double n=w>0?std::max(1.0,std::floor(side.length/(6*w)+.5)):1;
  side.period=side.length/n;
 }
 return geo;
}
// Posicion de la muestra (x, y), en coordenadas del grupo, a lo largo del lado.
inline double position(const Geometry& geo,int s,double x,double y) noexcept {
 static constexpr int start[]{0,1,3,0},end[]{1,2,2,3};
 const auto& side=geo.sides[std::size_t(s)];
 const bool horizontal=s%2==0;
 const double coord=horizontal?x:y;
 const auto& a=geo.corners[std::size_t(start[s])];const auto& z=geo.corners[std::size_t(end[s])];
 if(a.round && coord<side.straight_start) {
  const double l=arc(a,angle(a,x,y));
  return horizontal?l-a.at_split:a.at_split-l;
 }
 if(z.round && coord>side.straight_end) {
  const double l=arc(z,angle(z,x,y));
  return side.start_part+(side.straight_end-side.straight_start)+(side.end_part-(horizontal?l-z.at_split:z.at_split-l));
 }
 return side.start_part+(coord-side.straight_start);
}
inline bool dash(const Geometry& geo,int s,double x,double y) noexcept {
 const double phase=position(geo,s,x,y)/geo.sides[std::size_t(s)].period;
 return std::abs(phase-std::floor(phase+.5))<.25;
}
// Cobro de la evaluacion del arco. Una muestra evalua el arco de la esquina k
// solo si cae en el anillo y su lado (el horizontal o el vertical de k) es
// discontinuo y queda fuera de su tramo recto. Esas muestras estan dentro de
// dos rectangulos por esquina: el de las columnas de la esquina hasta
// max(ry, grosor horizontal) en vertical y el de sus filas hasta
// max(rx, grosor vertical) en horizontal (debajo de eso el hueco empieza o la
// muestra es del otro lado). De esos pixeles se descartan, con margen, los
// que quedan enteros fuera de la elipse exterior de k o enteros dentro del
// hueco (caja interior y, en cada caja de esquina interior que tocan, dentro
// de su elipse): ahi ninguna muestra llega a evaluar el arco. Cada pixel
// restante se cobra una vez por esquina. Todo en coordenadas de dispositivo.
struct Box { double l{},t{},r{},b{}; };
struct ArcCharge {
 Box outer,inner;
 double orx[4]{},ory[4]{},irx[4]{},iry[4]{};
 bool horizontal[4]{},vertical[4]{};     // lado horizontal / vertical de la esquina k discontinuo
 double down[4]{},across[4]{};           // max(ry, grosor horizontal), max(rx, grosor vertical)
 // Cuantas esquinas (de las de mask) cobran el pixel [x, x+1] x [y, y+1].
 int hits(long x,long y,unsigned mask=15) const noexcept {
  const double px=double(x),py=double(y),qx=px+1,qy=py+1;
  int n=0;
  for(int k=0;k<4;++k) {
   if(!(mask>>k&1) || !(orx[k]>0 && ory[k]>0) || !(horizontal[k]||vertical[k]))continue;
   const bool left=k==0||k==3,top=k<2;
   const auto touches=[&](double l,double t,double r,double b){return qx>l && px<r && qy>t && py<b;};
   const double cl=left?outer.l:outer.r-orx[k],cr=left?outer.l+orx[k]:outer.r;
   const double rt=top?outer.t:outer.b-ory[k],rb=top?outer.t+ory[k]:outer.b;
   const bool in_h=horizontal[k] && touches(cl,top?outer.t:outer.b-down[k],cr,top?outer.t+down[k]:outer.b);
   const bool in_v=vertical[k] && touches(left?outer.l:outer.r-across[k],rt,left?outer.l+across[k]:outer.r,rb);
   if(!in_h && !in_v)continue;
   // Entero fuera de la elipse exterior de k (pixel entero dentro del cuadrante).
   const double cx=left?outer.l+orx[k]:outer.r-orx[k],cy=top?outer.t+ory[k]:outer.b-ory[k];
   const bool quadrant=(left?qx<=cx:px>=cx) && (top?qy<=cy:py>=cy);
   if(quadrant) {
    const double nx=(std::clamp(cx,px,qx)-cx)/orx[k],ny=(std::clamp(cy,py,qy)-cy)/ory[k];
    if(nx*nx+ny*ny>1+1e-9)continue;
   }
   // Entero dentro del hueco.
   if(px>=inner.l && qx<=inner.r && py>=inner.t && qy<=inner.b) {
    bool hole=true;
    for(int j=0;j<4 && hole;++j) {
     if(!(irx[j]>0 && iry[j]>0))continue;
     const bool jl=j==0||j==3,jt=j<2;
     const double ix=jl?inner.l+irx[j]:inner.r-irx[j],iy=jt?inner.t+iry[j]:inner.b-iry[j];
     if(!touches(jl?inner.l:ix,jt?inner.t:iy,jl?ix:inner.r,jt?iy:inner.b))continue;
     const double fx=std::max(std::abs(px-ix),std::abs(qx-ix))/irx[j],fy=std::max(std::abs(py-iy),std::abs(qy-iy))/iry[j];
     if(fx*fx+fy*fy>1-1e-9)hole=false;
    }
    if(hole)continue;
   }
   ++n;
  }
  return n;
 }
 // Suma de hits sobre los pixeles que toca el rectangulo r (el dibujo recortado).
 std::uint64_t count(Box r) const noexcept {
  std::uint64_t total=0;
  if(!(r.r>r.l && r.b>r.t))return 0;
  for(int k=0;k<4;++k) {
   if(!(orx[k]>0 && ory[k]>0) || !(horizontal[k]||vertical[k]))continue;
   const bool left=k==0||k==3,top=k<2;
   const double w=std::max(orx[k],vertical[k]?across[k]:0.0),h=std::max(ory[k],horizontal[k]?down[k]:0.0);
   const double l=std::max(r.l,left?outer.l:outer.r-w),rr=std::min(r.r,left?outer.l+w:outer.r);
   const double t=std::max(r.t,top?outer.t:outer.b-h),b=std::min(r.b,top?outer.t+h:outer.b);
   if(!(rr>l && b>t))continue;
   for(long y=long(std::floor(t));double(y)<b;++y)for(long x=long(std::floor(l));double(x)<rr;++x) {
    total+=std::uint64_t(hits(x,y,1u<<k));
   }
  }
  return total;
 }
};
// outer e inner: las cajas del grupo ya en coordenadas de dispositivo (las
// mismas que usa el pintado).
inline ArcCharge arc_charge(const p::BorderGroup& g,Box outer,Box inner) noexcept {
 ArcCharge c;
 c.outer=outer;c.inner=inner;
 const auto& q=g.outer_radii;const auto& i=g.inner_radii;
 const double orx[]{q.top_left_x,q.top_right_x,q.bottom_right_x,q.bottom_left_x},ory[]{q.top_left_y,q.top_right_y,q.bottom_right_y,q.bottom_left_y};
 const double irx[]{i.top_left_x,i.top_right_x,i.bottom_right_x,i.bottom_left_x},iry[]{i.top_left_y,i.top_right_y,i.bottom_right_y,i.bottom_left_y};
 const auto dashed=[&](int s){return g.sides[std::size_t(s)].present && g.sides[std::size_t(s)].style==AETHER_BORDER_STYLE_DASHED;};
 for(int k=0;k<4;++k) {
  const int horizontal=k<2?0:2,vertical=(k==0||k==3)?3:1;
  c.orx[k]=orx[k];c.ory[k]=ory[k];c.irx[k]=irx[k];c.iry[k]=iry[k];
  c.horizontal[k]=dashed(horizontal);c.vertical[k]=dashed(vertical);
  c.down[k]=std::max(ory[k],thickness(g,horizontal));c.across[k]=std::max(orx[k],thickness(g,vertical));
 }
 return c;
}
}
