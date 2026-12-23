#pragma once
// Sombra exterior con radios (T4.2): la cobertura de cada pixel es la integral,
// sobre el pixel menos la caja B, de la figura de la sombra S convolucionada con
// la gaussiana de desviacion sigma. Sin aproximar la figura: S se escribe como su
// rectangulo menos la muesca de cada esquina (la zona de la caja de esquina que
// queda fuera de la elipse), y cada muesca se parte en el punto donde el arco
// tiene pendiente 1:
//   - un rectangulo pegado al vertice, separable como el resto de la sombra;
//   - la parte casi vertical del arco, integrada en v: para cada v, la muesca es
//     el tramo [vertice, l(v)] de la fila;
//   - la parte casi horizontal, integrada en u con el tramo [vertice, m(u)].
// La integral de cada parte sobre el pixel es exacta en la otra variable (forma
// cerrada con la funcion Psi) y Gauss-Legendre de 16 nodos por tramo de
// longitud segment*sigma en la variable de la parte; en las dos partes la
// pendiente del arco no pasa de 1, asi que las dos funciones que se multiplican
// varian a la escala de sigma. Lo que queda a mas de reach*sigma de una muesca no
// la toca: Phi(-7) = 1.3e-12.
// El hueco de B: en un pixel que no toca ninguna caja de esquina de B, B es su
// rectangulo y la integral se resta en forma cerrada; en uno que cruza el arco de
// B se integra exactamente cada una de sus 16x16 subceldas y se suman las que
// tienen el centro fuera de B: el mismo predicado y la misma rejilla de 16x16
// muestras por pixel que el relleno redondeado de la caja (si el rectangulo de
// la caja no recorta el pixel, las mismas muestras).
// Sin desenfoque (sigma 0) la cobertura es el area de S menos B, con 16x16
// muestras en los pixeles que tocan una caja de esquina de S o de B.
#include <array>
#include <optional>
#include <limits>
#include <utility>
#include <vector>
#include <bit>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace aether::rendering::software::rounded_shadow {

inline constexpr double reach=7;    // sigmas
inline constexpr double segment=3;  // sigmas por tramo de 16 nodos (error medido < 1e-6)
inline constexpr int max_part_nodes=4096;
// Memoria de las tablas de un dibujo (32 MiB); mas alla el plan rechaza la
// sombra (shadow_extent) en vez de aproximarla, igual que con max_part_nodes.
inline constexpr std::size_t max_doubles=std::size_t(1)<<22;
inline constexpr double gl_x[8]{.095012509837637440185,.28160355077925891323,.45801677765722738634,.61787624440264374845,.75540440835500303390,.86563120238783174388,.94457502307323257608,.98940093499164993260};
inline constexpr double gl_w[8]{.18945061045506849629,.18260341504492358887,.16915651939500253819,.14959598881657673208,.12462897125553387205,.09515851168249278481,.06225352393864789286,.02715245941175409485};

struct Box { double l,t,r,b; };
// Radios en el orden de Corners: arriba izquierda, arriba derecha, abajo
// derecha, abajo izquierda.
struct Radii { double x[4]{},y[4]{}; };

inline double cdf(double t) noexcept {return .5*std::erfc(-t*0.70710678118654752440);}
inline double psi(double t) noexcept {return t*cdf(t)+0.39894228040143267794*std::exp(-.5*t*t);}
// Integral en [lo,hi] de Phi((x-a)/s). Con lo a la derecha de a usa
// Psi(t) = t + Psi(-t) para no restar dos numeros grandes casi iguales.
inline double ramp(double lo,double hi,double a,double s) noexcept {
 if(!(hi>lo)) return 0;
 const double t0=(lo-a)/s,t1=(hi-a)/s;
 if(t0>=0) return (hi-lo)+s*(psi(-t1)-psi(-t0));
 return s*(psi(t1)-psi(t0));
}
// Integral en [lo,hi] de la gaussiana de [a,b]: masa que [a,b] deja en el tramo.
inline double band(double lo,double hi,double a,double b,double s) noexcept {
 if(!(hi>lo) || !(b>a)) return 0;
 return ramp(lo,hi,a,s)-ramp(lo,hi,b,s);
}
// Integral en [lo,hi] de g(x-v): Phi((hi-v)/s)-Phi((lo-v)/s), en la cola buena.
inline double bump(double lo,double hi,double v,double s) noexcept {
 if(!(hi>lo)) return 0;
 const double k=0.70710678118654752440/s,u=(hi-v)*k,w=(lo-v)*k;
 if(w>=0) return .5*(std::erfc(w)-std::erfc(u));
 if(u<=0) return .5*(std::erfc(-u)-std::erfc(-w));
 return 1-.5*(std::erfc(u)+std::erfc(-w));
}

// Primitivas por borde: band(lo,hi,a,b,s) = band_at(hi)-band_at(lo) y
// bump(lo,hi,v,s) = cdf((hi-v)/s)-cdf((lo-v)/s). Con ellas cada borde de pixel
// o de subcelda se evalua una vez y cada tramo es una resta. tail(t) =
// Psi(-|t|) no pasa de 0.4 y Psi(t) = max(t,0)+tail(t), asi que band_at no resta
// numeros grandes: su parte lineal es clamp(t,a,b)-a.
// Mas alla de 9 sigmas Psi(-9) < 1e-20 y 1-Phi(9) < 1e-19: se toman como 0 y 1,
// el mismo numero en el oraculo y en los tramos; ahorra el erfc en los bordes
// lejos de un borde de la figura, que son la mayoria.
inline constexpr double far=9;
#ifdef RS_COUNT
inline unsigned long long rs_calls=0;
// Prueba de sombras repetidas: el plan no reutiliza tablas (todo lo demas igual).
inline bool rs_no_reuse=false;
// Terminos por pixel de las muescas: hechos en notch, y cobrados en la zona a un
// pixel que fue por subceldas (sampled_cover tiene su propio cobro).
inline unsigned long long rs_terms=0,rs_terms_unused=0;
// Busquedas resueltas en la memoria de arco de unas tablas compartidas.
inline unsigned long long rs_memo_hits=0;
// Pixeles de muesca cuya parte en B es 0 exacto sin calcularla (notch), y
// interruptor de prueba que la calcula siempre (todo lo demas igual).
inline unsigned long long rs_ex_skipped=0;
inline bool notch_ex_off=false;
// Pixeles de fila especial que cover resuelve con el tramo llano (plain_span), y
// interruptor de prueba que lo apaga.
inline unsigned long long rs_plain=0;
inline bool cover_plain_off=false;
#define RS_TICK ++rs_calls;
#else
inline constexpr bool notch_ex_off=false;
inline constexpr bool cover_plain_off=false;
#define RS_TICK
#endif
inline double tail(double t) noexcept {RS_TICK const double a=std::fabs(t);return a>far?0:psi(-a);}
inline double edge_cdf(double t) noexcept {RS_TICK return t>far?1:t<-far?0:cdf(t);}
inline double band_at(double t,double a,double b,double s,double ta) noexcept {  // ta = tail((t-a)/s)
 if(!(b>a)) return 0;
 return (std::clamp(t,a,b)-a)+s*(ta-tail((t-b)/s));
}

// Regla de CSS (Backgrounds 3, 7.1.1) para el radio de la sombra exterior: el
// radio crece con la extension; si el radio es menor que una extension positiva,
// la extension se multiplica antes por 1+(r/e-1)^3; con extension negativa se
// resta sin bajar de 0. Un radio 0 sigue en 0. Despues, si los radios no caben en
// los lados de la figura, se reducen todos por el mismo factor.
inline double spread_radius(double r,double e) noexcept {
 if(r<=0) return 0;
 if(e>0 && r<e){const double q=r/e-1;return r+e*(1+q*q*q);}
 return std::max(0.0,r+e);
}
inline Radii spread_radii(const Radii& box,double e,double w,double h) noexcept {
 Radii r{};
 for(int k=0;k<4;++k){
  r.x[k]=spread_radius(box.x[k],e);r.y[k]=spread_radius(box.y[k],e);
  if(r.x[k]<=0||r.y[k]<=0){r.x[k]=0;r.y[k]=0;}
 }
 double f=1;
 const auto fit=[&](double side,double a,double b){if(a+b>side && a+b>0)f=std::min(f,side/(a+b));};
 fit(w,r.x[0],r.x[1]);fit(w,r.x[3],r.x[2]);fit(h,r.y[0],r.y[3]);fit(h,r.y[1],r.y[2]);
 if(f<1)for(int k=0;k<4;++k){r.x[k]*=f;r.y[k]*=f;}
 return r;
}
inline bool any_radius(const Radii& r) noexcept {
 for(int k=0;k<4;++k)if(r.x[k]>0&&r.y[k]>0)return true;
 return false;
}

// Una esquina de S en el marco canonico (arriba a la izquierda): las x de las
// esquinas de la derecha y las y de las de abajo cambian de signo.
struct Corner {
 bool present{};
 int fx{1},fy{1};                       // signo de x y de y
 double vx{},vy{},cx{},cy{},rx{},ry{};  // vertice y centro, canonicos
 double us{},vs{};                      // punto de pendiente 1
 int nv{},nh{};                         // nodos de cada parte
 std::size_t at_v{},at_h{};             // primer nodo de cada parte
 Box zone{};                            // pixeles que la muesca alcanza (marco real)
};

inline int part_segments(double length,double sigma) noexcept {
 if(!(length>0)) return 0;
 return std::max(1,int(std::ceil(length/(segment*sigma))));
}
// Esquina k de la figura s con radios rx, ry; sigma > 0.
inline Corner corner_of(Box s,const Radii& r,int k,double sigma) noexcept {
 Corner c{};
 if(!(r.x[k]>0&&r.y[k]>0)) return c;
 c.present=true;
 c.fx=(k==1||k==2)?-1:1;c.fy=(k>=2)?-1:1;
 c.rx=r.x[k];c.ry=r.y[k];
 c.vx=c.fx>0?s.l:-s.r;c.vy=c.fy>0?s.t:-s.b;
 c.cx=c.vx+c.rx;c.cy=c.vy+c.ry;
 const double th=std::atan2(c.rx,c.ry);
 c.us=c.cx-c.rx*std::sin(th);c.vs=c.cy-c.ry*std::cos(th);
 c.nv=16*part_segments(c.cy-c.vs,sigma);c.nh=16*part_segments(c.cx-c.us,sigma);
 const double d=reach*sigma;
 const double ax=c.vx-d,bx=c.cx+d,ay=c.vy-d,by=c.cy+d;
 c.zone.l=c.fx>0?ax:-bx;c.zone.r=c.fx>0?bx:-ax;
 c.zone.t=c.fy>0?ay:-by;c.zone.b=c.fy>0?by:-ay;
 return c;
}
inline bool shape_fits(const Radii& r,double sigma) noexcept {
 if(!(sigma>0)) return true;
 for(int k=0;k<4;++k){const Corner c=corner_of({0,0,0,0},r,k,sigma);if(c.nv>max_part_nodes||c.nh>max_part_nodes)return false;}
 return true;
}
// Nodos de las dos partes: posicion, borde del tramo y peso. pos y edge son
// canonicos; para la parte v, pos es v y edge es l(v); para la parte h, pos es u
// y edge es m(u).
// Las posiciones se calculan relativas al centro de la elipse y solo despues se
// trasladan, asi que dos esquinas con los mismos radios tienen, en cada eje,
// exactamente los mismos numeros (las simetricas comparten tablas y caches).
inline void corner_nodes(const Corner& c,double* pos,double* edge,double* weight) noexcept {
 const double th=std::atan2(c.rx,c.ry);
 const auto part=[&](double from,int n,double radius_along,double radius_across,double center_along,double center_across,std::size_t at){
  const int m=n/16;const double h=-from/m;
  for(int s=0;s<m;++s){
   const double mid=from+(s+.5)*h,half=h/2;
   for(int i=0;i<8;++i)for(int side=0;side<2;++side){
    const double p=side?mid+half*gl_x[i]:mid-half*gl_x[i];
    const double q=p/radius_along;
    const double e=-radius_across*std::sqrt(std::max(0.0,1-q*q));
    const std::size_t j=at+std::size_t(s*16+i*2+side);
    pos[j]=center_along+p;edge[j]=center_across+e;weight[j]=half*gl_w[i];
   }
  }
 };
 if(c.nv)part(-c.ry*std::cos(th),c.nv,c.ry,c.rx,c.cy,c.cx,c.at_v);
 if(c.nh)part(-c.rx*std::sin(th),c.nh,c.rx,c.ry,c.cx,c.cy,c.at_h);
}
// Intervalo de un eje en el marco canonico.
inline void canon(double lo,double hi,int f,double& a,double& b) noexcept {
 if(f>0){a=lo;b=hi;}else{a=-hi;b=-lo;}
}
// Nodos [first,last) de una parte cuya posicion cae en [lo-reach*sigma,
// hi+reach*sigma] (canonico). Las posiciones de una parte crecen con el indice.
inline void window(const double* pos,std::size_t at,int n,double lo,double hi,double sigma,int& first,int& last) noexcept {
 const double a=lo-reach*sigma,b=hi+reach*sigma;
 const double* begin=pos+at;const double* end=begin+n;
 first=int(std::lower_bound(begin,end,a)-begin);last=int(std::upper_bound(begin,end,b)-begin);
 if(last<first)last=first;
}

// Muesca de la esquina c integrada sobre [xlo,xhi] x [ylo,yhi] (marco real).
// Para la parte v, y suma el nodo j con bump(fila) * band(columna); para la
// parte h al reves. Sin tablas: la usa la cuadricula de 16x16 subceldas.
inline double notch_cell(const Corner& c,const double* pos,const double* edge,const double* weight,
                         double xlo,double xhi,double ylo,double yhi,double sigma,int v0,int v1,int h0,int h1) noexcept {
 double x0,x1,y0,y1;canon(xlo,xhi,c.fx,x0,x1);canon(ylo,yhi,c.fy,y0,y1);
 double sum=band(x0,x1,c.vx,c.us,sigma)*band(y0,y1,c.vy,c.vs,sigma);
 for(int j=v0;j<v1;++j){const std::size_t i=c.at_v+std::size_t(j);sum+=weight[i]*bump(y0,y1,pos[i],sigma)*band(x0,x1,c.vx,edge[i],sigma);}
 for(int j=h0;j<h1;++j){const std::size_t i=c.at_h+std::size_t(j);sum+=weight[i]*bump(x0,x1,pos[i],sigma)*band(y0,y1,c.vy,edge[i],sigma);}
 return sum;
}


// ---- Caja B y figura S como predicados de muestra --------------------------
inline bool ellipse_in(double dx,double dy,double rx,double ry) noexcept {
 if(rx==ry) return dx*dx+dy*dy<=rx*rx;
 return dx*dx*(ry*ry)+dy*dy*(rx*rx)<=(rx*rx)*(ry*ry);
}
// Punto dentro de o con esquinas r (cerrado), el mismo predicado que
// corner_inside y contains(o,0) del nucleo.
inline bool shape_in(Box o,const Radii& r,double px,double py) noexcept {
 if(!(o.r>o.l&&o.b>o.t) || px<o.l||px>o.r||py<o.t||py>o.b) return false;
 if(px<o.l+r.x[0] && py<o.t+r.y[0] && !ellipse_in(px-(o.l+r.x[0]),py-(o.t+r.y[0]),r.x[0],r.y[0])) return false;
 if(px>o.r-r.x[1] && py<o.t+r.y[1] && !ellipse_in(px-(o.r-r.x[1]),py-(o.t+r.y[1]),r.x[1],r.y[1])) return false;
 if(px>o.r-r.x[2] && py>o.b-r.y[2] && !ellipse_in(px-(o.r-r.x[2]),py-(o.b-r.y[2]),r.x[2],r.y[2])) return false;
 if(px<o.l+r.x[3] && py>o.b-r.y[3] && !ellipse_in(px-(o.l+r.x[3]),py-(o.b-r.y[3]),r.x[3],r.y[3])) return false;
 return true;
}
// Tramo de una fila de subceldas dentro de una figura convexa: el intervalo
// [lo,hi] en x calculado con la raiz de la elipse y su margen eps. Un centro a
// mas de eps del intervalo se decide con el; dentro del margen se llama al
// predicado exacto, asi que el resultado es el mismo que probar cada centro y
// el predicado solo se evalua en las pocas subceldas pegadas al borde.
// unsure() deja todo al predicado.
struct Row {
 double lo,hi,eps;
 static constexpr Row all() noexcept {return {-std::numeric_limits<double>::infinity(),std::numeric_limits<double>::infinity(),0};}
 static constexpr Row unsure() noexcept {return {0,0,std::numeric_limits<double>::infinity()};}
 // 1 dentro, 0 fuera, -1 hay que preguntar al predicado.
 int classify(double x) const noexcept {
  if(x>=lo+eps&&x<=hi-eps)return 1;
  if(x<lo-eps||x>hi+eps)return 0;
  return -1;
 }
 Row operator&(const Row& o) const noexcept {return {std::max(lo,o.lo),std::min(hi,o.hi),std::max(eps,o.eps)};}
};
// Fila y de un rectangulo o con esquinas elipticas (rx[k], ry[k]) en el orden
// de shape_in: el mismo conjunto que shape_in y corner_inside. Cada esquina
// izquierda solo acota por abajo y cada derecha por arriba, aunque las cajas de
// esquina se solapen. El margen cubre el error de la raiz cerca de la tangente
// (del orden de rx por la raiz del epsilon de la maquina) y el redondeo de las
// coordenadas.
inline Row shape_row(Box o,const double* rx,const double* ry,double y) noexcept {
 if(!(o.r>o.l&&o.b>o.t))return {1,0,0};
 double m=0;for(int k=0;k<4;++k)m=std::max({m,rx[k],ry[k]});
 const double eps=1e-6*(1+m)+1e-9*(1+std::fabs(o.l)+std::fabs(o.r)+std::fabs(o.t)+std::fabs(o.b));
 if(y<o.t-eps||y>o.b+eps)return {1,0,0};
 if(y<o.t+eps||y>o.b-eps)return Row::unsure();
 double lo=o.l,hi=o.r;
 const auto half=[](double d,double r){const double q=d/r;return r*std::sqrt(std::max(0.0,1-q*q));};
 if(rx[0]>0&&ry[0]>0&&y<o.t+ry[0])lo=std::max(lo,o.l+rx[0]-half(y-(o.t+ry[0]),ry[0])*rx[0]/ry[0]);
 if(rx[3]>0&&ry[3]>0&&y>o.b-ry[3])lo=std::max(lo,o.l+rx[3]-half(y-(o.b-ry[3]),ry[3])*rx[3]/ry[3]);
 if(rx[1]>0&&ry[1]>0&&y<o.t+ry[1])hi=std::min(hi,o.r-rx[1]+half(y-(o.t+ry[1]),ry[1])*rx[1]/ry[1]);
 if(rx[2]>0&&ry[2]>0&&y>o.b-ry[2])hi=std::min(hi,o.r-rx[2]+half(y-(o.b-ry[2]),ry[2])*rx[2]/ry[2]);
 return {lo,hi,eps};
}
inline Row shape_row(Box o,const Radii& r,double y) noexcept {return shape_row(o,r.x,r.y,y);}
// Caja de la esquina k de o (rx x ry pegada al vertice).
inline Box corner_box(Box o,const Radii& r,int k) noexcept {
 const double rx=r.x[k],ry=r.y[k];
 switch(k){
 case 0: return {o.l,o.t,o.l+rx,o.t+ry};
 case 1: return {o.r-rx,o.t,o.r,o.t+ry};
 case 2: return {o.r-rx,o.b-ry,o.r,o.b};
 default: return {o.l,o.b-ry,o.l+rx,o.b};
 }
}
// El pixel recortado p tiene area comun con alguna caja de esquina de o.
inline bool touches_corner(Box p,Box o,const Radii& r) noexcept {
 for(int k=0;k<4;++k){
  if(!(r.x[k]>0&&r.y[k]>0))continue;
  const Box c=corner_box(o,r,k);
  if(p.l<c.r&&p.r>c.l&&p.t<c.b&&p.b>c.t)return true;
 }
 return false;
}
// Que hacer con el hueco de B en el pixel recortado p:
//  0: p no toca ninguna caja de esquina de B, o esta entero dentro de B: B
//     cuenta como su rectangulo (dentro de B la resta da 0 exacto);
//  1: p no tiene nada en comun con B (cae en una muesca de B): no se resta nada;
//  2: p cruza el arco de B: se integran sus 16x16 subceldas.
enum class Hole : unsigned char { rect, none, sampled };
#if defined(__GNUC__)
[[gnu::always_inline]]
#endif
inline Hole hole_of(Box p,Box b,const Radii& r) noexcept {
 if(!touches_corner(p,b,r)) return Hole::rect;
 for(int k=0;k<4;++k){
  if(!(r.x[k]>0&&r.y[k]>0))continue;
  const double rx=r.x[k],ry=r.y[k];
  // Centro de la elipse y el punto del pixel mas cercano a el dentro del cuadrante.
  const bool left=k==0||k==3,top=k<2;
  const double cx=left?b.l+rx:b.r-rx,cy=top?b.t+ry:b.b-ry;
  const bool quadrant=(left?p.r<=cx:p.l>=cx)&&(top?p.b<=cy:p.t>=cy);
  if(quadrant && !ellipse_in((left?p.r:p.l)-cx,(top?p.b:p.t)-cy,rx,ry)) return Hole::none;
 }
 // B es convexo: si los cuatro vertices del pixel estan dentro, el pixel tambien.
 if(shape_in(b,r,p.l,p.t)&&shape_in(b,r,p.r,p.t)&&shape_in(b,r,p.l,p.b)&&shape_in(b,r,p.r,p.b)) return Hole::rect;
 return Hole::sampled;
}

// ---- Tablas de un dibujo ----------------------------------------------------
// Para cada esquina, los pixeles de su zona (recortada al dibujo) guardan, por
// fila y por columna, los factores de cada nodo para el pixel entero y para su
// parte dentro del rectangulo de B; el peso de cada nodo va en el factor de la
// variable de la parte (fila para la parte v, columna para la parte h).
struct Zone {
 int xa{},xb{},ya{},yb{};
 std::size_t r0c{},r0r{},v_row{},v_col{},h_col{},h_row{},w_v{},w_h{};
 bool own_x{},own_y{};  // falso: comparte las tablas de ese eje con una esquina simetrica
 bool some() const noexcept {return xa<xb&&ya<yb;}
};
// Cuentas de trabajo de un dibujo, las mismas que cobra el plan.
// Recorte redondeado del dibujo (T4.7): inside(px,py) es la pertenencia de un
// punto a la cadena de recortes y central(y,x0,x1) el tramo [a,b) de pixeles de
// la fila y que son centrales a todas sus curvas. Fuera de ese tramo cada pixel
// suma sus 16x16 subceldas con centro dentro del recorte y fuera de B: el mismo
// predicado de centro de subcelda que el relleno de la caja bajo ese recorte, asi
// que la sombra cubre justo las subceldas que la caja no cubre. Sin recorte,
// NoClip.
struct NoClip {
 static constexpr bool active() noexcept {return false;}
 static constexpr bool inside(double,double) noexcept {return true;}
 static constexpr Row row(double) noexcept {return Row::all();}
 static std::pair<int,int> central(int,int x0,int x1) noexcept {return {x0,x1};}
};

struct Work {
 std::uint64_t entries{};  // evaluaciones de Phi o de Psi (cada una, un erfc)
 std::uint64_t terms{};    // productos y restas de las tablas y de cada pixel
 std::uint64_t sampled{};  // pixeles del arco de B integrados por subceldas
 std::uint64_t clipped{};  // pixeles no centrales al recorte que suman subceldas
 std::uint64_t samples{};  // pixeles muestreados sin desenfoque
 std::uint64_t pixel_terms{};  // parte de terms: el termino y las ventanas de cada pixel de zona
 std::size_t doubles{};    // memoria de las tablas
};

template<class V,class I> class Tables {
public:
 Tables(V pos_,V edge_,V weight_,V cells_,V sub_,I wins_):pos(std::move(pos_)),edge(std::move(edge_)),weight(std::move(weight_)),
  cells(std::move(cells_)),sub(std::move(sub_)),wins(std::move(wins_)){}
 // Geometria del dibujo: S y sus radios, B y los suyos, sigma, rectangulo del
 // dibujo r y sus pixeles [x0,x1) x [y0,y1). Solo nodos y ventanas: lo que
 // necesita el plan para contar.
 template<class Clip=NoClip>
 void shape(Box s_,const Radii& sr_,Box b_,const Radii& br_,double sigma_,Box r_,int x0_,int x1_,int y0_,int y1_,const Clip& clip=Clip{}) {
  s=s_;sr=sr_;b=b_;br=br_;sigma=sigma_;r=r_;x0=x0_;x1=x1_;y0=y0_;y1=y1_;row_ready=false;plain_ready=false;
  b_round=any_radius(br);s_round=any_radius(sr);
  nodes=0;
  for(int k=0;k<4;++k){
   c[k]=sigma>0?corner_of(s,sr,k,sigma):Corner{};
   if(!c[k].present)continue;
   c[k].at_v=nodes;nodes+=std::size_t(c[k].nv);c[k].at_h=nodes;nodes+=std::size_t(c[k].nh);
  }
  pos.resize(nodes);edge.resize(nodes);weight.resize(nodes);
  for(int k=0;k<4;++k)if(c[k].present)corner_nodes(c[k],pos.data(),edge.data(),weight.data());
  std::size_t at=0,wat=0;
  for(int k=0;k<4;++k){
   Zone& q=z[k];q={};
   if(!c[k].present)continue;
   q.xa=std::max(x0,int(std::floor(c[k].zone.l)));q.xb=std::min(x1,int(std::ceil(c[k].zone.r)));
   q.ya=std::max(y0,int(std::floor(c[k].zone.t)));q.yb=std::min(y1,int(std::ceil(c[k].zone.b)));
   if(!q.some()){q={};continue;}
   const std::size_t nx=std::size_t(q.xb-q.xa),ny=std::size_t(q.yb-q.ya),nv=std::size_t(c[k].nv),nh=std::size_t(c[k].nh);
   // Una esquina simetrica de otra en un eje (mismos parametros y nodos en ese
   // eje y la misma franja de pixeles) usa sus tablas de ese eje: son los
   // mismos numeros.
   int ax=-1,ay=-1;
   for(int j=0;j<k;++j){
    if(!z[j].some())continue;
    if(ax<0&&z[j].xa==q.xa&&z[j].xb==q.xb&&same_x(j,k))ax=j;
    if(ay<0&&z[j].ya==q.ya&&z[j].yb==q.yb&&same_y(j,k))ay=j;
   }
   if(ax>=0){q.r0c=z[ax].r0c;q.v_col=z[ax].v_col;q.h_col=z[ax].h_col;q.w_h=z[ax].w_h;}
   else{q.own_x=true;q.r0c=at;at+=2*nx;q.v_col=at;at+=2*nx*nv;q.h_col=at;at+=2*nx*nh;q.w_h=wat;wat+=2*nx;}
   if(ay>=0){q.r0r=z[ay].r0r;q.v_row=z[ay].v_row;q.h_row=z[ay].h_row;q.w_v=z[ay].w_v;}
   else{q.own_y=true;q.r0r=at;at+=2*ny;q.v_row=at;at+=2*ny*nv;q.h_row=at;at+=2*ny*nh;q.w_v=wat;wat+=2*ny;}
  }
  cell_count=at;win_count=wat;
  wins.resize(win_count);
  for(int k=0;k<4;++k){
   const Zone& q=z[k];if(!q.some())continue;
   if(q.own_y)for(int y=q.ya;y<q.yb;++y){
    double lo,hi;canon(row_lo(y),row_hi(y),c[k].fy,lo,hi);
    int* w=wins.data()+q.w_v+2*std::size_t(y-q.ya);window(pos.data(),c[k].at_v,c[k].nv,lo,hi,sigma,w[0],w[1]);
   }
   if(q.own_x)for(int x=q.xa;x<q.xb;++x){
    double lo,hi;canon(col_lo(x),col_hi(x),c[k].fx,lo,hi);
    int* w=wins.data()+q.w_h+2*std::size_t(x-q.xa);window(pos.data(),c[k].at_h,c[k].nh,lo,hi,sigma,w[0],w[1]);
   }
  }

  // Caches de las subceldas. Ranura 0, la figura S; por grupo de esquinas con
  // los mismos valores en ese eje, la cola del vertice, el rectangulo pegado y
  // un nodo por ranura (parte v y parte h). Las filas valen para la fila que se
  // pinta; las columnas, para todo el dibujo, solo en las columnas que tocan una
  // caja de esquina de B (las unicas con pixeles que cruzan su arco).
  row_slots=1;
  for(int k=0;k<4;++k){
   xg[k]=yg[k]=-1;
   if(!z[k].some())continue;
   for(int j=0;j<k&&xg[k]<0;++j)if(z[j].some()&&same_x(j,k))xg[k]=xg[j];
   for(int j=0;j<k&&yg[k]<0;++j)if(z[j].some()&&same_y(j,k))yg[k]=yg[j];
   const std::size_t n=2+std::size_t(c[k].nv+c[k].nh);
   if(xg[k]<0)xg[k]=k;
   if(yg[k]<0){yg[k]=k;row_at[k]=row_slots;row_slots+=n;}
  }
  cache_cols=0;
  const std::size_t nx_all=std::size_t(x1-x0);
  wins.resize(win_count+row_slots+nx_all);
  int* index=wins.data()+win_count+row_slots;
  // Columnas con algun pixel no central al recorte: tambien guardan cache.
  std::fill_n(index,nx_all,-1);
  if(sigma>0&&clip.active())for(int y=y0;y<y1;++y){
   const auto [a,e]=clip.central(y,x0,x1);
   for(int x=x0;x<std::min(a,x1);++x)if(needs_cells(x,y,clip))index[x-x0]=-2;
   for(int x=std::max(e,x0);x<x1;++x)if(needs_cells(x,y,clip))index[x-x0]=-2;
  }
  for(int x=x0;x<x1;++x){
   bool touch=index[x-x0]==-2;
   if(sigma>0&&b_round)for(int k=0;k<4;++k){
    if(!(br.x[k]>0&&br.y[k]>0))continue;
    const Box cb=corner_box(b,br,k);
    if(col_lo(x)<cb.r&&col_hi(x)>cb.l)touch=true;
   }
   index[x-x0]=touch?int(cache_cols++):-1;
  }
  // T4.3: la cache de una columna solo guarda, por grupo, los nodos que piden
  // sus pixeles de subceldas: los de la parte v en la union de las ventanas de
  // sus filas y los de la parte h en la ventana de la columna, desde una base
  // por columna y grupo, tantos como la union mas ancha de cada parte. Mismos
  // nodos y mismos numeros que guardandolos todos; menos memoria, que con
  // radios grandes y poco desenfoque pasaba del tope (max_doubles).
  std::vector<int> lo_v(4*cache_cols,0),hi_v(4*cache_cols,0),lo_h(4*cache_cols,0),hi_h(4*cache_cols,0);
  std::vector<unsigned char> seen_v(4*cache_cols,0),seen_h(4*cache_cols,0);
  if(sigma>0){
   const auto mark=[&](int x,int y){
    const int ci=wins.data()[win_count+row_slots+std::size_t(x-x0)];if(ci<0)return;
    for(int k=0;k<4;++k){
     if(!in_zone(k,x,y))continue;
     const std::size_t at=4*std::size_t(ci)+std::size_t(xg[k]);
     const int* v=win_v(k,y);const int* h=win_h(k,x);
     if(v[1]>v[0]){if(!seen_v[at]){lo_v[at]=v[0];hi_v[at]=v[1];seen_v[at]=1;}else{lo_v[at]=std::min(lo_v[at],v[0]);hi_v[at]=std::max(hi_v[at],v[1]);}}
     if(h[1]>h[0]){if(!seen_h[at]){lo_h[at]=h[0];hi_h[at]=h[1];seen_h[at]=1;}else{lo_h[at]=std::min(lo_h[at],h[0]);hi_h[at]=std::max(hi_h[at],h[1]);}}
    }
   };
   visit_special([&](int x,int y,Hole h){if(h==Hole::sampled)mark(x,y);});
   if(clip.active())for(int y=y0;y<y1;++y){
    const auto [a,e]=clip.central(y,x0,x1);
    const auto each=[&](int x){if(col_hi(x)>col_lo(x)&&row_hi(y)>row_lo(y)&&needs_cells(x,y,clip))mark(x,y);};
    for(int x=x0;x<std::min(a,x1);++x)each(x);
    for(int x=std::max(e,x0);x<x1;++x)each(x);
   }
  }
  // Por columna con cache: su primera ranura y, por grupo, su primera ranura,
  // los anchos de las partes v y h y sus nodos base (col_meta, 21 enteros).
  col_total=0;
  std::vector<int> meta(21*cache_cols,0);
  for(std::size_t ci=0;ci<cache_cols;++ci){
   int* m=meta.data()+21*ci;
   m[0]=int(col_total);
   std::size_t at=1;
   for(int k=0;k<4;++k){
    if(!z[k].some()||xg[k]!=k)continue;
    const std::size_t u=4*ci+std::size_t(k);
    const int wv=hi_v[u]-lo_v[u],wh=hi_h[u]-lo_h[u];
    int* g=m+1+5*k;g[0]=int(at);g[1]=wv;g[2]=wh;g[3]=lo_v[u];g[4]=lo_h[u];
    at+=2+std::size_t(wv)+std::size_t(wh);
   }
   col_total+=at;
  }
  col_meta_at=win_count+row_slots+nx_all+col_total;
  wins.resize(col_meta_at+meta.size());
  std::copy(meta.begin(),meta.end(),wins.data()+col_meta_at);
 }
 // Lo que cuesta pintar el dibujo; recorre los pixeles de las cajas de esquina
 // de B (y de S sin desenfoque) para saber cuales se integran por subceldas.
 template<class Clip=NoClip> Work work(const Clip& clip=Clip{}) const {
  Work w{};w.doubles=cell_count+16*16*4+sub_need();
  for(int k=0;k<4;++k){
   const Zone& q=z[k];if(!q.some())continue;
   const std::uint64_t nx=std::uint64_t(q.xb-q.xa),ny=std::uint64_t(q.yb-q.ya);
   const std::uint64_t f=1+std::uint64_t(c[k].nv)+std::uint64_t(c[k].nh);
   const std::uint64_t ex=edges(std::size_t(nx),[&](std::size_t i){return col_lo(q.xa+int(i));},[&](std::size_t i){return col_hi(q.xa+int(i));});
   const std::uint64_t ey=edges(std::size_t(ny),[&](std::size_t i){return row_lo(q.ya+int(i));},[&](std::size_t i){return row_hi(q.ya+int(i));});
   // Cola respecto del vertice y un valor por factor en cada borde; restas de
   // bordes, pixel entero y parte en B. Un eje compartido no se calcula.
   if(q.own_x){w.entries+=ex*(1+f);w.terms+=2*nx*f;}
   if(q.own_y){w.entries+=ey*(1+f);w.terms+=2*ny*f;}
   w.pixel_terms+=nx*ny;
   for(int y=q.ya;y<q.yb;++y){const int* v=wins.data()+q.w_v+2*std::size_t(y-q.ya);w.pixel_terms+=nx*std::uint64_t(v[1]-v[0]);}
   for(int x=q.xa;x<q.xb;++x){const int* h=wins.data()+q.w_h+2*std::size_t(x-q.xa);w.pixel_terms+=ny*std::uint64_t(h[1]-h[0]);}
  }
  // Pixeles enteros dentro de B (inside_hole): el pintado no llama a cover y no
  // hace sus terminos en ninguna esquina.
  for(int y=y0;y<y1;++y){
   const auto [a,e]=inside_hole(y);if(a>=e)continue;
   for(int k=0;k<4;++k){
    const Zone& q=z[k];if(!q.some()||y<q.ya||y>=q.yb)continue;
    const int xa=std::max(a,q.xa),xb=std::min(e,q.xb);if(xa>=xb)continue;
    const int* v=win_v(k,y);
    w.pixel_terms-=std::uint64_t(xb-xa)*(1+std::uint64_t(v[1]-v[0]));
    for(int x=xa;x<xb;++x){const int* h=win_h(k,x);w.pixel_terms-=std::uint64_t(h[1]-h[0]);}
   }
  }
  w.terms+=w.pixel_terms;
  // Con recorte, los pixeles no centrales a el van por clipped_cover y no por
  // cover: se cuentan una vez, con su propio arco.
  std::vector<std::pair<int,int>> central;
  if(clip.active())for(int y=y0;y<y1;++y)central.push_back(clip.central(y,x0,x1));
  const auto off=[&](int x,int y){
   if(!clip.active())return false;
   const auto& c=central[std::size_t(y-y0)];return (x<c.first||x>=c.second)&&needs_cells(x,y,clip);
  };
  std::vector<std::array<int,3>> sampled;
  visit_special([&](int x,int y,Hole h){
   if(off(x,y))return;
   if(sigma==0){++w.samples;return;}
   if(h==Hole::sampled)sampled.push_back({y,x,0});
  });
  if(clip.active())for(int y=y0;y<y1;++y){
   const auto& c=central[std::size_t(y-y0)];
   const auto each=[&](int x){
    const Box p{col_lo(x),row_lo(y),col_hi(x),row_hi(y)};
    if(!(p.r>p.l&&p.b>p.t))return;
    ++w.clipped;
    if(sigma==0)++w.samples;else sampled.push_back({y,x,1});
   };
   for(int x=x0;x<std::min(c.first,x1);++x)if(needs_cells(x,y,clip))each(x);
   for(int x=std::max(c.second,x0);x<x1;++x)if(needs_cells(x,y,clip))each(x);
  }
  // El pintado recorre cada fila de una vez, de izquierda a derecha: los bordes
  // de fila de cada ranura se evaluan la primera vez que un pixel de esa fila
  // los pide (row_needs, la misma lista que usa sampled_cover).
  std::sort(sampled.begin(),sampled.end());
  std::vector<unsigned> known(row_slots,0u),known_col(col_total,0u);
  const int* index=wins.data()+win_count+row_slots;
  int at_y=0;bool any=false;
  for(const auto& [y,x,cut]:sampled){
   if(!any||y!=at_y){std::fill(known.begin(),known.end(),0u);at_y=y;any=true;}
   ++w.sampled;
   // Cada factor suma un producto por tramo y resta los bordes de sus subfilas.
   const Box p{col_lo(x),row_lo(y),col_hi(x),row_hi(y)};
   const Arc a=cut?arc(p,clip):arc(p);
   const std::uint64_t per=std::uint64_t(a.pieces)+std::uint64_t(a.rows);
   w.terms+=per;
   for(int k=0;k<4;++k){
    if(!in_zone(k,x,y))continue;
    const int* v=win_v(k,y);const int* h=win_h(k,x);
    w.terms+=per*(1+std::uint64_t(v[1]-v[0]+h[1]-h[0]));
   }
   // Toda columna con un pixel de subceldas tiene cache (shape); si no, el plan
   // no puede contarla y la sombra se rechaza en vez de escribir fuera.
   if(index[x-x0]<0){w.doubles=std::numeric_limits<std::uint64_t>::max();return w;}
   // T4.3: cada ventana que pedira el pixel cae en lo guardado de su columna
   // (shape las une sobre estos mismos pixeles); si no, se rechaza.
   for(int k=0;k<4;++k){
    if(!in_zone(k,x,y))continue;
    const int* g=col_group(index[x-x0],xg[k]);
    const int* v=win_v(k,y);const int* h=win_h(k,x);
    if((v[1]>v[0]&&(v[0]<g[3]||v[1]-g[3]>g[1]))||(h[1]>h[0]&&(h[0]<g[4]||h[1]-g[4]>g[2]))){w.doubles=std::numeric_limits<std::uint64_t>::max();return w;}
   }
   unsigned* col_known=known_col.data()+std::size_t(col_meta(index[x-x0])[0]);
   const auto count=[&](unsigned* seen){
    return [&,seen](std::size_t slot,unsigned mask,unsigned evals){
     const unsigned missing=mask&~seen[slot];
     w.entries+=std::uint64_t(evals)*std::uint64_t(std::popcount(missing));seen[slot]|=missing;
    };
   };
   needs(x,y,a,count(known.data()),count(col_known));
  }
  return w;
 }
 // Factores de todas las zonas. Por eje, cada factor se evalua una vez en cada
 // borde de pixel (y en los dos bordes de B) y el de un pixel es la resta de
 // sus dos bordes; dentro de B el tramo recortado es el mismo y da los mismos
 // numeros, asi que la resta del hueco sigue siendo 0 exacto.
 void fill() {
  cells.resize(cell_count);
  sub.resize(sub_need());
  std::fill_n(wins.data()+win_count+row_slots+std::size_t(x1-x0),col_total,0);
  row_ready=false;plain_ready=false;
  for(int k=0;k<4;++k){
   const Zone& q=z[k];if(!q.some())continue;
   const Corner& e=c[k];
   const std::size_t nx=std::size_t(q.xb-q.xa),ny=std::size_t(q.yb-q.ya),nv=std::size_t(e.nv),nh=std::size_t(e.nh);
   double* rc=cells.data()+q.r0c;double* rr=cells.data()+q.r0r;
   // Columnas: rectangulo pegado y parte v son bandas en x; la parte h, golpes.
   if(q.own_x)axis(nx,[&](std::size_t i){return col_lo(q.xa+int(i));},[&](std::size_t i){return col_hi(q.xa+int(i));},b.l,b.r,
        e.fx,e.vx,e.us,rc,rc+nx,e.at_v,nv,cells.data()+q.v_col,e.at_h,nh,cells.data()+q.h_col);
   // Filas: al reves, la parte v son golpes y la parte h bandas en y.
   if(q.own_y)axis(ny,[&](std::size_t i){return row_lo(q.ya+int(i));},[&](std::size_t i){return row_hi(q.ya+int(i));},b.t,b.b,
        e.fy,e.vy,e.vs,rr,rr+ny,e.at_h,nh,cells.data()+q.h_row,e.at_v,nv,cells.data()+q.v_row);
  }
 }
 // Filas que necesitan la cobertura por pixel: tocan una zona de muesca, una
 // caja de esquina de B o, sin desenfoque, una de S. Fuera de ellas la cobertura
 // es la de la sombra rectangular.
 bool special_row(int y) const noexcept {
  for(int k=0;k<4;++k)if(z[k].some()&&y>=z[k].ya&&y<z[k].yb)return true;
  const double t=double(y),u=double(y)+1;
  const auto rows=[&](Box o,const Radii& q){
   for(int k=0;k<4;++k){if(!(q.x[k]>0&&q.y[k]>0))continue;const Box cb=corner_box(o,q,k);if(t<cb.b&&u>cb.t)return true;}
   return false;
  };
  return (b_round&&rows(b,br))||(sigma==0&&s_round&&rows(s,sr));
 }
 // Cobertura del pixel (x,y). rect es la de la sombra rectangular con el hueco
 // rectangular (shadow_math::cover); all_x y all_y son las columnas y filas sin
 // hueco. La misma funcion para el oraculo y para los tramos.
 double cover(int x,int y,double rect,double all_x,double all_y) noexcept {
  if(sigma>0&&!cover_plain_off){
   if(!plain_ready||plain_y!=y){plain=plain_span(y);plain_y=y;plain_ready=true;}
   if(x>=plain.first&&x<plain.second){
#ifdef RS_COUNT
    ++rs_plain;
#endif
    return rect;
   }
  }
  const Box p{col_lo(x),row_lo(y),col_hi(x),row_hi(y)};
  if(sigma==0){
   if(!((s_round&&touches_corner(p,s,sr))||(b_round&&touches_corner(p,b,br))))return rect;
   unsigned inside=0;
   for(int sy=0;sy<16;++sy)for(int sx=0;sx<16;++sx){
    const double px=p.l+(sx+.5)*(p.r-p.l)/16,py=p.t+(sy+.5)*(p.b-p.t)/16;
    if(shape_in(s,sr,px,py)&&!(b_round&&shape_in(b,br,px,py)))++inside;
   }
   return (p.r-p.l)*(p.b-p.t)*inside/256;
  }
  const Hole h=b_round?hole_of(p,b,br):Hole::rect;
  if(h==Hole::sampled){
#ifdef RS_COUNT
   for(int k=0;k<4;++k)if(in_zone(k,x,y)){const int* v=win_v(k,y);const int* g=win_h(k,x);rs_terms_unused+=1+unsigned(v[1]-v[0])+unsigned(g[1]-g[0]);}
#endif
   return memo_values?remembered(x,y,p):sampled_cover(x,y,p,arc(p));
  }
  double all=0,ex=0;notch(x,y,all,ex);
  if(h==Hole::none)return all_x*all_y-all;
  if(all==0&&ex==0)return rect;
  return rect-(all-ex);
 }
 // Pixel (x,y) fuera del tramo central del recorte: pide sus subceldas salvo que
 // este entero dentro del recorte (sus cuatro vertices dentro de cada curva, que
 // es convexa) y ademas no toque la caja B o quede entero dentro de ella. Ahi la
 // suma de sus 256 subceldas es la integral del pixel entero, la misma cantidad
 // que da el camino de siempre salvo el redondeo, y el hueco por centros no
 // cambia nada. Sin desenfoque todos piden subceldas (la figura S tambien va por
 // centros). Lo usan el plan, el oraculo y los tramos.
 template<class Clip> bool needs_cells(int x,int y,const Clip& clip) const noexcept {
  if(sigma==0)return true;
  const Box p{col_lo(x),row_lo(y),col_hi(x),row_hi(y)};
  if(!(p.r>p.l&&p.b>p.t))return true;
  if(!(clip.inside(p.l,p.t)&&clip.inside(p.r,p.t)&&clip.inside(p.l,p.b)&&clip.inside(p.r,p.b)))return true;
  if(p.r<=b.l||p.l>=b.r||p.b<=b.t||p.t>=b.b)return false;
  return !(shape_in(b,br,p.l,p.t)&&shape_in(b,br,p.r,p.t)&&shape_in(b,br,p.l,p.b)&&shape_in(b,br,p.r,p.b));
 }
 // Cobertura del pixel (x,y), no central al recorte clip: suma de sus subceldas
 // con centro dentro del recorte y fuera de B. Sin desenfoque, las que ademas
 // tienen el centro en S. La misma funcion para el oraculo y para los tramos.
 template<class Clip> double clipped_cover(int x,int y,const Clip& clip) noexcept {
  const Box p{col_lo(x),row_lo(y),col_hi(x),row_hi(y)};
  if(!(p.r>p.l&&p.b>p.t))return 0;
  if(sigma==0){
   unsigned inside=0;
   for(int sy=0;sy<16;++sy){
    const double py=p.t+(sy+.5)*(p.b-p.t)/16;
    const Row kept=clip.row(py),fig=shape_row(s,sr,py),hole=shape_row(b,br,py);
    for(int sx=0;sx<16;++sx){
     const double px=p.l+(sx+.5)*(p.r-p.l)/16;
     const int k=kept.classify(px),f=fig.classify(px),h=hole.classify(px);
     if((k>0||(k<0&&clip.inside(px,py)))&&(f>0||(f<0&&shape_in(s,sr,px,py)))&&(h==0||(h<0&&!shape_in(b,br,px,py))))++inside;
    }
   }
   return (p.r-p.l)*(p.b-p.t)*inside/256;
  }
  if(wins.data()[win_count+row_slots+std::size_t(x-x0)]<0)return std::numeric_limits<double>::quiet_NaN();
  return sampled_cover(x,y,p,arc(p,clip));
 }
 // T4.3, sombra interior: area de las celdas de 1/16 del pixel (x,y) que suma
 // clipped_cover (centro dentro del recorte y fuera de B), para restarle su
 // integral. Las mismas celdas que arc; sin desenfoque no se usa.
 template<class Clip> double clipped_area(int x,int y,const Clip& clip) const noexcept {
  const Box p{col_lo(x),row_lo(y),col_hi(x),row_hi(y)};
  if(!(p.r>p.l&&p.b>p.t))return 0;
  const Arc a=arc(p,clip);
  int cells=0;
  for(int sy=0;sy<16;++sy)for(int k=0;k<a.runs[sy];++k)cells+=a.run[sy][2*k+1]-a.run[sy][2*k];
  return (p.r-p.l)*(p.b-p.t)*cells/256;
 }
 // Pixeles [a,b) de la fila y que caen enteros dentro de B: sus cuatro vertices
 // dentro de la figura de B (convexa), decididos con el tramo de fila de B
 // (shape_row) en el borde de arriba y en el de abajo del pixel, solo donde no
 // hay duda. Con desenfoque su cobertura es 0 exacto: el pixel esta en el
 // rectangulo de B, asi que la sombra rectangular resta su total (rect = 0), el
 // hueco es Hole::rect y cada factor de muesca de la parte en B es el mismo
 // numero que el del pixel entero (all = ex). El pintado no llama a cover ahi y
 // el plan no cobra sus terminos; un pixel dudoso cerca del arco sigue por cover,
 // que da lo mismo. Sin desenfoque no se usa (cover muestrea y work lo cuenta).
 std::pair<int,int> inside_hole(int y) const noexcept {
  if(!(sigma>0))return {x1,x1};
  const Row t=shape_row(b,br,row_lo(y)),u=shape_row(b,br,row_hi(y));
  const double lo=std::max(t.lo+t.eps,u.lo+u.eps),hi=std::min(t.hi-t.eps,u.hi-u.eps);
  if(!(hi>lo))return {x1,x1};
  const double fa=std::ceil(lo),fb=std::floor(hi);
  if(!(fa<double(x1))||!(fb>double(x0)))return {x1,x1};
  int a=std::max(x0,int(fa)-1);
  while(a<x1&&col_lo(a)<lo)++a;
  int e=std::min(x1,int(fb)+1);
  while(e>a&&col_hi(e-1)>hi)--e;
  return a<e?std::pair<int,int>{a,e}:std::pair<int,int>{x1,x1};
 }
 std::size_t node_count() const noexcept {return nodes;}
 // Sombras repetidas (T4.2, undecimo paso): unas tablas que pintan varios
 // dibujos iguales en coordenadas locales guardan la cobertura de cada pixel de
 // arco (los que integran por subceldas) por su indice local, en el orden en que
 // se pintan. Otro dibujo con las mismas tablas que pide el mismo pixel recibe
 // ese numero sin evaluar nada: sampled_cover es una funcion de las tablas y del
 // pixel (las caches de fila y de columna guardan los valores que calcularia de
 // nuevo), asi que es el mismo numero bit a bit.
 void remember(V values,I keys) {memo_values.emplace(std::move(values));memo_keys.emplace(std::move(keys));}
 std::size_t remembered_count() const noexcept {return memo_keys?memo_keys->size():0;}
private:
 double remembered(int x,int y,Box p) noexcept {
  auto& k=*memo_keys;auto& v=*memo_values;
  const int key=(y-y0)*(x1-x0)+(x-x0);
  const auto at=std::lower_bound(k.begin(),k.end(),key);
  if(at!=k.end()&&*at==key){
#ifdef RS_COUNT
   ++rs_memo_hits;
#endif
   return v[std::size_t(at-k.begin())];
  }
  const double value=sampled_cover(x,y,p,arc(p));
  // Solo se agrega al final: la lista sigue ordenada y la busqueda vale.
  if(at==k.end()){k.push_back(key);v.push_back(value);}
  return value;
 }
 std::optional<V> memo_values;std::optional<I> memo_keys;
 V pos,edge,weight,cells,sub;I wins;
 Box s{},b{},r{};Radii sr{},br{};double sigma{};bool b_round{},s_round{};
 int x0{},x1{},y0{},y1{};
 Corner c[4]{};Zone z[4]{};
 std::size_t nodes{},cell_count{},win_count{};
 // Caches de las subceldas: ranuras por eje, primera ranura de cada grupo de
 // esquinas (indice: la primera esquina del grupo) y columnas con cache.
 std::size_t row_slots{},row_at[4]{},cache_cols{};
 // T4.3: ranuras de columna, por columna con cache y grupo (col_meta).
 std::size_t col_total{},col_meta_at{};int col_now{};
 const int* col_meta(int column) const noexcept {return wins.data()+col_meta_at+21*std::size_t(column);}
 // Del grupo k en la columna: primera ranura, ancho v, ancho h, base v y base h.
 const int* col_group(int column,int k) const noexcept {return col_meta(column)+1+5*k;}
 int column_of(int x) const noexcept {return wins.data()[win_count+row_slots+std::size_t(x-x0)];}
 int xg[4]{},yg[4]{};
 int row_y{};bool row_ready{};
 int plain_y{};bool plain_ready{};std::pair<int,int> plain{};
 bool same_x(int j,int k) const noexcept {
  const Corner& a=c[j];const Corner& e=c[k];
  if(!(a.fx==e.fx&&a.vx==e.vx&&a.us==e.us&&a.nv==e.nv&&a.nh==e.nh))return false;
  for(int w=0;w<a.nv;++w)if(edge[a.at_v+std::size_t(w)]!=edge[e.at_v+std::size_t(w)])return false;
  for(int w=0;w<a.nh;++w)if(pos[a.at_h+std::size_t(w)]!=pos[e.at_h+std::size_t(w)]||weight[a.at_h+std::size_t(w)]!=weight[e.at_h+std::size_t(w)])return false;
  return true;
 }
 bool same_y(int j,int k) const noexcept {
  const Corner& a=c[j];const Corner& e=c[k];
  if(!(a.fy==e.fy&&a.vy==e.vy&&a.vs==e.vs&&a.nv==e.nv&&a.nh==e.nh))return false;
  for(int w=0;w<a.nh;++w)if(edge[a.at_h+std::size_t(w)]!=edge[e.at_h+std::size_t(w)])return false;
  for(int w=0;w<a.nv;++w)if(pos[a.at_v+std::size_t(w)]!=pos[e.at_v+std::size_t(w)]||weight[a.at_v+std::size_t(w)]!=weight[e.at_v+std::size_t(w)])return false;
  return true;
 }
 double col_lo(int x) const noexcept {return std::max(double(x),r.l);}
 double col_hi(int x) const noexcept {return std::min(double(x)+1,r.r);}
 double row_lo(int y) const noexcept {return std::max(double(y),r.t);}
 double row_hi(int y) const noexcept {return std::min(double(y)+1,r.b);}
 // Parte del pixel dentro del rectangulo de B (vacia si no hay).
 double col_ex_lo(int x) const noexcept {return std::max(col_lo(x),b.l);}
 double col_ex_hi(int x) const noexcept {return std::max(col_ex_lo(x),std::min(col_hi(x),b.r));}
 double row_ex_lo(int y) const noexcept {return std::max(row_lo(y),b.t);}
 double row_ex_hi(int y) const noexcept {return std::max(row_ex_lo(y),std::min(row_hi(y),b.b));}
 const int* win_v(int k,int y) const noexcept {return wins.data()+z[k].w_v+2*std::size_t(y-z[k].ya);}
 const int* win_h(int k,int x) const noexcept {return wins.data()+z[k].w_h+2*std::size_t(x-z[k].xa);}
 bool in_zone(int k,int x,int y) const noexcept {return z[k].some()&&x>=z[k].xa&&x<z[k].xb&&y>=z[k].ya&&y<z[k].yb;}
 // Bordes que se evaluan en un eje de n tramos: el primero y cada borde alto
 // que no repite el bajo siguiente, mas los dos de B.
 template<class Lo,class Hi> static std::size_t edges(std::size_t n,Lo lo,Hi hi) noexcept {
  std::size_t m=n?1:0;
  for(std::size_t i=0;i<n;++i){++m;if(i+1<n&&lo(i+1)!=hi(i))++m;}
  return m+2;
 }
 // Un eje de la zona: n tramos [lo(i),hi(i)], su parte en [bl,bh] y, por
 // factor, el tramo entero y la parte en B. Bandas [a,a_end] (rectangulo pegado)
 // y [a,edge] (nodos nb desde at_b), golpes ponderados (nodos ng desde at_g);
 // f es el signo del marco canonico. Escribe r0 y r0_ex, band[i*nb+j] (y el
 // bloque de la parte en B n*nb despues) y bump igual.
 template<class Lo,class Hi>
 void axis(std::size_t n,Lo lo,Hi hi,double bl,double bh,int f,double a,double a_end,double* r0,double* r0_ex,
           std::size_t at_b,std::size_t nb,double* band_out,std::size_t at_g,std::size_t ng,double* bump_out) noexcept {
  if(!n)return;
  // Bordes: p[2i] el bajo del tramo i, p[2i+1] el alto; t su canonico y ta su
  // cola respecto de a; los de B al final.
  double* p=sub.data();double* ta=p+2*n+2;double* val=ta+2*n+2;
  for(std::size_t i=0;i<n;++i){p[2*i]=lo(i);p[2*i+1]=hi(i);}
  p[2*n]=bl;p[2*n+1]=bh;
  const auto fresh=[&](std::size_t j){return !(j>0&&j<2*n&&(j&1)==0&&p[j]==p[j-1]);};
  for(std::size_t j=0;j<2*n+2;++j)ta[j]=fresh(j)?tail((f*p[j]-a)/sigma):ta[j-1];
  // ex: el borde recortado a [bl,bh] es el mismo borde o uno de los de B.
  const auto ex=[&](std::size_t j){const double v=p[j];return v<bl?2*n:v>bh?2*n+1:j;};
  const auto store=[&](double* all,double* exo,std::size_t stride){
   for(std::size_t i=0;i<n;++i){
    all[i*stride]=val[2*i+1]-val[2*i];
    exo[i*stride]=val[ex(2*i+1)]-val[ex(2*i)];
   }
  };
  const auto band_values=[&](double end){
   for(std::size_t j=0;j<2*n+2;++j)val[j]=fresh(j)?f*band_at(f*p[j],a,end,sigma,ta[j]):val[j-1];
  };
  band_values(a_end);store(r0,r0_ex,1);
  for(std::size_t m=0;m<nb;++m){band_values(edge[at_b+m]);store(band_out+m,band_out+n*nb+m,nb);}
  for(std::size_t m=0;m<ng;++m){
   const double v=pos[at_g+m],w=weight[at_g+m];
   for(std::size_t j=0;j<2*n+2;++j)val[j]=fresh(j)?f*w*edge_cdf((f*p[j]-v)/sigma):val[j-1];
   store(bump_out+m,bump_out+n*ng+m,ng);
  }
 }
 std::size_t sub_need() const noexcept {
  // Ejes de fill: bordes, colas y valores; despues, las dos caches.
  std::size_t f=0;
  for(int k=0;k<4;++k){
   if(!z[k].some())continue;
   const std::size_t m=std::size_t(std::max(z[k].xb-z[k].xa,z[k].yb-z[k].ya));
   f=std::max(f,3*(2*m+2));
  }
  return f+64+17*(row_slots+col_total);
 }
 std::size_t row_cache_at() const noexcept {return sub_need()-17*(row_slots+col_total);}
 std::size_t col_cache_at() const noexcept {return sub_need()-17*col_total;}
 // Pixeles especiales: los que tocan una caja de esquina de B (o, sin
 // desenfoque, de S) dentro del dibujo, cada uno una vez; f(x,y,hueco).
 template<class F> void visit_special(F&& f) const {
  const auto first_box=[&](Box p,Box o,const Radii& q){
   for(int k=0;k<4;++k){
    if(!(q.x[k]>0&&q.y[k]>0))continue;
    const Box cb=corner_box(o,q,k);
    if(p.l<cb.r&&p.r>cb.l&&p.t<cb.b&&p.b>cb.t)return k;
   }
   return 4;
  };
  const auto each=[&](Box o,const Radii& q,auto&& g){
   for(int k=0;k<4;++k){
    if(!(q.x[k]>0&&q.y[k]>0))continue;
    const Box cb=corner_box(o,q,k);
    const int xa=std::max(x0,int(std::floor(cb.l))),xb=std::min(x1,int(std::ceil(cb.r)));
    const int ya=std::max(y0,int(std::floor(cb.t))),yb=std::min(y1,int(std::ceil(cb.b)));
    for(int y=ya;y<yb;++y)for(int x=xa;x<xb;++x){
     const Box p{col_lo(x),row_lo(y),col_hi(x),row_hi(y)};
     if(!(p.r>p.l&&p.b>p.t) || first_box(p,o,q)!=k)continue;
     g(x,y,p);
    }
   }
  };
  if(sigma==0){
   if(s_round)each(s,sr,[&](int x,int y,Box){f(x,y,Hole::sampled);});
   if(b_round)each(b,br,[&](int x,int y,Box p){if(!(s_round&&touches_corner(p,s,sr)))f(x,y,Hole::sampled);});
   return;
  }
  if(b_round)each(b,br,[&](int x,int y,Box p){f(x,y,hole_of(p,b,br));});
 }
 // Pixel cuya columna o fila no toca el rectangulo de B (sus dos bordes caen del
 // mismo lado de B en sentido estricto): en axis los dos bordes recortados son
 // el mismo borde de B, asi que cada factor de la parte en B de ese eje es la
 // resta de un numero consigo mismo, 0 exacto, y cada termino de ex es +-0 por
 // un factor finito. Sumar +-0 a ex (que empieza en +0) no cambia ningun bit,
 // asi que esos terminos no se calculan. all se suma en el mismo orden.
public:
 // Columnas [a,b) de la fila y (con desenfoque) donde cover devuelve rect sin
 // calcular nada: el mayor hueco de [x0,x1) entre las columnas de las zonas
 // activas en la fila y las que pueden tocar una caja de esquina de B que toque
 // la fila (con un pixel de margen a cada lado). Ahi hole_of da Hole::rect
 // (touches_corner es falso), notch no suma nada (all = ex = 0) y cover
 // devuelve rect: el mismo numero, sin evaluar nada.
#if defined(__GNUC__)
 [[gnu::noinline]]
#endif
 std::pair<int,int> plain_span(int y) const noexcept {
  std::array<std::pair<int,int>,8> used{};int n=0;
  for(int k=0;k<4;++k)if(z[k].some()&&y>=z[k].ya&&y<z[k].yb)used[std::size_t(n++)]={z[k].xa,z[k].xb};
  if(b_round){
   for(int k=0;k<4;++k){
    if(!(br.x[k]>0&&br.y[k]>0))continue;
    const Box cb=corner_box(b,br,k);
    if(!(double(y)+1>cb.t&&double(y)<cb.b))continue;
    const double lo=std::floor(cb.l)-1,hi=std::ceil(cb.r)+1;
    used[std::size_t(n++)]={int(std::clamp(lo,double(x0),double(x1))),int(std::clamp(hi,double(x0),double(x1)))};
   }
  }
  for(int i=1;i<n;++i)for(int j=i;j>0&&used[std::size_t(j)]<used[std::size_t(j-1)];--j)std::swap(used[std::size_t(j)],used[std::size_t(j-1)]);
  std::pair<int,int> best{x1,x1};int at=x0;
  const auto gap=[&](int a,int e){if(e-a>best.second-best.first)best={a,e};};
  for(int i=0;i<n;++i){gap(at,std::min(used[std::size_t(i)].first,x1));at=std::max(at,used[std::size_t(i)].second);}
  gap(at,x1);
  return best;
 }
 bool ex_zero(int x,int y) const noexcept {
  return col_hi(x)<b.l||col_lo(x)>b.r||row_hi(y)<b.t||row_lo(y)>b.b;
 }
private:
 void notch(int x,int y,double& all,double& ex) const noexcept {
  const bool with_ex=notch_ex_off||!ex_zero(x,y);
#ifdef RS_COUNT
  if(!with_ex)++rs_ex_skipped;
#endif
  for(int k=0;k<4;++k){
   if(!in_zone(k,x,y))continue;
   const Zone& q=z[k];const Corner& e=c[k];
   const std::size_t nx=std::size_t(q.xb-q.xa),ny=std::size_t(q.yb-q.ya),nv=std::size_t(e.nv),nh=std::size_t(e.nh);
   const std::size_t i=std::size_t(x-q.xa),j=std::size_t(y-q.ya);
   const double* rc=cells.data()+q.r0c;const double* rr=cells.data()+q.r0r;
   const int* v=win_v(k,y);
   const double* rva=cells.data()+q.v_row+j*nv;const double* rve=rva+ny*nv;
   const double* cva=cells.data()+q.v_col+i*nv;const double* cve=cva+nx*nv;
#ifdef RS_COUNT
   {const int* g=win_h(k,x);rs_terms+=1+unsigned(v[1]-v[0])+unsigned(g[1]-g[0]);}
#endif
   const int* h=win_h(k,x);
   const double* cha=cells.data()+q.h_col+i*nh;const double* che=cha+nx*nh;
   const double* rha=cells.data()+q.h_row+j*nh;const double* rhe=rha+ny*nh;
   if(with_ex){
    all+=rc[i]*rr[j];ex+=rc[nx+i]*rr[ny+j];
    for(int w=v[0];w<v[1];++w){all+=rva[w]*cva[w];ex+=rve[w]*cve[w];}
    for(int w=h[0];w<h[1];++w){all+=cha[w]*rha[w];ex+=che[w]*rhe[w];}
   } else {
    all+=rc[i]*rr[j];
    for(int w=v[0];w<v[1];++w)all+=rva[w]*cva[w];
    for(int w=h[0];w<h[1];++w)all+=cha[w]*rha[w];
   }
  }
 }
 // Pixel que cruza el arco de B: 16x16 subceldas, cada una integrada en forma
 // cerrada; cuentan las de centro fuera de B (las muestras del relleno de B).
 // B es convexo, asi que en cada subfila las de fuera son a lo sumo dos tramos
 // seguidos: por tramo basta la resta de dos bordes de columna. Solo se evaluan
 // los bordes de columna que cierran un tramo y las subfilas que tienen alguno.
 // Subceldas de fuera de B de un pixel que cruza su arco: tramos por subfila,
 // bordes de columna que los cierran y bordes de fila de las subfilas con tramo.
 struct Arc {
  int run[16][4]{},runs[16]{};
  bool col[17]{},edge_row[17]{};
  int cols{},rows{},edges{},pieces{};
 };
 Arc arc(Box p) const noexcept {return arc(p,NoClip{});}
 template<class Clip> Arc arc(Box p,const Clip& clip) const noexcept {
  Arc a{};
  for(int sy=0;sy<16;++sy){
   int open=-1;
   const double cy=p.t+(sy+.5)*(p.b-p.t)/16;
   const Row hole=shape_row(b,br,cy),kept=clip.row(cy);
   for(int sx=0;sx<=16;++sx){
    const double px=p.l+(sx+.5)*(p.r-p.l)/16,py=cy;
    bool out=false;
    if(sx<16){
     const int h=hole.classify(px);
     if(h==0||(h<0&&!shape_in(b,br,px,py))){const int k=kept.classify(px);out=k>0||(k<0&&clip.inside(px,py));}
    }
    if(out&&open<0)open=sx;
    if(!out&&open>=0){
     int* r=a.run[sy]+2*a.runs[sy];r[0]=open;r[1]=sx;++a.runs[sy];open=-1;
     a.col[r[0]]=a.col[r[1]]=true;
    }
   }
   if(a.runs[sy]){a.edge_row[sy]=a.edge_row[sy+1]=true;++a.rows;a.pieces+=a.runs[sy];}
  }
  for(int i=0;i<=16;++i){a.cols+=a.col[i];a.edges+=a.edge_row[i];}
  return a;
 }
 // Ranuras de las caches que necesita el pixel (x,y) con arco a, cada una con
 // la mascara de sus bordes; las evalua o las cuenta la misma lista.
 // row(ranura,mascara,evaluaciones por borde) y col(...) igual.
 template<class R,class C> void needs(int x,int y,const Arc& a,R&& row,C&& col) const {
  unsigned rmask=0,cmask=0;
  for(int i=0;i<=16;++i){if(a.edge_row[i])rmask|=1u<<i;if(a.col[i])cmask|=1u<<i;}
  row(std::size_t(0),rmask,2u);col(std::size_t(0),cmask,2u);
  for(int k=0;k<4;++k){
   if(!in_zone(k,x,y))continue;
   const int* g=col_group(column_of(x),xg[k]);
   const std::size_t rb=row_at[yg[k]],cb=std::size_t(g[0]),nv=std::size_t(c[k].nv);
   row(rb,rmask,1u);row(rb+1,rmask,1u);col(cb,cmask,1u);col(cb+1,cmask,1u);
   const int vb=g[3],hb=g[4];const std::size_t wv=std::size_t(g[1]);
   const int* v=win_v(k,y);
   for(int w=v[0];w<v[1];++w){row(rb+2+std::size_t(w),rmask,1u);col(cb+2+std::size_t(w-vb),cmask,1u);}
   const int* h=win_h(k,x);
   for(int w=h[0];w<h[1];++w){row(rb+2+nv+std::size_t(w),rmask,1u);col(cb+2+wv+std::size_t(w-hb),cmask,1u);}
  }
 }
 // Grupo (su primera esquina) de una ranura de un eje.
 static int group_of(std::size_t slot,const std::size_t* at,const int* g,const Corner* cs,const Zone* zs) noexcept {
  for(int k=0;k<4;++k)if(zs[k].some()&&g[k]==k&&slot>=at[k]&&slot<at[k]+2+std::size_t(cs[k].nv+cs[k].nh))return k;
  return 0;
 }
 int col_group_of(std::size_t slot) const noexcept {
  for(int k=0;k<4;++k){
   if(!z[k].some()||xg[k]!=k)continue;
   const int* g=col_group(col_now,k);
   if(slot>=std::size_t(g[0])&&slot<std::size_t(g[0])+2+std::size_t(g[1])+std::size_t(g[2]))return k;
  }
  return 0;
 }
 // Valor de una ranura de fila en el borde de fila i (posicion t); cache es la
 // de la fila (para la cola del vertice de su grupo).
 double row_value(std::size_t slot,double t,const double* cache,int i) const noexcept {
  if(slot==0)return band_at(t,s.t,s.b,sigma,tail((t-s.t)/sigma));
  const int k=group_of(slot,row_at,yg,c,z);
  const Corner& e=c[k];const std::size_t j=slot-row_at[k];
  if(j==0)return tail((e.fy*t-e.vy)/sigma);
  const double qy=cache[17*row_at[k]+std::size_t(i)];
  if(j==1)return e.fy*band_at(e.fy*t,e.vy,e.vs,sigma,qy);
  if(j<2+std::size_t(e.nv)){const std::size_t n=e.at_v+(j-2);return e.fy*weight[n]*edge_cdf((e.fy*t-pos[n])/sigma);}
  const std::size_t n=e.at_h+(j-2-std::size_t(e.nv));
  return e.fy*band_at(e.fy*t,e.vy,edge[n],sigma,qy);
 }
 // Lo mismo para una ranura de columna; cache es la de la columna.
 double col_value(std::size_t slot,double t,const double* cache,int i) const noexcept {
  if(slot==0)return band_at(t,s.l,s.r,sigma,tail((t-s.l)/sigma));
  const int k=col_group_of(slot);
  const int* g=col_group(col_now,k);
  const Corner& e=c[k];const std::size_t j=slot-std::size_t(g[0]);
  if(j==0)return tail((e.fx*t-e.vx)/sigma);
  const double qx=cache[17*std::size_t(g[0])+std::size_t(i)];
  if(j==1)return e.fx*band_at(e.fx*t,e.vx,e.us,sigma,qx);
  if(j<2+std::size_t(g[1])){const std::size_t n=e.at_v+std::size_t(g[3])+(j-2);return e.fx*band_at(e.fx*t,e.vx,edge[n],sigma,qx);}
  const std::size_t n=e.at_h+std::size_t(g[4])+(j-2-std::size_t(g[1]));
  return e.fx*weight[n]*edge_cdf((e.fx*t-pos[n])/sigma);
 }
 double sampled_cover(int x,int y,Box p,const Arc& a) noexcept {
  if(!a.rows)return 0;
  double xl[17],yl[17];
  for(int i=0;i<=16;++i){xl[i]=i==16?p.r:p.l+i*(p.r-p.l)/16;yl[i]=i==16?p.b:p.t+i*(p.b-p.t)/16;}
  // Los valores de cada borde de fila dependen solo de y y los de cada borde de
  // columna solo de x: se guardan (la fila mientras se pinta, la columna para
  // todo el dibujo) y cada uno se evalua una vez.
  double* rows=sub.data()+row_cache_at();
  int* row_known=wins.data()+win_count;
  if(!row_ready||row_y!=y){std::fill_n(row_known,row_slots,0);row_y=y;row_ready=true;}
  const int column=wins.data()[win_count+row_slots+std::size_t(x-x0)];
  col_now=column;
  double* cols=sub.data()+col_cache_at()+17*std::size_t(col_meta(column)[0]);
  int* col_known=wins.data()+win_count+row_slots+std::size_t(x1-x0)+std::size_t(col_meta(column)[0]);
  const auto fill_with=[&](int* known,double* cache,const double* at,auto value){
   return [=,this](std::size_t slot,unsigned mask,unsigned){
    const unsigned missing=mask&~unsigned(known[slot]);
    if(!missing)return;
    for(int i=0;i<=16;++i)if(missing>>i&1u)cache[17*slot+std::size_t(i)]=(this->*value)(slot,at[i],cache,i);
    known[slot]=int(unsigned(known[slot])|missing);
   };
  };
  needs(x,y,a,fill_with(row_known,rows,yl,&Tables::row_value),fill_with(col_known,cols,xl,&Tables::col_value));
  // Suma, sobre los tramos de fuera, de (fila[sy+1]-fila[sy])*(col[b]-col[a]).
  const auto over=[&](std::size_t cs,std::size_t rs){
   const double* col=cols+17*cs;const double* cy=rows+17*rs;
   double t=0;
   for(int sy=0;sy<16;++sy){
    if(!a.runs[sy])continue;
    const double d=cy[sy+1]-cy[sy];
    for(int u=0;u<a.runs[sy];++u)t+=d*(col[a.run[sy][2*u+1]]-col[a.run[sy][2*u]]);
   }
   return t;
  };
  double sum=over(0,0);
  for(int k=0;k<4;++k){
   if(!in_zone(k,x,y))continue;
   const int* g=col_group(column,xg[k]);
   const std::size_t rb=row_at[yg[k]],cb=std::size_t(g[0]),nv=std::size_t(c[k].nv);
   const int* v=win_v(k,y);const int* h=win_h(k,x);
   const int vb=g[3],hb=g[4];const std::size_t wv=std::size_t(g[1]);
   sum-=over(cb+1,rb+1);
   for(int w=v[0];w<v[1];++w)sum-=over(cb+2+std::size_t(w-vb),rb+2+std::size_t(w));
   for(int w=h[0];w<h[1];++w)sum-=over(cb+2+wv+std::size_t(w-hb),rb+2+nv+std::size_t(w));
  }
  return sum;
 }
};

} // namespace aether::rendering::software::rounded_shadow
