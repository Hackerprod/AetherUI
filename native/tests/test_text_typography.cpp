// T3.2 y T3.4 en el host de texto de la ruta general: altura x de OS/2,
// kerning (GPOS con prioridad sobre `kern`), opcion desactivada sin cambio de
// avances, ancho pintado igual al medido por palabras y lectura robusta de
// tablas de kerning rotas.
#include "../src/rendering/general/text_host.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using aether::rendering::general::TextHost;
namespace tt=aether::rendering::text::truetype;
static int failures=0,checks=0;
#define CHECK(c) do{++checks;if(!(c)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#c);}}while(0)
#define NEAR(a,b) CHECK(std::abs(double(a)-double(b))<1e-9)

static std::vector<std::uint8_t> slurp(const std::string& path) {
 std::ifstream in(path,std::ios::binary);
 return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
static double sum_advances(const TextHost::Line& l){double w=0;for(const auto& g:l.glyphs)w+=g.advance;return w;}
static aether_computed_style_t style(const char* family,float size,int weight){
 aether_computed_style_t s{};
 std::strncpy(s.font_family,family,sizeof(s.font_family)-1);
 s.font_size=size;s.font_weight=weight;
 return s;
}
static bool table(const std::vector<std::uint8_t>& f,const char* name,std::size_t& off,std::size_t& len){
 const auto u16=[&](std::size_t a){return std::size_t(f[a])<<8|f[a+1];};
 const auto u32=[&](std::size_t a){return u16(a)<<16|u16(a+2);};
 for(std::size_t i=0;i<u16(4);++i) if(std::memcmp(&f[12+i*16],name,4)==0){off=u32(12+i*16+8);len=u32(12+i*16+12);return true;}
 return false;
}

int main(int argc,char** argv) {
 if(argc<2){std::fprintf(stderr,"uso: %s <carpeta de fuentes de prueba>\n",argv[0]);return 2;}
 const std::string dir=argv[1];
 const auto dejavu=slurp(dir+"/DejaVuSans.ttf"),dejavu_bold=slurp(dir+"/DejaVuSans-Bold.ttf");
 const auto typo400=slurp(dir+"/aethertypo-400.ttf"),typo700=slurp(dir+"/aethertypo-700.ttf"),fallback=slurp(dir+"/aetherfallback-400.ttf");
 CHECK(!dejavu.empty()&&!typo400.empty()&&!typo700.empty()&&!fallback.empty()&&!dejavu_bold.empty());

 TextHost host;
 CHECK(host.add_font("DejaVu Sans",400,dejavu)==TextHost::AddStatus::ok);
 CHECK(host.add_font("DejaVu Sans",700,dejavu_bold)==TextHost::AddStatus::ok);
 CHECK(host.add_font("AetherTypo",400,typo400)==TextHost::AddStatus::ok);
 CHECK(host.add_font("AetherTypo",700,typo700)==TextHost::AddStatus::ok);
 CHECK(host.add_font("AetherFallback",400,fallback)==TextHost::AddStatus::ok);
 auto* dv=host.select("DejaVu Sans",400);auto* ty=host.select("AetherTypo",400);auto* ty7=host.select("AetherTypo",700);
 CHECK(dv&&ty&&ty7&&ty7!=ty);
 if(!dv||!ty||!ty7)return 1;

 // T3.2: las tablas completas se leen al anadir la cara.
 CHECK(dv->has_tables&&ty->has_tables);
 CHECK(dv->tables.underline_position==-40&&dv->tables.underline_thickness==90);
 CHECK(ty->tables.has_x_height&&ty->tables.x_height==500);
 // Altura x: OS/2 cuando la trae (AetherTypo, 500 de 1000), la caja de 'x' si
 // no (DejaVu v1: yMax 1120 de 2048), como antes.
 {
  aether_font_metrics_t m{};auto s=style("AetherTypo",20.f,400);
  CHECK(host.font_metrics(&s,&m));NEAR(m.x_height,10.0f);
  s=style("DejaVu Sans",20.48f,400);
  CHECK(host.font_metrics(&s,&m));NEAR(m.x_height,float(1120*20.48/2048.0));
 }

 // Kerning desactivado por defecto: avances de hmtx, nada mas.
 CHECK(!host.kerning());
 {
  const auto l=host.shape("AVATAR To",*dv,20.48);
  NEAR(l.width,(1401*4+1251+1423+651+1251+1253)*0.01);
  const auto t=host.shape("AVTo",*ty,10.0);
  NEAR(t.width,(600+600+550+500)*0.01);
 }

 // Activarlo cambia la generacion y retira las lineas colocadas.
 {
  TextHost::PlacedLine placed;host.keep_line("clave",placed);
  CHECK(host.placed_lines()==1);
  const auto before=host.generation();
  host.set_kerning(true);
  CHECK(host.kerning()&&host.generation()!=before&&host.placed_lines()==0);
  const auto same=host.generation();host.set_kerning(true);CHECK(host.generation()==same);
 }

 // AetherTypo 400: GPOS manda (AV -90, no el -80 de `kern`); T con o y x por clase, -130.
 NEAR(host.shape("AV",*ty,10.0).width,(600+600-90)*0.01);
 NEAR(host.shape("To",*ty,10.0).width,(550+500-130)*0.01);
 NEAR(host.shape("Tx",*ty,10.0).width,(550+500-130)*0.01);
 NEAR(host.shape("TA",*ty,10.0).width,(550+600)*0.01);
 // AetherTypo 700: solo tabla `kern`, AV -100.
 NEAR(host.shape("AV",*ty7,10.0).width,(700+700-100)*0.01);
 // DejaVu: pares conocidos de su GPOS (iguales a su tabla `kern`).
 NEAR(host.shape("AV",*dv,20.48).width,(1401+1401-131)*0.01);
 NEAR(host.shape("To",*dv,20.48).width,(1251+1253-348)*0.01);
 {
  const auto l=host.shape("AVATAR",*dv,20.48);
  // El ajuste va en el avance del primer glifo del par.
  NEAR(l.glyphs[0].advance,(1401-131)*0.01);
  NEAR(l.width,sum_advances(l));
 }
 // El espacio corta el kerning: " A V " mide lo mismo que sin kerning.
 NEAR(host.shape("A V",*dv,20.48).width,(1401+651+1401)*0.01);
 // Sin pares entre caras distintas: A y Alfa (de la reserva) no se ajustan.
 {
  const auto l=host.shape("A\xCE\x91",*ty,10.0);
  CHECK(l.glyphs.size()==2&&l.glyphs[1].face!=ty);
  host.set_kerning(false);const auto plain=host.shape("A\xCE\x91",*ty,10.0);host.set_kerning(true);
  NEAR(l.width,plain.width);
 }

 // Ancho medido igual al pintado: el motor mide por palabras (max_width 0) y
 // suma los espacios; la linea pintada usa los avances de shape().
 {
  const char* texts[]={"AVATAR To Ty Yo LT WAVE Pavo Fjord","Vamos, Lw. \"A\" P. T, V. Wa yv kv","  doble  espacio\tTAB LTA",
                       "\xCE\x91\xCE\xA5\xCE\xA4\xCE\x9F \xD0\xA2\xD0\x90\xD0\xAF AV1/2 77 74"};
  bool all_equal=true,measure_equal=true;
  for(const char* text:texts) for(double size:{9.5,13.0,20.48,37.25}) {
   const auto line=host.shape(text,*dv,size);
   double tokens=0;std::string word;
   const auto flush=[&]{if(!word.empty()){tokens+=host.shape(word,*dv,size).width;word.clear();}};
   for(const char* p=text;*p;++p){
    if(*p==' '||*p=='\t'){flush();tokens+=host.shape(" ",*dv,size).width;}
    else word.push_back(*p);
   }
   flush();
   if(std::abs(line.width-tokens)>1e-9||std::abs(line.width-sum_advances(line))>1e-9)all_equal=false;
   auto s=style("DejaVu Sans",float(size),400);
   const auto m=host.measure(text,&s,-1.f,0.f);
   if(std::abs(double(m.width)-double(float(line.width)))>0)measure_equal=false;
  }
  CHECK(all_equal);CHECK(measure_equal);
 }

 // Desactivarlo devuelve los avances sin tocar.
 host.set_kerning(false);
 NEAR(host.shape("AV",*ty,10.0).width,(600+600)*0.01);

 // Escrituras.
 CHECK(tt::Kerning::script_of('A')==tt::Kerning::tag('l','a','t','n'));
 CHECK(tt::Kerning::script_of(0x0391)==tt::Kerning::tag('g','r','e','k'));
 CHECK(tt::Kerning::script_of(0x0416)==tt::Kerning::tag('c','y','r','l'));
 CHECK(tt::Kerning::script_of('1')==0&&tt::Kerning::script_of(' ')==0&&tt::Kerning::script_of(0x00D7)==0);

 // Tablas rotas. GPOS danado: se descarta GPOS y queda `kern` (AV -80).
 {
  std::size_t off{},len{};
  CHECK(table(typo400,"GPOS",off,len));
  auto bad=typo400;
  bad[off]=9; // version mayor desconocida
  const auto k=tt::Kerning::read(bad);
  CHECK(k&&k->malformed()&&k->gpos_lookups()==0&&k->kern_pairs()==2);
  CHECK(k&&k->pair(2,3)==-80);
  auto good=tt::Kerning::read(typo400);
  CHECK(good&&!good->malformed()&&good->gpos_lookups()==1&&good->pair(2,3)==-90);
  CHECK(good&&good->pair(4,5)==-130&&good->pair(4,6)==-130&&good->pair(4,2)==0);
  CHECK(good&&good->pair(2,3,tt::Kerning::tag('c','y','r','l'))==-90); // sin 'cyrl': cae en DFLT
 }
 // Mutaciones deterministas de GPOS, GDEF y kern: nunca falla y aplica sin salirse.
 {
  bool ok=true;
  std::uint32_t seed=12345;
  const auto next=[&]{seed=seed*1664525u+1013904223u;return seed>>8;};
  for(const char* name:{"GPOS","kern"}) for(const auto* font:{&typo400,&dejavu}) {
   std::size_t off{},len{};
   if(!table(*font,name,off,len)||!len)continue;
   for(int round=0;round<400;++round){
    auto bad=*font;
    const int edits=1+int(next()%4);
    for(int e=0;e<edits;++e)bad[off+next()%std::min<std::size_t>(len,4096)]=std::uint8_t(next());
    const auto k=tt::Kerning::read(bad);
    if(!k){ok=false;continue;}
    std::vector<std::uint16_t> glyphs;for(int g=0;g<64;++g)glyphs.push_back(std::uint16_t(next()%3000));
    std::vector<std::int32_t> adv(glyphs.size());
    k->apply(glyphs,0,adv);k->apply(glyphs,tt::Kerning::tag('l','a','t','n'),adv);
   }
  }
  // Fuente cortada en cualquier punto: sin lecturas fuera.
  for(std::size_t cut=0;cut<typo400.size();cut+=3){
   const auto k=tt::Kerning::read(std::span<const std::uint8_t>(typo400.data(),cut));
   if(!k){ok=false;continue;}
   const std::uint16_t g[3]{2,3,4};std::int32_t a[3]{};
   k->apply(g,0,a);
  }
  CHECK(ok);
 }

 std::printf("text-typography: %d/%d comprobaciones\n",checks-failures,checks);
 if(failures){std::fprintf(stderr,"text-typography: %d fallos\n",failures);return 1;}
 std::printf("text-typography: OK\n");
 return 0;
}
