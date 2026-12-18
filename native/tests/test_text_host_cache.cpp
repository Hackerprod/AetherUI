// T1.6: las caches del host de texto desalojan por uso reciente sin vaciarse
// del todo, respetan su limite entre cuadros y no cambian ni un byte de las
// mascaras. Una linea conservada que usa algo desalojado desaparece con ello.
#include "../src/rendering/general/text_host.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <tuple>
#include <vector>

using aether::rendering::general::TextHost;
static int failures=0,checks=0;
#define CHECK(c) do{++checks;if(!(c)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#c);}}while(0)

static std::vector<std::uint8_t> slurp(const char* path) {
 std::ifstream in(path,std::ios::binary);
 return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
static bool same(const aether::rendering::text::GlyphMaskA8& a,const aether::rendering::text::GlyphMaskA8& b) {
 return a.glyph_id==b.glyph_id&&a.phase_x==b.phase_x&&a.width==b.width&&a.height==b.height&&a.stride==b.stride&&
        a.bearing_left==b.bearing_left&&a.bearing_top==b.bearing_top&&a.bytes==b.bytes&&a.font->size_26_6==b.font->size_26_6;
}

int main(int argc,char** argv) {
 if(argc<2){std::fprintf(stderr,"uso: %s DejaVuSans.ttf\n",argv[0]);return 2;}
 const auto font=slurp(argv[1]);
 CHECK(!font.empty());
 TextHost reference,host;
 CHECK(reference.add_font("DejaVu Sans",400,font)==TextHost::AddStatus::ok);
 CHECK(host.add_font("DejaVu Sans",400,font)==TextHost::AddStatus::ok);
 constexpr std::size_t byte_limit=96*1024,instance_limit=8;
 host.set_cache_limits(byte_limit,instance_limit);
 auto* face=host.select("DejaVu Sans",400);auto* ref_face=reference.select("DejaVu Sans",400);
 CHECK(face&&ref_face);
 if(!face||!ref_face)return 1;
 const std::uint16_t glyphs[]={36,37,38,68,69,70,71,72}; // indices de glifo de DejaVu (A B C a b c d e)
 bool identical=true,stable=true,bounded=true,ok_all=true;
 std::size_t max_inside=0;
 for(int frame=0;frame<40;++frame) {
  // Ventana de 6 tamanos que avanza despacio: se repiten tamanos recientes
  // y aparecen otros nuevos, asi que hay aciertos y desalojos.
  std::map<std::tuple<int,int,int>,const void*> seen;
  for(int round=0;round<2;++round)
   for(int s=0;s<6;++s) {
    const std::int32_t size=(10+(frame/2+s)%24)*64;
    auto inst=host.instance(*face,size);
    if(!inst){ok_all=false;continue;}
    for(auto g:glyphs)for(unsigned phase:{0u,16u,32u}) {
     auto m=host.mask(*face,inst,g,phase);
     if(!m){ok_all=false;continue;}
     auto& first=seen[{size,int(g),int(phase)}];
     if(!first)first=m.get();else if(first!=m.get())stable=false;   // misma clave, mismo objeto en el cuadro
     if(round==0) {
      auto ref=reference.mask(*ref_face,reference.instance(*ref_face,size),g,phase);
      if(!ref||!same(*m,*ref))identical=false;
     }
    }
   }
  max_inside=std::max(max_inside,host.cached_mask_bytes());
  host.trim_caches();
  if(host.cached_mask_bytes()>byte_limit||host.cached_instances()>instance_limit)bounded=false;
 }
 CHECK(ok_all);
 CHECK(identical);
 CHECK(stable);
 CHECK(bounded);
 CHECK(max_inside>byte_limit);           // el caso de prueba si pasa del limite dentro del cuadro
 CHECK(host.evictions()>0);
 CHECK(host.cached_instances()>0);       // desaloja parte, no todo
 CHECK(host.cached_mask_bytes()>0);

 // Una linea conservada que usa una mascara desalojada se retira con ella.
 {
  TextHost h;CHECK(h.add_font("DejaVu Sans",400,font)==TextHost::AddStatus::ok);
  auto* f=h.select("DejaVu Sans",400);
  auto inst=h.instance(*f,16*64);auto m=h.mask(*f,inst,36,0);CHECK(m!=nullptr);
  TextHost::PlacedLine line;line.masks.push_back(m);line.size_26_6=16*64;
  h.keep_line("linea",line);
  h.trim_caches();
  CHECK(h.find_line("linea")!=nullptr);   // limite holgado: sigue
  h.set_cache_limits(1,1000);
  h.trim_caches();
  CHECK(h.find_line("linea")==nullptr);   // su mascara salio: la linea tambien
  CHECK(h.cached_mask_bytes()<=1);
  CHECK(h.cached_instances()==1);         // el limite de instancias no se toco
  // Una mascara nueva con la misma clave es otro objeto, con los mismos bytes.
  auto again=h.mask(*f,inst,36,0);CHECK(again&&again.get()!=m.get()&&same(*again,*m));
 }
 // Instancias: al salir una se van sus mascaras.
 {
  TextHost h;CHECK(h.add_font("DejaVu Sans",400,font)==TextHost::AddStatus::ok);
  h.set_cache_limits(std::size_t(1)<<30,4);
  auto* f=h.select("DejaVu Sans",400);
  for(int s=10;s<20;++s){auto inst=h.instance(*f,s*64);CHECK(h.mask(*f,inst,36,0)!=nullptr);}
  CHECK(h.cached_instances()==10);
  const auto before=h.cached_mask_bytes();
  h.trim_caches();
  CHECK(h.cached_instances()==3);         // tres cuartos del limite
  CHECK(h.cached_mask_bytes()<before);
 }
 std::printf("%d checks, %d failures\n",checks,failures);
 return failures?1:0;
}
