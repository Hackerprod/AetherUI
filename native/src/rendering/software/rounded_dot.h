#pragma once
// T4.4, cuarto paso: lado punteado (dotted) de un grupo de borde con esquinas
// redondeadas.
//
// Regla, igual que la de los navegadores en lo esencial: cada punto es un disco
// de diametro igual al grosor t del lado, centrado en la linea media del borde.
// La linea media es el contorno exterior encogido medio grosor de cada lado,
// con radios max(0, r - grosor / 2) (la misma regla que da los radios
// interiores, a medio camino). Los centros se reparten a lo largo de esa linea:
//
// - El tramo de un lado empieza y acaba en sus dos esquinas. En una esquina
//   exterior recta, en el punto de la linea media a t / 2 del vertice exterior
//   (la regla de border_math::dot). En una esquina redondeada cuya linea media
//   tambien es curva, en el punto donde la recta que reparte la esquina entre
//   los dos lados (del vertice exterior al interior, la de
//   rounded_border_owner) corta la elipse media: los dos lados ponen ahi un
//   punto, cada uno pinta la mitad que es suya y con el mismo grosor y color se
//   ve un solo punto entero. Si la linea media de la esquina no es curva (el
//   radio no llega a medio grosor), en su vertice, por donde pasa esa misma
//   recta.
// - Longitud S del tramo: la parte de arco de cada esquina (longitud de arco
//   sobre la elipse media, con las tablas de rounded_dash) y el tramo recto
//   entre ellas. n = max(1, redondeo(S / (2 t))) huecos, centros en
//   k * S / n para k = 0..n: el primero y el ultimo en los extremos y los demas
//   repartidos igual, a unos dos grosores. Es la regla de border_math::dot
//   medida sobre la linea media.
// - Un centro que cae en una parte de arco se coloca en la elipse media por
//   biseccion sobre su longitud de arco, una vez por grupo y cuadro.
//
// Una muestra del lado pinta si esta en alguno de esos discos:
// (x - cx)^2 + (y - cy)^2 <= t^2 / 4, en dobles. Solo se prueban los centros
// cuya coordenada a lo largo del lado queda a menos de t / 2 + 1/1024 de la de
// la muestra (los demas no pueden contenerla); quitar esa criba no cambia el
// resultado. Un lado cuyas dos esquinas exteriores son rectas usa
// border_math::dot tal cual, asi que pinta los mismos bytes que en un grupo
// sin radios.
//
// No es una aproximacion de otra figura: es la definicion del punteado con
// radios en este rasterizador. Lo que queda fuera del anillo (un disco junto a
// una esquina eliptica puede asomar un poco por fuera de la elipse exterior)
// lo recorta el anillo, como a cualquier otra muestra.
#include "rounded_dash.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <vector>
namespace aether::rendering::software::rounded_dot {
namespace p=aether::rendering::preparation;
inline constexpr double margin=1.0/1024;
struct Center { double x{},y{}; };
struct Side {
 bool rounded{};          // false: border_math::dot
 double radius{},r2{};    // t / 2 y t * t / 4
 double span{},step{};    // S y S / n
 int n{};                 // centros k * step, k = 0..n; n = 0: un solo centro (en la lista de esquina)
 double start_arc{},straight{};
 bool start_round{},end_round{}; // la linea media de la esquina inicial / final es curva
 double origin{},line{};  // coordenada a lo largo donde empieza el tramo recto y coordenada transversal de la linea media
 std::uint32_t first{},count{}; // centros fuera del tramo recto, en Dots::centers, ordenados a lo largo
};
struct Dots {
 std::array<Side,4> sides;
 std::vector<Center> centers;
 std::uint64_t evaluations{}; // centros colocados por biseccion y esquinas medias tabuladas (para el cobro)
};
enum class Build { ok, radii, too_many };
inline bool round_outer(double rx,double ry) noexcept {return rx>0 && ry>0;}
// Angulo parametrico de la elipse media con longitud de arco `target` (desde el
// punto del lado vertical, como rounded_dash::arc).
inline double invert(const rounded_dash::Corner& c,double target) noexcept {
 double lo=0,hi=rounded_dash::quarter_turn;
 for(int i=0;i<200;++i) {
  const double mid=(lo+hi)/2;
  if(!(mid>lo && mid<hi))break;
  if(rounded_dash::arc(c,mid)<target)lo=mid;else hi=mid;
 }
 return rounded_dash::arc(c,hi)-target<target-rounded_dash::arc(c,lo)?hi:lo;
}
// El centro en la posicion c va en el tramo recto salvo que caiga antes de el
// con la esquina inicial curva o despues con la final curva (con una esquina
// sin curva, k * paso puede pasar del final por redondeo y sigue siendo recto).
inline bool straight_part(const Side& sd,double c) noexcept {
 return !(sd.start_round && c<sd.start_arc) && !(sd.end_round && c>sd.start_arc+sd.straight);
}
inline Center at(const rounded_dash::Corner& c,double theta) noexcept {
 return {c.cx+c.sx*c.rx*std::cos(theta),c.cy+c.sy*c.ry*std::sin(theta)};
}
// Los lados con estilo punteado y grosor positivo que tocan una esquina
// exterior redondeada. Devuelve radii si el tramo recto de alguno sale negativo
// (dos esquinas que se pisan) y too_many si S / (6 t) pasa de max_segments.
inline Build make(const p::BorderGroup& g,double max_segments,Dots& out) {
 using border_math::thickness;
 out=Dots{};
 const double l=g.outer.x,t=g.outer.y,r=double(g.outer.x)+g.outer.width,b=double(g.outer.y)+g.outer.height;
 const auto& q=g.outer_radii;
 const double rx[]{q.top_left_x,q.top_right_x,q.bottom_right_x,q.bottom_left_x};
 const double ry[]{q.top_left_y,q.top_right_y,q.bottom_right_y,q.bottom_left_y};
 const double w[]{std::max(0.0,thickness(g,0)),std::max(0.0,thickness(g,1)),std::max(0.0,thickness(g,2)),std::max(0.0,thickness(g,3))};
 std::array<rounded_dash::Corner,4> mid{};
 bool needed[4]{};
 static constexpr int start[]{0,1,3,0},end[]{1,2,2,3};
 const auto dotted=[&](int s){const auto& d=g.sides[std::size_t(s)];return d.present && d.style==AETHER_BORDER_STYLE_DOTTED && w[s]>0;};
 for(int s=0;s<4;++s)if(dotted(s) && (round_outer(rx[start[s]],ry[start[s]]) || round_outer(rx[end[s]],ry[end[s]])))
  needed[start[s]]=needed[end[s]]=true;
 for(int k=0;k<4;++k) {
  if(!needed[k] || !round_outer(rx[k],ry[k]))continue;
  const double sx=(k==0||k==3)?-1:1,sy=k<2?-1:1;
  const int vertical=sx<0?3:1,horizontal=sy<0?0:2;
  const double mrx=rx[k]-w[vertical]/2,mry=ry[k]-w[horizontal]/2;
  if(!(mrx>0 && mry>0))continue;
  const double cx=sx<0?l+rx[k]:r-rx[k],cy=sy<0?t+ry[k]:b-ry[k];
  mid[std::size_t(k)]=rounded_dash::corner(mrx,mry,cx,cy,sx,sy,w[vertical],w[horizontal]);
  ++out.evaluations;
 }
 for(int s=0;s<4;++s) {
  auto& side=out.sides[std::size_t(s)];
  if(!dotted(s))continue;
  const int ka=start[s],kz=end[s];
  if(!round_outer(rx[ka],ry[ka]) && !round_outer(rx[kz],ry[kz]))continue;
  side.rounded=true;
  const double th=w[s];
  side.radius=th/2;side.r2=th*th/4;
  const bool horizontal=s%2==0;
  const auto& a=mid[std::size_t(ka)];const auto& z=mid[std::size_t(kz)];
  // Coordenada a lo largo de los extremos del tramo recto.
  const auto anchor=[&](int k,bool at_start){
   const bool round=round_outer(rx[k],ry[k]);
   const auto& c=mid[std::size_t(k)];
   if(horizontal) {
    const bool left=k==0||k==3;
    if(c.round)return c.cx;
    if(round)return left?l+w[3]/2:r-w[1]/2;
    return at_start?l+th/2:r-th/2;
   }
   const bool top=k<2;
   if(c.round)return c.cy;
   if(round)return top?t+w[0]/2:b-w[2]/2;
   return at_start?t+th/2:b-th/2;
  };
  const double from=anchor(ka,true),raw_to=anchor(kz,false);
  // Los lados llegan en float: un tramo recto nulo puede salir negativo por un
  // ulp (b-ry frente a t+ry). Hasta unos ulp de la caja es cero; mas, esquinas
  // que se pisan de verdad, y entonces se rechaza.
  const double slack=8*double(FLT_EPSILON)*std::max({1.0,std::fabs(l),std::fabs(r),std::fabs(t),std::fabs(b)});
  if(!(raw_to>=from-slack))return Build::radii;
  const double to=std::max(raw_to,from);
  side.start_arc=!a.round?0:horizontal?a.quarter-a.at_split:a.at_split;
  const double end_arc=!z.round?0:horizontal?z.quarter-z.at_split:z.at_split;
  side.straight=to-from;side.origin=from;side.start_round=a.round;side.end_round=z.round;
  side.line=s==0?t+th/2:s==1?r-th/2:s==2?b-th/2:l+th/2;
  side.span=side.start_arc+side.straight+end_arc;
  if(side.span/(6*th)>max_segments)return Build::too_many;
  side.first=std::uint32_t(out.centers.size());
  const auto place=[&](double c){
   if(straight_part(side,c))return;
   if(c<side.start_arc) {
    const double target=horizontal?a.at_split+c:a.at_split-c;
    out.centers.push_back(at(a,invert(a,target)));++out.evaluations;
   } else {
    const double local=c-(side.start_arc+side.straight);
    const double target=horizontal?z.quarter-local:local;
    out.centers.push_back(at(z,invert(z,target)));++out.evaluations;
   }
  };
  if(side.span>0) {
   const double n=std::max(1.0,std::floor(side.span/(2*th)+.5));
   side.n=int(n);side.step=side.span/n;
   for(int k=0;k<=side.n;++k)place(side.step*k);
  } else {
   // Tramo de longitud cero: un solo punto en su origen.
   side.n=0;
   const bool h=horizontal;
   out.centers.push_back(h?Center{from,side.line}:Center{side.line,from});
  }
  side.count=std::uint32_t(out.centers.size())-side.first;
  std::sort(out.centers.begin()+side.first,out.centers.end(),[horizontal](const Center& p,const Center& q){return horizontal?p.x<q.x:p.y<q.y;});
 }
 return Build::ok;
}
// Recorre los centros candidatos de la muestra (o del intervalo de muestras
// [main0, main1] a lo largo del lado) y llama a f(cx, cy) con cada uno, en
// coordenadas del grupo. f devuelve true para parar.
template<class F> inline void candidates(const Dots& d,int s,double main0,double main1,F&& f) noexcept {
 const Side& sd=d.sides[std::size_t(s)];
 const bool h=s%2==0;
 const double reach=sd.radius+margin;
 if(sd.n>0) {
  const double u0=sd.start_arc+(main0-sd.origin),u1=sd.start_arc+(main1-sd.origin);
  const double klo=std::max(0.0,std::ceil((u0-reach)/sd.step)),khi=std::min(double(sd.n),std::floor((u1+reach)/sd.step));
  for(double k=klo;k<=khi;++k) {
   const double c=sd.step*k;
   if(!straight_part(sd,c))continue;
   const double along=sd.origin+(c-sd.start_arc);
   if(h?f(along,sd.line):f(sd.line,along))return;
  }
 }
 const Center* first=d.centers.data()+sd.first;const Center* last=first+sd.count;
 const Center* it=std::lower_bound(first,last,main0-reach,[h](const Center& c,double m){return (h?c.x:c.y)<m;});
 for(;it!=last && (h?it->x:it->y)<=main1+reach;++it)if(f(it->x,it->y))return;
}
inline bool paints(const Dots& d,const p::BorderGroup& g,int s,double x,double y) noexcept {
 const Side& sd=d.sides[std::size_t(s)];
 if(!sd.rounded)return border_math::dot(g,s,x,y);
 const double main=s%2==0?x:y;
 bool hit=false;
 candidates(d,s,main,main,[&](double cx,double cy){const double ex=x-cx,ey=y-cy;hit=ex*ex+ey*ey<=sd.r2;return hit;});
 return hit;
}
// T4.4, sexto paso: numero de centros candidatos del intervalo [main0, main1]
// (0, 1 o 2 si hay mas de uno) y, con uno solo, su centro. Con uno solo, cada
// muestra del intervalo tiene ese candidato o ninguno; sin ninguno, su
// distancia a lo largo pasa de radius + margin, asi que la suma de cuadrados
// de paints tampoco llega a r2 con ese centro: paints da lo mismo que probar
// ese disco, con las mismas operaciones.
inline int only(const Dots& d,int s,double main0,double main1,double& cx,double& cy) noexcept {
 int found=0;
 candidates(d,s,main0,main1,[&](double a,double b){cx=a;cy=b;return ++found>1;});
 return found;
}
// Como border_math::dot_block: un pixel de interior de banda dado por la
// primera y la ultima posicion de sus muestras. 256 si las 256 caen en un mismo
// disco, 0 si ninguna cae en ninguno, -1 si hay que mirarlas una a una. Exacto:
// los candidatos de cada muestra estan entre los del intervalo; con uno solo,
// x - cx e y - cy son monotonos en la posicion y el maximo (o el minimo) de la
// suma de cuadrados, calculada como en paints, esta acotado por los extremos.
inline int block(const Dots& d,const p::BorderGroup& g,int s,double x0,double x1,double y0,double y1) noexcept {
 const Side& sd=d.sides[std::size_t(s)];
 if(!sd.rounded)return border_math::dot_block(g,s,x0,x1,y0,y1);
 const bool h=s%2==0;
 int found=0;double cx=0,cy=0;
 candidates(d,s,h?x0:y0,h?x1:y1,[&](double a,double b){cx=a;cy=b;return ++found>1;});
 if(found==0)return 0;
 if(found>1)return -1;
 const double ea=x0-cx,eb=x1-cx,va=y0-cy,vb=y1-cy;
 const double x_max=std::max(ea*ea,eb*eb),y_max=std::max(va*va,vb*vb);
 const double x_min=ea<=0&&eb>=0?0.0:std::min(ea*ea,eb*eb),y_min=va<=0&&vb>=0?0.0:std::min(va*va,vb*vb);
 if(x_max+y_max<=sd.r2)return 256;
 if(x_min+y_min>sd.r2)return 0;
 return -1;
}
}
