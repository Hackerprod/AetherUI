// T3.2: metricas completas de fuente (native/src/rendering/text/font_tables.h).
// Compara cada campo con el valor de la tabla, leido con fontTools 4.69.1 y
// escrito aqui a mano, en DejaVu Sans y Sans Bold y en las cinco fuentes
// sinteticas de tests/fixtures/fonts/make_typography_fonts.py. Despues rompe la
// fuente de proposito (tablas truncadas, repetidas o de version desconocida) y
// exige el error esperado, nunca un valor estimado.
//
// Uso: aether_font_tables_test <carpeta tests/fixtures/fonts>
//      aether_font_tables_test --dump <fuente.ttf>...   (JSON por linea, para
//      native/scripts/font_metrics_crosscheck.py)
#include "../src/rendering/text/font_tables.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace tt=aether::rendering::text::truetype;
static int failures=0;
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#c);++failures;}}while(0)
#define EQ(a,b) do{const auto va=(a);const auto vb=(b);if(!(va==vb)){std::fprintf(stderr,"%s:%d: %s = %lld, esperado %lld\n",__FILE__,__LINE__,#a,(long long)va,(long long)vb);++failures;}}while(0)

static std::vector<std::uint8_t> load(const std::string& path){
 std::ifstream in(path,std::ios::binary);
 if(!in){std::fprintf(stderr,"no se puede abrir %s\n",path.c_str());std::exit(2);}
 return {std::istreambuf_iterator<char>(in),{}};
}
static tt::FontMetrics metrics(const std::vector<std::uint8_t>& b){
 auto r=tt::read_font_metrics(b);
 if(!std::holds_alternative<tt::FontMetrics>(r)){std::fprintf(stderr,"lectura fallida (%d)\n",int(std::get<tt::BindingError>(r)));++failures;return {};}
 return std::get<tt::FontMetrics>(r);
}
static std::uint32_t u32(const std::vector<std::uint8_t>& b,std::size_t at){return (std::uint32_t(b[at])<<24)|(std::uint32_t(b[at+1])<<16)|(std::uint32_t(b[at+2])<<8)|b[at+3];}
static void put32(std::vector<std::uint8_t>& b,std::size_t at,std::uint32_t v){b[at]=std::uint8_t(v>>24);b[at+1]=std::uint8_t(v>>16);b[at+2]=std::uint8_t(v>>8);b[at+3]=std::uint8_t(v);}
static void put16(std::vector<std::uint8_t>& b,std::size_t at,std::uint16_t v){b[at]=std::uint8_t(v>>8);b[at+1]=std::uint8_t(v);}
// Posicion en el directorio del registro de la tabla `name`; 0 si no esta.
static std::size_t record(const std::vector<std::uint8_t>& b,const char* name){
 const std::size_t count=(std::size_t(b[4])<<8)|b[5];
 for(std::size_t i=0;i<count;++i){const auto at=12+16*i;if(std::memcmp(&b[at],name,4)==0)return at;}
 return 0;
}
static tt::BindingError error_of(const std::vector<std::uint8_t>& b){
 auto r=tt::read_font_metrics(b);
 if(auto* e=std::get_if<tt::BindingError>(&r))return *e;
 return tt::BindingError::invalid_input; // "no fallo": ningun caso espera este valor
}

static void dump(const char* path){
 const auto b=load(path);auto r=tt::read_font_metrics(b);
 if(auto* e=std::get_if<tt::BindingError>(&r)){std::printf("{\"path\":\"%s\",\"error\":%d}\n",path,int(*e));return;}
 const auto& m=std::get<tt::FontMetrics>(r);
 std::printf("{\"path\":\"%s\",\"units_per_em\":%u,\"mac_style\":%u,\"hhea\":[%d,%d,%d],\"caret\":[%d,%d],"
  "\"has_os2\":%d,\"os2_version\":%u,\"weight\":%u,\"width\":%u,\"fs_selection\":%u,\"typo\":[%d,%d,%d],\"win\":[%u,%u],"
  "\"sub\":[%d,%d,%d,%d],\"sup\":[%d,%d,%d,%d],\"strike\":[%d,%d],\"x_height\":%d,\"cap_height\":%d,"
  "\"has_post\":%d,\"underline\":[%d,%d],\"italic_angle\":%d,\"fixed_pitch\":%d,\"vertical\":[%d,%d,%d,%d]}\n",
  path,m.units_per_em,m.mac_style,m.hhea_ascender,m.hhea_descender,m.hhea_line_gap,m.caret_slope_rise,m.caret_slope_run,
  int(m.has_os2),m.os2_version,m.weight_class,m.width_class,m.fs_selection,m.typo_ascender,m.typo_descender,m.typo_line_gap,
  m.win_ascent,m.win_descent,m.subscript_x_size,m.subscript_y_size,m.subscript_x_offset,m.subscript_y_offset,
  m.superscript_x_size,m.superscript_y_size,m.superscript_x_offset,m.superscript_y_offset,m.strikeout_size,m.strikeout_position,
  m.has_x_height?m.x_height:-1,m.has_cap_height?m.cap_height:-1,int(m.has_post),m.underline_position,m.underline_thickness,
  m.italic_angle_16_16,int(m.fixed_pitch),m.vertical.ascent,m.vertical.descent,m.vertical.line_gap,int(m.vertical.policy));
}

int main(int argc,char** argv){
 if(argc>=2&&std::strcmp(argv[1],"--dump")==0){for(int i=2;i<argc;++i)dump(argv[i]);return 0;}
 if(argc!=2){std::fprintf(stderr,"uso: %s <carpeta de fuentes>\n",argv[0]);return 2;}
 const std::string dir=std::string(argv[1])+"/";

 // DejaVu Sans y Sans Bold 2.37: valores de fontTools.
 for(const char* name:{"DejaVuSans.ttf","DejaVuSans-Bold.ttf"}) {
  const bool bold=std::strstr(name,"Bold");
  const auto m=metrics(load(dir+name));
  EQ(m.units_per_em,2048);EQ(m.mac_style,bold?1:0);
  EQ(m.hhea_ascender,1901);EQ(m.hhea_descender,-483);EQ(m.hhea_line_gap,0);
  CHECK(m.has_os2);EQ(m.os2_version,1);EQ(m.weight_class,bold?700:400);EQ(m.fs_selection,bold?0x20:0x40);
  EQ(m.typo_ascender,1556);EQ(m.typo_descender,-492);EQ(m.typo_line_gap,410);
  EQ(m.win_ascent,1901u);EQ(m.win_descent,483u);
  EQ(m.strikeout_size,102);EQ(m.strikeout_position,530);
  CHECK(!m.has_x_height);CHECK(!m.has_cap_height); // OS/2 version 1
  CHECK(m.has_post);EQ(m.underline_position,-40);EQ(m.underline_thickness,90);EQ(m.italic_angle_16_16,0);
  CHECK(!m.fixed_pitch);CHECK(!m.italic());EQ(m.bold(),bold);
  // Metrica de linea: hhea (version 1 no interpreta USE_TYPO_METRICS).
  CHECK(m.vertical.policy==tt::VerticalMetricPolicy::hhea);
  EQ(m.vertical.ascent,1901);EQ(m.vertical.descent,483);EQ(m.vertical.line_gap,0);
  // Decoraciones a 20,48 px (escala 0,01): grosor y posicion de la tabla.
  const auto d=tt::decoration_metrics(m,20.48);
  CHECK(d.underline.from_font&&d.line_through.from_font);
  CHECK(std::abs(d.underline.thickness-0.9)<1e-9);CHECK(std::abs(d.underline.offset-0.4)<1e-9);
  CHECK(std::abs(d.line_through.thickness-1.02)<1e-9);CHECK(std::abs(d.line_through.offset+5.3)<1e-9);
  CHECK(std::abs(d.overline.offset+19.01)<1e-9);
 }

 // Sinteticas: valores escritos por make_typography_fonts.py.
 {
  const auto m=metrics(load(dir+"aethertypo-400.ttf"));
  EQ(m.units_per_em,1000);EQ(m.hhea_ascender,800);EQ(m.hhea_descender,-200);EQ(m.hhea_line_gap,0);
  EQ(m.os2_version,4);EQ(m.weight_class,400);EQ(m.fs_selection,0xC0);
  EQ(m.typo_ascender,750);EQ(m.typo_descender,-250);EQ(m.typo_line_gap,100);EQ(m.win_ascent,900u);EQ(m.win_descent,300u);
  CHECK(m.has_x_height&&m.has_cap_height);EQ(m.x_height,500);EQ(m.cap_height,700);
  EQ(m.strikeout_size,50);EQ(m.strikeout_position,300);
  EQ(m.subscript_x_size,650);EQ(m.subscript_y_size,600);EQ(m.subscript_y_offset,75);
  EQ(m.superscript_x_size,650);EQ(m.superscript_y_size,600);EQ(m.superscript_y_offset,350);
  EQ(m.underline_position,-100);EQ(m.underline_thickness,60);
  // USE_TYPO_METRICS en version 4: se elige typo.
  CHECK(m.vertical.policy==tt::VerticalMetricPolicy::os2_typo);
  EQ(m.vertical.ascent,750);EQ(m.vertical.descent,250);EQ(m.vertical.line_gap,100);
  const auto d=tt::decoration_metrics(m,10.0);
  CHECK(std::abs(d.underline.offset-1.0)<1e-12&&std::abs(d.underline.thickness-0.6)<1e-12);
  CHECK(std::abs(d.line_through.offset+3.0)<1e-12&&std::abs(d.line_through.thickness-0.5)<1e-12);
  CHECK(std::abs(d.overline.offset+7.5)<1e-12);
 }
 {
  const auto m=metrics(load(dir+"aethertypo-700.ttf"));
  EQ(m.weight_class,700);EQ(m.fs_selection,0xA0);EQ(m.mac_style,1);CHECK(m.bold());CHECK(!m.italic());
 }
 {
  const auto m=metrics(load(dir+"aethertypo-400i.ttf"));
  EQ(m.fs_selection,0x81);EQ(m.mac_style,2);CHECK(m.italic());CHECK(!m.oblique());
  EQ(m.italic_angle_16_16,-12*65536);CHECK(m.italic_angle()==-12.0);
 }
 {
  // OS/2 version 1 sin USE_TYPO_METRICS y sin post: hhea y reserva declarada.
  const auto m=metrics(load(dir+"aethertypo-legacy.ttf"));
  EQ(m.os2_version,1);CHECK(!m.has_post);CHECK(!m.has_x_height);
  CHECK(m.vertical.policy==tt::VerticalMetricPolicy::hhea);EQ(m.vertical.ascent,800);EQ(m.vertical.descent,200);
  const auto d=tt::decoration_metrics(m,14.0);
  CHECK(!d.underline.from_font);CHECK(d.line_through.from_font);
  CHECK(std::abs(d.underline.thickness-1.0)<1e-12); // 1000/14 unidades a 14 px por em
  CHECK(std::abs(d.underline.offset-1.4)<1e-12);
 }
 {
  const auto m=metrics(load(dir+"aetherfallback-400.ttf"));
  EQ(m.units_per_em,1000);CHECK(m.has_post);EQ(m.underline_thickness,60);
 }

 // Fuentes rotas: el error esperado, nunca un valor estimado.
 const auto base=load(dir+"aethertypo-400.ttf");
 {
  auto b=base;const auto at=record(b,"OS/2");CHECK(at);
  put32(b,at+12,90); // version 4 necesita 96 bytes
  EQ(int(error_of(b)),int(tt::BindingError::malformed));
 }
 {
  auto b=base;const auto at=record(b,"OS/2");put16(b,u32(b,at+8),6); // version desconocida
  EQ(int(error_of(b)),int(tt::BindingError::unsupported));
 }
 {
  auto b=base;const auto at=record(b,"post");put32(b,at+12,31);
  EQ(int(error_of(b)),int(tt::BindingError::malformed));
 }
 {
  auto b=base;const auto at=record(b,"post");put32(b,u32(b,at+8),0x00070000);
  EQ(int(error_of(b)),int(tt::BindingError::malformed));
 }
 {
  auto b=base;const auto at=record(b,"post");std::memcpy(&b[at],"OS/2",4); // etiqueta repetida
  EQ(int(error_of(b)),int(tt::BindingError::malformed));
 }
 {
  auto b=base;const auto at=record(b,"head");put32(b,at+8,u32(b,at+8)+std::uint32_t(b.size())); // fuera del archivo
  EQ(int(error_of(b)),int(tt::BindingError::malformed));
 }
 {
  auto b=base;const auto at=record(b,"head");put32(b,u32(b,at+8)+12,0); // magia de head
  EQ(int(error_of(b)),int(tt::BindingError::malformed));
 }
 {
  auto b=base;std::memcpy(&b[record(b,"hhea")],"hhex",4); // sin hhea
  EQ(int(error_of(b)),int(tt::BindingError::malformed));
 }
 {
  // Cada prefijo del archivo: error o lectura igual a la completa, nunca otra cosa.
  const auto full=metrics(base);
  for(std::size_t n=0;n<base.size();n+=7) {
   std::vector<std::uint8_t> b(base.begin(),base.begin()+std::ptrdiff_t(n));
   auto r=tt::read_font_metrics(b);
   if(auto* m=std::get_if<tt::FontMetrics>(&r))CHECK(m->x_height==full.x_height&&m->underline_position==full.underline_position);
  }
 }
 if(failures){std::fprintf(stderr,"%d fallos\n",failures);return 1;}
 std::puts("font-tables: OK");
 return 0;
}
