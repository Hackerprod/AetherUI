#ifdef NDEBUG
#error assertions required
#endif
// Render propio, T4.9: filtro de fondo en la ruta general, desde HTML y CSS.
//  1. Un panel con backdrop-filter:blur() sobre texto y franjas se pinta sin
//     avisos, igual al oraculo, y suaviza lo que tiene debajo sin tocar lo de fuera.
//  2. Una traslacion y una escala uniforme lo pintan en su sitio; con el doble de
//     densidad, el desenfoque crece con ella.
//  3. brightness, contrast y saturate (el parser del motor todavia no los admite,
//     asi que se ponen en la lista ya construida).
//  4. Dentro de un giro se rechaza con el motivo backdrop_filter, y en
//     diagnostico se omite y se pinta lo demas. Igual con demasiados filtros (limite).
//  5. El mismo cuadro otra vez se reconoce; otro radio no.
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

static const std::string page="<html><body><div class='s'>Texto de fondo HHHHHHHHHHHH</div><div class='s t'></div><div class='wrap'><div class='panel'></div></div></body></html>";
static std::string css(const std::string& panel,const std::string& wrap="") {
 return "body{width:160px;height:100px;background:#fff;font-family:sans-serif;font-size:14px;color:#000}.s{position:absolute;left:0;top:30px;width:160px;height:20px}"
  ".t{top:50px;background:#d00;width:80px}"
  ".wrap{position:absolute;left:0;top:0;width:160px;height:100px;"+wrap+"}.panel{position:absolute;left:40px;top:20px;width:80px;height:60px;"+panel+"}";
}
static int index_of(aether_display_list_t list){for(std::size_t i=0;i<list->commands.size();++i)if(list->commands[i].tag==AETHER_PAINT_APPLY_BACKDROP_FILTER)return int(i);return -1;}
// Suma de diferencias entre columnas vecinas (cuanto detalle queda).
static long detail(const Shot& s,int l,int t,int rr,int b){long n=0;for(int y=t;y<b;++y)for(int x=l;x+1<rr;++x)for(int c=0;c<3;++c)n+=std::abs(int(px(s,x,y)[c])-int(px(s,x+1,y)[c]));return n;}
static Shot shot(aether_text_host_t host,const std::string& style,float scale=1,std::uint32_t flags=0,void (*edit)(aether_display_list_t)=nullptr) {
 Scene s;build(s,host,nullptr,page.c_str(),style.c_str(),160,100);if(edit)edit(s.list);
 auto out=render(s.list,&host->host,nullptr,160,100,scale,flags);release(s);return out;
}
int main(int argc,char** argv) {
 if(argc<2){std::cerr<<"uso: fuente\n";return 2;}
 aether_text_host_t host=nullptr;OK(aether_text_host_create(&host));
 std::ifstream f(argv[1],std::ios::binary);const std::vector<unsigned char> font{std::istreambuf_iterator<char>(f),{}};CHECK(!font.empty());
 OK(aether_text_host_add_font(host,"DejaVu Sans",400,font.data(),font.size()));OK(aether_text_host_add_alias(host,"sans-serif","DejaVu Sans"));
 // 1
 const auto plain=shot(host,css("")),blurred=shot(host,css("backdrop-filter:blur(8px)"));
 CHECK(plain.ok&&blurred.ok&&blurred.report.issue_count==0);
 for(int y=0;y<100;++y)for(int x=0;x<160;++x)if(x<40||x>=120||y<20||y>=80)CHECK(!std::memcmp(px(plain,x,y),px(blurred,x,y),4));
 CHECK(detail(plain,41,30,119,50)>20000);CHECK(detail(blurred,41,30,119,50)*8<detail(plain,41,30,119,50));
 // 2: la misma caja, llegando por una traslacion y por una escala con el centro arriba a la izquierda.
 const auto moved=shot(host,css("left:20px;top:10px;backdrop-filter:blur(8px)","transform:translate(20px,10px)"));
 CHECK(moved.ok&&moved.pixels==blurred.pixels);
 const auto scaled=shot(host,css("left:20px;top:10px;width:40px;height:30px;backdrop-filter:blur(4px)","transform-origin:0 0;transform:scale(2)"));
 CHECK(scaled.ok&&scaled.pixels==blurred.pixels);
 const auto dense=shot(host,css("backdrop-filter:blur(8px)"),2);CHECK(dense.ok&&dense.report.issue_count==0);
 long off=0;for(int y=22;y<78;++y)for(int x=42;x<118;++x)for(int c=0;c<3;++c)off=std::max(off,std::labs(long(px(dense,2*x,2*y)[c])-long(px(blurred,x,y)[c])));
 CHECK(off<=24);
 // 3
 const auto gray=shot(host,css("backdrop-filter:blur(8px)"),1,0,[](aether_display_list_t l){auto& i=l->commands[std::size_t(index_of(l))].data.apply_backdrop_filter.filters.items[0];i.kind=AETHER_BACKDROP_FILTER_SATURATE;i.scalar_amount=0;});
 CHECK(gray.ok);{const auto* q=px(gray,60,60);CHECK(q[0]==q[1]&&q[1]==q[2]&&std::abs(int(q[0])-int(std::lround(.213*0xdd)))<=1);}
 const auto dark=shot(host,css("backdrop-filter:blur(8px)"),1,0,[](aether_display_list_t l){auto& i=l->commands[std::size_t(index_of(l))].data.apply_backdrop_filter.filters.items[0];i.kind=AETHER_BACKDROP_FILTER_BRIGHTNESS;i.scalar_amount=.5f;});
 CHECK(dark.ok);{const auto* q=px(dark,60,60);CHECK(std::abs(int(q[2])-0xdd/2)<=1&&q[0]==0);CHECK(px(dark,110,75)[0]==128||px(dark,110,75)[0]==127);}
 const auto flat=shot(host,css("backdrop-filter:blur(8px)"),1,0,[](aether_display_list_t l){auto& i=l->commands[std::size_t(index_of(l))].data.apply_backdrop_filter.filters.items[0];i.kind=AETHER_BACKDROP_FILTER_CONTRAST;i.scalar_amount=0;});
 CHECK(flat.ok);for(int y=20;y<80;++y)for(int x=40;x<120;++x)for(int c=0;c<3;++c)CHECK(px(flat,x,y)[c]==128||px(flat,x,y)[c]==127);
 // 4
 const std::string turned=css("backdrop-filter:blur(8px);background:rgba(0,128,0,.5)","transform:rotate(10deg)");
 const auto refused=shot(host,turned);CHECK(!refused.ok&&refused.report.first_issue_reason==g::Reason::backdrop_filter&&refused.report.first_issue_tag==AETHER_PAINT_APPLY_BACKDROP_FILTER);
 const auto dropped=shot(host,turned,1,g::diagnostic_flag),without=shot(host,css("background:rgba(0,128,0,.5)","transform:rotate(10deg)"));
 CHECK(dropped.ok&&without.ok&&dropped.report.dropped==1&&dropped.pixels==without.pixels);
 {std::string many="backdrop-filter:";for(int i=0;i<17;++i)many+="blur(1px) ";
  const auto a=shot(host,css(many));CHECK(!a.ok&&a.report.first_issue_reason==g::Reason::limit);
  const auto b=shot(host,css(many),1,g::diagnostic_flag);CHECK(b.ok&&b.pixels==plain.pixels&&b.report.dropped==1);}
 // 5
 {
  r::FrameStore store;CHECK(store.resize(r::Viewport{160,100,1})==r::FrameStatus::ok);
  Scene a,b,c;for(auto* s:{&a,&b})build(*s,host,nullptr,page.c_str(),css("backdrop-filter:blur(8px)").c_str(),160,100);build(c,host,nullptr,page.c_str(),css("backdrop-filter:blur(9px)").c_str(),160,100);
  g::Report x,y,z;
  CHECK(!g::render_display_list(store,a.list,&host->host,0,1,x).preparation);CHECK(!g::render_display_list(store,b.list,&host->host,0,1,y).preparation);
  CHECK(y.reused_preparation);CHECK(!g::render_display_list(store,c.list,&host->host,0,1,z).preparation);CHECK(!z.reused_preparation);
  std::optional<r::Frame> now;CHECK(store.copy_confirmed(now)==r::FrameStatus::ok&&now);
  CHECK(now->pixels==shot(host,css("backdrop-filter:blur(9px)")).pixels);
  release(a);release(b);release(c);
 }
 aether_text_host_destroy(host);
 std::cout<<"PASS filtro de fondo en la ruta general ("<<checks<<" cuadros contra el oraculo)\n";
}
