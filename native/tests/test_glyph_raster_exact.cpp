// El rasterizado de glifos con aristas activas debe dar las mismas mascaras,
// byte a byte, que el nucleo anterior (copia congelada en glyph_raster_reference.h).
// Recorre glifos de las fuentes dadas en varios tamanos y fases, por las tres
// entradas (legado, presupuestada y de documento), compara estado, medidas,
// bytes y avance, y dice cuanto tarda cada version.
//
// Uso: aether_glyph_raster_exact_test Fuente.ttf [Fuente2.ttf ...] [--stride N]
// --stride N toma uno de cada N glifos (por defecto 7; 1 es exhaustivo).
#include "glyph_raster_reference.h"
#include "../src/rendering/text/truetype_raster.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace tt=aether::rendering::text::truetype;
namespace text=aether::rendering::text;
static int failures=0;static long checks=0;
#define CHECK(c,...) do{++checks;if(!(c)){if(++failures<=20){std::fprintf(stderr,"FAIL %s:%d %s ",__FILE__,__LINE__,#c);std::fprintf(stderr,__VA_ARGS__);std::fprintf(stderr,"\n");}}}while(0)

namespace {
// Igual que LegacyRasterStorage de truetype_raster.cpp, para llamar al oraculo.
struct ReferenceStorage {
 using Outline=tt::Outline;using Font=text::FontInstance;using Result=tt::RasterResult;using Output=tt::RasterOutput;
 template<class T> auto vector()const{return std::vector<T>{};}
 auto bytes()const{return std::vector<std::uint8_t>{};}
 bool identity(const Outline& o,const Font& f)const{return f.source==o.source()&&f.source_hash==o.digest();}
 auto face_index(const Outline& o)const{return o.face_index();}
 auto mask(std::shared_ptr<const Font> f,std::uint32_t id,std::uint32_t flags,unsigned px,unsigned py,std::uint32_t w,std::uint32_t h,std::uint32_t stride,std::int32_t left,std::int32_t top,std::vector<std::uint8_t> bytes)const {
  return std::make_shared<const text::GlyphMaskA8>(std::move(f),id,flags,px,py,w,h,stride,left,top,std::move(bytes));
 }
 tt::RasterError unexpected()const noexcept{return tt::RasterError::numeric_failure;}
};
std::vector<std::uint8_t> slurp(const char* path) {
 std::ifstream in(path,std::ios::binary);
 return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}
bool same(const tt::RasterResult& a,const tt::RasterResult& b,std::string& why) {
 if(a.index()!=b.index()){why="estado distinto";return false;}
 if(const auto* ea=std::get_if<tt::RasterError>(&a)){if(*ea!=std::get<tt::RasterError>(b)){why="error distinto";return false;}return true;}
 const auto& oa=std::get<tt::RasterOutput>(a);const auto& ob=std::get<tt::RasterOutput>(b);
 if(oa.advance_px!=ob.advance_px||oa.advance_26_6!=ob.advance_26_6){why="avance distinto";return false;}
 if(!oa.mask||!ob.mask){if(bool(oa.mask)!=bool(ob.mask)){why="mascara ausente";return false;}return true;}
 const auto& ma=*oa.mask;const auto& mb=*ob.mask;
 if(ma.glyph_id!=mb.glyph_id||ma.phase_x!=mb.phase_x||ma.width!=mb.width||ma.height!=mb.height||ma.stride!=mb.stride||ma.bearing_left!=mb.bearing_left||ma.bearing_top!=mb.bearing_top){why="medidas distintas";return false;}
 if(ma.bytes!=mb.bytes){why="bytes distintos";return false;}
 return true;
}
}

int main(int argc,char** argv) {
 std::vector<const char*> fonts;unsigned stride=7;
 for(int i=1;i<argc;++i){if(!std::strcmp(argv[i],"--stride")&&i+1<argc)stride=unsigned(std::max(1,std::atoi(argv[++i])));else fonts.push_back(argv[i]);}
 if(fonts.empty()){std::fprintf(stderr,"uso: %s Fuente.ttf [...] [--stride N]\n",argv[0]);return 2;}
 // Tamanos en 26.6: enteros, fraccionarios y uno grande; fases en los bordes y en medio.
 const std::int32_t sizes[]={8*64,9*64+32,12*64,13*64+16,16*64,23*64+40,37*64+48,72*64};
 const unsigned phases[][2]={{0,0},{1,0},{17,0},{32,0},{63,0},{21,45}};
 using clock=std::chrono::steady_clock;
 double old_ms=0,new_ms=0;long masks=0,errors=0,nonempty=0;
 std::uint64_t old_checks=0,new_checks=0;
 for(const char* path:fonts) {
  auto source=std::make_shared<const text::FontSource>(slurp(path),std::string("prueba"));
  auto created=tt::ValidatedFace::create(source);
  CHECK(std::holds_alternative<std::shared_ptr<const tt::ValidatedFace>>(created),"%s",path);
  if(!std::holds_alternative<std::shared_ptr<const tt::ValidatedFace>>(created))continue;
  const auto face=std::get<std::shared_ptr<const tt::ValidatedFace>>(created);
  for(std::uint32_t id=0;id<face->glyph_count();id+=stride) {
   auto got=face->outline(id);
   if(!std::holds_alternative<std::shared_ptr<const tt::Outline>>(got))continue;
   const auto outline=std::get<std::shared_ptr<const tt::Outline>>(got);
   for(const auto size:sizes) {
    auto font=std::make_shared<const text::FontInstance>(source,0u,size,tt::q1_unhinted);
    for(const auto& p:phases) for(int entry=0;entry<3;++entry) {
     tt::RasterWork wold{},wnew{};tt::RasterResult a,b;
     tt::AggregateBudget ra{~0ull},ma{~0ull},rb{~0ull},mb{~0ull};
     auto t0=clock::now();
     if(entry==0)a=tt::raster_reference::rasterize_impl(ReferenceStorage{},outline,font,p[0],p[1],nullptr,&wold,nullptr,nullptr);
     else a=tt::raster_reference::rasterize_impl(ReferenceStorage{},outline,font,p[0],p[1],nullptr,&wold,&ra,&ma,entry==2);
     auto t1=clock::now();
     if(entry==0)b=tt::rasterize(outline,font,p[0],p[1],nullptr,&wnew);
     else if(entry==1)b=tt::rasterize_budgeted(outline,font,p[0],p[1],rb,mb,nullptr,&wnew);
     else b=tt::rasterize_document_budgeted(outline,font,p[0],p[1],rb,mb,nullptr,&wnew);
     auto t2=clock::now();
     old_ms+=std::chrono::duration<double,std::milli>(t1-t0).count();new_ms+=std::chrono::duration<double,std::milli>(t2-t1).count();
     std::string why;
     CHECK(same(a,b,why),"glifo %u tamano %d fase %u,%u entrada %d: %s (%s)",id,size,p[0],p[1],entry,why.c_str(),path);
     // La reserva y lo cobrado a los presupuestos no cambian: rechazar o aceptar es igual.
     CHECK(wold.reserved==wnew.reserved&&wold.aggregate_charged==wnew.aggregate_charged&&wold.mask_charged==wnew.mask_charged,"glifo %u reserva distinta",id);
     CHECK(ra.remaining==rb.remaining&&ma.remaining==mb.remaining,"glifo %u presupuesto distinto",id);
     // Menos aristas probadas y nunca mas trabajo que el reservado. Las unidades
     // totales pueden variar un poco porque la ordenacion de cruces recibe otro orden.
     CHECK(wnew.edge_checks<=wold.edge_checks&&wnew.units<=wnew.reserved,"glifo %u trabajo fuera de lo reservado",id);
     old_checks+=wold.edge_checks;new_checks+=wnew.edge_checks;
     ++masks;if(std::holds_alternative<tt::RasterError>(a))++errors;
     else if(const auto& m=std::get<tt::RasterOutput>(a).mask;m&&m->width&&m->height)++nonempty;
    }
   }
  }
 }
 CHECK(nonempty>0,"no se dibujo ningun glifo");
 std::printf("mascaras %ld (con pixeles %ld, errores iguales %ld), comprobaciones %ld, fallos %d\n",masks,nonempty,errors,checks,failures);
 std::printf("aristas probadas: antes %llu, ahora %llu; tiempo: antes %.1f ms, ahora %.1f ms\n",(unsigned long long)old_checks,(unsigned long long)new_checks,old_ms,new_ms);
 return failures?1:0;
}
