#ifdef NDEBUG
#error assertions required
#endif
// Render propio, cache de integrales de borde de sombras entre cuadros (T4.3,
// coste). La cache vive en el FrameStore y la clave es la geometria de cada eje
// bit a bit. Cada escena se pinta despues de otra en el mismo FrameStore (el
// segundo pintado de la misma escena acierta) y tiene que dar los mismos bytes
// que en un FrameStore nuevo. Las escenas difieren en un solo dato de la sombra:
// desenfoque, posicion fraccionaria, extension, tamano, o una sombra mayor que la
// superficie, recortada a ella, con otro desenfoque; y dos en las que solo
// cambia un borde de la caja excluida.
// Mutaciones de la clave comprobadas a mano: quitar el desenfoque, o solo el
// borde izquierdo o derecho de la caja excluida, hace fallar esta prueba. Quitar
// solo low, high, a, b o last no se distingue con escenas producibles, porque la
// caja de la sombra sale de la fuente y del desenfoque y last sale de high; la
// clave los guarda igual porque es la lista entera de argumentos de la integral.
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/shadow_axis_cache.h"
#include <cassert>
#include <iostream>
#include <vector>
namespace p=aether::rendering::preparation;
namespace r=aether::rendering;
static p::Fill fill(float x,float y,float w,float h,p::Color c){return {{x,y,w,h},{},c};}
static p::BoxShadow shadow(float x,float y,float w,float h,float ox,float oy,float blur,float spread){
 return {{x,y,w,h},{},aether_shadow{ox,oy,blur,spread,{.1f,.2f,.6f,.8f},0}};
}
static std::vector<unsigned char> pixels(r::FrameStore& store){std::optional<r::Frame> f;assert(store.copy_confirmed(f)==r::FrameStatus::ok&&f);return f->pixels;}
static void paint(r::FrameStore& store,const p::Snapshot& s){auto f=p::prepare(s);assert(std::holds_alternative<p::PreparedFrame>(f));assert(r::software::render(store,std::get<p::PreparedFrame>(f)).status==r::software::Status::ok);}
int main(){
 const std::vector<p::Snapshot> scenes{
  p::Snapshot{{fill(0,0,23,17,{1,1,1,1}),shadow(5,5,8,5,1,2,4,0)}},
  p::Snapshot{{fill(0,0,23,17,{1,1,1,1}),shadow(5,5,8,5,1,2,5,0)}},
  p::Snapshot{{fill(0,0,23,17,{1,1,1,1}),shadow(5.25f,5,8,5,1,2,4,0)}},
  p::Snapshot{{fill(0,0,23,17,{1,1,1,1}),shadow(5,5,8,5,1,2,4,1.5f)}},
  p::Snapshot{{fill(0,0,23,17,{1,1,1,1}),shadow(5,5,9,5,1,2,4,0)}},
  p::Snapshot{{shadow(-60,4,143,6,0,0,6,0)}},
  p::Snapshot{{shadow(-60,4,143,6,0,0,8,0)}},
  p::Snapshot{{shadow(-60,4,143,6,0,.5f,6,0)}},
  p::Snapshot{{shadow(3,3,6,6,0,0,3,0),shadow(11,9,6,6,0,0,3,0),fill(3,3,6,6,{1,0,0,1})}},
  // Misma fuente de sombra en x, [5,15], con otra caja excluida: solo cambia su
  // borde izquierdo (9) o solo el derecho (10); el resto de la clave es igual.
  p::Snapshot{{shadow(5,5,8,5,1,0,4,1)}},
  p::Snapshot{{shadow(4,5,9,5,1.5f,0,4,.5f)}},
  p::Snapshot{{shadow(5,5,9,5,.5f,0,4,.5f)}},
 };
 std::vector<std::vector<unsigned char>> fresh;
 for(const auto& sc:scenes){r::FrameStore f;assert(f.resize({23,17,1})==r::FrameStatus::ok);paint(f,sc);fresh.push_back(pixels(f));}
 for(std::size_t i=0;i<scenes.size();++i)for(std::size_t j=i+1;j<scenes.size();++j)
  if(fresh[i]==fresh[j]){std::cerr<<"FAIL las escenas "<<i<<" y "<<j<<" dan el mismo cuadro: la prueba no distinguiria una clave incompleta\n";return 1;}
 int pairs=0;
 for(std::size_t i=0;i<scenes.size();++i)for(std::size_t j=0;j<scenes.size();++j){
  r::FrameStore used;assert(used.resize({23,17,1})==r::FrameStatus::ok);
  for(const auto k:{i,j,j,i}){paint(used,scenes[k]);if(pixels(used)!=fresh[k]){std::cerr<<"FAIL escena "<<k<<" tras escena "<<i<<" y "<<j<<"\n";return 1;}}
  auto* cache=dynamic_cast<r::software::ShadowAxisCache*>(used.raster_cache(r::CacheSlot::shadow_axes));
  assert(cache!=nullptr);
  if(i==j)assert(cache->hits()>0);
  ++pairs;
 }
 std::cout<<"PASS cache de sombras: "<<pairs<<" secuencias con los mismos bytes que en un FrameStore nuevo\n";
}
