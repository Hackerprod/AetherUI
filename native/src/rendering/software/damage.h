#pragma once
// Render propio, dano parcial por rectangulos (T2.5 tercer paso, T5.2).
//
// Compara la lista de dibujo del cuadro anterior con la nueva y da las cajas de
// pixeles que pueden cambiar. Todo lo de aqui es generico: no sabe que es un
// dibujo; recibe por cada elemento su caja de pixeles, un hash y un predicado de
// igualdad (render_kernel.h los da para DrawData).
//
// Por que el resultado es exacto. El valor final de un pixel p sale de aplicar,
// en orden, las operaciones que lo tocan: los dibujos cuya caja contiene p y, si
// esta dentro de una capa, borrar y componer esa capa. La alineacion empareja
// elementos iguales conservando el orden (subsecuencia comun). Si ningun
// elemento sin pareja, de una lista o de la otra, toca p, la secuencia de
// operaciones sobre p es la misma en los dos cuadros y p no cambia. Por eso el
// dano es la union de las cajas de los elementos sin pareja. Un evento de capa
// lleva como caja la extension de su capa (union de su contenido), y cada
// elemento lleva en su hash y en su igualdad la firma de las capas que lo
// envuelven: dos dibujos iguales en capas distintas no se emparejan.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
namespace aether::rendering::software::damage {
struct Box { int l{},t{},r{},b{}; };
inline bool empty(const Box& b) noexcept {return b.r<=b.l||b.b<=b.t;}
inline std::uint64_t area(const Box& b) noexcept {return empty(b)?0:std::uint64_t(b.r-b.l)*std::uint64_t(b.b-b.t);}
inline Box join(const Box& a,const Box& b) noexcept {
 if(empty(a))return b;
 if(empty(b))return a;
 return {std::min(a.l,b.l),std::min(a.t,b.t),std::max(a.r,b.r),std::max(a.b,b.b)};
}
inline bool touch(const Box& a,const Box& b) noexcept {return a.l<=b.r&&b.l<=a.r&&a.t<=b.b&&b.t<=a.b;}
// Hasta cuantas cajas separadas se pintan; con mas, se unen las que menos area
// anaden al juntarse. Cada caja es una pasada por la lista de dibujo.
inline constexpr int max_boxes=8;
// Tope de la distancia de edicion de la alineacion: con mas cambios, el medio
// entero (lo que queda tras quitar el principio y el final iguales) es dano.
inline constexpr int max_edits=256;
// Si el dano cubre al menos esta fraccion del objetivo, se repinta entero.
inline constexpr double full_fraction=0.85;
struct Region {
 Box boxes[max_boxes]{};
 int count{};
 bool full{}; // repintar entero
 std::uint64_t pixels{}; // pixeles cubiertos por las cajas
 Box bounds{}; // union de las cajas
 int unmatched{}; // elementos sin pareja (de las dos listas)
 bool aligned{}; // se alineo el medio (false: medio entero por superar max_edits)
};
// Memoria de trabajo que se conserva entre cuadros (sin asignar en regimen).
struct Scratch {
 std::vector<int> v,trace;
 std::vector<unsigned char> keep_a,keep_b;
 std::vector<Box> pending;
 std::vector<std::uint64_t> hashes_a,hashes_b;
};
// Cajas pendientes como mucho: pasado este numero, una caja nueva se junta con
// la que menos area anade (acota el coste con miles de dibujos sin pareja).
inline constexpr std::size_t max_pending=32;
// Union de cajas en a lo sumo max_boxes, sin solapes entre ellas (las que se
// tocan o solapan se juntan).
// Area de mas a partir de la cual se busca otro par que juntar (ver add_box).
constexpr std::uint64_t far_growth=1024;
inline void add_box(std::vector<Box>& pending,Box b,bool search_far=false) {
 if(empty(b))return;
 // Junta en cadena: una caja nueva puede unir a varias.
 for(;;) {
  bool merged=false;
  for(std::size_t k=0;k<pending.size();++k) {
   if(touch(pending[k],b)){b=join(pending[k],b);pending[k]=pending.back();pending.pop_back();merged=true;break;}
  }
  if(!merged) {
   if(pending.size()<max_pending)break;
   // Sin sitio: juntar la nueva con la caja que menos area de mas anade. Con
   // search_far, si eso anade mucho (una caja lejos de las demas, como una linea
   // arriba cuando las otras estan abajo), mirar antes si juntar dos de las que
   // ya hay anade menos (cuesta un recorrido de pares; lo usa el scroll, T5.4).
   std::size_t best_k=0;std::uint64_t best=~std::uint64_t(0);
   for(std::size_t k=0;k<pending.size();++k){const std::uint64_t grow=area(join(pending[k],b))-area(pending[k])-area(b);if(grow<best){best=grow;best_k=k;}}
   if(search_far&&best>far_growth) {
    std::size_t bi=0,bj=1;std::uint64_t pair=~std::uint64_t(0);
    for(std::size_t i=0;i<pending.size();++i)for(std::size_t j=i+1;j<pending.size();++j) {
     const std::uint64_t grow=area(join(pending[i],pending[j]))-area(pending[i])-area(pending[j]);
     if(grow<pair){pair=grow;bi=i;bj=j;}
    }
    if(pair<best) {
     const Box u=join(pending[bi],pending[bj]);
     pending[bj]=pending.back();pending.pop_back();pending[bi]=pending.back();pending.pop_back();
     add_box(pending,u); // hay sitio: solo junta las que toca
     continue;
    }
   }
   b=join(pending[best_k],b);pending[best_k]=pending.back();pending.pop_back();
  }
 }
 pending.push_back(b);
}
inline void finish(std::vector<Box>& pending,Region& out,int width,int height) {
 // Reducir a max_boxes juntando el par que menos area anade.
 while(int(pending.size())>max_boxes) {
  std::size_t bi=0,bj=1;std::uint64_t best=~std::uint64_t(0);
  for(std::size_t i=0;i<pending.size();++i)for(std::size_t j=i+1;j<pending.size();++j) {
   const Box u=join(pending[i],pending[j]);
   const std::uint64_t grow=area(u)-area(pending[i])-area(pending[j]);
   if(grow<best){best=grow;bi=i;bj=j;}
  }
  Box u=join(pending[bi],pending[bj]);
  pending.erase(pending.begin()+std::ptrdiff_t(bj));pending.erase(pending.begin()+std::ptrdiff_t(bi));
  add_box(pending,u);
 }
 out.count=0;out.pixels=0;out.bounds={};
 for(const auto& b:pending){out.boxes[out.count++]=b;out.pixels+=area(b);out.bounds=join(out.bounds,b);}
 // Por filas de arriba abajo: el orden no cambia el resultado (cajas disjuntas),
 // pero asi se recorre la memoria en orden.
 std::sort(out.boxes,out.boxes+out.count,[](const Box& a,const Box& b){return a.t!=b.t?a.t<b.t:a.l<b.l;});
 out.full=double(out.pixels)>=full_fraction*double(width)*double(height);
}
// Caja de pixeles de un rectangulo en coma flotante: [floor, ceil), recortada al
// objetivo. Es lo que el bucle de pintado recorre para ese dibujo.
inline Box pixel_box(double l,double t,double r,double b,int width,int height) noexcept {
 if(!(l<r&&t<b))return {};
 const auto c=[](double v,int hi){return int(std::clamp(v,0.0,double(hi)));};
 return {c(std::floor(l),width),c(std::floor(t),height),c(std::ceil(r),width),c(std::ceil(b),height)};
}
// Cajas para el scroll por composicion (T5.4): interseccion, caja desplazada y
// recortada al objetivo, y resta de una caja menos otra en hasta cuatro tiras.
inline Box meet(const Box& a,const Box& b) noexcept {
 const Box m{std::max(a.l,b.l),std::max(a.t,b.t),std::min(a.r,b.r),std::min(a.b,b.b)};
 return empty(m)?Box{}:m;
}
inline Box moved(const Box& b,int dx,int dy,int width,int height) noexcept {
 if(empty(b))return {};
 return meet({b.l+dx,b.t+dy,b.r+dx,b.b+dy},{0,0,width,height});
}
// a menos b: arriba y abajo a lo ancho de a, izquierda y derecha en la banda de b.
inline int minus(const Box& a,const Box& b,Box out[4]) noexcept {
 if(empty(a))return 0;
 const Box m=meet(a,b);
 if(empty(m)){out[0]=a;return 1;}
 int n=0;
 if(a.t<m.t)out[n++]={a.l,a.t,a.r,m.t};
 if(m.b<a.b)out[n++]={a.l,m.b,a.r,a.b};
 if(a.l<m.l)out[n++]={a.l,m.t,m.l,m.b};
 if(m.r<a.r)out[n++]={m.r,m.t,a.r,m.b};
 return n;
}
// Pixeles enteros dentro de un rectangulo en coma flotante: [ceil, floor).
inline Box inner_box(double l,double t,double r,double b,int width,int height) noexcept {
 if(!(l<r&&t<b))return {};
 const auto c=[](double v,int hi){return int(std::clamp(v,0.0,double(hi)));};
 const Box i{c(std::ceil(l),width),c(std::ceil(t),height),c(std::floor(r),width),c(std::floor(b),height)};
 return empty(i)?Box{}:i;
}
// Alinea a[0,n) con b[0,m) (Myers, O((n+m)D), D <= max_edits) y marca en keep_a
// y keep_b los elementos emparejados. Devuelve false si D supera el tope.
template<class Eq> bool align(int n,int m,const Eq& eq,Scratch& s) {
 s.keep_a.assign(std::size_t(n),0);s.keep_b.assign(std::size_t(m),0);
 const int max=std::min(n+m,max_edits);
 const int offset=max+1;
 s.v.assign(std::size_t(2*max+3),0);
 s.trace.clear();
 int found=-1;
 for(int d=0;d<=max;++d) {
  // Se guarda V antes de avanzar en d (para deshacer el camino).
  s.trace.insert(s.trace.end(),s.v.begin(),s.v.end());
  for(int k=-d;k<=d;k+=2) {
   int x;
   if(k==-d||(k!=d&&s.v[std::size_t(offset+k-1)]<s.v[std::size_t(offset+k+1)]))x=s.v[std::size_t(offset+k+1)];
   else x=s.v[std::size_t(offset+k-1)]+1;
   int y=x-k;
   while(x<n&&y<m&&eq(x,y)){++x;++y;}
   s.v[std::size_t(offset+k)]=x;
   if(x>=n&&y>=m){found=d;break;}
  }
  if(found>=0)break;
 }
 if(found<0)return false;
 // Deshacer: en cada d, la diagonal que se siguio marca pares.
 const std::size_t width=std::size_t(2*max+3);
 int x=n,y=m;
 for(int d=found;d>0;--d) {
  const int* v=s.trace.data()+std::size_t(d)*width;
  const int k=x-y;
  int prev_k;
  if(k==-d||(k!=d&&v[offset+k-1]<v[offset+k+1]))prev_k=k+1;else prev_k=k-1;
  const int prev_x=v[offset+prev_k],prev_y=prev_x-prev_k;
  while(x>prev_x&&y>prev_y){--x;--y;s.keep_a[std::size_t(x)]=1;s.keep_b[std::size_t(y)]=1;}
  x=prev_x;y=prev_y;
 }
 while(x>0&&y>0){--x;--y;s.keep_a[std::size_t(x)]=1;s.keep_b[std::size_t(y)]=1;}
 return true;
}
// Dano entre dos listas. Items: lo que el llamador quiera; box(list,i) da la
// caja de pixeles del elemento i, hash(list,i) un valor que coincide en
// elementos iguales y same(i,j) si a[i] y b[j] son iguales a efectos de pixeles.
template<class BoxA,class BoxB,class HashA,class HashB,class Same>
void compare(std::size_t n,std::size_t m,const BoxA& box_a,const BoxB& box_b,const HashA& hash_a,const HashB& hash_b,const Same& same,
             int width,int height,Scratch& s,Region& out) {
 out=Region{};
 s.pending.clear();
 std::size_t head=0;
 const std::size_t common=std::min(n,m);
 while(head<common&&hash_a(head)==hash_b(head)&&same(head,head))++head;
 std::size_t tail=0;
 while(tail<common-head&&hash_a(n-1-tail)==hash_b(m-1-tail)&&same(n-1-tail,m-1-tail))++tail;
 const int mid_a=int(n-head-tail),mid_b=int(m-head-tail);
 bool aligned=false;
 // Cota inferior de las ediciones: elementos de un medio cuyo hash no esta (con
 // su multiplicidad) en el otro. Si ya pasa de max_edits no se alinea.
 std::size_t differ=0;
 if(mid_a>0&&mid_b>0&&mid_a+mid_b>2*max_edits) {
  s.hashes_a.resize(std::size_t(mid_a));s.hashes_b.resize(std::size_t(mid_b));
  for(int i=0;i<mid_a;++i)s.hashes_a[std::size_t(i)]=hash_a(head+std::size_t(i));
  for(int j=0;j<mid_b;++j)s.hashes_b[std::size_t(j)]=hash_b(head+std::size_t(j));
  std::sort(s.hashes_a.begin(),s.hashes_a.end());std::sort(s.hashes_b.begin(),s.hashes_b.end());
  std::size_t i=0,j=0;
  while(i<s.hashes_a.size()&&j<s.hashes_b.size()){if(s.hashes_a[i]==s.hashes_b[j]){++i;++j;}else if(s.hashes_a[i]<s.hashes_b[j]){++i;++differ;}else{++j;++differ;}}
  differ+=(s.hashes_a.size()-i)+(s.hashes_b.size()-j);
 }
 if(mid_a>0&&mid_b>0&&mid_a+mid_b<=(1<<20)&&differ<=std::size_t(max_edits)) {
  aligned=align(mid_a,mid_b,[&](int i,int j){
   const std::size_t ai=head+std::size_t(i),bj=head+std::size_t(j);
   return hash_a(ai)==hash_b(bj)&&same(ai,bj);
  },s);
 }
 out.aligned=aligned||mid_a==0||mid_b==0;
 for(int i=0;i<mid_a;++i) if(!(aligned&&s.keep_a[std::size_t(i)])){++out.unmatched;add_box(s.pending,box_a(head+std::size_t(i)));}
 for(int j=0;j<mid_b;++j) if(!(aligned&&s.keep_b[std::size_t(j)])){++out.unmatched;add_box(s.pending,box_b(head+std::size_t(j)));}
 finish(s.pending,out,width,height);
}
// Mezcla de 64 bits para hashes de campos.
inline std::uint64_t mix(std::uint64_t h,std::uint64_t v) noexcept {
 h^=v+0x9e3779b97f4a7c15ull+(h<<6)+(h>>2);
 h*=0xff51afd7ed558ccdull;h^=h>>33;
 return h;
}
inline std::uint64_t bits(double d) noexcept {std::uint64_t u;std::memcpy(&u,&d,sizeof u);return u;}
inline std::uint64_t bits(float f) noexcept {std::uint32_t u;std::memcpy(&u,&f,sizeof u);return u;}
}
