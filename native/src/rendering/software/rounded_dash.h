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
//
// T4.2, decimotercer paso: cortes de trazo por esquina. Dentro de una esquina
// la posicion es a + sigma * arc(angulo), monotona en el angulo; los trazos
// empiezan y acaban donde la fase vale k +- 1/4. make busca esos angulos una
// vez por borde (biseccion sobre la misma funcion arc) y guarda el estado de
// cada intervalo entre cortes, evaluado con la regla exacta en su punto medio.
// Una muestra compara su direccion con la de cada corte con dos productos, sin
// arcotangente ni integral. Si cae a menos de un margen de un corte (o en el
// centro de la elipse) se resuelve con la regla exacta de siempre. El margen
// sale del error de la tabla de arco (salto de gauss4 frente a gauss8 en cada
// nodo) y de la velocidad minima de la esquina, min(rx, ry): fuera de el, la
// arc numerica no puede volver a cruzar el umbral. Con demasiados cortes o un
// margen grande la esquina no usa cortes.
#include "border_math.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
namespace aether::rendering::software::rounded_dash {
namespace p=aether::rendering::preparation;
inline constexpr int nodes=32;
inline constexpr double quarter_turn=1.5707963267948966;
struct Corner {
 bool round{};
 double rx{},ry{},cx{},cy{},sx{},sy{};
 double split{},at_split{},quarter{};
 double margin{-1};   // margen angular de los cortes (decimotercer paso); <0: sin cortes
 double irx{},iry{};  // 1/rx, 1/ry para los cortes
 std::array<double,nodes+1> theta{},length{};
};
#if defined(_MSC_VER)
#define AETHER_DASH_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
#define AETHER_DASH_NOINLINE __attribute__((noinline))
#else
#define AETHER_DASH_NOINLINE
#endif
inline constexpr int max_cuts=256;
inline bool no_cuts=false;   // solo para pruebas: siempre la regla exacta
struct Cuts {
 int n{-1};                   // -1: sin cortes, la esquina usa la regla exacta
 double margin{};             // en radianes del angulo parametrico
 // En el monton y solo si hay cortes: Geometry se crea en cada grupo de borde
 // y se copia al plan, y con arrays fijos pesaba unos 35 KB.
 std::vector<double> c,s;            // coseno y seno de cada corte, en orden creciente
 std::vector<unsigned char> state;   // trazo o hueco antes de cada corte (y tras el ultimo)
};
struct Side {
 double length{},period{1},start_part{},straight_start{},straight_end{},end_part{};
 Cuts start_cuts,end_cuts;    // esquina inicial y final del lado
};
struct Geometry {
 std::array<Corner,4> corners;   // 0 arriba izquierda, 1 arriba derecha, 2 abajo derecha, 3 abajo izquierda
 std::array<Side,4> sides;       // 0 arriba, 1 derecha, 2 abajo, 3 izquierda
 std::uint64_t evaluations{};    // evaluaciones de arc al buscar cortes y estados (para el cobro)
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
// Fuera de linea, como antes del decimotercer paso: sin el margen quedaba lo
// bastante corta para entrar en linea en el planificador y cambiar su codigo.
AETHER_DASH_NOINLINE inline Corner corner(double rx,double ry,double cx,double cy,double sx,double sy,double tv,double th) noexcept {
 Corner c;
 if(!(rx>0 && ry>0))return c;
 c.round=true;c.rx=rx;c.ry=ry;c.cx=cx;c.cy=cy;c.sx=sx;c.sy=sy;c.irx=1/rx;c.iry=1/ry;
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
// Margen de los cortes: el mayor salto de la tabla en un nodo (gauss4 desde el
// nodo anterior frente al valor tabulado), con holgura, sobre la velocidad
// minima; -1 si es grande (entonces no hay cortes). Aparte de corner(): los
// bordes punteados tambien usan Corner y no lo necesitan.
inline double cut_margin(const Corner& c) noexcept {
 if(!c.round)return -1;
 double jump=0;
 for(int j=1;j<=nodes;++j)jump=std::max(jump,std::abs(c.length[std::size_t(j-1)]+gauss4(c,c.theta[std::size_t(j-1)],c.theta[std::size_t(j)])-c.length[std::size_t(j)]));
 const double error=4*jump+1e-13*c.quarter,margin=std::max(1e-9,1e3*error/std::min(c.rx,c.ry));
 return std::isfinite(margin) && margin<1e-4?margin:-1;
}
using border_math::thickness;
inline void cuts(Geometry& geo,int s,bool start);
// Puede lanzar std::bad_alloc (los cortes van en el monton); render_frame lo
// convierte en allocation_failed. Fuera de linea: una vez por grupo
// discontinuo con radios, y en linea agrandaba el planificador.
AETHER_DASH_NOINLINE inline Geometry make(const p::BorderGroup& g) {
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
 // Cortes solo en los lados discontinuos, que son los que llaman a dash.
 bool measured[4]{};
 for(int s=0;s<4;++s) {
  if(!(g.sides[std::size_t(s)].present && g.sides[std::size_t(s)].style==AETHER_BORDER_STYLE_DASHED))continue;
  for(const int k:{start[s],end[s]})if(!measured[k]){geo.corners[std::size_t(k)].margin=cut_margin(geo.corners[std::size_t(k)]);measured[k]=true;}
  cuts(geo,s,true);cuts(geo,s,false);
 }
 return geo;
}
// Cortes de la esquina inicial (start) o final del lado s. En la esquina la
// posicion es a + sigma * arc, como en position.
inline void cuts(Geometry& geo,int s,bool start) {
 static constexpr int first[]{0,1,3,0},last[]{1,2,2,3};
 auto& side=geo.sides[std::size_t(s)];
 Cuts& out=start?side.start_cuts:side.end_cuts;
 out.n=-1;
 const Corner& c=geo.corners[std::size_t(start?first[s]:last[s])];
 if(!c.round || !(c.margin>0) || !(side.period>0) || !std::isfinite(side.period))return;
 const bool horizontal=s%2==0;
 // horizontal: l - at_split; vertical: at_split - l.
 double a=horizontal?-c.at_split:c.at_split,sigma=horizontal?1:-1;
 if(!start){a=side.start_part+(side.straight_end-side.straight_start)+side.end_part-a;sigma=-sigma;}
 const double p0=a/side.period,p1=(a+sigma*c.quarter)/side.period;
 const double lo=std::min(p0,p1),hi=std::max(p0,p1);
 if(!(hi-lo<2.0*max_cuts))return;
 std::array<double,max_cuts> at{};int n=0;
 for(double k=std::floor(lo-1);k<=hi+1;k+=1)for(double d:{-.25,.25}) {
  const double l=(side.period*(k+d)-a)/sigma;
  if(l>0 && l<c.quarter){if(n==max_cuts)return;at[std::size_t(n++)]=l;}
 }
 std::sort(at.begin(),at.begin()+n);
 std::array<double,max_cuts> theta{};
 out.c.resize(std::size_t(n));out.s.resize(std::size_t(n));out.state.resize(std::size_t(n)+1);
 for(int i=0;i<n;++i) {
  double u=0,v=quarter_turn;
  for(int it=0;it<64;++it){const double m=(u+v)/2;if(arc(c,m)<at[std::size_t(i)])u=m;else v=m;}
  theta[std::size_t(i)]=(u+v)/2;
  out.c[std::size_t(i)]=std::cos(theta[std::size_t(i)]);out.s[std::size_t(i)]=std::sin(theta[std::size_t(i)]);
 }
 geo.evaluations+=std::uint64_t(n)*64+std::uint64_t(n+1);
 for(int i=0;i<=n;++i) {
  const double u=i==0?0:theta[std::size_t(i-1)],v=i==n?quarter_turn:theta[std::size_t(i)];
  const double phase=(a+sigma*arc(c,(u+v)/2))/side.period;
  out.state[std::size_t(i)]=std::abs(phase-std::floor(phase+.5))<.25;
 }
 out.margin=c.margin;out.n=n;
}
// Intervalo de la muestra (x, y) entre los cortes, o -1 si cae a menos del
// margen de un corte o en el centro de la elipse (entonces, regla exacta).
inline int cut_index(const Cuts& k,const Corner& c,double x,double y) noexcept {
 const double qx=std::max(c.sx*(x-c.cx)*c.irx,0.0),qy=std::max(c.sy*(y-c.cy)*c.iry,0.0);
 const double m=k.margin*(qx+qy);
 if(!(m>0))return -1;
 // d = |q| sen(angulo - corte), decreciente con el corte: primer corte con d <= m.
 int lo=0,hi=k.n;
 while(lo<hi){const int mid=(lo+hi)/2;if(qy*k.c[std::size_t(mid)]-qx*k.s[std::size_t(mid)]>m)lo=mid+1;else hi=mid;}
 if(lo<k.n && qy*k.c[std::size_t(lo)]-qx*k.s[std::size_t(lo)]>=-m)return -1;
 return lo;
}
// Trazo segun los cortes: 1 o 0, o -1 si hay que usar la regla exacta.
inline int cut(const Cuts& k,const Corner& c,double x,double y) noexcept {
 if(k.n<0)return -1;
 const int i=cut_index(k,c,x,y);
 return i<0?-1:k.state[std::size_t(i)];
}
// Si todas las muestras de la caja [l, r] x [t, b] (coordenadas del grupo) se
// resuelven con los cortes, en el mismo intervalo. Las cuatro esquinas de la
// caja, con q recortado a no negativo, dan una caja en q; d - m y d + m son
// lineales en q, asi que si las cuatro esquinas quedan del mismo lado de cada
// corte con margen, toda la caja tambien.
inline bool box_decided(const Cuts& k,const Corner& c,double l,double t,double r,double b) noexcept {
 if(k.n<0)return false;
 const int i=cut_index(k,c,l,t);
 return i>=0 && cut_index(k,c,r,t)==i && cut_index(k,c,r,b)==i && cut_index(k,c,l,b)==i;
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
inline bool dash_exact(const Geometry& geo,int s,double x,double y) noexcept {
 const double phase=position(geo,s,x,y)/geo.sides[std::size_t(s)].period;
 return std::abs(phase-std::floor(phase+.5))<.25;
}
// Muestra en la esquina inicial (start) o final de un lado: la misma posicion
// que position(), con los cortes delante del arco. Fuera de linea: dentro del
// bucle de pixeles, el cuerpo en linea cambiaba el codigo de escenas sin
// bordes discontinuos con radios (+0,25 % de instrucciones en
// bordes_lados_esquina sin una sola llamada).
AETHER_DASH_NOINLINE inline bool dash_corner(const Geometry& geo,int s,double x,double y,bool start) noexcept {
 static constexpr int first[]{0,1,3,0},last[]{1,2,2,3};
 const auto& side=geo.sides[std::size_t(s)];
 const bool horizontal=s%2==0;
 const auto& c=geo.corners[std::size_t(start?first[s]:last[s])];
 if(!no_cuts){const int r=cut(start?side.start_cuts:side.end_cuts,c,x,y);if(r>=0)return r!=0;}
 const double l=arc(c,angle(c,x,y));
 const double at=start?(horizontal?l-c.at_split:c.at_split-l)
                      :side.start_part+(side.straight_end-side.straight_start)+(side.end_part-(horizontal?l-c.at_split:c.at_split-l));
 const double phase=at/side.period;
 return std::abs(phase-std::floor(phase+.5))<.25;
}
inline bool dash(const Geometry& geo,int s,double x,double y) noexcept {
 static constexpr int start[]{0,1,3,0},end[]{1,2,2,3};
 const auto& side=geo.sides[std::size_t(s)];
 const double coord=s%2==0?x:y;
 if(geo.corners[std::size_t(start[s])].round && coord<side.straight_start)return dash_corner(geo,s,x,y,true);
 if(geo.corners[std::size_t(end[s])].round && coord>side.straight_end)return dash_corner(geo,s,x,y,false);
 const double phase=(side.start_part+(coord-side.straight_start))/side.period;
 return std::abs(phase-std::floor(phase+.5))<.25;
}
// T4.2, decimocuarto paso: estado comun de las muestras de la caja
// [l, r] x [t, b] (coordenadas del grupo) del lado s, o -1 si no se puede
// afirmar. Todas las muestras han de ir a la misma esquina en dash() (la caja
// entera antes del tramo recto, o entera despues) y box_decided ha de dejar
// las cuatro esquinas de la caja en un mismo intervalo de sus cortes; entonces
// dash() da ese estado en cada muestra de dentro. Sin cortes (no_cuts), -1.
inline int box_state(const Geometry& geo,int s,double l,double t,double r,double b) noexcept {
 static constexpr int first[]{0,1,3,0},last[]{1,2,2,3};
 if(no_cuts)return -1;
 const auto& side=geo.sides[std::size_t(s)];
 const bool horizontal=s%2==0;
 const double lo=horizontal?l:t,hi=horizontal?r:b;
 bool start;
 if(geo.corners[std::size_t(first[s])].round && hi<side.straight_start)start=true;
 else if(geo.corners[std::size_t(last[s])].round && lo>side.straight_end)start=false;
 else return -1;
 const Cuts& k=start?side.start_cuts:side.end_cuts;
 const Corner& c=geo.corners[std::size_t(start?first[s]:last[s])];
 if(!box_decided(k,c,l,t,r,b))return -1;
 return k.state[std::size_t(cut_index(k,c,l,t))];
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
  const auto c=corners(r);
  return c[0]+c[1]+c[2]+c[3];
 }
 // Decimotercer paso: de los pixeles que cobra cada esquina, los que pueden
 // mandar alguna muestra a la regla exacta (un lado discontinuo de la esquina
 // sin cortes, o una caja de pixel que box_decided no resuelve). dx y dy: el
 // desplazamiento del grupo, como en el pintado.
 // Fuera de linea, como dash_corner: solo la llaman grupos discontinuos con
 // radios, y en linea cambiaba el codigo del planificador.
 AETHER_DASH_NOINLINE std::array<std::uint64_t,4> exact(const Geometry& geo,Box r,double dx,double dy) const noexcept {
  std::array<std::uint64_t,4> total{};
  if(!(r.r>r.l && r.b>r.t))return total;
  for(int k=0;k<4;++k) {
   if(!(orx[k]>0 && ory[k]>0) || !(horizontal[k]||vertical[k]))continue;
   const int hs=k<2?0:2,vs=(k==0||k==3)?3:1;
   const Cuts& hc=(k==0||k==3)?geo.sides[std::size_t(hs)].start_cuts:geo.sides[std::size_t(hs)].end_cuts;
   const Cuts& vc=(k==0||k==1)?geo.sides[std::size_t(vs)].start_cuts:geo.sides[std::size_t(vs)].end_cuts;
   const Corner& corner=geo.corners[std::size_t(k)];
   const bool left=k==0||k==3,top=k<2;
   const double w=std::max(orx[k],vertical[k]?across[k]:0.0),h=std::max(ory[k],horizontal[k]?down[k]:0.0);
   const double l=std::max(r.l,left?outer.l:outer.r-w),rr=std::min(r.r,left?outer.l+w:outer.r);
   const double t=std::max(r.t,top?outer.t:outer.b-h),b=std::min(r.b,top?outer.t+h:outer.b);
   if(!(rr>l && b>t))continue;
   for(long y=long(std::floor(t));double(y)<b;++y)for(long x=long(std::floor(l));double(x)<rr;++x) {
    if(!hits(x,y,1u<<k))continue;
    const double bl=double(x)-dx,bt=double(y)-dy,br=double(x+1)-dx,bb=double(y+1)-dy;
    if(no_cuts || (horizontal[k] && !box_decided(hc,corner,bl,bt,br,bb)) || (vertical[k] && !box_decided(vc,corner,bl,bt,br,bb)))++total[std::size_t(k)];
   }
  }
  return total;
 }
 // Lo mismo, esquina por esquina.
 std::array<std::uint64_t,4> corners(Box r) const noexcept {
  std::array<std::uint64_t,4> total{};
  if(!(r.r>r.l && r.b>r.t))return total;
  for(int k=0;k<4;++k) {
   if(!(orx[k]>0 && ory[k]>0) || !(horizontal[k]||vertical[k]))continue;
   const bool left=k==0||k==3,top=k<2;
   const double w=std::max(orx[k],vertical[k]?across[k]:0.0),h=std::max(ory[k],horizontal[k]?down[k]:0.0);
   const double l=std::max(r.l,left?outer.l:outer.r-w),rr=std::min(r.r,left?outer.l+w:outer.r);
   const double t=std::max(r.t,top?outer.t:outer.b-h),b=std::min(r.b,top?outer.t+h:outer.b);
   if(!(rr>l && b>t))continue;
   for(long y=long(std::floor(t));double(y)<b;++y)for(long x=long(std::floor(l));double(x)<rr;++x) {
    total[std::size_t(k)]+=std::uint64_t(hits(x,y,1u<<k));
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
