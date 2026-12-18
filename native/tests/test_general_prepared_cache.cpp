#ifdef NDEBUG
#error assertions required
#endif
// Render propio, T2.2: la ruta general no vuelve a escalar, resolver texto ni
// preparar una lista igual a la del cuadro anterior en la misma superficie. La
// clave es el contenido capturado byte a byte, no la direccion de la lista.
// Cada cambio sigue justo a la escena de la que difiere en ese solo dato.
// Cada cuadro se pinta en un FrameStore que va acumulando la secuencia y en uno
// nuevo; los bytes y el informe tienen que coincidir, y tambien con el oraculo.
// Ademas se exige cuando hay reutilizacion y cuando no: un pixel de cuarto de
// punto, una letra, un color, otra escala, otras banderas o un alias nuevo en el
// anfitrion de texto tienen que invalidarla; una lista nueva con el mismo
// contenido, o un objetivo de otro tamano, no.
// Mutaciones comprobadas a mano: quitar de la clave la generacion del anfitrion,
// la escala, las banderas, el texto o el color de un texto, o el color de un
// relleno hace fallar esta prueba. Del plan: no comparar la identidad, el ancho,
// el alto o la escala del objetivo, o no reutilizarlo nunca.
// Desde el dano parcial (T2.5) el nucleo guarda el plan desde el primer render
// de cada cuadro, asi que el plan se reutiliza en cuanto la preparacion se
// reutiliza con el mismo objetivo.
// T2.5, dano vacio: con el plan reutilizado y el cuadro confirmado pintado con
// ese plan, el cuadro se copia del confirmado sin pintar (paint_repeated). Si
// otra ruta confirma un cuadro en medio, hay que repintar. No comparar la
// secuencia del confirmado hace fallar esta prueba (copia los bytes ajenos).
// argv[1] = DejaVuSans.ttf, argv[2] = DejaVuSans-Bold.ttf (fixtures del repo).
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
#include "../src/rendering/general/general_render.h"
#include "../src/rendering/general/text_host_handle.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <vector>
namespace r=aether::rendering;
namespace g=aether::rendering::general;
// Con el plan desde el cuadro resuelto la lista de dibujo apunta a eventos
// locales del nucleo y el plan no se guarda (solo se reutiliza la preparacion).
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
static bool same_report(const g::Report& a,const g::Report& b) {
 if(a.commands!=b.commands||a.text_commands!=b.text_commands||a.glyphs!=b.glyphs||a.missing_glyphs!=b.missing_glyphs||a.degraded!=b.degraded||
    a.dropped!=b.dropped||a.retries!=b.retries||a.first_issue_index!=b.first_issue_index||a.first_issue_tag!=b.first_issue_tag||
    a.first_issue_reason!=b.first_issue_reason||a.issue_count!=b.issue_count||a.raster_work!=b.raster_work||a.issues.size()!=b.issues.size())return false;
 for(std::size_t i=0;i<a.issues.size();++i)if(a.issues[i].index!=b.issues[i].index||a.issues[i].tag!=b.issues[i].tag||a.issues[i].reason!=b.issues[i].reason||a.issues[i].action!=b.issues[i].action)return false;
 return true;
}
static const char* const html_base="<body><div class='a'><p>Texto de prueba</p></div><div class='b'></div><div class='c'><p>Otra linea</p></div></body>";
static const char* const css_base="body{font-family:sans-serif;font-size:13px;padding:6px}.a{width:90px;height:24px;background:#1e3a8a;color:#f8fafc;box-shadow:0 2px 6px rgba(0,0,0,.4)}"
 ".b{margin-top:8px;width:70px;height:10px;background:linear-gradient(90deg,#f97316,#22c55e);border:1px solid #0f172a}.c{margin-top:6px;color:#7c2d12}";
int main(int argc,char** argv) {
 if(argc<3){std::cerr<<"uso: fuentes\n";return 2;}
 aether_text_host_t host=nullptr;OK(aether_text_host_create(&host));
 const auto regular=slurp(argv[1]),bold=slurp(argv[2]);CHECK(!regular.empty()&&!bold.empty());
 OK(aether_text_host_add_font(host,"DejaVu Sans",400,regular.data(),regular.size()));
 OK(aether_text_host_add_font(host,"DejaVu Sans",700,bold.data(),bold.size()));
 OK(aether_text_host_add_alias(host,"sans-serif","DejaVu Sans"));
 const int W=131,H=71;
 // 0 base; 1 misma escena construida otra vez (otra lista, mismo contenido);
 // 2 un cuarto de pixel; 3 una letra; 4 el color de un fondo; 5 el de un texto.
 // La letra se cambia por una permutacion: mismo ancho, solo cambia el texto.
 const std::string html_letter=std::string(html_base).replace(std::string(html_base).find("prueba"),6,"purbea");
 const std::string css_quarter=std::string(css_base).replace(std::string(css_base).find("padding:6px"),11,"padding:6.25px");
 const std::string css_color=std::string(css_base).replace(std::string(css_base).find("#1e3a8a"),7,"#1e3a8b");
 const std::string css_text_color=std::string(css_base).replace(std::string(css_base).find("#7c2d12"),7,"#7c2d13");
 // 6 y 7: sin texto (sin mascaras), distintas en un relleno: solo la identidad
 // separa sus planes.
 Scene scenes[8];
 CHECK(build(scenes[0],host,html_base,css_base,W,H));
 CHECK(build(scenes[1],host,html_base,css_base,W,H));
 CHECK(build(scenes[2],host,html_base,css_quarter.c_str(),W,H));
 CHECK(build(scenes[3],host,html_letter.c_str(),css_base,W,H));
 CHECK(build(scenes[4],host,html_base,css_color.c_str(),W,H));
 CHECK(build(scenes[5],host,html_base,css_text_color.c_str(),W,H));
 CHECK(build(scenes[6],host,"<body><div class='a'></div><div class='b'></div></body>","body{padding:5px}.a{width:40px;height:12px;background:#0ea5e9}.b{margin-top:4px;width:30px;height:9px;background:#a21caf}",W,H));
 CHECK(build(scenes[7],host,"<body><div class='a'></div><div class='b'></div></body>","body{padding:5px}.a{width:40px;height:12px;background:#0ea5e9}.b{margin-top:5px;width:30px;height:9px;background:#a21caf}",W,H));
 g::TextHost* th=&host->host;
 r::FrameStore used;
 // plan: el nucleo reutiliza el plan de dibujo (segundo acierto seguido con el
 // mismo objetivo).
 // dpi es la escala del objetivo y scale la que se pasa al render; la superficie
 // siempre pasa la misma, aqui se separan para probar el plan solo.
 struct Step { int scene; int width; int height; float dpi; float scale; std::uint32_t flags; bool alias; bool reused; bool plan; const char* what; bool other=false; };
 const Step steps[]={
  {0,W,H,1,1,0,false,false,false,"primer cuadro"},
  {0,W,H,1,1,0,false,true,true,"misma lista"},
  {1,W,H,1,1,0,false,true,true,"otra lista con el mismo contenido"},
  {2,W,H,1,1,0,false,false,false,"un cuarto de pixel"},
  {2,W,H,1,1,0,false,true,true,"repite el cuarto de pixel"},
  {0,W,H,1,1,0,false,false,false,"vuelve la base: solo se guarda la ultima"},
  {3,W,H,1,1,0,false,false,false,"una letra"},
  {0,W,H,1,1,0,false,false,false,"base"},
  {5,W,H,1,1,0,false,false,false,"color de un texto"},
  {0,W,H,1,1,0,false,false,false,"base"},
  {4,W,H,1,1,0,false,false,false,"color de un fondo"},
  {4,W,H,1,1,0,false,true,true,"repite el color"},
  {4,W,H,1,1,0,false,true,true,"repite el color otra vez: plan reutilizado"},
  {4,W+9,H-5,1,1,0,false,true,false,"otro tamano de objetivo, misma lista"},
  {4,W+9,H-5,1,1,0,false,true,true,"repite el tamano"},
  {4,W+9,H-5,1.5f,1,0,false,true,false,"otra escala del objetivo, misma lista"},
  {4,W+9,H-5,1.5f,1,0,false,true,true,"repite la escala del objetivo"},
  {4,W+9,H-5,1.5f,1.5f,0,false,false,false,"otra escala"},
  {4,W+9,H-5,1.5f,1.5f,0,false,true,true,"repite la escala"},
  {4,W+9,H-5,1.5f,1.5f,g::diagnostic_flag,false,false,false,"otras banderas"},
  {4,W+9,H-5,1.5f,1.5f,g::diagnostic_flag,false,true,true,"repite las banderas"},
  {4,W+9,H-5,1.5f,1.5f,g::diagnostic_flag,true,false,false,"alias nuevo en el anfitrion"},
  {4,W+9,H-5,1.5f,1.5f,g::diagnostic_flag,false,true,true,"repite tras el alias"},
  {6,W,H,1,1,0,false,false,false,"sin texto"},
  {6,W,H,1,1,0,false,true,true,"sin texto, repite"},
  {6,W,H,1,1,0,false,true,true,"sin texto, plan reutilizado"},
  {6,W,H,1,1,0,false,true,true,"otra ruta confirma un cuadro antes: hay que repintar",true},
  {6,W,H,1,1,0,false,true,true,"repite tras la otra ruta"},
  {7,W,H,1,1,0,false,false,false,"sin texto, otro relleno"},
  {7,W,H,1,1,0,false,true,true,"sin texto, otro relleno repite: plan nuevo"},
  {0,W,H,1,1,0,false,false,false,"base al final"},
  {0,W,H,1,1,0,false,true,true,"base repetida"},
 };
 int index=0;
 for(const auto& s:steps) {
  ++index;
  if(s.alias)CHECK(th->add_alias("alias-de-prueba-"+std::to_string(index),"DejaVu Sans"));
  const r::Viewport viewport{s.width,s.height,s.dpi};
  CHECK(used.resize(viewport)==r::FrameStatus::ok);
  if(s.other) {
   r::FrameStore::Token token;std::span<std::uint8_t> view;
   CHECK(used.prepare(token)==r::FrameStatus::ok&&used.candidate(token,view)==r::FrameStatus::ok);
   std::memset(view.data(),0x5a,view.size());CHECK(used.commit(token)==r::FrameStatus::ok);
  }
  g::Report a,b,c;
  const auto oa=g::render_display_list(used,scenes[s.scene].list,th,s.flags,s.scale,a);
  r::FrameStore fresh;CHECK(fresh.resize(viewport)==r::FrameStatus::ok);
  const auto ob=g::render_display_list(fresh,scenes[s.scene].list,th,s.flags,s.scale,b);
  r::FrameStore oracle;CHECK(oracle.resize(viewport)==r::FrameStatus::ok);
  const auto oc=g::render_display_list(oracle,scenes[s.scene].list,th,s.flags|g::reference_flag,s.scale,c);
  CHECK(!oa.preparation&&!ob.preparation&&!oc.preparation);
  if(!(oa.render.status==r::software::Status::ok&&ob.render.status==r::software::Status::ok&&oc.render.status==r::software::Status::ok)){std::cerr<<"FAIL paso "<<index<<" estado "<<int(oa.render.status)<<" "<<int(ob.render.status)<<" "<<int(oc.render.status)<<" primer problema "<<a.first_issue_index<<" tag "<<a.first_issue_tag<<" motivo "<<int(a.first_issue_reason)<<"\n";return 1;}
  if(a.reused_preparation!=s.reused){std::cerr<<"FAIL paso "<<index<<" ("<<s.what<<"): reutilizada="<<a.reused_preparation<<"\n";return 1;}
  CHECK(!b.reused_preparation&&!c.reused_preparation);
  if(oa.render.plan_reused!=(s.plan&&plan_cache_enabled)){std::cerr<<"FAIL paso "<<index<<" ("<<s.what<<"): plan reutilizado="<<oa.render.plan_reused<<"\n";return 1;}
  CHECK(!ob.render.plan_reused&&!oc.render.plan_reused);
  if(oa.render.paint_repeated!=(s.plan&&plan_cache_enabled&&!s.other)){std::cerr<<"FAIL paso "<<index<<" ("<<s.what<<"): cuadro copiado="<<oa.render.paint_repeated<<"\n";return 1;}
  CHECK(!ob.render.paint_repeated&&!oc.render.paint_repeated);
  if(!same_report(a,b)){std::cerr<<"FAIL paso "<<index<<" ("<<s.what<<"): informe distinto\n";return 1;}
  if((a.glyphs==0)!=(s.scene>=6)){std::cerr<<"FAIL paso "<<index<<": texto inesperado\n";return 1;}
  const auto pa=pixels(used),pb=pixels(fresh),pc=pixels(oracle);
  if(pa!=pb||pa!=pc){std::cerr<<"FAIL paso "<<index<<" ("<<s.what<<"): bytes distintos\n";return 1;}
 }
 // Las escenas mutadas tienen que pintar distinto de la base (si no, la prueba
 // no distinguiria una clave que ignora el cambio).
 {
  r::FrameStore base;CHECK(base.resize({W,H,1})==r::FrameStatus::ok);g::Report rb;
  CHECK(g::render_display_list(base,scenes[0].list,th,g::reference_flag,1,rb).render.status==r::software::Status::ok);
  const auto pb=pixels(base);
  for(int k=2;k<6;++k) {
   r::FrameStore other;CHECK(other.resize({W,H,1})==r::FrameStatus::ok);g::Report ro;
   CHECK(g::render_display_list(other,scenes[k].list,th,g::reference_flag,1,ro).render.status==r::software::Status::ok);
   if(pixels(other)==pb){std::cerr<<"FAIL escena "<<k<<" pinta igual que la base\n";return 1;}
  }
 }
 for(auto& s:scenes)release(s);
 aether_text_host_destroy(host);
 std::cout<<"ok "<<index<<" cuadros\n";
 return 0;
}
