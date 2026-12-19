#ifdef NDEBUG
#error assertions required
#endif
// Render propio, T5.3 segundo paso (ABI 0.52): grupos de opacidad en la lista
// publica. aether_display_list_builder_set_opacity_groups hace que un elemento
// con opacidad abra AETHER_PAINT_BEGIN/END_OPACITY_GROUP en lugar de multiplicar
// su opacidad en cada orden; la ruta general los pinta como capas y, con la
// identidad de cuadro, el nucleo guarda su contenido entre cuadros.
//  1. API: argumentos, bit de capacidad, version.
//  2. Sin la opcion, la lista es la de siempre (sin grupos, opacidad multiplicada).
//  3. Con la opcion: grupos equilibrados, ids crecientes, padres, ordenes sin la
//     opacidad del elemento; anidamiento mas alla de 8 se pliega.
//  4. Semantica de grupo: dos hijos opacos que se solapan dentro de un grupo dan
//     en el solape el color del de arriba (con capas), no la mezcla de los dos.
//  5. Animacion de opacidad sobre la misma superficie: mismos bytes que una
//     superficie nueva y que el oraculo, la verificacion del dano no ve
//     diferencias y el nucleo usa la capa guardada.
// argv[1] = DejaVuSans.ttf, argv[2] = DejaVuSans-Bold.ttf (fixtures del repo).
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
#include "../src/rendering/display_list_types.h"
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
namespace k=aether::rendering::software::render_kernel;
#define CHECK(x) do{ if(!(x)){std::cerr<<"FAIL "<<__LINE__<<": "#x"\n";std::exit(1);} }while(0)
#define OK(x) CHECK((x)==AETHER_OK)

static std::vector<unsigned char> slurp(const char* path){std::ifstream f(path,std::ios::binary);CHECK(f);return {std::istreambuf_iterator<char>(f),{}};}
static aether_text_host_t host_for(const char* regular,const char* bold) {
 aether_text_host_t h=nullptr;OK(aether_text_host_create(&h));
 auto r=slurp(regular);OK(aether_text_host_add_font(h,"DejaVu Sans",400,r.data(),r.size()));
 auto b=slurp(bold);OK(aether_text_host_add_font(h,"DejaVu Sans",700,b.data(),b.size()));
 OK(aether_text_host_add_alias(h,"sans-serif","DejaVu Sans"));return h;
}
struct Scene {
 aether_doc_t doc{};aether_style_runtime_t runtime{};aether_style_map_t styles{};aether_layout_engine_t engine{};aether_layout_result_t layout{};
 aether_display_list_builder_t builder{};aether_display_list_t list{};
 ~Scene(){aether_display_list_destroy(list);aether_display_list_builder_destroy(builder);aether_layout_result_destroy(layout);aether_layout_destroy(engine);
  aether_style_map_destroy(styles);aether_style_runtime_destroy(runtime);aether_doc_destroy(doc);}
};
static void build(Scene& s,aether_text_host_t host,const std::string& html,const std::string& css,int w,int h,bool groups) {
 OK(aether_doc_create(&s.doc));OK(aether_doc_parse_html(s.doc,html.c_str()));
 aether_style_runtime_options_t options{};aether_style_environment_t env{float(w),float(h),1,16,0,0,0};int64_t sheet=0;aether_style_update_t* updates=nullptr;
 OK(aether_style_runtime_create(&options,&env,nullptr,nullptr,&s.runtime));
 OK(aether_style_runtime_add_stylesheet(s.runtime,"*{margin:0;padding:0;border:0;}html,body,div,p{display:block;}",0,"reset",&sheet,nullptr));
 OK(aether_style_runtime_add_stylesheet(s.runtime,css.c_str(),2,"consumer",&sheet,nullptr));
 const int32_t count=aether_style_runtime_resolve_subtree(s.runtime,aether_doc_get_document_element(s.doc),&updates);CHECK(count>=0);aether_style_updates_free(updates,count);
 OK(aether_style_runtime_create_resolved_style_map(s.runtime,s.doc,&s.styles));
 OK(aether_layout_create(aether_text_host_measure,host,&s.engine));
 aether_layout_set_contextual_text_measurer(s.engine,aether_text_host_measure_contextual,host);
 OK(aether_layout_layout(s.engine,s.doc,s.styles,float(w),float(h),nullptr,nullptr,&s.layout));
 OK(aether_display_list_builder_create(aether_text_host_measure,host,&s.builder));
 aether_display_list_builder_set_contextual_text_measurer(s.builder,aether_text_host_measure_contextual,host);
 if(groups)OK(aether_display_list_builder_set_opacity_groups(s.builder,AETHER_TRUE));
 OK(aether_display_list_build(s.builder,s.layout,nullptr,&s.list));
}
static std::vector<aether_paint_command_t> commands(const Scene& s){return s.list->commands;}
static std::vector<unsigned char> frame(aether_surface_t surface) {
 aether_surface_frame_info i{};i.struct_size=sizeof(i);OK(aether_surface_copy_frame(surface,&i,nullptr,0));
 std::vector<unsigned char> px(i.byte_count);OK(aether_surface_copy_frame(surface,&i,px.data(),px.size()));return px;
}
static aether_surface_render_report_t report(){aether_surface_render_report_t r;std::memset(&r,0,sizeof(r));r.size=sizeof(r);return r;}
static std::vector<unsigned char> paint(aether_surface_t surface,const Scene& s,aether_text_host_t host,std::uint32_t flags=0) {
 auto r=report();const auto status=aether_surface_render_with_text(surface,s.list,host,flags,&r);
 if(status!=AETHER_OK){std::cerr<<"render: estado "<<status<<"\n";std::exit(1);}
 return frame(surface);
}
static std::vector<unsigned char> paint_fresh(const Scene& s,aether_text_host_t host,int w,int h,std::uint32_t flags=0) {
 aether_surface_t surface=nullptr;OK(aether_surface_create(w,h,&surface));auto px=paint(surface,s,host,flags);OK(aether_surface_destroy(surface));return px;
}
static const unsigned char* at(const std::vector<unsigned char>& px,int w,int x,int y){return px.data()+(std::size_t(y)*std::size_t(w)+std::size_t(x))*4;}

int main(int argc,char** argv) {
 CHECK(argc>=3);
 int checks=0;
 auto* host=host_for(argv[1],argv[2]);
 // --- 1. API -----------------------------------------------------------------
 CHECK(aether_display_list_builder_set_opacity_groups(nullptr,AETHER_TRUE)==AETHER_ERROR_NULL_ARG);
 {
  aether_display_list_builder_t b=nullptr;OK(aether_display_list_builder_create(nullptr,nullptr,&b));
  CHECK(aether_display_list_builder_set_opacity_groups(b,2)==AETHER_ERROR_INVALID_ARGUMENT);
  OK(aether_display_list_builder_set_opacity_groups(b,AETHER_FALSE));
  aether_display_list_builder_destroy(b);
 }
 CHECK((aether_abi_capabilities()&AETHER_CAPABILITY_OPACITY_GROUPS)!=0);
 CHECK(AETHER_ABI_VERSION_GET_MINOR(aether_abi_version())==AETHER_ABI_VERSION_MINOR&&AETHER_ABI_VERSION_MINOR>=52u);
 checks+=5;
 // --- 2 y 3. Listas ------------------------------------------------------------
 const int W=200,H=140;
 const std::string html="<body><div class='g'><div class='a'></div><div class='b'></div></div><div class='n'><div class='m'><div class='k'></div></div></div></body>";
 const std::string css="body{background:#ffffff}.g{opacity:0.5;width:120px;height:60px}.a{width:80px;height:40px;background:#ff0000}"
                       ".b{width:80px;height:40px;margin-top:-20px;margin-left:30px;background:#0000ff}"
                       ".n{opacity:0.8;width:60px;height:40px}.m{opacity:0.5;width:60px;height:40px}.k{width:60px;height:40px;background:#00aa00}";
 Scene plain,grouped;build(plain,host,html,css,W,H,false);build(grouped,host,html,css,W,H,true);
 {
  int begins=0,ends=0;float red_alpha=-1;
  for(const auto& c:commands(plain)) {
   begins+=c.tag==AETHER_PAINT_BEGIN_OPACITY_GROUP;ends+=c.tag==AETHER_PAINT_END_OPACITY_GROUP;
   if(c.tag==AETHER_PAINT_FILL_ROUNDED_RECT&&c.data.fill_rounded_rect.color.r==1&&c.data.fill_rounded_rect.color.g==0)red_alpha=c.data.fill_rounded_rect.color.a;
  }
  CHECK(begins==0&&ends==0);CHECK(red_alpha==0.5f);checks+=2;
 }
 {
  std::vector<std::uint64_t> open;std::uint64_t last=0;int begins=0;float red_alpha=-1;std::vector<float> opacities;std::vector<std::uint64_t> parents;
  for(const auto& c:commands(grouped)) {
   if(c.tag==AETHER_PAINT_BEGIN_OPACITY_GROUP) {
    const auto& d=c.data.opacity_group;CHECK(d.group_id>last);last=d.group_id;
    CHECK(d.parent_id==(open.empty()?0:open.back()));open.push_back(d.group_id);++begins;opacities.push_back(d.opacity);parents.push_back(d.parent_id);
   } else if(c.tag==AETHER_PAINT_END_OPACITY_GROUP) {
    CHECK(!open.empty()&&open.back()==c.data.opacity_group.group_id);open.pop_back();
   }
   if(c.tag==AETHER_PAINT_FILL_ROUNDED_RECT&&c.data.fill_rounded_rect.color.r==1&&c.data.fill_rounded_rect.color.g==0)red_alpha=c.data.fill_rounded_rect.color.a;
  }
  CHECK(open.empty());CHECK(begins==3);CHECK(red_alpha==1.f);
  CHECK(opacities[0]==0.5f&&opacities[1]==0.8f&&opacities[2]==0.5f);CHECK(parents[0]==0&&parents[1]==0&&parents[2]!=0);
  checks+=5;
 }
 {
  // Mas de 8 grupos anidados: los 8 de fuera son grupos y el resto se pliega.
  std::string deep="<body>",deep_css="body{background:#fff}div{opacity:0.9;width:50px;height:30px}.leaf{background:#123456}";
  for(int i=0;i<11;++i)deep+="<div>";
  deep+="<div class='leaf'></div>";
  for(int i=0;i<11;++i)deep+="</div>";
  deep+="</body>";
  Scene d;build(d,host,deep,deep_css,W,H,true);
  int begins=0,depth=0,max_depth=0;float leaf_alpha=-1;
  for(const auto& c:commands(d)) {
   if(c.tag==AETHER_PAINT_BEGIN_OPACITY_GROUP){++begins;max_depth=std::max(max_depth,++depth);}
   if(c.tag==AETHER_PAINT_END_OPACITY_GROUP)--depth;
   if(c.tag==AETHER_PAINT_FILL_ROUNDED_RECT)leaf_alpha=c.data.fill_rounded_rect.color.a;
  }
  CHECK(begins==8&&max_depth==8&&depth==0);
  // Plegadas: los divs 9, 10 y 11 y la hoja (0,9^4), redondeo de float aparte.
  CHECK(leaf_alpha>0.6560f&&leaf_alpha<0.6562f);
  const auto a=paint_fresh(d,host,W,H),b=paint_fresh(d,host,W,H,AETHER_SURFACE_RENDER_REFERENCE);CHECK(a==b);
  checks+=3;
 }
 // --- 4. Semantica de grupo ----------------------------------------------------
 {
  const auto g=paint_fresh(grouped,host,W,H),p=paint_fresh(plain,host,W,H);
  CHECK(g==paint_fresh(grouped,host,W,H,AETHER_SURFACE_RENDER_REFERENCE));
  // a: x 0..80, y 0..40; b: x 30..110, y 20..60. Solape en (50,30); solo b en (90,50).
  const auto* overlap=at(g,W,50,30);const auto* only_b=at(g,W,90,50);
  CHECK(std::memcmp(overlap,only_b,4)==0); // con capa, el solape es solo b
  const auto* overlap_plain=at(p,W,50,30);const auto* only_b_plain=at(p,W,90,50);
  CHECK(std::memcmp(overlap_plain,only_b_plain,4)!=0); // sin capa, se ve el rojo debajo
  CHECK(std::memcmp(at(g,W,10,10),at(p,W,10,10),4)==0); // solo a: igual con y sin grupo
  checks+=4;
 }
 // --- 5. Animacion de opacidad: capas guardadas -----------------------------
 {
  k::damage_verify=true;
  const auto hits=k::kept_layer_hits,mismatches=k::damage_verify_mismatches;
  std::string panel="<body><div class='top'></div><div class='panel'>";
  for(int i=0;i<12;++i)panel+="<div class='row r"+std::to_string(i%3)+"'></div>";
  panel+="</div></body>";
  aether_surface_t surface=nullptr;OK(aether_surface_create(W,H,&surface));
  for(int step=0;step<6;++step) {
   char op[64];std::snprintf(op,sizeof op,"%.2f",0.3+0.1*step);
   const std::string pc=std::string("body{background:#202830}.top{height:12px;background:#4455")+(step==3?"ff":"aa")+"}"
    ".panel{opacity:"+op+";margin:8px;width:160px;height:110px;background:#f0f0f0}.row{height:6px;margin:2px;border:1px solid #333}"
    ".r0{background:#c03030}.r1{background:#30c030;width:90px}.r2{background:#3030c0;border-radius:3px}";
   Scene s;build(s,host,panel,pc,W,H,true);
   const auto used=paint(surface,s,host);
   CHECK(used==paint_fresh(s,host,W,H));CHECK(used==paint_fresh(s,host,W,H,AETHER_SURFACE_RENDER_REFERENCE));
   checks+=2;
  }
  OK(aether_surface_destroy(surface));
  CHECK(k::damage_verify_mismatches==mismatches);
  CHECK(k::kept_layer_hits>=hits+4); // pasos 1, 2, 4 y 5 (el 3 cambia la cabecera, tambien la usa)
  std::cout<<"capas guardadas usadas: "<<(k::kept_layer_hits-hits)<<"\n";
  checks+=2;
 }
 aether_text_host_destroy(host);
 std::cout<<"PASS grupos de opacidad publicos ("<<checks<<" comprobaciones)\n";
}
