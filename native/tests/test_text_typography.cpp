// T3.2, T3.3, T3.4 y T3.7 en el host de texto de la ruta general: altura x de OS/2,
// kerning (GPOS con prioridad sobre `kern`), opcion desactivada sin cambio de
// avances, ancho pintado igual al medido por palabras y lectura robusta de
// tablas de kerning rotas; selectores de variacion, planos suplementarios y
// orden de la cadena de reserva.
#include "../src/rendering/general/text_host.h"
#include <algorithm>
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

 // T3.7: selectores de variacion, planos suplementarios y cadena de reserva.
 {
  const auto legacy=slurp(dir+"/aethertypo-legacy.ttf");
  TextHost h;
  CHECK(h.add_font("AetherFallback",400,fallback)==TextHost::AddStatus::ok);
  CHECK(h.add_font("DejaVu Sans",400,dejavu)==TextHost::AddStatus::ok);
  CHECK(h.add_font("AetherTypo",400,typo400)==TextHost::AddStatus::ok);
  CHECK(h.add_font("AetherTypoLegacy",400,legacy)==TextHost::AddStatus::ok);
  auto* fb=h.select("AetherFallback",400);auto* at=h.select("AetherTypo",400);auto* dj=h.select("DejaVu Sans",400);
  CHECK(fb&&at&&dj&&fb!=at);
  if(fb&&at&&dj) {
   CHECK(at->variations&&at->variations->selectors()==2&&!fb->variations&&!dj->variations);
   // Corazon U+2764 en la cara que lo tiene; FE0F pide la forma emoji.
   const char heart[]="\xE2\x9D\xA4",heart_emoji[]="\xE2\x9D\xA4\xEF\xB8\x8F",heart_text[]="\xE2\x9D\xA4\xEF\xB8\x8E";
   {
    auto l=h.shape(heart_emoji,*at,10.0);
    CHECK(l.glyphs.size()==1&&l.missing==0&&l.glyphs[0].glyph==8);NEAR(l.width,9.0);
    l=h.shape(heart_text,*at,10.0);
    CHECK(l.glyphs.size()==1&&l.missing==0&&l.glyphs[0].glyph==7);NEAR(l.width,8.0);
    l=h.shape(heart,*fb,10.0);
    CHECK(l.glyphs.size()==1&&l.glyphs[0].face==fb);NEAR(l.width,7.0);
    // La cara del corazon no tiene la secuencia: la toma la primera de la reserva que si.
    l=h.shape(heart_emoji,*fb,10.0,"AetherFallback");
    CHECK(l.glyphs.size()==1&&l.missing==0&&l.glyphs[0].face==at&&l.glyphs[0].glyph==8);NEAR(l.width,9.0);
    // Selector sin secuencia en ninguna cara: se ignora, no sale como ausente.
    l=h.shape("x\xEF\xB8\x8F",*at,10.0);
    CHECK(l.glyphs.size()==1&&l.missing==0);NEAR(l.width,5.0);
    l=h.shape("\xEF\xB8\x8F",*at,10.0);
    CHECK(l.glyphs.empty()&&l.missing==0);
    // Selector de un plano suplementario (U+E0100) tambien se reconoce.
    l=h.shape("x\xF3\xA0\x84\x80",*at,10.0);
    CHECK(l.glyphs.size()==1&&l.missing==0);
   }
   // Plano suplementario: U+1F600 de la primaria (AetherTypo, 1000) o de la reserva.
   {
    auto l=h.shape("\xF0\x9F\x98\x80",*at,10.0);
    CHECK(l.glyphs.size()==1&&l.glyphs[0].face==at&&l.missing==0);NEAR(l.width,10.0);
    l=h.shape("\xF0\x9F\x98\x80",*fb,10.0);
    CHECK(l.glyphs.size()==1&&l.glyphs[0].face==fb&&l.missing==0);
   }
   // Orden de la reserva para 'x', que AetherFallback no tiene.
   const double dejavu_x=1212*10.0/2048;
   NEAR(h.shape("x",*fb,10.0).width,dejavu_x);                           // orden de registro
   NEAR(h.shape("x",*fb,10.0,"AetherFallback, AetherTypo").width,5.0);   // lista CSS
   NEAR(h.shape("x",*fb,10.0,"AetherFallback, \"AetherTypo\", serif").width,5.0);
   const auto before=h.generation();
   h.set_fallback_families({"AetherTypo"," AetherTypoLegacy "});
   CHECK(h.generation()!=before&&h.fallback_families().size()==2&&h.fallback_families()[0]=="aethertypo");
   NEAR(h.shape("x",*fb,10.0).width,5.0);                                // cadena del anfitrion
   NEAR(h.shape("x",*fb,10.0,"AetherFallback, DejaVu Sans").width,dejavu_x); // la lista CSS va antes
   auto st=style("AetherFallback, DejaVu Sans",10.f,400);
   NEAR(h.measure("x",&st,-1.f,0.f).width,float(dejavu_x));
   // Tres fuentes en una linea: Alfa de la primaria, x de la cadena, emoji de la primaria.
   const auto l=h.shape("\xCE\x91x\xF0\x9F\x98\x80\xE2\x9D\xA4\xEF\xB8\x8F",*fb,10.0,"AetherFallback");
   CHECK(l.glyphs.size()==4&&l.missing==0);
   if(l.glyphs.size()==4)CHECK(l.glyphs[0].face==fb&&l.glyphs[1].face==at&&l.glyphs[2].face==fb&&l.glyphs[3].face==at);
   // Caracter que nadie tiene: glifo de ausente de la primaria, contado.
   const auto none=h.shape("\xE1\x9A\xA0",*fb,10.0);
   CHECK(none.glyphs.size()==1&&none.missing==1&&none.glyphs[0].glyph==0&&none.glyphs[0].face==fb);
  }
  // Subtabla 14 rota: la fuente sigue valiendo, sin variaciones.
  {
   auto bad=typo400;std::size_t off{},len{};
   CHECK(table(bad,"cmap",off,len));
   // Busca el registro (0,5) y rompe el formato de su subtabla.
   const auto u16=[&](std::size_t a){return std::size_t(bad[a])<<8|bad[a+1];};
   bool broken=false;
   for(std::size_t r=0;r<u16(off+2);++r) if(u16(off+4+r*8)==0&&u16(off+6+r*8)==5) {
    const std::size_t sub=off+((u16(off+8+r*8)<<16)|u16(off+10+r*8));
    bad[sub+1]=13;broken=true;
   }
   CHECK(broken);
   bool malformed=false;
   CHECK(!tt::VariationMap::read(bad,&malformed)&&malformed);
   TextHost h;CHECK(h.add_font("AetherTypo",400,bad)==TextHost::AddStatus::ok);
   auto* f=h.select("AetherTypo",400);
   CHECK(f&&!f->variations);
   if(f){const auto l=h.shape("\xE2\x9D\xA4\xEF\xB8\x8F",*f,10.0);CHECK(l.glyphs.size()==1&&l.glyphs[0].glyph==7&&l.missing==0);}
   for(std::size_t cut=0;cut<typo400.size();cut+=2)(void)tt::VariationMap::read(std::span<const std::uint8_t>(typo400.data(),cut));
  }
 }

 // T3.3: compuestos con escala (U+00C5: 0.5, desplazado 100) y matriz (U+00C6:
 // x' = x + 0.25*y). Contorno igual al de 'A' transformado a mano.
 {
  TextHost h;CHECK(h.add_font("AetherTypo",400,typo400)==TextHost::AddStatus::ok);
  auto* f=h.select("AetherTypo",400);
  if(f) {
   const auto base=f->face->outline(2),scaled=f->face->outline(10),matrix=f->face->outline(11);
   using O=std::shared_ptr<const tt::Outline>;
   CHECK(std::holds_alternative<O>(base)&&std::holds_alternative<O>(scaled)&&std::holds_alternative<O>(matrix));
   if(std::holds_alternative<O>(base)&&std::holds_alternative<O>(scaled)&&std::holds_alternative<O>(matrix)) {
    const auto& a=*std::get<O>(base);const auto& sc=*std::get<O>(scaled);const auto& mx=*std::get<O>(matrix);
    CHECK(a.segments.size()==sc.segments.size()&&a.segments.size()==mx.segments.size()&&a.contours.size()==sc.contours.size());
    bool same=true;
    const auto eq=[](tt::Point p,double x,double y){return std::abs(p.x-x)<1e-9&&std::abs(p.y-y)<1e-9;};
    for(std::size_t i=0;i<a.segments.size()&&i<sc.segments.size()&&i<mx.segments.size();++i){
     const auto& s0=a.segments[i];
     same&=sc.segments[i].kind==s0.kind&&eq(sc.segments[i].from,s0.from.x*0.5+100,s0.from.y*0.5)&&eq(sc.segments[i].to,s0.to.x*0.5+100,s0.to.y*0.5);
     same&=mx.segments[i].kind==s0.kind&&eq(mx.segments[i].from,s0.from.x+0.25*s0.from.y,s0.from.y)&&eq(mx.segments[i].to,s0.to.x+0.25*s0.to.y,s0.to.y);
    }
    CHECK(same);
    CHECK(sc.bounds.x_min==125&&sc.bounds.y_min==0&&sc.bounds.x_max==375&&sc.bounds.y_max==350&&sc.metrics.advance==400);
    CHECK(mx.bounds.x_min==50&&mx.bounds.x_max==725&&mx.bounds.y_max==700&&mx.metrics.advance==700);
   }
   // Se pintan: hay mascara con tinta.
   auto inst=h.instance(*f,24*64);
   for(std::uint16_t g:{std::uint16_t(10),std::uint16_t(11)}){
    const auto m=inst?h.mask(*f,inst,g,0):nullptr;
    bool ink=false;if(m)for(auto v:m->bytes)ink|=v!=0;
    CHECK(m&&ink);
   }
   const auto l=h.shape("\xC3\x85\xC3\x86",*f,10.0);
   CHECK(l.glyphs.size()==2&&l.missing==0);NEAR(l.width,11.0);
  }
 }


 // T3.3 (resto): DejaVu entera. Las cajas de cabecera que el compilador
 // redondeo una unidad hacia fuera y USE_MY_METRICS con desplazamiento ya no se
 // rechazan; pp1 sigue a la cabecera, como FreeType.
 {
  using O=std::shared_ptr<const tt::Outline>;
  for(const auto* bytes:{&dejavu,&dejavu_bold}){
   const auto fr=tt::ValidatedFace::create(std::make_shared<const aether::rendering::text::FontSource>(*bytes));
   CHECK(std::holds_alternative<std::shared_ptr<const tt::ValidatedFace>>(fr));
   if(!std::holds_alternative<std::shared_ptr<const tt::ValidatedFace>>(fr))continue;
   const auto& face=*std::get<std::shared_ptr<const tt::ValidatedFace>>(fr);
   std::size_t ok=0;
   for(std::uint32_t g=0;g<face.glyph_count();++g)ok+=std::holds_alternative<O>(face.outline(g));
   CHECK(ok==face.glyph_count());
  }
  const auto fr=tt::ValidatedFace::create(std::make_shared<const aether::rendering::text::FontSource>(dejavu));
  if(std::holds_alternative<std::shared_ptr<const tt::ValidatedFace>>(fr)){
   const auto& face=*std::get<std::shared_ptr<const tt::ValidatedFace>>(fr);
   // Glifo 1574: cabecera xMin 107, puntos desde 108, lsb 107. La caja que se
   // entrega abarca ambas y pp1 = 107-107 = 0.
   const auto g=face.outline(1574);CHECK(std::holds_alternative<O>(g));
   if(std::holds_alternative<O>(g)){const auto& o=*std::get<O>(g);CHECK(o.bounds.x_min==107&&o.metrics.pp1==0&&o.metrics.lsb==107);
    double xmin=1e9;for(const auto& sg:o.segments)xmin=std::min({xmin,sg.from.x,sg.to.x,sg.kind==tt::SegmentKind::quadratic?sg.control.x:sg.to.x});NEAR(xmin,108.0);}
   // Glifo 806: compuesto con USE_MY_METRICS en un componente desplazado 15
   // unidades; avance de hmtx (693) y el hijo coincide.
   const auto c=face.outline(806);CHECK(std::holds_alternative<O>(c));
   if(std::holds_alternative<O>(c))CHECK(std::get<O>(c)->metrics.advance==693&&!std::get<O>(c)->segments.empty());
  }
  // Una cabecera que difiere en dos unidades sigue siendo dano: se rechaza ese
  // glifo y solo ese. Se toca la xMin del glifo 1574 en una copia.
  std::size_t head=0,hl=0,loca=0,ll=0,glyf=0,gl=0;
  CHECK(table(dejavu,"head",head,hl)&&table(dejavu,"loca",loca,ll)&&table(dejavu,"glyf",glyf,gl));
  const auto u16=[](const std::vector<std::uint8_t>& f,std::size_t a){return std::size_t(f[a])<<8|f[a+1];};
  const bool long_loca=u16(dejavu,head+50)!=0;
  const auto at=[&](std::size_t g){return long_loca?(u16(dejavu,loca+4*g)<<16|u16(dejavu,loca+4*g+2)):2*u16(dejavu,loca+2*g);};
  for(const int delta:{1,-1,2,-2}){
   auto bent=dejavu;const std::size_t x=glyf+at(1574)+2;
   const int v=std::int16_t(u16(bent,x))+delta;bent[x]=std::uint8_t((v>>8)&255);bent[x+1]=std::uint8_t(v&255);
   const auto br=tt::ValidatedFace::create(std::make_shared<const aether::rendering::text::FontSource>(bent));
   CHECK(std::holds_alternative<std::shared_ptr<const tt::ValidatedFace>>(br));
   if(!std::holds_alternative<std::shared_ptr<const tt::ValidatedFace>>(br))continue;
   const auto& bf=*std::get<std::shared_ptr<const tt::ValidatedFace>>(br);
   const auto r=bf.outline(1574);
   // Cabecera 108 (+1) o 106 (-1): a una unidad de los puntos (108). 109 y 105 no.
   const int hdr=107+delta;const bool near=std::abs(hdr-108)<=1;
   CHECK(std::holds_alternative<O>(r)==near);
   if(!near)CHECK(std::get<tt::Error>(r)==tt::Error::unsupported);
   if(std::holds_alternative<O>(r))CHECK(std::get<O>(r)->metrics.pp1==hdr-107&&std::get<O>(r)->bounds.x_min==std::min(hdr,108));
   CHECK(std::holds_alternative<O>(bf.outline(1573)));
  }
 }

 // T3.6: estilo de la cara, emparejamiento de CSS Fonts 4 y cursiva sintetica.
 {
  const auto typo400i=slurp(dir+"/aethertypo-400i.ttf");
  CHECK(!typo400i.empty());
  TextHost h;
  CHECK(h.add_font("AetherTypo",400,typo400)==TextHost::AddStatus::ok);
  CHECK(h.add_font("AetherTypo",400,typo400i)==TextHost::AddStatus::ok); // estilo leido de OS/2
  CHECK(h.add_font("AetherTypo",700,typo700)==TextHost::AddStatus::ok);
  CHECK(h.add_font("AetherTypo",400,typo400,3)==TextHost::AddStatus::invalid);
  auto* up=h.select("AetherTypo",400,0);auto* it=h.select("AetherTypo",400,1);auto* ob=h.select("AetherTypo",400,2);
  CHECK(up&&it&&up->style==0&&it->style==1&&!it->synthetic_oblique);
  CHECK(ob==it); // oblique pide oblique, luego italic, luego normal
  // Negrita cursiva: la familia no tiene cursiva 700, pero el estilo va antes
  // que el peso, asi que gana la cursiva 400 y se engrosa (negrita sintetica
  // de la cursiva real, sin inclinar nada).
  auto* bi=h.select("AetherTypo",700,1);
  CHECK(bi&&bi!=it&&bi->synthetic_bold&&!bi->synthetic_oblique&&bi->style==1&&bi->weight==400);
  CHECK(h.select("AetherTypo",700,1)==bi&&h.select("AetherTypo",500,1)==it);
  // Normal sigue eligiendo la cara recta aunque la cursiva se registrara despues.
  CHECK(h.select("AetherTypo",700,0)&&h.select("AetherTypo",700,0)->weight==700&&h.select("AetherTypo",700,0)->style==0);
  // El anfitrion puede fijar el estilo (descriptor font-style de @font-face).
  TextHost forced;
  CHECK(forced.add_font("Forced",400,typo400i,0)==TextHost::AddStatus::ok);
  CHECK(forced.select("Forced",400,0)&&forced.select("Forced",400,0)->style==0);
  // Sin cursiva en la familia: oblicua sintetica de la cara normal elegida,
  // siempre el mismo objeto, con las mismas metricas y avances.
  TextHost syn;
  CHECK(syn.add_font("AetherTypo",400,typo400)==TextHost::AddStatus::ok);
  auto* base=syn.select("AetherTypo",400,0);
  auto* fake=syn.select("AetherTypo",400,1);
  CHECK(base&&fake&&fake!=base&&fake->synthetic_oblique&&fake->style==2&&fake->weight==400);
  CHECK(syn.select("AetherTypo",400,2)==fake&&syn.select("AetherTypo",400,1)==fake);
  if(base&&fake) {
   const auto a=syn.shape("AVTo",*base,20.0),b=syn.shape("AVTo",*fake,20.0);
   NEAR(a.width,b.width);
   const auto ib=syn.instance(*base,20*64),ifk=syn.instance(*fake,20*64);
   CHECK(ib&&ifk&&ib->raster_flags==tt::q1_unhinted&&ifk->raster_flags==(tt::q1_unhinted|tt::q1_synthetic_oblique));
   // El glifo 'T' (barra arriba, fuste centrado) se inclina a la derecha: la
   // tinta de la fila de arriba se desplaza unos h*tan(14) px; la de abajo apenas.
   const auto mt=syn.mask(*base,ib,4,0),ms=syn.mask(*fake,ifk,4,0);
   CHECK(mt&&ms&&ms->flags==ifk->raster_flags);
   if(mt&&ms) {
    const auto centre=[](const auto& m,std::uint32_t row){double s=0,w=0;for(std::uint32_t x=0;x<m->width;++x){const double v=m->bytes[row*m->stride+x];s+=v*(x+0.5+m->bearing_left);w+=v;}return w>0?s/w:0.0;};
    CHECK(mt->height==ms->height&&mt->bearing_top==ms->bearing_top);
    const double top_shift=centre(ms,0)-centre(mt,0),bottom_shift=centre(ms,ms->height-1)-centre(mt,mt->height-1);
    const double expected=double(ms->height)*tt::synthetic_oblique_skew;
    CHECK(top_shift>bottom_shift+expected*0.6&&top_shift<bottom_shift+expected*1.4);
   }
   // Un texto con cursiva pedida y un caracter que la familia no tiene: la
   // reserva tambien se sintetiza.
   CHECK(syn.add_font("AetherFallback",400,fallback)==TextHost::AddStatus::ok);
   const auto l=syn.shape("A\xCE\x91",*fake,20.0,"AetherTypo, AetherFallback",1);
   CHECK(l.glyphs.size()==2&&l.missing==0&&l.glyphs[1].face&&l.glyphs[1].face->synthetic_oblique&&l.glyphs[1].face->family=="aetherfallback");
   // Las caras sinteticas entran en el desalojo de caches como las demas.
   syn.set_cache_limits(1,1);
   for(int size=8;size<40;++size){auto i2=syn.instance(*fake,size*64);if(i2)syn.mask(*fake,i2,2,0);syn.trim_caches();}
   CHECK(syn.cached_instances()<=2&&syn.evictions()>0);
  }
  // Negrita sintetica: solo hay cara 400. Con 600 o mas se engrosa; con 500 no.
  {
   TextHost nb;
   CHECK(nb.add_font("AetherTypo",400,typo400)==TextHost::AddStatus::ok);
   auto* plain=nb.select("AetherTypo",400,0);auto* fat=nb.select("AetherTypo",700,0);
   CHECK(plain&&fat&&fat!=plain&&fat->synthetic_bold&&!fat->synthetic_oblique&&fat->style==0&&fat->weight==400);
   CHECK(nb.select("AetherTypo",500,0)==plain&&nb.select("AetherTypo",600,0)==fat&&nb.select("AetherTypo",900,0)==fat);
   auto* both=nb.select("AetherTypo",700,1);
   CHECK(both&&both!=fat&&both->synthetic_bold&&both->synthetic_oblique&&both->style==2&&nb.select("AetherTypo",800,2)==both);
   NEAR(TextHost::synthetic_bold_radius(9.0),9.0/48);NEAR(TextHost::synthetic_bold_radius(36.0),36.0/64);
   NEAR(TextHost::synthetic_bold_radius(4.0),4.0/48);NEAR(TextHost::synthetic_bold_radius(72.0),72.0/64);
   if(plain&&fat&&both) {
    // Mismos avances: el motor mide igual con y sin negrita sintetica.
    NEAR(nb.shape("AVTo",*plain,20.0).width,nb.shape("AVTo",*fat,20.0).width);
    const auto ip=nb.instance(*plain,40*64),ifat=nb.instance(*fat,40*64),iboth=nb.instance(*both,40*64);
    CHECK(ip&&ifat&&iboth&&ifat->raster_flags==(tt::q1_unhinted|tt::q1_synthetic_bold)&&
          iboth->raster_flags==(tt::q1_unhinted|tt::q1_synthetic_oblique|tt::q1_synthetic_bold));
    // 'T' a 40 px: radio 40/64 px por lado. La mascara engrosada contiene a
    // la normal, ningun pixel baja y la tinta sube como un trazo de 2r.
    const auto mp=nb.mask(*plain,ip,4,0),mf=nb.mask(*fat,ifat,4,0),mb=nb.mask(*both,iboth,4,0);
    CHECK(mp&&mf&&mb&&mf->flags==ifat->raster_flags&&mb->flags==iboth->raster_flags&&mf->phase_x==0);
    if(mp&&mf) {
     const double r=TextHost::synthetic_bold_radius(40.0);
     NEAR(r,0.625);
     const int ox=mp->bearing_left-mf->bearing_left,oy=mf->bearing_top-mp->bearing_top;
     CHECK(ox>=0&&oy>=0&&ox<=1&&oy<=1&&mf->width>=mp->width+std::uint32_t(ox)&&mf->height>=mp->height+std::uint32_t(oy));
     CHECK(mf->width<=mp->width+2&&mf->height<=mp->height+2);
     double ink_p=0,ink_f=0;bool never_less=true;
     for(std::uint32_t y=0;y<mp->height;++y)for(std::uint32_t x=0;x<mp->width;++x){
      const auto a=mp->bytes[y*mp->stride+x],b=mf->bytes[(y+oy)*mf->stride+x+ox];ink_p+=a;if(b<a)never_less=false;}
     for(const auto v:mf->bytes)ink_f+=v;
     CHECK(never_less);
     // Contorno de la T en pixeles: tinta/255 de ancho por alto de los trazos.
     // Engrosar r por lado suma unos 2r por cada pixel de contorno.
     double edge=0;
     const auto px=[&](int x,int y)->int{return x<0||y<0||x>=int(mp->width)||y>=int(mp->height)?0:mp->bytes[std::size_t(y)*mp->stride+std::size_t(x)];};
     for(int y=-1;y<int(mp->height);++y)for(int x=-1;x<int(mp->width);++x)
      edge+=std::abs(px(x,y)-px(x+1,y))/255.0+std::abs(px(x,y)-px(x,y+1))/255.0;
     const double gained=(ink_f-ink_p)/255.0;
     CHECK(gained>edge*r*0.8&&gained<edge*r*1.25);
     // La mascara se guarda: pedirla otra vez da el mismo objeto.
     CHECK(nb.mask(*fat,ifat,4,0)==mf);
    }
    // Reserva con negrita pedida: la cara de reserva tambien se engrosa.
    CHECK(nb.add_font("AetherFallback",400,fallback)==TextHost::AddStatus::ok);
    const auto l=nb.shape("A\xCE\x91",*fat,20.0,"AetherTypo, AetherFallback",0);
    CHECK(l.glyphs.size()==2&&l.missing==0&&l.glyphs[1].face&&l.glyphs[1].face->synthetic_bold&&l.glyphs[1].face->family=="aetherfallback");
   }
  }
  // Pesos de CSS Fonts 4, 5.2: las mismas bytes con cinco pesos declarados.
  TextHost w;
  for(int weight:{300,400,600,700,900})CHECK(w.add_font("Pesos",weight,dejavu)==TextHost::AddStatus::ok);
  const auto pick=[&](int wanted){auto* f=w.select("Pesos",wanted,0);return f?f->weight:-1;};
  CHECK(pick(400)==400);CHECK(pick(450)==400);CHECK(pick(500)==400);CHECK(pick(550)==600);
  CHECK(pick(350)==300);CHECK(pick(200)==300);CHECK(pick(800)==900);CHECK(pick(650)==700);CHECK(pick(1000)==900);
  TextHost w2;
  for(int weight:{300,500,800})CHECK(w2.add_font("P",weight,dejavu)==TextHost::AddStatus::ok);
  const auto pick2=[&](int wanted){auto* f=w2.select("P",wanted,0);return f?f->weight:-1;};
  CHECK(pick2(400)==500);CHECK(pick2(450)==500);CHECK(pick2(600)==800);CHECK(pick2(350)==300);CHECK(pick2(100)==300);
 }

 // T7.1: modelado OpenType en el host (apagado por defecto). Valores de la
 // referencia para DejaVu Sans (2048 unidades) a 20.48 px: 1 unidad = 0.01 px.
 {
  TextHost sh;
  CHECK(sh.add_font("DejaVu Sans",400,dejavu)==TextHost::AddStatus::ok);
  CHECK(sh.add_font("AetherTypo",400,typo400)==TextHost::AddStatus::ok);
  CHECK(sh.add_font("AetherFallback",400,fallback)==TextHost::AddStatus::ok);
  auto* d=sh.select("DejaVu Sans",400);auto* t=sh.select("AetherTypo",400);
  CHECK(d&&t);
  if(d&&t) {
   CHECK(!sh.shaping());
   CHECK(sh.shape("office",*d,20.48).glyphs.size()==6); // sin modelado, un glifo por caracter
   TextHost::PlacedLine placed;sh.keep_line("clave",placed);
   const auto before=sh.generation();
   sh.set_shaping(true);
   CHECK(sh.shaping()&&sh.generation()!=before&&sh.placed_lines()==0);
   const auto same=sh.generation();sh.set_shaping(true);CHECK(sh.generation()==same);
   // Ligadura ffi (GSUB liga): o, ffi, c, e; el grupo de la ligadura es el de la primera f.
   {
    const auto l=sh.shape("office",*d,20.48);
    CHECK(l.glyphs.size()==4);
    if(l.glyphs.size()==4){
     CHECK(l.glyphs[1].glyph==5044&&l.glyphs[1].cluster==1&&l.glyphs[2].cluster==4);
     NEAR(l.glyphs[1].advance,19.80);
    }
    NEAR(l.width,(1253+1980+1126+1260)*0.01);NEAR(l.width,sum_advances(l));
   }
   // Normalizacion: e + acento agudo se compone en e con acento (un glifo).
   {
    const auto l=sh.shape("e\xCC\x81",*d,20.48);
    CHECK(l.glyphs.size()==1&&l.glyphs[0].glyph==171&&l.glyphs[0].cluster==0);
   }
   // Marca por GPOS (mark): q + acento, sin forma compuesta; el acento queda
   // sin avance y desplazado como en la referencia.
   {
    const auto l=sh.shape("q\xCC\x81",*d,20.48);
    CHECK(l.glyphs.size()==2);
    if(l.glyphs.size()==2){
     CHECK(l.glyphs[0].glyph==84&&l.glyphs[1].glyph==690&&l.glyphs[1].cluster==0);
     NEAR(l.glyphs[1].advance,0.0);NEAR(l.glyphs[1].offset_x,-1.65);NEAR(l.glyphs[1].offset_y,0.0);
    }
   }
   // Kerning: sigue a set_kerning tambien con el modelado (GPOS de AetherTypo, AV -90).
   NEAR(sh.shape("AV",*t,10.0).width,(600+600)*0.01);
   sh.set_kerning(true);
   NEAR(sh.shape("AV",*t,10.0).width,(600+600-90)*0.01);
   NEAR(sh.shape("A V",*t,10.0).width,sh.shape("A",*t,10.0).width+sh.shape(" ",*t,10.0).width+sh.shape("V",*t,10.0).width);
   // Reserva por grupos: la alfa sola sale de AetherFallback (la lista CSS va
   // antes); con dieresis, que AetherFallback no tiene, la letra y su marca van
   // juntas a DejaVu Sans, la primera cara que tiene las dos.
   {
    auto l=sh.shape("A\xCE\x91",*t,10.0,"AetherTypo, AetherFallback");
    CHECK(l.missing==0&&l.glyphs.size()==2&&l.glyphs[0].face==t&&l.glyphs[1].face==sh.select("AetherFallback",400));
    l=sh.shape("A\xCE\x91\xCC\x88",*t,10.0,"AetherTypo, AetherFallback");
    CHECK(l.missing==0&&l.glyphs.size()==3&&l.glyphs[0].face==t);
    if(l.glyphs.size()==3){CHECK(l.glyphs[1].face==d&&l.glyphs[2].face==d);NEAR(l.glyphs[2].advance,0.0);}
    // A con dieresis: AetherTypo no tiene la marca, DejaVu Sans tiene las dos
    // y el modelado las compone en un solo glifo.
    l=sh.shape("A\xCC\x88",*t,10.0,"AetherTypo");
    CHECK(l.missing==0&&l.glyphs.size()==1&&l.glyphs[0].face==d&&l.glyphs[0].cluster==0);
   }
   // Un caracter sin glifo en ninguna cara cuenta como ausente; los ignorables no.
   {
    const auto l=sh.shape("a\xE2\x80\x8D\xEF\xBF\xBF",*t,10.0);
    CHECK(l.missing==1);
   }
   // Medida igual al pintado con el modelado: por palabras mas espacios.
   {
    const char* texts[]={"office fluffy affine AVATAR To","e\xCC\x81 q\xCC\x81 A\xCC\x88\xCC\xA3 \xCE\x91\xCC\x81 \xD0\xB8\xCC\x86",
                         "1\xE2\x81\x84" "2 ffl Th\xC3\xA9"};
    bool all_equal=true,measure_equal=true;
    for(const char* text:texts) for(double size:{9.5,13.0,20.48}) {
     const auto line=sh.shape(text,*d,size);
     double tokens=0;std::string word;
     const auto flush=[&]{if(!word.empty()){tokens+=sh.shape(word,*d,size).width;word.clear();}};
     for(const char* p=text;*p;++p){
      if(*p==' '){flush();tokens+=sh.shape(" ",*d,size).width;}
      else word.push_back(*p);
     }
     flush();
     if(std::abs(line.width-tokens)>1e-9||std::abs(line.width-sum_advances(line))>1e-9)all_equal=false;
     auto st=style("DejaVu Sans",float(size),400);
     const auto m=sh.measure(text,&st,-1.f,0.f);
     if(std::abs(double(m.width)-double(float(line.width)))>0)measure_equal=false;
    }
    CHECK(all_equal);CHECK(measure_equal);
   }
   // Bidireccionalidad (T7.2), linea de base izquierda a derecha.
   {
    const auto clusters=[](const TextHost::Line& l){std::vector<std::uint32_t> v;for(const auto& g:l.glyphs)v.push_back(g.cluster);return v;};
    // Hebreo entre latin: el tramo hebreo se invierte, los espacios quedan a nivel 0.
    auto l=sh.shape("ab \xD7\x90\xD7\x91\xD7\x92 cd",*d,20.48);
    CHECK((clusters(l)==std::vector<std::uint32_t>{0,1,2,7,5,3,9,10,11}));
    if(l.glyphs.size()==9)CHECK(l.glyphs[3].glyph==1321&&l.glyphs[4].glyph==1320&&l.glyphs[5].glyph==1319);
    NEAR(l.width,sum_advances(l));
    // Parentesis en un tramo de derecha a izquierda: se invierten y se reflejan (L4).
    l=sh.shape("\xD7\x90(\xD7\x91)",*d,20.48);
    CHECK((clusters(l)==std::vector<std::uint32_t>{5,3,2,0}));
    if(l.glyphs.size()==4)CHECK(l.glyphs[0].glyph==11&&l.glyphs[1].glyph==1320&&l.glyphs[2].glyph==12&&l.glyphs[3].glyph==1319);
    // Numeros dentro del hebreo: nivel 2, siguen de izquierda a derecha.
    l=sh.shape("\xD7\x90 12",*d,20.48);
    CHECK((clusters(l)==std::vector<std::uint32_t>{3,4,2,0}));
    // El ancho no depende del orden: igual a la suma por tramos.
    NEAR(sh.shape("ab \xD7\x90\xD7\x91\xD7\x92 cd",*d,20.48).width,
         sh.shape("ab",*d,20.48).width+sh.shape(" ",*d,20.48).width*2+sh.shape("\xD7\x90\xD7\x91\xD7\x92",*d,20.48).width+sh.shape("cd",*d,20.48).width);
    // Sin caracteres de derecha a izquierda el orden es el logico.
    CHECK((clusters(sh.shape("a (b) 1",*d,20.48))==std::vector<std::uint32_t>{0,1,2,3,4,5,6}));
    // Direccion base (ABI 0.53). Derecha a izquierda: los tramos latinos (nivel 2)
    // conservan su orden interno, pero la linea se lee desde la derecha.
    const double ltr_width=sh.shape("ab \xD7\x90\xD7\x91\xD7\x92 cd",*d,20.48).width;
    sh.set_base_direction(TextHost::BaseDirection::rtl);
    CHECK((clusters(sh.shape("ab \xD7\x90\xD7\x91\xD7\x92 cd",*d,20.48))==std::vector<std::uint32_t>{10,11,9,7,5,3,2,0,1}));
    CHECK((clusters(sh.shape("ab cd",*d,20.48))==std::vector<std::uint32_t>{0,1,2,3,4}));
    CHECK((clusters(sh.shape("\xD7\x90 ab",*d,20.48))==std::vector<std::uint32_t>{3,4,2,0}));
    NEAR(sh.shape("ab \xD7\x90\xD7\x91\xD7\x92 cd",*d,20.48).width,ltr_width);
    // La del primer fuerte: hebreo primero, derecha a izquierda; latino primero o
    // sin fuertes, izquierda a derecha.
    sh.set_base_direction(TextHost::BaseDirection::first_strong);
    CHECK((clusters(sh.shape("\xD7\x90 ab",*d,20.48))==std::vector<std::uint32_t>{3,4,2,0}));
    CHECK((clusters(sh.shape("ab \xD7\x90\xD7\x91\xD7\x92 cd",*d,20.48))==std::vector<std::uint32_t>{0,1,2,7,5,3,9,10,11}));
    CHECK((clusters(sh.shape("12 \xD7\x90",*d,20.48))==std::vector<std::uint32_t>{3,2,0,1}));
    sh.set_base_direction(TextHost::BaseDirection::ltr);
    CHECK((clusters(sh.shape("\xD7\x90 ab",*d,20.48))==std::vector<std::uint32_t>{0,2,3,4}));
   }
   // Escrituras complejas (T7.3) con DejaVu Sans.
   {
    const auto glyph_ids=[](const TextHost::Line& l){std::vector<std::uint32_t> v;for(const auto& g:l.glyphs)v.push_back(g.glyph);return v;};
    // Arabe: tres beh se unen (final, media, inicial en orden visual); lam y alef forman una ligadura.
    auto l=sh.shape("\xD8\xA8\xD8\xA8\xD8\xA8",*d,20.48);
    CHECK((glyph_ids(l)==std::vector<std::uint32_t>{5258,5260,5259}));
    NEAR(l.width,(2011+618+570)*0.01);
    CHECK((glyph_ids(sh.shape("\xD9\x84\xD8\xA7",*d,20.48))==std::vector<std::uint32_t>{5365}));
    CHECK((glyph_ids(sh.shape("\xD8\xA8",*d,20.48))==std::vector<std::uint32_t>{1366}));
    // Shadda y fatha sobre beh: la marca combinada queda colocada por GPOS sobre la base.
    l=sh.shape("\xD8\xA8\xD9\x91\xD9\x8E",*d,20.48);
    CHECK((glyph_ids(l)==std::vector<std::uint32_t>{6020,1366}));
    if(l.glyphs.size()==2){NEAR(l.glyphs[0].offset_x,3.88);NEAR(l.glyphs[0].advance,0.0);}
   }
   // Cache de lineas modeladas: la segunda vez es un acierto con el mismo
   // resultado; cambiar el kerning (la generacion) la vacia y se vuelve a
   // modelar; otro tamano, otra cara u otro estilo son claves distintas.
   {
    const auto same=[](const TextHost::Line& a,const TextHost::Line& b){
     if(a.glyphs.size()!=b.glyphs.size()||a.width!=b.width||a.missing!=b.missing)return false;
     for(std::size_t k=0;k<a.glyphs.size();++k){const auto& x=a.glyphs[k];const auto& y=b.glyphs[k];
      if(x.face!=y.face||x.glyph!=y.glyph||x.cluster!=y.cluster||x.advance!=y.advance||x.offset_x!=y.offset_x||x.offset_y!=y.offset_y||x.drawable!=y.drawable)return false;}
     return true;
    };
    sh.set_kerning(true);
    const auto h0=sh.shaped_hits(),m0=sh.shaped_misses();
    const auto first=sh.shape("AVATAR office",*d,20.48);
    const auto again=sh.shape("AVATAR office",*d,20.48);
    CHECK(sh.shaped_misses()==m0+1&&sh.shaped_hits()==h0+1&&same(first,again));
    sh.shape("AVATAR office",*d,20.5);sh.shape("AVATAR office",*t,20.48);sh.shape("AVATAR office",*d,20.48,{},2);
    CHECK(sh.shaped_misses()==m0+4);
    sh.set_kerning(false);
    const auto plain=sh.shape("AVATAR office",*d,20.48);
    CHECK(sh.shaped_misses()==m0+5&&sh.shaped_lines()==1&&plain.width>first.width);
    // Con la cache recien vaciada, el resultado es el de modelar sin cache.
    sh.set_kerning(true);
    CHECK(same(sh.shape("AVATAR office",*d,20.48),first));
    // Tope: al llegar a max_shaped_lines se vacia entera.
    for(std::size_t i=0;i<TextHost::max_shaped_lines+10;++i)sh.shape("w"+std::to_string(i),*d,12);
    CHECK(sh.shaped_lines()<=TextHost::max_shaped_lines&&sh.shaped_lines()>0);
    sh.set_kerning(false);
   }
   // Apagarlo vuelve a un glifo por caracter.
   sh.set_shaping(false);
   const auto misses=sh.shaped_misses();
   CHECK(sh.shape("office",*d,20.48).glyphs.size()==6);
   CHECK(sh.shaped_misses()==misses); // sin modelado no se usa la cache
  }
 }

 // Simbolos y emoji: reserva con preferencia por la cara en color, secuencias
 // con ZWJ y banderas juntadas por ccmp aunque el modelado este apagado, y las
 // capas de COLR de la cara en color.
 {
  const auto complex=slurp(dir+"/aethercomplex-400.ttf"),symbol=slurp(dir+"/aethersymbol-400.ttf"),color=slurp(dir+"/aethercolor-400.ttf");
  TextHost h;
  CHECK(h.add_font("AetherComplex",400,complex)==TextHost::AddStatus::ok);
  CHECK(h.add_font("AetherSymbol",400,symbol)==TextHost::AddStatus::ok);
  CHECK(h.add_font("AetherColor",400,color)==TextHost::AddStatus::ok);
  h.set_fallback_families({"AetherSymbol","AetherColor"});
  auto* base=h.select("AetherComplex",400);auto* sym=h.select("AetherSymbol",400);auto* col=h.select("AetherColor",400);
  CHECK(base&&sym&&col);
  if(base&&sym&&col) {
   CHECK(!h.shaping());
   CHECK(h.color_of(*col)!=nullptr&&h.color_of(*sym)==nullptr&&h.color_of(*base)==nullptr);
   if(const auto* c=h.color_of(*col)) {
    const auto layers=c->layers(3); // u1F600
    CHECK(layers.size()==3);
    if(layers.size()==3)CHECK(layers[0].glyph==11&&layers[0].palette==0&&layers[1].glyph==12&&layers[1].palette==1&&layers[2].glyph==13&&layers[2].palette==0xFFFF);
    CHECK(c->layers(11).empty()&&c->layers(1).empty());
    aether::rendering::text::truetype::ColorGlyphs::Rgba8 rgba{};
    CHECK(c->color(1,rgba)&&rgba.r==0&&rgba.g==0&&rgba.b==255&&rgba.a==255);
    CHECK(!c->color(0xFFFF,rgba)&&!c->color(4,rgba));
   }
   const auto one=[&](const char* text,TextHost::Face* face,std::uint32_t glyph){
    const auto l=h.shape(text,*base,20);
    return l.glyphs.size()==1&&l.glyphs[0].face==face&&l.glyphs[0].glyph==glyph&&l.missing==0;
   };
   // U+1F600 es Emoji_Presentation: la cara en color aunque la de simbolos vaya antes.
   CHECK(one("\xF0\x9F\x98\x80",col,3));
   // U+25B6 se pinta como texto por defecto: la primera de la reserva; con U+FE0F, la de color.
   CHECK(one("\xE2\x96\xB6",sym,2));
   CHECK(one("\xE2\x96\xB6\xEF\xB8\x8F",col,15));
   CHECK(one("\xE2\x8F\xAE",sym,3));
   // Persona + ZWJ + portatil: un solo glifo de la cara en color, con el avance del ligado.
   const auto tech=h.shape("\xF0\x9F\xA7\x91\xE2\x80\x8D\xF0\x9F\x92\xBB",*base,20);
   CHECK(tech.glyphs.size()==1&&tech.missing==0);
   if(tech.glyphs.size()==1){CHECK(tech.glyphs[0].face==col&&tech.glyphs[0].glyph==9);NEAR(tech.width,20.0);}
   // Bandera (dos indicadores regionales).
   CHECK(one("\xF0\x9F\x87\xAA\xF0\x9F\x87\xB8",col,10));
   // Dentro de una palabra con letras: la letra de la primaria y el emoji de la de color.
   const auto mixed=h.shape("A\xF0\x9F\x98\x80" "A",*base,20);
   CHECK(mixed.glyphs.size()==3);
   if(mixed.glyphs.size()==3)CHECK(mixed.glyphs[0].face==base&&mixed.glyphs[1].face==col&&mixed.glyphs[2].face==base);
   // Con U+FE0E (presentacion de texto), el emoji sale de la de simbolos (monocromo).
   CHECK(one("\xF0\x9F\x98\x80\xEF\xB8\x8E",sym,4));
   // Las secuencias y las preferencias valen igual con el modelado encendido.
   h.set_shaping(true);
   CHECK(one("\xF0\x9F\xA7\x91\xE2\x80\x8D\xF0\x9F\x92\xBB",col,9));
   CHECK(one("\xE2\x96\xB6",sym,2));
   // Con el modelado, el selector se queda como glifo invisible sin avance (como HarfBuzz).
   {const auto l=h.shape("\xE2\x96\xB6\xEF\xB8\x8F",*base,20);
    CHECK(!l.glyphs.empty()&&l.glyphs[0].face==col&&l.glyphs[0].glyph==15&&l.missing==0);NEAR(l.width,20.0);}
   CHECK(one("\xF0\x9F\x98\x80",col,3));
   h.set_shaping(false);
   // Reserva con la de color primero (la de Windows: Segoe UI Emoji antes que
   // Symbol). Sin selector manda el orden y el glifo de esa cara: U+25B6 sale
   // monocromo de la de color y U+23EE en color, como en DirectWrite. U+FE0E
   // busca un glifo sin capas; U+FE0F, la forma en color (cmap formato 14).
   h.set_fallback_families({"AetherColor","AetherSymbol"});
   CHECK(h.color_glyph(*col,0x23EE,0)&&!h.color_glyph(*col,0x25B6,0)&&h.color_glyph(*col,0x25B6,0xFE0F)&&!h.color_glyph(*col,0x25B6,0xFE0E));
   CHECK(!h.color_glyph(*sym,0x23EE,0)&&!h.color_glyph(*col,0x41,0));
   for(const bool shaping:{false,true}) {
    h.set_shaping(shaping);
    CHECK(one("\xE2\x96\xB6",col,4));
    CHECK(one("\xE2\x8F\xAE",col,14));
    const auto plain=h.shape("\xE2\x8F\xAE\xEF\xB8\x8E",*base,20);
    CHECK(!plain.glyphs.empty()&&plain.glyphs[0].face==sym&&plain.glyphs[0].glyph==3);
    const auto emoji=h.shape("\xE2\x96\xB6\xEF\xB8\x8F",*base,20);
    CHECK(!emoji.glyphs.empty()&&emoji.glyphs[0].face==col&&emoji.glyphs[0].glyph==15);
   }
   h.set_shaping(false);
  }
 }

 // Cobertura de la reserva: Segoe UI Emoji entra con la de DirectWrite
 // (windows_fallback.h), asi que ▶ sale de Segoe UI Symbol aunque la de emoji lo
 // tenga en color, y ⏮ y 😀 de la de emoji, con o sin selector, como Direct2D.
 {
  const auto symbol=slurp(dir+"/aethersymbol-400.ttf"),color=slurp(dir+"/aethercolor-400.ttf"),complex=slurp(dir+"/aethercomplex-400.ttf");
  TextHost h;
  CHECK(h.add_font("AetherComplex",400,complex)==TextHost::AddStatus::ok);
  CHECK(h.add_font("Segoe UI Emoji",400,color)==TextHost::AddStatus::ok);
  CHECK(h.add_font("Segoe UI Symbol",400,symbol)==TextHost::AddStatus::ok);
  h.set_fallback_families({"Segoe UI Emoji","Segoe UI Symbol"});
  auto* base=h.select("AetherComplex",400);auto* emj=h.select("Segoe UI Emoji",400);auto* sym=h.select("Segoe UI Symbol",400);
  CHECK(base&&emj&&sym);
  if(base&&emj&&sym) {
   CHECK(!h.serves(*emj,0x25B6)&&h.serves(*emj,0x23EE)&&h.serves(*emj,0x1F600)&&h.serves(*sym,0x25B6));
   const auto first=[&](const char* text){const auto l=h.shape(text,*base,20);return l.glyphs.empty()?nullptr:l.glyphs[0].face;};
   for(const bool shaping:{false,true}) {
    h.set_shaping(shaping);
    CHECK(first("\xE2\x96\xB6")==sym);
    CHECK(first("\xE2\x96\xB6\xEF\xB8\x8F")==sym);
    CHECK(first("\xE2\x8F\xAE")==emj);
    CHECK(first("\xF0\x9F\x98\x80")==emj);
    CHECK(first("\xF0\x9F\xA7\x91\xE2\x80\x8D\xF0\x9F\x92\xBB")==emj);
   }
   h.set_shaping(false);
   // Sin Segoe UI Symbol en la lista, sigue detras como cara registrada y la cobertura la prefiere.
   h.set_fallback_families({"Segoe UI Emoji"});
   CHECK(first("\xE2\x96\xB6")==sym);
   // Cobertura propia: AetherColor solo para U+1F600; ⏮ pasa a la de simbolos.
   h.set_fallback_families({"Segoe UI Emoji","Segoe UI Symbol"});
   h.set_family_coverage("segoe ui emoji",{{0x1F600,0x1F600}});
   CHECK(first("\xE2\x8F\xAE")==sym&&first("\xF0\x9F\x98\x80")==emj);
   h.set_family_coverage("Segoe UI Emoji",{});
   CHECK(first("\xE2\x96\xB6")==emj); // sin cobertura manda el orden, y Emoji va antes
  }
 }

 // Si ninguna otra cara tiene el caracter, la de emoji lo da aunque este fuera de su cobertura.
 {
  const auto color=slurp(dir+"/aethercolor-400.ttf"),complex=slurp(dir+"/aethercomplex-400.ttf");
  TextHost h;
  CHECK(h.add_font("AetherComplex",400,complex)==TextHost::AddStatus::ok);
  CHECK(h.add_font("Segoe UI Emoji",400,color)==TextHost::AddStatus::ok);
  auto* base=h.select("AetherComplex",400);auto* emj=h.select("Segoe UI Emoji",400);
  CHECK(base&&emj);
  if(base&&emj){const auto l=h.shape("\xE2\x96\xB6",*base,20);CHECK(l.glyphs.size()==1&&l.glyphs[0].face==emj&&l.missing==0);}
 }

 // font-weight 800 con 400, 700 y 900 registradas: la 900 (CSS Fonts 4, como
 // DirectWrite con Segoe UI Black), sin engordar la 700.
 {
  TextHost h;
  CHECK(h.add_font("Pesos",400,typo400)==TextHost::AddStatus::ok);
  CHECK(h.add_font("Pesos",700,typo700)==TextHost::AddStatus::ok);
  CHECK(h.add_font("Pesos",900,typo700)==TextHost::AddStatus::ok);
  for(const int w:{800,900}){auto* f=h.select("Pesos",w);CHECK(f&&f->weight==900);}
  auto* f700=h.select("Pesos",700);CHECK(f700&&f700->weight==700);
  auto* f600=h.select("Pesos",600);CHECK(f600&&f600->weight==700);
 }

 std::printf("text-typography: %d/%d comprobaciones\n",checks-failures,checks);
 if(failures){std::fprintf(stderr,"text-typography: %d fallos\n",failures);return 1;}
 std::printf("text-typography: OK\n");
 return 0;
}
