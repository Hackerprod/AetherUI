// Medida de T5.3 por debajo de la lista publica (la lista publica no conserva
// los grupos de opacidad): una capa de opacidad grande con muchos rellenos cuya
// opacidad cambia en cada cuadro, con y sin capas guardadas. Opcional:
//   make aether_kept_layers_benchmark && ./aether_kept_layers_benchmark [ancho alto dibujos]
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <random>
#include <vector>
namespace p=aether::rendering::preparation;namespace r=aether::rendering;namespace sw=aether::rendering::software;namespace k=aether::rendering::software::render_kernel;
static std::shared_ptr<p::PreparedFrame> make(int W,int H,float opacity,int items,bool rounded){
 p::Snapshot s;std::mt19937 g(7);std::uniform_real_distribution<float> u(0,1);
 s.commands.push_back(p::Fill{{0,0,float(W),float(H)},{},{.06f,.09f,.16f,1}});
 s.commands.push_back(p::Fill{{0,0,240,float(H)},{},{.07f,.1f,.15f,1}});
 s.commands.push_back(p::BeginOpacity{1,0,opacity});
 const float px=260,py=100,pw=float(W)-300,ph=float(H)-140;
 s.commands.push_back(p::Fill{{px,py,pw,ph},{},{.12f,.16f,.23f,1}});
 for(int i=0;i<items;++i){
  const float x=px+8+u(g)*(pw-40),y=py+8+u(g)*(ph-30),w=4+u(g)*24,h=6+u(g)*12;
  const float rr=rounded?2.f:0.f;
  s.commands.push_back(p::Fill{{x,y,w,h},{rr,rr,rr,rr,rr,rr,rr,rr},{u(g),u(g),u(g),.9f}});
 }
 s.commands.push_back(p::EndOpacity{1});
 auto f=p::prepare(s);if(!std::holds_alternative<p::PreparedFrame>(f))return nullptr;
 return std::make_shared<p::PreparedFrame>(std::move(std::get<p::PreparedFrame>(f)));
}
int main(int argc,char**argv){
 const int W=argc>1?std::atoi(argv[1]):1920,H=argc>2?std::atoi(argv[2]):1080,items=argc>3?std::atoi(argv[3]):4000,frames=60;
 for(int rounded=0;rounded<2;++rounded) for(int off=0;off<2;++off){
  k::kept_layers_off=off;
  r::FrameStore store;store.resize({W,H,1});
  std::vector<double> t;std::shared_ptr<p::PreparedFrame> prev;unsigned long long sum=0;
  const auto hits=k::kept_layer_hits;
  for(int i=0;i<frames+5;++i){
   auto f=make(W,H,.3f+.4f*float((i*37)%64)/64.f,items,rounded);
   const auto a=std::chrono::steady_clock::now();
   const auto res=sw::render_general(store,*f,{},nullptr,false,std::uint64_t(i+1),i?std::uint64_t(i):0);
   const auto b=std::chrono::steady_clock::now();
   if(res.status!=sw::Status::ok){std::printf("estado %d\n",int(res.status));return 1;}
   if(i>=5)t.push_back(std::chrono::duration<double,std::milli>(b-a).count());
   std::optional<r::Frame> fr;store.copy_confirmed(fr);for(std::size_t j=0;j<fr->pixels.size();j+=97)sum+=fr->pixels[j];
   prev=std::move(f);
  }
  std::sort(t.begin(),t.end());
  std::printf("%dx%d %d dibujos %s, capas guardadas %s: P50 %.2f ms P95 %.2f ms, usos %llu, suma %llu\n",W,H,items,rounded?"con radio":"rectos",off?"no":"si",t[t.size()/2],t[t.size()*95/100],k::kept_layer_hits-hits,sum);
 }
}
