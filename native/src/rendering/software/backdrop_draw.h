#pragma once
// Filtro de fondo dentro del nucleo de la CPU (T4.9): lo que el plan guarda de
// cada filtro, como agranda el dano y como se pinta. La cuenta de los pixeles
// esta en backdrop_filter.h. Lo incluye render_kernel.h, que le da la cobertura.
#include "backdrop_filter.h"
#include "damage.h"
#include <cstdint>
#include <vector>
namespace aether::rendering::software::backdrop {
// Un filtro del plan de dibujo. DrawData::backdrop apunta a FramePlan::backdrops.
struct Planned {
 f::Plan plan;
 std::array<f::Step,f::max_steps> steps{};int step_count{}; // la cadena, para comparar dos cuadros
 damage::Box read{};   // pixeles de los que depende (la zona que lee, mas su caja)
 // El filtro es lo primero que pinta su grupo de opacidad, o solo lo preceden
 // sombras de su misma caja: el grupo es el del propio elemento y su fondo es
 // lo que hay debajo del grupo. En otro caso el grupo es el de un antepasado,
 // que en CSS es la raiz del fondo: solo se filtra lo pintado dentro de el.
 bool below_layer{};
};
inline bool same(const Planned* a,const Planned* b) noexcept {
 if(a==b)return true;
 if(!a||!b||a->step_count!=b->step_count||a->below_layer!=b->below_layer)return false;
 if(a->read.l!=b->read.l||a->read.t!=b->read.t||a->read.r!=b->read.r||a->read.b!=b->read.b)return false;
 for(int k=0;k<a->step_count;++k)if(a->steps[std::size_t(k)].kind!=b->steps[std::size_t(k)].kind||a->steps[std::size_t(k)].amount!=b->steps[std::size_t(k)].amount)return false;
 return true;
}
inline std::uint64_t hash(const Planned* p,std::uint64_t h) noexcept {
 if(!p)return h;
 for(int k=0;k<p->step_count;++k)h=damage::mix(damage::mix(h,std::uint64_t(p->steps[std::size_t(k)].kind)+1),damage::bits(p->steps[std::size_t(k)].amount));
 return h;
}
// Dano con filtros. Un pixel filtrado depende de toda su zona de lectura, y al
// repintar una ventana esa zona tiene que estar tal como estaba en su turno (sin
// lo que se pinto despues), no como quedo en el cuadro confirmado. Las dos cosas
// se cumplen si cada caja de dano que toca la zona de lectura de un filtro la
// contiene entera: el filtro se repinta entero y lee pixeles repintados en
// orden. `ready(i)` dice que el resultado del filtro i se tiene guardado y sigue
// valiendo: ese no lee nada. `copied`: caja que el scroll por composicion trae
// movida; un filtro que la lea tambien se repinta.
template<class Draws,class Ready> void extend_damage(const Draws& draws,const Ready& ready,const damage::Box* copied,
 damage::Scratch& scratch,damage::Region& region,int width,int height) {
 const auto overlap=[](const damage::Box& a,const damage::Box& b){return !damage::empty(damage::meet(a,b));};
 const auto contains=[](const damage::Box& a,const damage::Box& b){return a.l<=b.l&&a.t<=b.t&&a.r>=b.r&&a.b>=b.b;};
 while(!region.full) {
  bool grown=false;
  auto& pending=scratch.pending;pending.assign(region.boxes,region.boxes+region.count);
  for(std::size_t i=0;i<draws.size();++i) {
   const auto* p=draws[i].backdrop;
   if(!p||ready(i))continue;
   bool touched=copied&&overlap(*copied,p->read),inside=false;
   for(int k=0;k<region.count;++k)if(overlap(region.boxes[k],p->read)){touched=true;inside=inside||contains(region.boxes[k],p->read);}
   if(touched&&!inside){damage::add_box(pending,p->read);grown=true;}
  }
  if(!grown)return;
  damage::finish(pending,region,width,height);
 }
}
// Pixeles de una superficie o de una capa: datos con origen (l, t) y paso
// stride, validos en su caja; fuera de ella valen 0.
struct View { const std::uint8_t* data{}; damage::Box box{}; std::size_t stride{}; };
inline unsigned mul255(unsigned a,unsigned b) noexcept {return (a*b+127)/255;}
inline void read_row(const View& v,int y,int a,int b,std::uint8_t* to) noexcept {
 const int l=std::clamp(v.box.l,a,b),r=std::clamp(v.box.r,l,b);
 if(y<v.box.t||y>=v.box.b||l>=r){std::memset(to,0,std::size_t(b-a)*4);return;}
 std::memset(to,0,std::size_t(l-a)*4);
 std::memcpy(to+std::size_t(l-a)*4,v.data+std::size_t(y-v.box.t)*v.stride+std::size_t(l-v.box.l)*4,std::size_t(r-l)*4);
 std::memset(to+std::size_t(r-a)*4,0,std::size_t(b-r)*4);
}
// La capa abierta sobre lo que tiene debajo, como si ya se hubiera compuesto.
inline void read_over(const View& layer,const View& below,int y,int a,int b,std::uint8_t* to,std::vector<std::uint8_t>& scratch) {
 read_row(below,y,a,b,to);
 scratch.resize(std::size_t(b-a)*4);
 read_row(layer,y,a,b,scratch.data());
 for(std::size_t i=0,n=std::size_t(b-a)*4;i<n;i+=4) {
  const unsigned inv=255-scratch[i+3];
  if(inv==255)continue;
  for(std::size_t c=0;c<4;++c)to[i+c]=std::uint8_t(scratch[i+c]+mul255(to[i+c],inv));
 }
}
// Sustituye el destino por el resultado f en la parte cubierta c de 255.
inline void replace(std::uint8_t* p,const std::uint8_t* f,unsigned c) noexcept {
 for(int k=0;k<4;++k)p[k]=std::uint8_t(mul255(f[k],c)+mul255(p[k],255-c));
}
// Resultado guardado entre cuadros: los pixeles filtrados de la caja del
// dibujo `index` de la lista. Vale mientras la lista sea la misma hasta el.
struct Kept { std::size_t index{}; damage::Box box{}; std::vector<std::uint8_t> pixels; };
}
