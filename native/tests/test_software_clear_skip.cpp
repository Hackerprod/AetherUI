#ifdef NDEBUG
#error assertions required
#endif
// Render propio, borrado parcial del cuadro (T2.1): el nucleo no borra los
// pixeles que un relleno opaco de la superficie raiz escribe enteros. Pintar
// sobre una superficie con restos de otro cuadro tiene que dar los mismos bytes
// que sobre una superficie nueva. Un relleno opaco dentro de una capa de
// opacidad no cuenta, porque la capa se compone sobre lo que hay debajo.
#include "../src/rendering/software/software_renderer.h"
#include <cassert>
#include <iostream>
#include <vector>
namespace p=aether::rendering::preparation;
namespace r=aether::rendering;
static p::Fill fill(float x,float y,float w,float h,p::Color c){return {{x,y,w,h},{},c};}
static std::vector<unsigned char> pixels(r::FrameStore& store){std::optional<r::Frame> f;assert(store.copy_confirmed(f)==r::FrameStatus::ok&&f);return f->pixels;}
static void paint(r::FrameStore& store,const p::Snapshot& s){auto f=p::prepare(s);assert(std::holds_alternative<p::PreparedFrame>(f));assert(r::software::render(store,std::get<p::PreparedFrame>(f)).status==r::software::Status::ok);}
int main(){
 const std::vector<p::Snapshot> scenes{
  p::Snapshot{{fill(0,0,13,9,{1,1,1,1})}},
  p::Snapshot{{p::BeginOpacity{1,0,.5f},fill(0,0,13,9,{1,0,0,1}),p::EndOpacity{1}}},
  p::Snapshot{{fill(.5f,.25f,11.25f,8.5f,{0,0,1,1}),fill(2,2,3,3,{0,1,0,.5f})}},
  p::Snapshot{{p::BeginOpacity{1,0,.5f},fill(0,0,13,9,{1,0,0,1}),p::EndOpacity{1},fill(1,1,2,2,{0,0,1,1})}},
  p::Snapshot{{fill(0,0,13,9,{0,1,0,1}),p::BeginOpacity{1,0,.25f},fill(1,1,6,6,{1,0,1,1}),p::EndOpacity{1}}},
  p::Snapshot{{fill(-3,-2,20,20,{.2f,.4f,.6f,.5f})}},
  p::Snapshot{{p::PushClip{{.5f,.5f,10,7},{}},fill(0,0,13,9,{1,.5f,0,1}),p::PopClip{}}},
  p::Snapshot{{fill(3,0,10,9,{0,0,0,1}),fill(0,0,13,9,{1,1,0,.75f})}},
 };
 std::vector<std::vector<unsigned char>> fresh;
 for(const auto& sc:scenes){r::FrameStore f;assert(f.resize({13,9,1})==r::FrameStatus::ok);paint(f,sc);fresh.push_back(pixels(f));}
 assert(fresh[0]!=fresh[1]);
 int pairs=0;
 for(std::size_t i=0;i<scenes.size();++i)for(std::size_t j=0;j<scenes.size();++j){
  r::FrameStore used;assert(used.resize({13,9,1})==r::FrameStatus::ok);
  for(const auto k:{i,j,j}){paint(used,scenes[k]);if(pixels(used)!=fresh[k]){std::cerr<<"FAIL escena "<<k<<" tras escena "<<i<<"\n";return 1;}}
  ++pairs;
 }
 std::cout<<"PASS superficie usada: "<<pairs<<" pares de escenas con los mismos bytes que en superficie nueva\n";
}
