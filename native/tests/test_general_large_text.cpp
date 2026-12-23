#ifdef NDEBUG
#error assertions required
#endif
// Render propio, letras grandes: el rasterizador rechaza un glifo de mas de
// 128 px, o antes si tiene muchas aristas, y la ruta general lo pinta por
// baldosas (TextHost::mask_tiles). Antes esas letras desaparecian.
//  1. rasterize_window da los mismos bytes que esa parte de la mascara entera.
//  2. Una letra a 512 px por baldosas, promediada en bloques de 4x4, es la
//     mascara entera de 128 px: la misma forma, sin huecos ni costuras.
//  3. Cuadros reales de 60 a 2000 px, a varias escalas: ninguna letra falta y
//     el rapido es el oraculo byte a byte.
//  4. Desplazar la pagina, con lo que se ve recortado, pinta lo mismo que una
//     superficie y un host nuevos.
//  5. Sombra con desenfoque, degradado, negrita y cursiva sinteticas y giro.
// argv[1] = DejaVuSans.ttf, argv[2] = DejaVuSans-Bold.ttf (fixtures del repo).
#include "gpu_pages.h"
#include "../src/rendering/display_list_types.h"
#include "../src/rendering/general/general_render.h"
#include "../src/rendering/general/text_host_handle.h"
#include "../src/rendering/text/truetype_raster.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>
namespace r=aether::rendering;
namespace g=aether::rendering::general;
namespace text=aether::rendering::text;
namespace tt=aether::rendering::text::truetype;
#define CHECK(x) do{ if(!(x)){std::cerr<<"FAIL "<<__LINE__<<": "#x"\n";std::exit(1);} }while(0)
#define OK(x) CHECK((x)==AETHER_OK)
static std::vector<unsigned char> slurp(const char* path){std::ifstream f(path,std::ios::binary);CHECK(f.good());return {std::istreambuf_iterator<char>(f),{}};}
using Mask=std::shared_ptr<const text::GlyphMaskA8>;
constexpr tt::RasterWindow everything{-(1<<28),-(1<<28),1<<28,1<<28};

struct Shot { g::Report report;int w{},h{};std::vector<std::uint8_t> px;double ms{}; };
static Shot paint(r::FrameStore& store,aether_display_list_t list,g::TextHost* th,float scale,std::uint32_t flags=0) {
 Shot s;const auto t0=std::chrono::steady_clock::now();
 const auto out=g::render_display_list(store,list,th,flags,scale,s.report);
 s.ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count();
 CHECK(!out.preparation&&out.render.status==r::software::Status::ok);
 std::optional<r::Frame> frame;CHECK(store.copy_confirmed(frame)==r::FrameStatus::ok&&frame);
 r::Viewport v;CHECK(store.current_viewport(v)==r::FrameStatus::ok);
 s.w=v.width;s.h=v.height;s.px=frame->pixels;return s;
}
static Shot shoot(aether_display_list_t list,g::TextHost* th,int w,int h,float scale,std::uint32_t flags=0) {
 r::FrameStore store;CHECK(store.resize({int(std::lround(w*scale)),int(std::lround(h*scale)),scale})==r::FrameStatus::ok);
 return paint(store,list,th,scale,flags);
}
static std::size_t inked(const Shot& s){std::size_t n=0;for(std::size_t i=0;i<s.px.size();i+=4)n+=s.px[i]!=255||s.px[i+1]!=255||s.px[i+2]!=255;return n;}
static void same(const Shot& a,const Shot& b){CHECK(a.w==b.w&&a.h==b.h&&a.px==b.px);}
static aether_text_host_t fresh(const char* const* fonts,int count) {
 aether_text_host_t host=nullptr;OK(aether_text_host_create(&host));
 for(int i=0;i<count;++i){const auto bytes=slurp(fonts[i]);OK(aether_text_host_add_font(host,"DejaVu Sans",i?700:400,bytes.data(),bytes.size()));}
 OK(aether_text_host_add_alias(host,"sans-serif","DejaVu Sans"));return host;
}

// ---- 1 -----------------------------------------------------------------------------
static void windows(const char* font_path) {
 auto source=std::make_shared<const text::FontSource>(slurp(font_path),std::string("prueba"));
 auto created=tt::ValidatedFace::create(source);CHECK(std::holds_alternative<std::shared_ptr<const tt::ValidatedFace>>(created));
 const auto face=std::get<std::shared_ptr<const tt::ValidatedFace>>(created);
 int compared=0,refused=0;
 for(std::uint32_t id=3;id<face->glyph_count();id+=211)for(const std::int32_t size:{23*64+40,64*64,100*64})for(const unsigned flags:{0u,tt::q1_synthetic_oblique}) {
  auto got=face->outline(id);if(!std::holds_alternative<std::shared_ptr<const tt::Outline>>(got))continue;
  const auto outline=std::get<std::shared_ptr<const tt::Outline>>(got);
  const auto font=std::make_shared<const text::FontInstance>(source,0u,size,tt::q1_unhinted|flags);
  const auto whole=tt::rasterize(outline,font,16,0);
  const auto box=tt::raster_box(*outline,*font,16,0);
  if(std::holds_alternative<tt::RasterError>(whole)){++refused;continue;}
  const auto& m=*std::get<tt::RasterOutput>(whole).mask;
  if(!m.width){CHECK(box.right<=box.left||box.bottom<=box.top);continue;}
  CHECK(box.left==m.bearing_left&&box.top==-m.bearing_top&&box.right-box.left==int(m.width)&&box.bottom-box.top==int(m.height));
  // Una ventana que asoma por fuera y otra interior.
  for(const auto w:{tt::RasterWindow{box.left-3,box.top-2,box.right+1,box.bottom+4},
                    tt::RasterWindow{box.left+int(m.width)/3,box.top+int(m.height)/4,box.left+int(m.width)/3+int(m.width)/2+1,box.top+int(m.height)/4+int(m.height)/2+1}}) {
   const auto part=tt::rasterize_window(outline,font,16,0,w);CHECK(std::holds_alternative<tt::RasterOutput>(part));
   const auto& q=*std::get<tt::RasterOutput>(part).mask;
   CHECK(q.bearing_left==w.left&&q.bearing_top==-w.top&&int(q.width)==w.right-w.left&&int(q.height)==w.bottom-w.top);
   for(int y=0;y<int(q.height);++y)for(int x=0;x<int(q.width);++x) {
    const int mx=x+w.left-box.left,my=y+w.top-box.top;
    const int want=mx>=0&&my>=0&&mx<int(m.width)&&my<int(m.height)?m.bytes[std::size_t(my)*m.stride+std::size_t(mx)]:0;
    CHECK(q.bytes[std::size_t(y)*q.stride+std::size_t(x)]==want);
   }
   ++compared;
  }
 }
 std::printf("ventanas: %d iguales a su parte de la mascara entera (%d glifos que la entera rechaza)\n",compared,refused);
 CHECK(compared>60);
}

// ---- 2 -----------------------------------------------------------------------------
static void tiles_match_small(aether_text_host_t host) {
 auto& th=host->host;auto* face=th.select("sans-serif",400,0);CHECK(face);
 const auto line=th.shape("AgS&@%8Ñ",*face,128,"sans-serif",0);CHECK(line.glyphs.size()==8);
 const auto small=th.instance(*face,128*64),large=th.instance(*face,512*64);
 int worst=0,compared=0;
 for(const auto& glyph:line.glyphs) {
  std::vector<Mask> tiles;CHECK(!th.mask(*face,large,glyph.glyph,0));
  CHECK(th.mask_tiles(*face,large,glyph.glyph,0,everything,tiles)&&tiles.size()>=2);
  std::vector<Mask> reference;
  if(auto whole=th.mask(*face,small,glyph.glyph,0))reference.push_back(whole);
  else CHECK(th.mask_tiles(*face,small,glyph.glyph,0,everything,reference)); // las complejas ni a 128
  const int S=200;std::vector<double> sum(std::size_t(S*S));std::vector<int> want(std::size_t(S*S)); // caja [-20,180)x[-150,50)
  for(const auto& t:tiles) {
   CHECK((t->glyph_id&0xffff)==glyph.glyph&&t->glyph_id>>16);
   for(int y=0;y<int(t->height);++y)for(int x=0;x<int(t->width);++x) {
    const int X=x+t->bearing_left+80,Y=y-t->bearing_top+600;CHECK(X>=0&&Y>=0&&X/4<S&&Y/4<S);
    sum[std::size_t(Y/4*S+X/4)]+=t->bytes[std::size_t(y)*t->stride+std::size_t(x)]/16.0;
   }
  }
  for(const auto& m:reference)for(int y=0;y<int(m->height);++y)for(int x=0;x<int(m->width);++x)
   want[std::size_t((y-m->bearing_top+150)*S+x+m->bearing_left+20)]=m->bytes[std::size_t(y)*m->stride+std::size_t(x)];
  for(std::size_t i=0;i<sum.size();++i)worst=std::max(worst,int(std::ceil(std::abs(sum[i]-want[i])-.5)));
  // Lo que no se ve no se da; lo ya dado es el mismo objeto.
  std::vector<Mask> again,some,none;
  CHECK(th.mask_tiles(*face,large,glyph.glyph,0,everything,again)&&again==tiles);
  CHECK(th.mask_tiles(*face,large,glyph.glyph,0,{0,-300,40,-200},some)&&some.size()<tiles.size());
  CHECK(th.mask_tiles(*face,large,glyph.glyph,0,{5000,0,5100,100},none)&&none.empty());
  ++compared;
 }
 std::printf("baldosas a 512 px frente a la mascara de 128 px: %d glifos, como mucho %d/255\n",compared,worst);
 CHECK(worst<=2);
}

// ---- 3 a 5 -------------------------------------------------------------------------
static std::string css(int size,const char* extra=""){return "body{font-family:sans-serif;background:#ffffff;color:#102040;margin:0}p{white-space:nowrap;margin:0;font-size:"+std::to_string(size)+"px;line-height:"+std::to_string(size*5/4)+"px;"+extra+"}";}
static void frames(aether_text_host_t host) {
 for(const int size:{60,100,127,129,140,200,400,2000})for(const float scale:{1.f,1.25f,2.f}) {
  const int W=900,H=std::min(700,size*3/2);
  gpu_pages::Scene s;gpu_pages::build(s,host,"<body><p>&amp;@g8Ñ</p></body>",css(size).c_str(),W,H);
  const auto fast=shoot(s.list,&host->host,W,H,scale);
  CHECK(fast.report.missing_glyphs==0&&fast.report.issue_count==0&&fast.report.glyphs==5);
  CHECK(inked(fast)>std::size_t(W*scale)*std::size_t(H*scale)/40);
  if(scale!=1.25f)same(fast,shoot(s.list,&host->host,W,H,scale,g::reference_flag));
  std::printf("%4d px x%.2f: %.1f ms, %.0f %% de tinta\n",size,double(scale),fast.ms,100.0*double(inked(fast))/double(fast.px.size()/4));
 }
}
static void scrolling(aether_text_host_t host,const char* const* fonts) {
 struct Case{const char* extra;};
 for(const Case c:{Case{""},Case{"text-shadow:10px 20px 40px #c00;"},Case{"text-decoration:underline;"},
                   Case{"background:linear-gradient(in srgb 60deg,#f40,#40f);background-clip:text;color:transparent;"}}) {
  r::FrameStore store;CHECK(store.resize({500,400,1})==r::FrameStatus::ok);
  for(const int y:{40,0,-133,-300,-640,-1000,-300}) {
   const std::string page=css(700,(std::string(c.extra)+"padding-top:0;transform:translate("+std::to_string(y/3)+"px,"+std::to_string(y)+"px)").c_str());
   gpu_pages::Scene s;gpu_pages::build(s,host,"<body><p>R&amp;S</p></body>",page.c_str(),500,400);
   const auto kept=paint(store,s.list,&host->host,1);CHECK(kept.report.missing_glyphs==0&&kept.report.issue_count==0);
   auto other=fresh(fonts,2);const auto clean=shoot(s.list,&other->host,500,400,1);aether_text_host_destroy(other);
   if(!c.extra[0]||c.extra[5]!='s')same(kept,clean);
   else { // la sombra: el desenfoque de una tinta recortada, a 1/255
    int worst=0;for(std::size_t i=0;i<clean.px.size();++i)worst=std::max(worst,std::abs(int(clean.px[i])-int(kept.px[i])));CHECK(worst<=1);
   }
  }
 }
 std::puts("desplazamiento: igual que una superficie nueva");
}
static void styles(const char* const* fonts) {
 auto host=fresh(fonts,1); // solo la redonda: negrita y cursiva sinteticas
 const char* const page="<body><p>Rg&amp;</p></body>";
 std::size_t plain=0;
 for(const char* extra:{"","font-weight:700;","font-style:italic;","font-weight:700;font-style:italic;","transform:rotate(12deg);"}) {
  gpu_pages::Scene s;gpu_pages::build(s,host,page,css(300,extra).c_str(),900,500);
  const auto shot=shoot(s.list,&host->host,900,500,1);
  CHECK(shot.report.missing_glyphs==0&&shot.report.issue_count==0);
  const auto ink=inked(shot);
  if(!extra[0])plain=ink;
  else if(extra[5]=='w')CHECK(ink>plain+plain/20); // engrosa tambien por baldosas
  else CHECK(ink>plain*9/10&&ink<plain*11/10);
 }
 aether_text_host_destroy(host);std::puts("negrita, cursiva y giro: sin letras perdidas");
}

int main(int argc,char** argv) {
 CHECK(argc>=3);const char* const fonts[]={argv[1],argv[2]};
 windows(argv[1]);
 auto host=fresh(fonts,2);
 tiles_match_small(host);frames(host);scrolling(host,fonts);
 aether_text_host_destroy(host);
 styles(fonts);
 std::puts("aether.text-large: OK");
}
