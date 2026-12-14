// T2.3: la tabla de mascaras del cuadro (FlatMaskLookup en render_kernel.h)
// debe devolver los mismos estados que el arbol al que sustituye, tambien
// cuando una mascara repetida se mezcla con un limite o una cancelacion.
// Los estados esperados son los que daba el arbol (commit 6fb887e).
#ifdef NDEBUG
#error Assertions required
#endif
#include "../src/rendering/software/software_renderer.h"
#include <cassert>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <chrono>
#include <limits>
using namespace aether::rendering;
namespace p=aether::rendering::preparation;
namespace s=aether::rendering::software;
static long fail_after=-1;
void* operator new(std::size_t n){if(fail_after==0)throw std::bad_alloc();if(fail_after>0)--fail_after;if(auto* q=std::malloc(n?n:1))return q;throw std::bad_alloc();}
void operator delete(void* q)noexcept{std::free(q);}void operator delete(void* q,std::size_t)noexcept{std::free(q);}
static int checks=0;
#define CK(x) do{++checks;assert(x);}while(0)
using Mask=std::shared_ptr<const text::GlyphMaskA8>;
using Font=std::shared_ptr<const text::FontInstance>;
Font font(){return std::make_shared<const text::FontInstance>(std::vector<std::uint8_t>{1},"SYNTHETIC_NOT_A_FONT",0,640,0);}
Mask mask(Font f,unsigned id=1,unsigned px=0,unsigned py=0,std::vector<std::uint8_t> b={0,1,127,128,254,255},int left=0,int top=0){auto w=b.size();return std::make_shared<const text::GlyphMaskA8>(f,id,0,px,py,w,w?1:0,w,left,top,std::move(b));}
p::Text textcmd(Font f,float x=1,float y=1,std::vector<text::Glyph> g={{1,0,0,0,0,0}}){
 p::Text t{};t.text="x";t.rect={x,y,6,10};t.font_family="synthetic";t.font_size=10;t.font_weight=400;t.color={.8f,.4f,.2f,.5f};
 t.native=p::NativeText{std::make_shared<const text::ShapedRun>(f,"x",std::move(g),aether_text_metrics_t{6,10,0}),y};return t;
}
p::PreparedFrame prep(std::vector<p::Command> cmds){p::Snapshot snap{std::move(cmds),true};auto a=p::prepare(snap);CK(std::holds_alternative<p::PreparedFrame>(a));return std::get<p::PreparedFrame>(std::move(a));}
Frame read(FrameStore& store){std::optional<Frame> f;CK(store.copy_confirmed(f)==FrameStatus::ok&&f);return *f;}
unsigned mul(unsigned a,unsigned b){return (a*b+127)/255;}
struct Cancel:p::Cancellation{int n,count=0;explicit Cancel(int v):n(v){}bool cancelled()noexcept override{return ++count==n;}};
std::uint64_t sum(FrameStore& st){auto f=read(st);std::uint64_t h=1469598103934665603ull;for(auto b:f.pixels){h^=b;h*=1099511628211ull;}return h;}
int main(){
 FrameStore store;CK(store.resize({64,24,1})==FrameStatus::ok);auto f=font();
 auto m1=mask(f,1),m3=mask(f,3,0,0,{9,99,199}),m5=mask(f,5),m9=mask(f,9,0,0,{255,1});
 auto bigm=[&](unsigned id){return std::make_shared<const text::GlyphMaskA8>(f,id,0,0,0,8192,4096,8192,0,0,std::vector<std::uint8_t>(8192u*4096u,1));};auto b7=bigm(7),b8=bigm(8),b10=bigm(10);
 auto t=textcmd(f,1,1,{{1,0,640,0,0,0},{3,0,640,0,0,0},{9,0,0,0,0,0}});auto fr=prep({t});
 auto first=std::uint64_t{};
 auto run=[&](const char* name,std::vector<Mask> ms,s::Status want,p::Cancellation* c=nullptr){auto r=s::render_a8(store,fr,ms,c);if(r.status!=want){std::cerr<<name<<": estado "<<int(r.status)<<", esperado "<<int(want)<<"\n";std::abort();}if(!first)first=sum(store);CK(sum(store)==first);};
 run("ordenado",{m1,m3,m5,m9},s::Status::ok);run("desordenado",{m9,m5,m1,m3},s::Status::ok);run("falta",{m1,m9},s::Status::missing_mask);
 run("repetida",{m1,m1},s::Status::invalid_mask);run("repetida_luego_limite",{m3,m1,m3,b7,b8,b10},s::Status::invalid_mask);run("limite_luego_repetida",{b7,b8,b10,m1,m1},s::Status::limit_exceeded);run("limite_sin_repetida",{m1,b7,b8,b10},s::Status::limit_exceeded);run("repetida_grande",{b7,b7},s::Status::limit_exceeded);
 run("repetida_lejos",{m1,m3,m5,m9,m3},s::Status::invalid_mask);run("nula",{m1,nullptr},s::Status::invalid_mask);
 for(int n=1;n<8;++n){Cancel c(n);std::string nm="cancelar"+std::to_string(n);run(nm.c_str(),{m1,m1,m3,m9},n<=3?s::Status::cancelled:s::Status::invalid_mask,&c);Cancel d(n);nm="cancelar_ok"+std::to_string(n);run(nm.c_str(),{m9,m3,m1},s::Status::cancelled,&d);}
 std::cout<<"OK "<<checks<<" comprobaciones\n";
}
