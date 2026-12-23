#ifdef NDEBUG
#error assertions required
#endif
// Render propio: simbolos y emoji en la ruta general, en CPU y en GPU.
// Con fuentes sinteticas (make_color_fonts.py): AetherComplex como primaria,
// AetherSymbol (monocroma) y AetherColor (COLR v0 y CPAL) como reserva.
// Comprueba en pixeles:
//  - U+1F600 sale de la cara en color con sus tres capas: roja, azul y la del
//    color del texto (indice 0xFFFF), que sigue al color CSS;
//  - U+25B6 sale de la de simbolos en el color del texto, y con U+FE0F de la de
//    color (verde de la paleta);
//  - persona + ZWJ + portatil y la bandera: un glifo de dos capas;
//  - la linea medida es tan ancha como la pintada;
//  - el rapido por tramos pinta lo mismo que la referencia, la linea en cache
//    igual que la primera vez, y la emulacion de la GPU queda a 1/255 de la CPU.
// argv[1] = carpeta de fixtures de fuentes.
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
#include "gpu_pages.h"
#include "../src/rendering/general/general_render.h"
#include "../src/rendering/general/text_host_handle.h"
#include "../src/rendering/gpu/emulator.h"
#include "../src/rendering/gpu/encoder.h"
#include "../src/rendering/gpu/glyph_atlas.h"
#include "../src/rendering/native_frame.h"
#include "../src/rendering/resolved/resolve.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <tuple>
#include <vector>
namespace r=aether::rendering;
namespace gen=aether::rendering::general;
namespace g=aether::rendering::gpu;
static int checks=0;
#define CHECK(x) do{ ++checks; if(!(x)){std::cerr<<"FAIL "<<__LINE__<<": "#x"\n";std::exit(1);} }while(0)
#define OK(x) CHECK((x)==AETHER_OK)
static std::vector<unsigned char> slurp(const std::string& path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}

struct EmulatingSink final : gen::PreparedSink {
 std::uint32_t width,height;double scale;bool called{};
 g::EncodeResult encoded{};std::vector<std::uint8_t> pixels;
 g::GlyphAtlas atlas;g::ImageAtlas image_atlas;g::AtlasImage image;g::DrawList list;
 EmulatingSink(std::uint32_t w,std::uint32_t h,double s):width(w),height(h),scale(s){}
 bool still_showing() noexcept override{return false;}
 bool paint(const r::preparation::PreparedFrame& frame,std::span<const std::shared_ptr<const r::text::GlyphMaskA8>> masks) noexcept override {
  called=true;r::resolved::Bindings bindings;
  auto resolved=r::resolved::resolve(frame,width,height,scale,&bindings);
  if(std::holds_alternative<r::resolved::ResolveFailure>(resolved))return false;
  atlas.begin_frame();
  encoded=g::encode(std::get<r::resolved::Frame>(resolved),list,g::GlyphInputs{masks,&atlas,bindings.images,&image_atlas});
  if(encoded.status!=g::EncodeStatus::ok)return false;
  pixels=g::emulate(list,image);return false;
 }
};

struct Shot {
 int w{},h{};std::size_t stride{};std::vector<std::uint8_t> px;
 const std::uint8_t* at(int x,int y)const{return px.data()+std::size_t(y)*stride+std::size_t(x)*4;}
 bool is(int x,int y,int R,int G,int B)const{const auto* p=at(x,y);return p[0]==B&&p[1]==G&&p[2]==R&&p[3]==255;}
 bool white(int x,int y)const{return is(x,y,255,255,255);}
 // Caja de los pixeles que cumplen f.
 template<class F> bool box(F f,int& x0,int& y0,int& x1,int& y1)const{
  x0=w;y0=h;x1=-1;y1=-1;
  for(int y=0;y<h;++y)for(int x=0;x<w;++x)if(f(x,y)){x0=std::min(x0,x);y0=std::min(y0,y);x1=std::max(x1,x);y1=std::max(y1,y);}
  return x1>=0;
 }
};
constexpr int W=200,H=60;
// Pinta la pagina por la CPU (rapido), por la referencia y por la emulacion de
// la GPU; exige los mismos bytes en CPU y referencia y a 1/255 en la GPU.
static Shot paint(aether_text_host_t host,const std::string& text,const char* color="#000000") {
 const std::string html="<body><p>"+text+"</p></body>";
 const std::string css=std::string("body{font-family:AetherComplex;font-size:40px;padding:10px;background:#ffffff;color:")+color+"}p{white-space:nowrap}";
 gpu_pages::Scene scene;gpu_pages::build(scene,host,html.c_str(),css.c_str(),W,H);
 Shot shot;
 for(int pass=0;pass<2;++pass) { // la segunda pasada sale de la cache de lineas
  r::FrameStore store;CHECK(store.resize({W,H,1.f})==r::FrameStatus::ok);
  EmulatingSink sink{W,H,1.0};gen::Report report;
  const auto o=gen::render_display_list(store,scene.list,&host->host,0,1.f,report,nullptr,&sink);
  CHECK(!o.preparation&&o.render.status==r::software::Status::ok);
  CHECK(sink.called&&sink.encoded.status==g::EncodeStatus::ok);
  std::optional<r::Frame> f;CHECK(store.copy_confirmed(f)==r::FrameStatus::ok&&f);
  CHECK(f->pixels.size()==sink.pixels.size());
  int diff=0;for(std::size_t i=0;i<f->pixels.size();++i)diff=std::max(diff,std::abs(int(f->pixels[i])-int(sink.pixels[i])));
  CHECK(diff<=1);
  r::FrameStore oracle;CHECK(oracle.resize({W,H,1.f})==r::FrameStatus::ok);
  gen::Report rr;const auto oo=gen::render_display_list(oracle,scene.list,&host->host,gen::reference_flag,1.f,rr);
  std::optional<r::Frame> fo;CHECK(!oo.preparation&&oracle.copy_confirmed(fo)==r::FrameStatus::ok&&fo);
  CHECK(fo->pixels==f->pixels);
  if(pass==0){shot.w=f->viewport.width;shot.h=f->viewport.height;shot.stride=f->stride;shot.px=f->pixels;}
  else CHECK(shot.px==f->pixels);
 }
 return shot;
}

int main(int argc,char** argv) {
 if(argc<2){std::cerr<<"uso: carpeta-de-fuentes\n";return 2;}
 const std::string dir=argv[1];
 const auto complex=slurp(dir+"/aethercomplex-400.ttf"),symbol=slurp(dir+"/aethersymbol-400.ttf"),color=slurp(dir+"/aethercolor-400.ttf");
 CHECK(!complex.empty()&&!symbol.empty()&&!color.empty());
 aether_text_host_t host=nullptr;OK(aether_text_host_create(&host));
 OK(aether_text_host_add_font(host,"AetherComplex",400,complex.data(),complex.size()));
 OK(aether_text_host_add_font(host,"AetherSymbol",400,symbol.data(),symbol.size()));
 OK(aether_text_host_add_font(host,"AetherColor",400,color.data(),color.size()));
 const char* fams[]={"AetherSymbol","AetherColor"};
 OK(aether_text_host_set_fallback_families(host,fams,2));
 const auto red=[](const Shot& s){return [&s](int x,int y){return s.is(x,y,255,0,0);};};
 const auto non_white=[](const Shot& s){return [&s](int x,int y){return !s.white(x,y);};};
 int x0,y0,x1,y1;
 for(const bool shaping:{false,true}) {
  OK(aether_text_host_set_shaping(host,shaping?AETHER_TRUE:AETHER_FALSE));
  // 1. U+1F600: 40 x 32 px rojos, la caja media azul y el centro en el color del texto.
  for(const auto& [css,R,G,B]:{std::tuple{"#000000",0,0,0},std::tuple{"#00ff00",0,255,0}}) {
   const Shot s=paint(host,"\xF0\x9F\x98\x80",css);
   CHECK(s.box(red(s),x0,y0,x1,y1));
   CHECK(x1-x0+1==40&&y1-y0+1==32);
   CHECK(s.is(x0+20,y0+16,R,G,B)); // capa pequena: color del texto
   CHECK(s.is(x0+12,y0+20,0,0,255)); // capa media: azul de la paleta
   CHECK(s.is(x0+2,y0+2,255,0,0)&&s.is(x1-2,y1-2,255,0,0));
   int nx0,ny0,nx1,ny1;CHECK(s.box(non_white(s),nx0,ny0,nx1,ny1));
   CHECK(nx0==x0&&nx1==x1&&ny0==y0&&ny1==y1);
  }
  // 2. U+25B6 de la de simbolos (monocroma, 24 px de ancho, color del texto);
  // con U+FE0F, de la de color: 40 px verdes.
  {
   const Shot s=paint(host,"\xE2\x96\xB6");
   CHECK(s.box([&](int x,int y){return s.is(x,y,0,0,0);},x0,y0,x1,y1));
   CHECK(x1-x0+1==20&&y1-y0+1==24);
   CHECK(!s.box([&](int x,int y){return s.is(x,y,0,255,0);},x0,y0,x1,y1));
   const Shot e=paint(host,"\xE2\x96\xB6\xEF\xB8\x8F");
   CHECK(e.box([&](int x,int y){return e.is(x,y,0,255,0);},x0,y0,x1,y1));
   CHECK(x1-x0+1==40&&y1-y0+1==32);
  }
  // 2b. Con la de color primero (la reserva de Windows): U+23EE en color (azul
  // de la paleta, no el gris del texto) y U+25B6 monocromo de la de color, en
  // el color del texto; U+23EE U+FE0E de la de simbolos, en gris.
  {
   const char* first_color[]={"AetherColor","AetherSymbol"};
   OK(aether_text_host_set_fallback_families(host,first_color,2));
   const Shot prev=paint(host,"\xE2\x8F\xAE","#a1a1aa");
   CHECK(prev.box([&](int x,int y){return prev.is(x,y,0,0,255);},x0,y0,x1,y1));
   CHECK(x1-x0+1==40&&y1-y0+1==32);
   CHECK(!prev.box([&](int x,int y){return prev.is(x,y,0xa1,0xa1,0xaa);},x0,y0,x1,y1));
   const Shot play=paint(host,"\xE2\x96\xB6","#a1a1aa");
   CHECK(play.box([&](int x,int y){return play.is(x,y,0xa1,0xa1,0xaa);},x0,y0,x1,y1));
   CHECK(x1-x0+1==40&&y1-y0+1==32);
   const Shot text=paint(host,"\xE2\x8F\xAE\xEF\xB8\x8E","#a1a1aa");
   CHECK(text.box([&](int x,int y){return text.is(x,y,0xa1,0xa1,0xaa);},x0,y0,x1,y1));
   CHECK(x1-x0+1==20&&y1-y0+1==24);
   OK(aether_text_host_set_fallback_families(host,fams,2));
  }
  // 3. Persona + ZWJ + portatil: un glifo, rojo con la caja media verde (no
  // el amarillo de la persona ni el azul del portatil). La bandera: rojo y amarillo.
  for(const auto& [text,MR,MG]:{std::tuple{"\xF0\x9F\xA7\x91\xE2\x80\x8D\xF0\x9F\x92\xBB",0,255},std::tuple{"\xF0\x9F\x87\xAA\xF0\x9F\x87\xB8",255,255}}) {
   const Shot s=paint(host,text);
   CHECK(s.box(red(s),x0,y0,x1,y1));
   CHECK(x1-x0+1==40&&y1-y0+1==32);
   CHECK(s.is(x0+20,y0+16,MR,MG,0));
   CHECK(!s.box([&](int x,int y){return s.is(x,y,0,0,255);},x0,y0,x1,y1));
  }
  // 4. Letra, emoji y letra en una palabra: lo pintado mide lo que se midio.
  {
   const Shot s=paint(host,"A\xF0\x9F\x98\x80" "A");
   int nx0,ny0,nx1,ny1;CHECK(s.box(non_white(s),nx0,ny0,nx1,ny1));
   CHECK(s.box(red(s),x0,y0,x1,y1));
   // A: avance 600 (24 px) con 50 de margen a cada lado (2 px): emoji desde 24.
   CHECK(x0-nx0==22&&x1-x0+1==40&&nx1-x1==22);
   auto* primary=host->host.select("AetherComplex",400);CHECK(primary);
   const auto line=host->host.shape("A\xF0\x9F\x98\x80" "A",*primary,40);
   CHECK(line.missing==0&&std::abs(line.width-88.0)<1e-9);
  }
 }
 aether_text_host_destroy(host);
 std::printf("text-emoji: %d comprobaciones, OK\n",checks);
 return 0;
}
