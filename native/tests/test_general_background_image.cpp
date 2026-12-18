#ifdef NDEBUG
#error assertions required
#endif
// Render propio, T4.6: imagenes de fondo (y <img>) en la ruta general.
// El motor resuelve posicion, tamano y repeticion en teselas (has_resolved_geometry)
// cuando el builder sabe las dimensiones; la ruta general pinta cada tesela con
// los pixeles del registro de imagenes.
//  1. Todas las combinaciones de background-size, background-position y
//     background-repeat sobre una imagen opaca: cada pixel cubierto del todo por
//     una tesela (dentro del recorte) es opaco, cada pixel fuera de todas es
//     transparente, y una tesela sin escalar en posicion entera copia la imagen
//     texel a texel. Igual al oraculo byte a byte.
//  2. Reducir 4 veces da el promedio por area de cada bloque de 4x4 (+-1).
//  3. Sin registro, o con una fuente que no esta, el cuadro se rechaza con el
//     motivo background_image; en diagnostico se omite y se cuenta.
//  4. <img>, opacidad, escala de dispositivo 2 y una imagen girada.
// argv[1] = DejaVuSans.ttf (fixture del repo).
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
#include "../src/rendering/display_list_types.h"
#include "../src/rendering/general/general_render.h"
#include "../src/rendering/general/text_host_handle.h"
#include "../src/rendering/html_ltr/image_registry.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>
namespace r=aether::rendering;
namespace g=aether::rendering::general;
namespace h=aether::rendering::html_ltr;
#define CHECK(x) do{ if(!(x)){std::cerr<<"FAIL "<<__LINE__<<": "#x"\n";std::exit(1);} }while(0)
#define OK(x) CHECK((x)==AETHER_OK)
static int checks=0;

// Imagen de prueba: cada texel distinto, opaca, en BMP de 24 bits.
static unsigned char texel(int x,int y,int c){return (unsigned char)(c==0?(x*37+y*11)%256:c==1?(x*7+y*53)%256:(x*91+y*19)%256);}
static std::vector<std::uint8_t> bmp(int w,int h) {
 const int row=(w*3+3)&~3;const std::uint32_t size=54+std::uint32_t(row*h);
 std::vector<std::uint8_t> b(size,0);
 const auto put32=[&](std::size_t at,std::uint32_t v){for(int i=0;i<4;++i)b[at+std::size_t(i)]=std::uint8_t(v>>(8*i));};
 b[0]='B';b[1]='M';put32(2,size);put32(10,54);put32(14,40);put32(18,std::uint32_t(w));put32(22,std::uint32_t(h));
 b[26]=1;b[28]=24;put32(34,std::uint32_t(row*h));
 for(int y=0;y<h;++y)for(int x=0;x<w;++x)for(int c=0;c<3;++c)b[54+std::size_t((h-1-y)*row+x*3+c)]=texel(x,y,c);
 return b;
}

struct Scene { aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t styles{}; aether_layout_engine_t engine{};
 aether_layout_result_t layout{}; aether_display_list_builder_t builder{}; aether_display_list_t list{}; };
static void build(Scene& s,aether_text_host_t host,h::ImageRegistry* images,const char* html,const char* css,int w,int hgt) {
 OK(aether_doc_create(&s.doc));OK(aether_doc_parse_html(s.doc,html));
 aether_style_runtime_options_t options{};aether_style_environment_t env={float(w),float(hgt),1,16,0,0,0};std::int64_t sheet=0;aether_style_update_t* updates=nullptr;
 OK(aether_style_runtime_create(&options,&env,nullptr,nullptr,&s.runtime));
 OK(aether_style_runtime_add_stylesheet(s.runtime,"*{margin:0;padding:0;border:0;}html,body,div,p{display:block;}",0,"reset",&sheet,nullptr));
 OK(aether_style_runtime_add_stylesheet(s.runtime,css,2,"consumer",&sheet,nullptr));
 const std::int32_t count=aether_style_runtime_resolve_subtree(s.runtime,aether_doc_get_document_element(s.doc),&updates);CHECK(count>=0);aether_style_updates_free(updates,count);
 OK(aether_style_runtime_create_resolved_style_map(s.runtime,s.doc,&s.styles));
 OK(aether_layout_create(aether_text_host_measure,host,&s.engine));
 aether_layout_set_contextual_text_measurer(s.engine,aether_text_host_measure_contextual,host);
 aether_layout_set_text_measure_options(s.engine,AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
 OK(aether_layout_set_font_metrics(s.engine,aether_text_host_font_metrics,host));
 OK(aether_layout_layout(s.engine,s.doc,s.styles,float(w),float(hgt),nullptr,nullptr,&s.layout));
 OK(aether_display_list_builder_create(aether_text_host_measure,host,&s.builder));
 aether_display_list_builder_set_contextual_text_measurer(s.builder,aether_text_host_measure_contextual,host);
 if(images)aether_display_list_builder_set_image_dimensions_callback(s.builder,h::ImageRegistry::dimensions,images);
 OK(aether_display_list_build(s.builder,s.layout,nullptr,&s.list));
}
static void release(Scene& s){aether_display_list_destroy(s.list);aether_display_list_builder_destroy(s.builder);aether_layout_result_destroy(s.layout);aether_layout_destroy(s.engine);aether_style_map_destroy(s.styles);aether_style_runtime_destroy(s.runtime);aether_doc_destroy(s.doc);}

struct Shot { std::vector<std::uint8_t> pixels; int w{},h{}; g::Report report; g::Outcome outcome; bool ok{}; };
static Shot render(aether_display_list_t list,g::TextHost* host,const h::ImageRegistry* images,int w,int hgt,float scale=1,std::uint32_t flags=0) {
 Shot s;s.w=int(w*scale);s.h=int(hgt*scale);
 r::FrameStore store;CHECK(store.resize(r::Viewport{s.w,s.h,scale})==r::FrameStatus::ok);
 s.outcome=g::render_display_list(store,list,host,flags,scale,s.report,images);
 s.ok=!s.outcome.preparation&&s.outcome.render.status==r::software::Status::ok;
 if(!s.ok)return s;
 std::optional<r::Frame> f;CHECK(store.copy_confirmed(f)==r::FrameStatus::ok&&f);s.pixels=f->pixels;
 r::FrameStore oracle;CHECK(oracle.resize(r::Viewport{s.w,s.h,scale})==r::FrameStatus::ok);
 g::Report rr;const auto o=g::render_display_list(oracle,list,host,flags|g::reference_flag,scale,rr,images);
 CHECK(!o.preparation&&o.render.status==r::software::Status::ok);
 std::optional<r::Frame> of;CHECK(oracle.copy_confirmed(of)==r::FrameStatus::ok&&of);CHECK(of->pixels==s.pixels);++checks;
 return s;
}
static const std::uint8_t* px(const Shot& s,int x,int y){return s.pixels.data()+(std::size_t(y)*std::size_t(s.w)+std::size_t(x))*4;}

struct Tile { aether_rectf dest,src,clip; };
static std::vector<Tile> tiles_of(aether_display_list_t list) {
 std::vector<Tile> out;std::vector<aether_rectf> clips;
 for(const auto& c:list->commands) {
  if(c.tag==AETHER_PAINT_PUSH_CLIP)clips.push_back(c.data.push_clip.rect);
  else if(c.tag==AETHER_PAINT_POP_CLIP){if(!clips.empty())clips.pop_back();}
  else if(c.tag==AETHER_PAINT_DRAW_BACKGROUND_IMAGE) {
   const auto& d=c.data.draw_background_image;CHECK(d.has_resolved_geometry);
   aether_rectf clip=clips.empty()?aether_rectf{-1e6f,-1e6f,2e6f,2e6f}:clips.back();
   out.push_back({d.destination_rect,d.source_rect,clip});
  }
 }
 return out;
}
static bool inside(aether_rectf r,double l,double t,double rr,double b){return l>=r.x&&t>=r.y&&rr<=double(r.x)+r.width&&b<=double(r.y)+r.height;}
static bool overlaps(aether_rectf r,double l,double t,double rr,double b){return l<double(r.x)+r.width&&rr>r.x&&t<double(r.y)+r.height&&b>r.y;}

static void combinations(aether_text_host_t th_handle,g::TextHost* host,h::ImageRegistry& images) {
 const char* sizes[]{"auto","cover","contain","10px 20px","50% auto","auto 7px"};
 const char* positions[]{"0 0","center","right bottom","3px 7px","25% 75%","-4px 2px"};
 const char* repeats[]{"repeat","no-repeat","repeat-x","repeat-y","space","round"};
 int scenes=0,exact_tiles=0;
 for(const char* size:sizes)for(const char* position:positions)for(const char* repeat:repeats) {
  char css[512];
  std::snprintf(css,sizeof css,"body{width:120px;height:90px}.b{margin:5px 0 0 6px;width:83px;height:61px;background-image:url(img.bmp);background-size:%s;background-position:%s;background-repeat:%s}",size,position,repeat);
  Scene s;build(s,th_handle,&images,"<html><body><div class=\"b\"></div></body></html>",css,120,90);
  const auto tiles=tiles_of(s.list);CHECK(!tiles.empty());
  const auto shot=render(s.list,host,&images,120,90);
  if(!shot.ok)std::cerr<<"no pinta: "<<css<<"\n";
  CHECK(shot.ok);CHECK(shot.report.issue_count==0);
  for(int y=0;y<90;++y)for(int x=0;x<120;++x) {
   bool full=false,touched=false;
   for(const auto& t:tiles) {
    if(inside(t.dest,x,y,x+1,y+1)&&inside(t.clip,x,y,x+1,y+1))full=true;
    if(overlaps(t.dest,x,y,x+1,y+1)&&overlaps(t.clip,x,y,x+1,y+1))touched=true;
   }
   const auto a=px(shot,x,y)[3];
   if(full&&a!=255){std::cerr<<css<<": pixel "<<x<<","<<y<<" alfa "<<int(a)<<"\n";CHECK(false);}
   if(!touched&&a!=0){std::cerr<<css<<": pixel "<<x<<","<<y<<" fuera con alfa "<<int(a)<<"\n";CHECK(false);}
  }
  for(const auto& t:tiles) {
   // Tesela sin escalar en posicion entera: copia exacta de la imagen.
   if(t.dest.width!=t.src.width||t.dest.height!=t.src.height||t.dest.x!=std::floor(t.dest.x)||t.dest.y!=std::floor(t.dest.y)||
      t.src.x!=std::floor(t.src.x)||t.src.y!=std::floor(t.src.y))continue;
   ++exact_tiles;
   for(int y=int(t.dest.y);y<int(t.dest.y+t.dest.height);++y)for(int x=int(t.dest.x);x<int(t.dest.x+t.dest.width);++x) {
    if(x<0||y<0||x>=120||y>=90||!inside(t.clip,x,y,x+1,y+1))continue;
    const int u=int(t.src.x)+x-int(t.dest.x),v=int(t.src.y)+y-int(t.dest.y);
    const auto* p=px(shot,x,y);
    for(int c=0;c<3;++c)if(p[c]!=texel(u,v,c)){std::cerr<<css<<": texel "<<u<<","<<v<<" en "<<x<<","<<y<<" canal "<<c<<" "<<int(p[c])<<" vs "<<int(texel(u,v,c))<<"\n";CHECK(false);}
   }
  }
  checks+=2;++scenes;release(s);
 }
 CHECK(exact_tiles>100);
 std::cout<<"combinaciones: "<<scenes<<" escenas, "<<exact_tiles<<" teselas exactas\n";
}

static void reduction(aether_text_host_t th_handle,g::TextHost* host,h::ImageRegistry& images) {
 // big.bmp es de 32x24: a 8x6 px cada pixel es el promedio de un bloque de 4x4.
 Scene s;build(s,th_handle,&images,"<html><body><div class=\"b\"></div></body></html>",
  "body{width:40px;height:30px}.b{width:8px;height:6px;background-image:url(big.bmp);background-size:8px 6px;background-repeat:no-repeat}",40,30);
 const auto shot=render(s.list,host,&images,40,30);CHECK(shot.ok);
 for(int y=0;y<6;++y)for(int x=0;x<8;++x)for(int c=0;c<3;++c) {
  double sum=0;for(int j=0;j<4;++j)for(int i=0;i<4;++i)sum+=texel(4*x+i,4*y+j,c);
  const int want=int(std::lround(sum/16)),got=px(shot,x,y)[c];
  if(std::abs(got-want)>1){std::cerr<<"reduccion "<<x<<","<<y<<" canal "<<c<<": "<<got<<" vs "<<want<<"\n";CHECK(false);}
 }
 checks+=1;release(s);
}

static void refusals(aether_text_host_t th_handle,g::TextHost* host,h::ImageRegistry& images) {
 Scene s;build(s,th_handle,&images,"<html><body><div class=\"b\"></div><div class=\"c\"></div></body></html>",
  "body{width:40px;height:30px}.b{width:8px;height:6px;background-image:url(img.bmp)}.c{width:8px;height:6px;background:#00f}",40,30);
 // Sin registro: rechazo con motivo.
 auto none=render(s.list,host,nullptr,40,30);
 CHECK(!none.ok&&none.outcome.preparation&&none.report.first_issue_reason==g::Reason::background_image);++checks;
 // Con un registro que no tiene la fuente: igual.
 h::ImageRegistry empty;
 auto missing=render(s.list,host,&empty,40,30);
 CHECK(!missing.ok&&missing.report.first_issue_reason==g::Reason::background_image);++checks;
 // Diagnostico: se omite, se cuenta y el resto se pinta.
 auto diagnostic=render(s.list,host,nullptr,40,30,1,g::diagnostic_flag);
 CHECK(diagnostic.ok&&diagnostic.report.dropped==1&&px(diagnostic,2,8)[0]==255);++checks;
 release(s);
 // Geometria sin resolver (el builder no sabe las dimensiones): rechazo aunque el registro tenga la fuente.
 Scene u;build(u,th_handle,nullptr,"<html><body><div class=\"b\"></div></body></html>","body{width:40px;height:30px}.b{width:8px;height:6px;background-image:url(img.bmp)}",40,30);
 auto unresolved=render(u.list,host,&images,40,30);
 CHECK(!unresolved.ok&&unresolved.report.first_issue_reason==g::Reason::background_image);++checks;
 release(u);
}

static void contexts(aether_text_host_t th_handle,g::TextHost* host,h::ImageRegistry& images) {
 // <img> (con tamano explicito: el tamano intrinseco es cosa del layout del motor): la imagen en su content box.
 {
  Scene s;build(s,th_handle,&images,"<html><body><img src=\"img.bmp\"></body></html>","body{width:40px;height:30px}img{display:block;margin:3px 0 0 2px;width:8px;height:6px}",40,30);
  const auto shot=render(s.list,host,&images,40,30);CHECK(shot.ok);
  for(int y=0;y<6;++y)for(int x=0;x<8;++x)for(int c=0;c<3;++c)if(px(shot,2+x,3+y)[c]!=texel(x,y,c)){std::cerr<<"img "<<x<<","<<y<<" "<<int(px(shot,2+x,3+y)[c])<<" vs "<<int(texel(x,y,c))<<" a "<<int(px(shot,2+x,3+y)[3])<<"\n";CHECK(false);}
  CHECK(px(shot,1,3)[3]==0&&px(shot,10,3)[3]==0);checks+=2;release(s);
 }
 // Opacidad: el builder la pliega en la imagen.
 {
  Scene s;build(s,th_handle,&images,"<html><body><div class=\"b\"></div></body></html>","body{width:40px;height:30px}.b{width:8px;height:6px;opacity:.5;background-image:url(img.bmp)}",40,30);
  const auto shot=render(s.list,host,&images,40,30);CHECK(shot.ok);
  CHECK(std::abs(int(px(shot,3,3)[3])-128)<=1);++checks;release(s);
 }
 // Escala de dispositivo 2: cada texel cubre 2x2 pixeles.
 {
  Scene s;build(s,th_handle,&images,"<html><body><div class=\"b\"></div></body></html>","body{width:40px;height:30px}.b{margin:1px;width:8px;height:6px;background-image:url(img.bmp)}",40,30);
  const auto shot=render(s.list,host,&images,40,30,2);CHECK(shot.ok);
  CHECK(px(shot,2,2)[3]==255&&px(shot,17,13)[3]==255&&px(shot,18,14)[3]==0&&px(shot,1,1)[3]==0);++checks;
  release(s);
 }
 // Girada 90 grados: la tesela girada es la imagen traspuesta.
 {
  Scene s;build(s,th_handle,&images,"<html><body><div class=\"b\"></div></body></html>",
   "body{width:40px;height:30px}.b{margin:10px 0 0 10px;width:8px;height:6px;background-image:url(img.bmp);transform:rotate(90deg)}",40,30);
  const auto shot=render(s.list,host,&images,40,30);CHECK(shot.ok);CHECK(shot.report.issue_count==0);
  // Centro de la caja en (14,13): tras el giro ocupa x 11..17, y 9..17; el texel (u,v) cae en (17-v-1+... )
  int painted=0;for(int y=0;y<30;++y)for(int x=0;x<40;++x)if(px(shot,x,y)[3])++painted;
  CHECK(painted==48);
  for(int v=0;v<6;++v)for(int u=0;u<8;++u) {
   const int x=16-v,y=9+u; // x' = cx - (y - cy), y' = cy + (x - cx) con centro (14,13)
   for(int c=0;c<3;++c)if(px(shot,x,y)[c]!=texel(u,v,c)){std::cerr<<"girada "<<u<<","<<v<<" -> "<<x<<","<<y<<"\n";CHECK(false);}
  }
  checks+=2;release(s);
 }
}

static std::vector<unsigned char> slurp(const char* path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
int main(int argc,char** argv) {
 if(argc<2){std::cerr<<"uso: test_general_background_image DejaVuSans.ttf\n";return 2;}
 const auto regular=slurp(argv[1]);CHECK(!regular.empty());
 aether_text_host_t host=nullptr;OK(aether_text_host_create(&host));
 OK(aether_text_host_add_font(host,"DejaVu Sans",400,regular.data(),regular.size()));
 OK(aether_text_host_add_alias(host,"sans-serif","DejaVu Sans"));
 h::ImageRegistry images;
 const auto small=bmp(8,6),big=bmp(32,24);
 OK(images.add("img.bmp",small.data(),small.size()));OK(images.add("big.bmp",big.data(),big.size()));
 const auto decoded=images.find("img.bmp");CHECK(decoded&&decoded->width==8&&decoded->height==6);
 for(int y=0;y<6;++y)for(int x=0;x<8;++x)for(int c=0;c<3;++c)CHECK(decoded->pixels[std::size_t((y*8+x)*4+c)]==texel(x,y,c));
 g::TextHost* th=&host->host;
 combinations(host,th,images);
 reduction(host,th,images);
 refusals(host,th,images);
 contexts(host,th,images);
 OK(aether_text_host_destroy(host));
 std::cout<<"ok "<<checks<<" comprobaciones\n";
 return 0;
}
