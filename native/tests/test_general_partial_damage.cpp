#ifdef NDEBUG
#error assertions required
#endif
// Render propio, T2.5, dano parcial: cuando la lista de dibujo cambia, el nucleo
// compara la lista nueva con la del cuadro anterior y repinta solo las filas
// donde difieren; el resto se copia del cuadro confirmado. Cada cuadro se pinta
// en un FrameStore que acumula la secuencia, en uno nuevo y con el oraculo, y
// los bytes tienen que coincidir.
// Parte 1: cambios sueltos (color, texto, posicion, degradado, borde, sombra,
// opacidad, elemento nuevo o quitado) con su resultado esperado: repintado
// parcial o entero, y la franja de filas dentro de lo esperado.
// Parte 2: 300 cuadros con cambios al azar (semilla fija) sobre una pagina de
// 12 cajas; ademas de los bytes, exige que la mayoria se pinte en parcial.
// La lista publica no tiene grupos de opacidad: el motor la lleva a los colores,
// asi que cambiarla es un cambio de color y se repinta en parcial.
// Mutaciones comprobadas a mano: no mirar la lista anterior al calcular las
// filas, ignorar el color al comparar dibujos, o no copiar las filas de fuera
// de la ventana hacen fallar esta prueba.
// argv[1] = DejaVuSans.ttf, argv[2] = DejaVuSans-Bold.ttf (fixtures del repo).
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
#include "../src/rendering/general/general_render.h"
#include "../src/rendering/general/text_host_handle.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <vector>
namespace r=aether::rendering;
namespace g=aether::rendering::general;
#ifdef AETHER_RESOLVED_PLAN
constexpr bool plan_cache_enabled=false;
#else
constexpr bool plan_cache_enabled=true;
#endif
#define OK(x) do{ if((x)!=AETHER_OK){std::cerr<<"FAIL "<<__LINE__<<": "#x"\n";return 1;} }while(0)
#define CHECK(x) do{ if(!(x)){std::cerr<<"FAIL "<<__LINE__<<": "#x"\n";return 1;} }while(0)
struct Scene { aether_doc_t doc{}; aether_style_runtime_t runtime{}; aether_style_map_t styles{}; aether_layout_engine_t engine{};
 aether_layout_result_t layout{}; aether_display_list_builder_t builder{}; aether_display_list_t list{}; };
static bool build(Scene& s,aether_text_host_t host,const char* html,const char* css,int w,int h) {
 if(aether_doc_create(&s.doc)!=AETHER_OK||aether_doc_parse_html(s.doc,html)!=AETHER_OK)return false;
 aether_style_runtime_options_t options{};aether_style_environment_t env={float(w),float(h),1,16,0,0,0};std::int64_t sheet=0;aether_style_update_t* updates=nullptr;
 if(aether_style_runtime_create(&options,&env,nullptr,nullptr,&s.runtime)!=AETHER_OK)return false;
 if(aether_style_runtime_add_stylesheet(s.runtime,"*{margin:0;padding:0;border:0;}html,body,div,p{display:block;}",0,"reset",&sheet,nullptr)!=AETHER_OK)return false;
 if(aether_style_runtime_add_stylesheet(s.runtime,css,2,"consumer",&sheet,nullptr)!=AETHER_OK)return false;
 const std::int32_t count=aether_style_runtime_resolve_subtree(s.runtime,aether_doc_get_document_element(s.doc),&updates);if(count<0)return false;aether_style_updates_free(updates,count);
 if(aether_style_runtime_create_resolved_style_map(s.runtime,s.doc,&s.styles)!=AETHER_OK)return false;
 if(aether_layout_create(aether_text_host_measure,host,&s.engine)!=AETHER_OK)return false;
 aether_layout_set_contextual_text_measurer(s.engine,aether_text_host_measure_contextual,host);
 aether_layout_set_text_measure_options(s.engine,AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
 if(aether_layout_set_font_metrics(s.engine,aether_text_host_font_metrics,host)!=AETHER_OK)return false;
 if(aether_layout_layout(s.engine,s.doc,s.styles,float(w),float(h),nullptr,nullptr,&s.layout)!=AETHER_OK)return false;
 if(aether_display_list_builder_create(aether_text_host_measure,host,&s.builder)!=AETHER_OK)return false;
 aether_display_list_builder_set_contextual_text_measurer(s.builder,aether_text_host_measure_contextual,host);
 return aether_display_list_build(s.builder,s.layout,nullptr,&s.list)==AETHER_OK;
}
static void release(Scene& s){aether_display_list_destroy(s.list);aether_display_list_builder_destroy(s.builder);aether_layout_result_destroy(s.layout);aether_layout_destroy(s.engine);aether_style_map_destroy(s.styles);aether_style_runtime_destroy(s.runtime);aether_doc_destroy(s.doc);}
static std::vector<unsigned char> slurp(const char* path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static std::vector<std::uint8_t> pixels(r::FrameStore& store){std::optional<r::Frame> f;assert(store.copy_confirmed(f)==r::FrameStatus::ok&&f);return f->pixels;}

struct Frame { std::vector<std::uint8_t> used,fresh,oracle; r::software::Result result; };
// Pinta la escena en `used` (que acumula) y en dos superficies nuevas.
static bool paint(r::FrameStore& used,g::TextHost* th,const Scene& scene,int w,int h,Frame& out) {
 const r::Viewport viewport{w,h,1};
 if(used.resize(viewport)!=r::FrameStatus::ok)return false;
 g::Report a,b,c;
 const auto oa=g::render_display_list(used,scene.list,th,0,1,a);
 r::FrameStore fresh;if(fresh.resize(viewport)!=r::FrameStatus::ok)return false;
 const auto ob=g::render_display_list(fresh,scene.list,th,0,1,b);
 r::FrameStore oracle;if(oracle.resize(viewport)!=r::FrameStatus::ok)return false;
 const auto oc=g::render_display_list(oracle,scene.list,th,g::reference_flag,1,c);
 if(oa.preparation||ob.preparation||oc.preparation){std::cerr<<"preparacion: "<<int(oa.preparation?int(oa.preparation->code):-1)<<" "<<int(a.first_issue_reason)<<" tag "<<a.first_issue_tag<<"\n";return false;}
 if(oa.render.status!=r::software::Status::ok||ob.render.status!=r::software::Status::ok||oc.render.status!=r::software::Status::ok){
  std::cerr<<"estado "<<int(oa.render.status)<<" "<<int(ob.render.status)<<" "<<int(oc.render.status)<<" motivo "<<int(a.first_issue_reason)<<"\n";return false;}
 if(ob.render.partial_paint||oc.render.partial_paint)return false;
 out.used=pixels(used);out.fresh=pixels(fresh);out.oracle=pixels(oracle);out.result=oa.render;
 return true;
}
static std::string replace(std::string s,const std::string& from,const std::string& to){const auto at=s.find(from);assert(at!=std::string::npos);return s.replace(at,from.size(),to);}
int main(int argc,char** argv) {
 if(argc<3){std::cerr<<"uso: fuentes\n";return 2;}
 aether_text_host_t host=nullptr;OK(aether_text_host_create(&host));
 const auto regular=slurp(argv[1]),bold=slurp(argv[2]);CHECK(!regular.empty()&&!bold.empty());
 OK(aether_text_host_add_font(host,"DejaVu Sans",400,regular.data(),regular.size()));
 OK(aether_text_host_add_font(host,"DejaVu Sans",700,bold.data(),bold.size()));
 OK(aether_text_host_add_alias(host,"sans-serif","DejaVu Sans"));
 g::TextHost* th=&host->host;
 // --- Parte 1 ---------------------------------------------------------------
 // Pagina de 200 px de alto con cinco bandas; cada cambio toca una sola banda.
 const int W=160,H=200;
 const std::string html="<body><div class='a'>Hola</div><div class='b'></div><div class='c'></div><div class='d'></div><div class='e'><div class='f'></div><div class='g'>Fin</div></div></body>";
 const std::string css="body{font-family:sans-serif;font-size:12px;background:#f1f5f9}"
  ".a{height:20px;background:#1e3a8a;color:#fff}"
  ".b{margin-top:20px;height:20px;width:120px;background:linear-gradient(90deg,#f97316,#22c55e)}"
  ".c{margin-top:20px;height:20px;width:100px;border:2px solid #0f172a;background:#e2e8f0}"
  ".d{margin-top:20px;height:16px;width:80px;background:#0ea5e9;box-shadow:0 2px 4px rgba(0,0,0,.5)}"
  ".e{margin-top:20px;opacity:.6}.f{height:8px;width:60px;background:#16a34a}.g{color:#7c2d12;margin-top:-4px}";
 struct Change { std::string html,css; bool partial; int top_min,bottom_max; const char* what; };
 // top_min y bottom_max: la franja repintada tiene que caer dentro.
 const Change changes[]={
  {html,css,false,0,H,"primer cuadro"},
  {html,replace(css,"#1e3a8a","#1e3a8b"),true,0,24,"color de la primera banda"},
  {replace(html,"Hola","Hala"),replace(css,"#1e3a8a","#1e3a8b"),true,0,24,"una letra"},
  {replace(html,"Hola","Hala"),replace(replace(css,"#1e3a8a","#1e3a8b"),"#22c55e","#22c55f"),true,36,64,"un color del degradado"},
  {replace(html,"Hola","Hala"),replace(replace(replace(css,"#1e3a8a","#1e3a8b"),"#22c55e","#22c55f"),"2px solid #0f172a","2px solid #0f172b"),true,76,108,"color del borde"},
  {replace(html,"Hola","Hala"),replace(replace(replace(replace(css,"#1e3a8a","#1e3a8b"),"#22c55e","#22c55f"),"2px solid #0f172a","2px solid #0f172b"),"rgba(0,0,0,.5)","rgba(0,0,0,.6)"),true,116,150,"color de la sombra"},
  {html,css,true,0,H,"vuelta a la base"},
  {html,replace(css,"opacity:.6","opacity:.7"),true,150,H,"opacidad de un grupo"},
  {html,css,true,150,H,"vuelta a la base desde la opacidad"},
  {html,replace(css,"width:80px","width:90px"),true,116,150,"ancho de la caja con sombra"},
  {replace(html,"<div class='d'></div>",""),css,true,40,H,"se quita una caja"},
  {html,css,true,40,H,"vuelve la caja"},
  {html,css,false,0,0,"igual: se copia entero"},
 };
 r::FrameStore used;
 std::vector<Scene> built(sizeof(changes)/sizeof(changes[0]));
 int step=0;
 for(const auto& ch:changes) {
  ++step;
  Scene& sc=built[step-1];CHECK(build(sc,host,ch.html.c_str(),ch.css.c_str(),W,H));
  Frame f;if(!paint(used,th,sc,W,H,f)){std::cerr<<"FAIL paso "<<step<<" ("<<ch.what<<"): render\n";return 1;}
  if(f.used!=f.fresh||f.used!=f.oracle){std::cerr<<"FAIL paso "<<step<<" ("<<ch.what<<"): bytes distintos\n";return 1;}
  if(step==sizeof(changes)/sizeof(changes[0])) {
   if(plan_cache_enabled&&!f.result.paint_repeated){std::cerr<<"FAIL paso "<<step<<": se esperaba copia\n";return 1;}
   continue;
  }
  if(std::getenv("DANO_TRAZA"))std::cerr<<"paso "<<step<<" parcial="<<f.result.partial_paint<<" filas "<<f.result.damage_top<<".."<<f.result.damage_bottom<<"\n";
  const bool expected=ch.partial&&plan_cache_enabled;
  if(f.result.partial_paint!=expected){std::cerr<<"FAIL paso "<<step<<" ("<<ch.what<<"): parcial="<<f.result.partial_paint<<"\n";return 1;}
  if(expected&&(f.result.damage_top<ch.top_min||f.result.damage_bottom>ch.bottom_max||f.result.damage_bottom<=f.result.damage_top)){
   std::cerr<<"FAIL paso "<<step<<" ("<<ch.what<<"): filas "<<f.result.damage_top<<".."<<f.result.damage_bottom<<"\n";return 1;}
 }
 // Otra ruta confirma un cuadro entre medias: no se puede copiar nada de el.
 {
  r::FrameStore::Token token;std::span<std::uint8_t> view;
  CHECK(used.prepare(token)==r::FrameStatus::ok&&used.candidate(token,view)==r::FrameStatus::ok);
  std::memset(view.data(),0x5a,view.size());CHECK(used.commit(token)==r::FrameStatus::ok);
  Frame f;CHECK(paint(used,th,built[1],W,H,f));
  CHECK(!f.result.partial_paint);CHECK(f.used==f.fresh&&f.used==f.oracle);
 }
 for(auto& s:built)release(s);
 // --- Parte 2 ---------------------------------------------------------------
 {
  const int W2=240,H2=260,N=12;
  std::mt19937 rng(20261215u);
  struct Box { int color,width,left,radius,shadow,border; bool text,gradient; };
  std::vector<Box> boxes(N);
  for(auto& b:boxes)b={int(rng()%0xffffff),40+int(rng()%120),int(rng()%40),int(rng()%6),int(rng()%3),int(rng()%3),rng()%2==0,rng()%4==0};
  const auto page=[&](std::string& h,std::string& c) {
   h="<body>";c="body{font-family:sans-serif;font-size:11px;background:#fff}";
   char buf[400];
   for(int k=0;k<N;++k) {
    const auto& b=boxes[k];
    h+="<div class='x"+std::to_string(k)+"'>"+(b.text?std::string("Caja ")+char('A'+k):std::string())+"</div>";
    // Esquinas redondeadas solo sin borde ni sombra: el render rechaza esas
    // combinaciones y aqui se prueba el dano, no la admision.
    std::snprintf(buf,sizeof buf,".x%d{height:15px;margin:3px 0 0 %dpx;width:%dpx;border-radius:%dpx;%s%s%s}",k,b.left,b.width,b.shadow||b.border?0:b.radius,
     b.gradient?"":"",b.shadow?"box-shadow:0 1px 3px rgba(0,0,0,.4);":"",b.border==1?"border:1px solid #334155;":b.border==2?"border:2px dashed #b91c1c;":"");
    c+=buf;
    if(b.gradient)std::snprintf(buf,sizeof buf,".x%d{background:linear-gradient(90deg,#%06x,#%06x)}",k,b.color,0xffffff-b.color);
    else std::snprintf(buf,sizeof buf,".x%d{background:#%06x}",k,b.color);
    c+=buf;
   }
   h+="</body>";
  };
  r::FrameStore used2;int partial=0;
  const int frames=300;
  for(int i=0;i<frames;++i) {
   // Uno o dos cambios por cuadro; a veces ninguno.
   const int edits=int(rng()%3);
   for(int e=0;e<edits;++e) {
    auto& b=boxes[rng()%N];
    switch(rng()%6) {
     case 0: b.color=int(rng()%0xffffff);break;
     case 1: b.width=40+int(rng()%120);break;
     case 2: b.left=int(rng()%40);break;
     case 3: b.text=!b.text;break;
     case 4: b.shadow=int(rng()%3);break;
     default: b.gradient=!b.gradient;break;
    }
   }
   std::string h,c;page(h,c);
   Scene sc;CHECK(build(sc,host,h.c_str(),c.c_str(),W2,H2));
   Frame f;if(!paint(used2,th,sc,W2,H2,f)){std::cerr<<"FAIL azar "<<i<<": render\n";return 1;}
   if(f.used!=f.fresh||f.used!=f.oracle){std::cerr<<"FAIL azar "<<i<<": bytes distintos (parcial="<<f.result.partial_paint<<" filas "<<f.result.damage_top<<".."<<f.result.damage_bottom<<")\n";return 1;}
   partial+=f.result.partial_paint;
   release(sc);
  }
  if(plan_cache_enabled&&partial<frames/2){std::cerr<<"FAIL solo "<<partial<<" cuadros parciales de "<<frames<<"\n";return 1;}
  std::cout<<"azar: "<<partial<<" de "<<frames<<" cuadros parciales\n";
 }
 aether_text_host_destroy(host);
 std::cout<<"ok dano parcial\n";
 return 0;
}
