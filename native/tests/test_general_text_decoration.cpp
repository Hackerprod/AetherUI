#ifdef NDEBUG
#error assertions required
#endif
// Render propio, T3.5 y T3.6 (ABI 0.51): decoraciones de texto y font-style en
// la ruta general. La lista sale del motor (que hoy deja los campos nuevos a
// cero) y la prueba los rellena, como hara el motor cuando los transporte.
// Comprueba, contra el mismo texto sin decorar:
//  - subrayado de la fuente: una fila justo bajo la base (DejaVu, 20 px), del
//    ancho de la linea; con grosor pedido, ese numero de filas;
//  - linea superior por encima de las mayusculas y tachado dentro de la x,
//    pintado encima del texto (los trazos verticales de la H quedan rojos);
//  - doble, punteado y discontinuo con su patron exacto en pixeles;
//  - color 0 = color del texto; la sombra de texto lleva las lineas en su color
//    y desplazadas;
//  - ondulado: estricto rechaza con TEXT_DECORATION, diagnostico pinta recto;
//  - campos invalidos: INVALID_PAYLOAD; demasiados trozos: LIMIT_EXCEEDED;
//  - escala 2: el grosor pedido se escala;
//  - cursiva pedida sin cara cursiva: oblicua sintetica inclinada a la derecha;
//  - rapido por tramos == referencia, y la linea en cache pinta igual.
// Ademas, las funciones nuevas del host (add_font_ex, set_kerning y
// set_fallback_families; en 0.53 set_shaping y set_base_direction) validan sus
// argumentos, y la direccion base ordena las lineas mixtas con el modelado.
// argv[1] = DejaVuSans.ttf, argv[2] = DejaVuSans-Bold.ttf (fixtures del repo).
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
#include "../src/rendering/general/general_render.h"
#include "../src/rendering/general/text_host_handle.h"
#include "../src/rendering/display_list_types.h"
#include <cassert>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <utility>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>
namespace r=aether::rendering;
namespace g=aether::rendering::general;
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

struct Shot {
 bool ok{}; std::optional<r::preparation::Error> preparation; g::Report report;
 int w{},h{}; std::size_t stride{}; std::vector<std::uint8_t> px;
 // BGRA premultiplicado.
 const std::uint8_t* at(int x,int y)const{return px.data()+std::size_t(y)*stride+std::size_t(x)*4;}
 bool is(int x,int y,int R,int G,int B)const{const auto* p=at(x,y);return p[0]==B&&p[1]==G&&p[2]==R&&p[3]==255;}
 bool red(int x,int y)const{return is(x,y,255,0,0);}
 bool blue(int x,int y)const{return is(x,y,0,0,255);}
 bool white(int x,int y)const{return is(x,y,255,255,255);}
 bool inked(int x,int y)const{return !white(x,y);}
};
using Edit=std::function<void(std::vector<aether_paint_command_t>&)>;
// Cambia los campos ABI 0.51 de cada comando de texto de la lista, pinta y
// los deja a cero otra vez (la lista se reutiliza entre casos).
static Shot shoot(Scene& s,g::TextHost* th,const Edit& edit,std::uint32_t flags=0,float scale=1,int W=240,int H=60) {
 auto& commands=s.list->commands;
 const auto saved=commands;
 edit(commands);
 Shot shot;
 r::FrameStore store;
 const r::Viewport viewport{int(W*scale),int(H*scale),scale};
 assert(store.resize(viewport)==r::FrameStatus::ok);
 const auto o=g::render_display_list(store,s.list,th,flags,scale,shot.report);
 shot.preparation=o.preparation;
 shot.ok=!o.preparation&&o.render.status==r::software::Status::ok;
 if(shot.ok) {
  std::optional<r::Frame> f;assert(store.copy_confirmed(f)==r::FrameStatus::ok&&f);
  shot.w=f->viewport.width;shot.h=f->viewport.height;shot.stride=f->stride;shot.px=f->pixels;
  // El rasterizador de referencia tiene que dar los mismos bytes.
  r::FrameStore oracle;assert(oracle.resize(viewport)==r::FrameStatus::ok);
  g::Report rr;const auto oo=g::render_display_list(oracle,s.list,th,flags|g::reference_flag,scale,rr);
  std::optional<r::Frame> fo;
  if(oo.preparation||oo.render.status!=r::software::Status::ok||oracle.copy_confirmed(fo)!=r::FrameStatus::ok||!fo||fo->pixels!=f->pixels) {
   std::cerr<<"FAIL el rapido y la referencia difieren\n";shot.ok=false;
  }
 }
 // Las copias de la lista comparten punteros de texto: restaurar solo los campos nuevos.
 for(std::size_t i=0;i<commands.size();++i) {
  auto& c=commands[i];const auto& o2=saved[i];
  if(c.tag==AETHER_PAINT_DRAW_TEXT){c.data.draw_text.font_style=o2.data.draw_text.font_style;c.data.draw_text.decoration=o2.data.draw_text.decoration;}
  if(c.tag==AETHER_PAINT_DRAW_TEXT_SHADOW){c.data.draw_text_shadow.font_style=o2.data.draw_text_shadow.font_style;c.data.draw_text_shadow.decoration=o2.data.draw_text_shadow.decoration;}
 }
 return shot;
}
static aether_text_decoration deco(std::uint32_t lines,std::int32_t style,aether_color_rgba color,float thickness=0) {
 aether_text_decoration d{};d.lines=lines;d.style=style;d.color=color;d.thickness=thickness;return d;
}
static Edit on_text(aether_text_decoration d,std::int32_t font_style=0) {
 return [=](std::vector<aether_paint_command_t>& cs){for(auto& c:cs)if(c.tag==AETHER_PAINT_DRAW_TEXT){c.data.draw_text.decoration=d;c.data.draw_text.font_style=font_style;}};
}
static const aether_color_rgba RED{1,0,0,1},NONE{0,0,0,0};
// Filas que tienen algun pixel que cumple `f`.
template<class F> static std::vector<int> rows(const Shot& s,F f){std::vector<int> out;for(int y=0;y<s.h;++y)for(int x=0;x<s.w;++x)if(f(x,y)){out.push_back(y);break;}return out;}
template<class F> static int count_row(const Shot& s,int y,F f){int n=0;for(int x=0;x<s.w;++x)if(f(x,y))++n;return n;}
static bool same_outside(const Shot& a,const Shot& b,const std::vector<int>& allowed) {
 for(int y=0;y<a.h;++y){
  bool skip=false;for(int r2:allowed)if(r2==y)skip=true;
  if(skip)continue;
  if(std::memcmp(a.at(0,y),b.at(0,y),std::size_t(a.w)*4)!=0){std::cerr<<"  fila distinta "<<y<<"\n";return false;}
 }
 return true;
}

int main(int argc,char** argv) {
 if(argc<3){std::cerr<<"uso: fuentes\n";return 2;}
 aether_text_host_t host=nullptr;OK(aether_text_host_create(&host));
 const auto regular=slurp(argv[1]),bold=slurp(argv[2]);CHECK(!regular.empty()&&!bold.empty());
 // ABI 0.51 del host: validacion de argumentos.
 CHECK(aether_text_host_add_font_ex(host,"DejaVu Sans",400,3,regular.data(),regular.size())==AETHER_ERROR_INVALID_ARGUMENT);
 CHECK(aether_text_host_add_font_ex(host,"DejaVu Sans",400,-2,regular.data(),regular.size())==AETHER_ERROR_INVALID_ARGUMENT);
 CHECK(aether_text_host_add_font_ex(nullptr,"DejaVu Sans",400,0,regular.data(),regular.size())==AETHER_ERROR_NULL_ARG);
 OK(aether_text_host_add_font_ex(host,"DejaVu Sans",400,AETHER_FONT_FACE_STYLE_NORMAL,regular.data(),regular.size()));
 OK(aether_text_host_add_font(host,"DejaVu Sans",700,bold.data(),bold.size()));
 OK(aether_text_host_add_alias(host,"sans-serif","DejaVu Sans"));
 CHECK(aether_text_host_set_kerning(nullptr,AETHER_TRUE)==AETHER_ERROR_NULL_ARG);
 OK(aether_text_host_set_kerning(host,AETHER_TRUE));CHECK(host->host.kerning());
 OK(aether_text_host_set_kerning(host,AETHER_FALSE));CHECK(!host->host.kerning());
 {
  const char* fams[]={"DejaVu Sans","sin registrar"};
  CHECK(aether_text_host_set_fallback_families(host,nullptr,1)==AETHER_ERROR_NULL_ARG);
  const char* with_null[]={"a",nullptr};
  CHECK(aether_text_host_set_fallback_families(host,with_null,2)==AETHER_ERROR_NULL_ARG);
  const char* empty_name[]={""};
  CHECK(aether_text_host_set_fallback_families(host,empty_name,1)==AETHER_ERROR_INVALID_ARGUMENT);
  const std::string longname(300,'a');const char* too_long[]={longname.c_str()};
  CHECK(aether_text_host_set_fallback_families(host,too_long,1)==AETHER_ERROR_LIMIT_EXCEEDED);
  std::vector<const char*> many(65,"a");
  CHECK(aether_text_host_set_fallback_families(host,many.data(),many.size())==AETHER_ERROR_LIMIT_EXCEEDED);
  OK(aether_text_host_set_fallback_families(host,fams,2));
  CHECK(host->host.fallback_families().size()==2&&host->host.fallback_families()[1]=="sin registrar");
  OK(aether_text_host_set_fallback_families(host,nullptr,0));
  CHECK(host->host.fallback_families().empty());
 }
 g::TextHost* th=&host->host;
 const char* css="body{font-family:sans-serif;font-size:20px;padding:10px;background:#ffffff;color:#000000}p{white-space:nowrap}";
 Scene plain_scene;CHECK(build(plain_scene,host,"<body><p>HoxyHoxy</p></body>",css,240,60));
 int text_commands=0;for(const auto& c:plain_scene.list->commands)text_commands+=c.tag==AETHER_PAINT_DRAW_TEXT;
 CHECK(text_commands==1);

 const Shot plain=shoot(plain_scene,th,[](auto&){});
 CHECK(plain.ok&&plain.report.text_commands==1);
 CHECK(rows(plain,[&](int x,int y){return plain.red(x,y);}).empty());
 // La H: primeras columnas con tinta. Su ultima fila con tinta es la de encima
 // de la linea base (base entera, la H acaba justo en ella).
 int ink_left=plain.w,ink_right=-1,ink_top=plain.h;
 for(int y=0;y<plain.h;++y)for(int x=0;x<plain.w;++x)if(plain.inked(x,y)){ink_left=std::min(ink_left,x);ink_right=std::max(ink_right,x);ink_top=std::min(ink_top,y);}
 CHECK(ink_right>ink_left+60);
 int h_stem=-1; // columna del trazo izquierdo de la H: negra de arriba abajo
 for(int x=ink_left;x<ink_left+4&&h_stem<0;++x){int n=0;for(int y=0;y<plain.h;++y)n+=plain.is(x,y,0,0,0);if(n>=12)h_stem=x;}
 CHECK(h_stem>=0);
 int h_top=-1,h_bottom=-1;for(int y=0;y<plain.h;++y)if(plain.is(h_stem,y,0,0,0)){if(h_top<0)h_top=y;h_bottom=y;}
 const int baseline=h_bottom+1;
 std::cerr<<"tinta x "<<ink_left<<".."<<ink_right<<", H filas "<<h_top<<".."<<h_bottom<<"\n";

 // Subrayado de la fuente: DejaVu underlinePosition -40, grosor 90 en 2048
 // => a 20 px, 0.39 px bajo la base y 0.88 px: una fila, la de la base.
 {
  const Shot s=shoot(plain_scene,th,on_text(deco(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_SOLID,RED)));
  if(!s.ok)std::cerr<<"prep "<<(s.preparation?int(s.preparation->code):-1)<<" motivo "<<int(s.report.first_issue_reason)<<" idx "<<s.report.first_issue_index<<" issues "<<s.report.issue_count<<"\n";
  CHECK(s.ok&&s.report.issue_count==0);
  const auto rr=rows(s,[&](int x,int y){return s.red(x,y);});
  CHECK(rr.size()==1&&rr[0]==baseline);
  int left=s.w,right=-1;for(int x=0;x<s.w;++x)if(s.red(x,baseline)){left=std::min(left,x);right=std::max(right,x);}
  CHECK(left<=ink_left&&left>=ink_left-3&&right>=ink_right-3&&right<=ink_right+3);
  CHECK(count_row(s,baseline,[&](int x,int y){return s.red(x,y);})*10>=(right-left+1)*7); // los descendentes tapan algo
  CHECK(same_outside(s,plain,{baseline}));
  // Segunda vez: la linea sale de la cache del host con su geometria.
  const Shot again=shoot(plain_scene,th,on_text(deco(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_SOLID,RED)));
  CHECK(again.ok&&again.px==s.px);
 }
 // Grosor pedido: 3 filas desde la base.
 {
  const Shot s=shoot(plain_scene,th,on_text(deco(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_SOLID,RED,3)));
  CHECK(s.ok);
  const auto rr=rows(s,[&](int x,int y){return s.red(x,y);});
  CHECK(rr==(std::vector<int>{baseline,baseline+1,baseline+2}));
  // A escala 2 el grosor tambien se dobla: 6 filas.
  const Shot s2=shoot(plain_scene,th,on_text(deco(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_SOLID,RED,3)),0,2.f);
  CHECK(s2.ok);
  const auto r2=rows(s2,[&](int x,int y){return s2.red(x,y);});
  CHECK(r2.size()==6&&r2.back()-r2.front()==5);
 }
 // Linea superior: por encima de la H y cerca (ascendente de DejaVu 0.93 em).
 {
  const Shot s=shoot(plain_scene,th,on_text(deco(AETHER_TEXT_DECORATION_OVERLINE,AETHER_TEXT_DECORATION_STYLE_SOLID,RED)));
  CHECK(s.ok);
  const auto rr=rows(s,[&](int x,int y){return s.red(x,y);});
  CHECK(rr.size()==1&&rr[0]<h_top&&rr[0]>=h_top-6);
  CHECK(same_outside(s,plain,rr));
 }
 // Tachado: dentro de la H y encima del texto (el trazo de la H queda rojo).
 {
  const Shot s=shoot(plain_scene,th,on_text(deco(AETHER_TEXT_DECORATION_LINE_THROUGH,AETHER_TEXT_DECORATION_STYLE_SOLID,RED)));
  CHECK(s.ok);
  const auto rr=rows(s,[&](int x,int y){return s.red(x,y);});
  CHECK(!rr.empty()&&rr.front()>h_top+2&&rr.back()<h_bottom-2);
  bool over=false;for(int y:rr)over|=s.red(h_stem,y);
  CHECK(over);
  CHECK(same_outside(s,plain,rr));
 }
 // Las tres a la vez, con el color del texto (alfa 0 = currentcolor).
 {
  const Shot s=shoot(plain_scene,th,on_text(deco(7,AETHER_TEXT_DECORATION_STYLE_SOLID,NONE,2)));
  CHECK(s.ok);
  CHECK(rows(s,[&](int x,int y){return s.red(x,y);}).empty());
  CHECK(count_row(s,baseline,[&](int x,int y){return s.is(x,y,0,0,0);})>=ink_right-ink_left-3);
 }
 // Doble de 1 px: dos filas con una en blanco entre ellas.
 {
  const Shot s=shoot(plain_scene,th,on_text(deco(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_DOUBLE,RED,1)));
  CHECK(s.ok);
  CHECK(rows(s,[&](int x,int y){return s.red(x,y);})==(std::vector<int>{baseline,baseline+2}));
 }
 // Punteado de 2 px: 2 rojos, 2 sin pintar, desde el inicio de la linea.
 {
  const Shot s=shoot(plain_scene,th,on_text(deco(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_DOTTED,RED,2)));
  CHECK(s.ok);
  CHECK(rows(s,[&](int x,int y){return s.red(x,y);})==(std::vector<int>{baseline,baseline+1}));
  int x0=0;while(x0<s.w&&!s.red(x0,baseline+1))++x0;
  for(int k=0;k<12;++k){const bool on=(k%4)<2;CHECK(s.red(x0+k,baseline+1)==on);}
 }
 // Discontinuo de 1 px: 3 rojos, 3 sin pintar.
 {
  const Shot s=shoot(plain_scene,th,on_text(deco(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_DASHED,RED,1)));
  CHECK(s.ok);
  int x0=0;while(x0<s.w&&!s.red(x0,baseline))++x0;
  for(int k=0;k<18;++k){const bool on=(k%6)<3;if(s.red(x0+k,baseline)!=on){std::cerr<<"discontinuo k="<<k<<"\n";return 1;}}
 }
 // Punteado grueso (>= 3 px): puntos redondos, la esquina del primero sin pintar.
 {
  const Shot s=shoot(plain_scene,th,on_text(deco(AETHER_TEXT_DECORATION_OVERLINE,AETHER_TEXT_DECORATION_STYLE_DOTTED,RED,4)));
  CHECK(s.ok);
  const auto rr=rows(s,[&](int x,int y){return s.inked(x,y)&&!plain.inked(x,y);});
  CHECK(rr.size()==4);
  int x0=s.w;for(int y:rr)for(int x=0;x<s.w;++x)if(s.red(x,y)){x0=std::min(x0,x);break;}
  CHECK(!s.red(x0,rr.front())&&s.red(x0+1,rr.front()+1));
 }
 // Ondulado: estricto rechaza con su motivo; diagnostico pinta recto y lo cuenta.
 {
  const Shot s=shoot(plain_scene,th,on_text(deco(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_WAVY,RED)));
  CHECK(!s.ok&&s.preparation&&s.report.first_issue_reason==g::Reason::text_decoration);
  CHECK(s.report.first_issue_tag==AETHER_PAINT_DRAW_TEXT);
  const Shot d=shoot(plain_scene,th,on_text(deco(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_WAVY,RED)),g::diagnostic_flag);
  const Shot solid=shoot(plain_scene,th,on_text(deco(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_SOLID,RED)),g::diagnostic_flag);
  CHECK(d.ok&&solid.ok&&d.px==solid.px);
  CHECK(d.report.degraded==1&&d.report.first_issue_reason==g::Reason::text_decoration&&!d.report.issues.empty()&&d.report.issues[0].action==g::Action::approximated);
 }
 // Campos invalidos.
 {
  const Shot bad_lines=shoot(plain_scene,th,on_text(deco(8,0,RED)));
  CHECK(!bad_lines.ok&&bad_lines.preparation&&bad_lines.preparation->code==r::preparation::ErrorCode::INVALID_PAYLOAD);
  const Shot bad_style=shoot(plain_scene,th,on_text(deco(1,5,RED)));
  CHECK(!bad_style.ok&&bad_style.preparation&&bad_style.preparation->code==r::preparation::ErrorCode::INVALID_PAYLOAD);
  const Shot bad_color=shoot(plain_scene,th,on_text(deco(1,0,aether_color_rgba{2,0,0,1})));
  CHECK(!bad_color.ok&&bad_color.preparation&&bad_color.preparation->code==r::preparation::ErrorCode::INVALID_PAYLOAD);
  const Shot nan_color=shoot(plain_scene,th,on_text(deco(1,0,aether_color_rgba{std::nanf(""),0,0,1})));
  CHECK(!nan_color.ok&&nan_color.preparation&&nan_color.preparation->code==r::preparation::ErrorCode::INVALID_PAYLOAD);
  const Shot bad_font_style=shoot(plain_scene,th,on_text(deco(0,0,RED),3));
  CHECK(!bad_font_style.ok&&bad_font_style.preparation&&bad_font_style.preparation->code==r::preparation::ErrorCode::INVALID_PAYLOAD);
  const Shot diag=shoot(plain_scene,th,on_text(deco(8,0,RED)),g::diagnostic_flag);
  CHECK(diag.ok&&diag.report.dropped==1&&diag.report.first_issue_reason==g::Reason::invalid_payload);
  // Grosor no finito o negativo: el de la fuente.
  const Shot nan_thick=shoot(plain_scene,th,on_text(deco(1,0,RED,std::nanf(""))));
  const Shot font_thick=shoot(plain_scene,th,on_text(deco(1,0,RED,0)));
  const Shot neg_thick=shoot(plain_scene,th,on_text(deco(1,0,RED,-4)));
  CHECK(nan_thick.ok&&font_thick.ok&&neg_thick.ok&&nan_thick.px==font_thick.px&&neg_thick.px==font_thick.px);
 }
 // Cursiva pedida sin cara cursiva: oblicua sintetica, 14 grados a la derecha.
 // El trazo de la H arriba queda unas 3.6 columnas a la derecha de abajo.
 {
  const Shot s=shoot(plain_scene,th,on_text(deco(0,0,NONE),AETHER_FONT_FACE_STYLE_ITALIC));
  CHECK(s.ok&&s.px!=plain.px);
  const auto first_ink=[&](int y){for(int x=0;x<s.w;++x)if(s.at(x,y)[1]<128)return x;return -1;};
  const int top=first_ink(h_top+1),bottom=first_ink(h_bottom-1);
  std::cerr<<"oblicua: arriba "<<top<<", abajo "<<bottom<<"\n";
  CHECK(top>=0&&bottom>=0&&top-bottom>=2&&top-bottom<=5);
  const Shot oblique=shoot(plain_scene,th,on_text(deco(0,0,NONE),AETHER_FONT_FACE_STYLE_OBLIQUE));
  CHECK(oblique.ok&&oblique.px==s.px);
 }
 // Negrita pedida (700) con solo la cara normal registrada: negrita sintetica.
 // Mismo ancho de linea (los avances no cambian), mas tinta, y la H gana una
 // columna de trazo. Con la cara negrita real registrada, se usa esa.
 {
  aether_text_host_t thin=nullptr;OK(aether_text_host_create(&thin));
  OK(aether_text_host_add_font(thin,"DejaVu Sans",400,regular.data(),regular.size()));
  OK(aether_text_host_add_alias(thin,"sans-serif","DejaVu Sans"));
  Scene thin_scene;CHECK(build(thin_scene,thin,"<body><p>HoxyHoxy</p></body>",css,240,60));
  const auto weight=[](std::int32_t w){return [w](std::vector<aether_paint_command_t>& cs){for(auto& c:cs)if(c.tag==AETHER_PAINT_DRAW_TEXT)c.data.draw_text.font_weight=w;};};
  const Shot normal=shoot(thin_scene,&thin->host,weight(400)),fake=shoot(thin_scene,&thin->host,weight(700)),mid=shoot(thin_scene,&thin->host,weight(500));
  CHECK(normal.ok&&fake.ok&&mid.ok&&mid.px==normal.px&&fake.px!=normal.px);
  const auto ink=[](const Shot& s){double t=0;for(int y=0;y<s.h;++y)for(int x=0;x<s.w;++x)t+=255-s.at(x,y)[1];return t;};
  const auto extent=[](const Shot& s){int l=s.w,r2=-1;for(int y=0;y<s.h;++y)for(int x=0;x<s.w;++x)if(s.inked(x,y)){l=std::min(l,x);r2=std::max(r2,x);}return std::pair<int,int>{l,r2};};
  const double gain=ink(fake)/ink(normal);
  std::cerr<<"negrita sintetica: tinta x"<<gain<<"\n";
  CHECK(gain>1.15&&gain<1.6);
  const auto en=extent(normal),ef=extent(fake);
  CHECK(ef.first>=en.first-1&&ef.second<=en.second+1);
  // Ancho del trazo izquierdo de la H por encima del travesano, en pixeles de
  // tinta: crece unos 2r (r = 0.37 px por lado a 20 px).
  double stem_n=0,stem_f=0;const int stem_row=h_top+(h_bottom-h_top)/4;
  for(int x=en.first-2;x<en.first+5;++x){stem_n+=(255-normal.at(x,stem_row)[1])/255.0;stem_f+=(255-fake.at(x,stem_row)[1])/255.0;}
  std::cerr<<"trazo de la H: "<<stem_n<<" -> "<<stem_f<<"\n";
  CHECK(stem_f-stem_n>0.5&&stem_f-stem_n<1.1);
  release(thin_scene);
  OK(aether_text_host_destroy(thin));
  const Shot real=shoot(plain_scene,th,[](std::vector<aether_paint_command_t>& cs){for(auto& c:cs)if(c.tag==AETHER_PAINT_DRAW_TEXT)c.data.draw_text.font_weight=700;});
  CHECK(real.ok&&real.px!=plain.px&&ink(real)>ink(plain));
 }
 // Sombra de texto: las mismas lineas en el color de la sombra, desplazadas.
 {
  Scene shadow_scene;
  CHECK(build(shadow_scene,host,"<body><p>HoxyHoxy</p></body>",
   "body{font-family:sans-serif;font-size:20px;padding:10px;background:#ffffff;color:#000000}p{white-space:nowrap;text-shadow:3px 4px 0 #0000ff}",240,60));
  int shadows=0;for(const auto& c:shadow_scene.list->commands)shadows+=c.tag==AETHER_PAINT_DRAW_TEXT_SHADOW;
  CHECK(shadows==1);
  const auto both=[](std::vector<aether_paint_command_t>& cs){
   for(auto& c:cs){
    if(c.tag==AETHER_PAINT_DRAW_TEXT)c.data.draw_text.decoration=deco(AETHER_TEXT_DECORATION_UNDERLINE,0,NONE,1);
    if(c.tag==AETHER_PAINT_DRAW_TEXT_SHADOW)c.data.draw_text_shadow.decoration=deco(AETHER_TEXT_DECORATION_UNDERLINE,0,NONE,1);
   }
  };
  const Shot s=shoot(shadow_scene,th,both);
  CHECK(s.ok&&s.report.issue_count==0);
  const auto blue_rows=rows(s,[&](int x,int y){return s.blue(x,y);});
  CHECK(!blue_rows.empty());
  CHECK(count_row(s,baseline+4,[&](int x,int y){return s.blue(x,y);})>=(ink_right-ink_left)/2);
  int bl=s.w;for(int x=0;x<s.w;++x)if(s.blue(x,baseline+4)){bl=x;break;}
  int kl=s.w;for(int x=0;x<s.w;++x)if(s.is(x,baseline,0,0,0)){kl=x;break;}
  CHECK(bl==kl+3);
  release(shadow_scene);
 }
 // Demasiados trozos: un punteado de 1 px sobre una linea de unos 18000 px.
 {
  Scene long_scene;
  const std::string text="<body><p>"+std::string(1500,'x')+"</p></body>";
  CHECK(build(long_scene,host,text.c_str(),css,240,60));
  const Shot s=shoot(long_scene,th,on_text(deco(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_DOTTED,RED,1)));
  CHECK(!s.ok&&s.preparation&&s.preparation->code==r::preparation::ErrorCode::LIMIT_EXCEEDED&&s.report.first_issue_reason==g::Reason::limit);
  const Shot d=shoot(long_scene,th,on_text(deco(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_DOTTED,RED,1)),g::diagnostic_flag);
  CHECK(d.ok&&d.report.degraded==1&&d.report.first_issue_reason==g::Reason::limit);
  CHECK(rows(d,[&](int x,int y){return d.red(x,y);}).empty());
  // El mismo texto con subrayado continuo cabe: un solo relleno.
  const Shot solid=shoot(long_scene,th,on_text(deco(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_SOLID,RED,1)));
  CHECK(solid.ok&&!rows(solid,[&](int x,int y){return solid.red(x,y);}).empty());
  release(long_scene);
 }
 // ABI 0.53 (T7.1-T7.3): modelado y direccion base desde la ABI. Validan sus
 // argumentos, cambian el estado del host y la generacion, y el orden visual de
 // una linea mixta sigue a la direccion base solo con el modelado activo.
 {
  CHECK(aether_text_host_set_shaping(nullptr,AETHER_TRUE)==AETHER_ERROR_NULL_ARG);
  CHECK(aether_text_host_set_base_direction(nullptr,AETHER_TEXT_DIRECTION_RTL)==AETHER_ERROR_NULL_ARG);
  CHECK(aether_text_host_set_base_direction(host,3)==AETHER_ERROR_INVALID_ARGUMENT);
  CHECK(aether_text_host_set_base_direction(host,-1)==AETHER_ERROR_INVALID_ARGUMENT);
  CHECK(!host->host.shaping()&&host->host.base_direction()==g::TextHost::BaseDirection::ltr);
  const auto gen0=host->host.generation();
  OK(aether_text_host_set_base_direction(host,AETHER_TEXT_DIRECTION_LTR)); // sin cambio: misma generacion
  CHECK(host->host.generation()==gen0);
  OK(aether_text_host_set_base_direction(host,AETHER_TEXT_DIRECTION_AUTO));
  CHECK(host->host.base_direction()==g::TextHost::BaseDirection::first_strong&&host->host.generation()!=gen0);
  OK(aether_text_host_set_base_direction(host,AETHER_TEXT_DIRECTION_RTL));
  CHECK(host->host.base_direction()==g::TextHost::BaseDirection::rtl);
  const auto gen1=host->host.generation();
  OK(aether_text_host_set_shaping(host,AETHER_TRUE));
  CHECK(host->host.shaping()&&host->host.generation()!=gen1);
  OK(aether_text_host_set_shaping(host,AETHER_FALSE));
  OK(aether_text_host_set_base_direction(host,AETHER_TEXT_DIRECTION_LTR));

  // El motor emite un DRAW_TEXT por palabra y coloca las palabras el mismo, en
  // orden logico: la direccion base del host solo ordena lo que cabe en un
  // comando, asi que la prueba usa palabras mixtas sin espacios.
  const char* hebrew_first="<body><p>\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D" "abc</p></body>"; // literal partido: \x9D seguido de "abc" se leeria como un solo escape
  const char* latin_first="<body><p>abc\xD7\xA9\xD7\x9C\xD7\x95\xD7\x9D</p></body>";
  Scene he;CHECK(build(he,host,hebrew_first,css,240,60));
  Scene la;CHECK(build(la,host,latin_first,css,240,60));
  Scene only;CHECK(build(only,host,"<body><p>abcxyz</p></body>",css,240,60));
  const auto one_text=[](const Scene& s){int n=0;for(const auto& c:s.list->commands)n+=c.tag==AETHER_PAINT_DRAW_TEXT;return n==1;};
  CHECK(one_text(he)&&one_text(la)&&one_text(only));
  // Sin OK() dentro: devolveria int y la lambda devuelve Shot (MSVC C3487).
  // Si el host rechaza la llamada, la toma sale con ok = false y el CHECK falla.
  const auto with=[&](Scene& s,bool shaping,std::int32_t dir)->Shot{
   if(aether_text_host_set_shaping(host,shaping?AETHER_TRUE:AETHER_FALSE)!=AETHER_OK||
      aether_text_host_set_base_direction(host,dir)!=AETHER_OK){std::cerr<<"FAIL "<<__LINE__<<": set_shaping o set_base_direction\n";return Shot{};}
   return shoot(s,th,[](auto&){});
  };
  const auto extent=[](const Shot& s){int l=s.w,r2=-1;for(int y=0;y<s.h;++y)for(int x=0;x<s.w;++x)if(s.inked(x,y)){l=std::min(l,x);r2=std::max(r2,x);}return std::pair<int,int>{l,r2};};
  // Sin modelado la direccion base no cambia nada.
  const Shot off_l=with(he,false,AETHER_TEXT_DIRECTION_LTR),off_r=with(he,false,AETHER_TEXT_DIRECTION_RTL);
  CHECK(off_l.ok&&off_r.ok&&off_l.px==off_r.px);
  // Con modelado: base LTR y RTL dan los mismos glifos en otro orden (misma
  // extension de tinta, pixeles distintos); AUTO sigue al primer fuerte.
  const Shot on_l=with(he,true,AETHER_TEXT_DIRECTION_LTR),on_r=with(he,true,AETHER_TEXT_DIRECTION_RTL),on_a=with(he,true,AETHER_TEXT_DIRECTION_AUTO);
  CHECK(on_l.ok&&on_r.ok&&on_a.ok&&on_l.px!=on_r.px&&on_a.px==on_r.px);
  const auto el=extent(on_l),er=extent(on_r);
  CHECK(std::abs(el.first-er.first)<=1&&std::abs((el.second-el.first)-(er.second-er.first))<=2);
  // El hebreo ya va de derecha a izquierda con el modelado: no pinta igual que sin el.
  CHECK(on_l.px!=off_l.px);
  const Shot la_l=with(la,true,AETHER_TEXT_DIRECTION_LTR),la_r=with(la,true,AETHER_TEXT_DIRECTION_RTL),la_a=with(la,true,AETHER_TEXT_DIRECTION_AUTO);
  CHECK(la_l.ok&&la_r.ok&&la_a.ok&&la_a.px==la_l.px&&la_r.px!=la_l.px);
  // Solo latino: un unico tramo de nivel 2 en base RTL, mismo orden que en LTR.
  const Shot only_l=with(only,true,AETHER_TEXT_DIRECTION_LTR),only_r=with(only,true,AETHER_TEXT_DIRECTION_RTL);
  CHECK(only_l.ok&&only_r.ok&&only_l.px==only_r.px);
  OK(aether_text_host_set_shaping(host,AETHER_FALSE));
  OK(aether_text_host_set_base_direction(host,AETHER_TEXT_DIRECTION_LTR));
  release(he);release(la);release(only);
 }
 release(plain_scene);
 OK(aether_text_host_destroy(host));
 std::cout<<"text-decoration: OK\n";
 return 0;
}
