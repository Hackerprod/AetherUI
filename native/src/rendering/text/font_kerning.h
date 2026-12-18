#pragma once
// Kerning entre pares (T3.4 del roadmap del render propio).
//
// Lee las dos fuentes de kerning de una fuente TrueType y las aplica a una
// secuencia de glifos de una misma cara:
//
//  - GPOS: las consultas de ajuste de par (tipo 2, formatos 1 y 2, tambien
//    dentro de una extension, tipo 9) que la funcion 'kern' enlaza en el sistema
//    de idioma por defecto de la escritura. Se respetan las banderas de la
//    consulta que saltan glifos (ignorar bases, ligaduras y marcas, clase de
//    anclaje de marca y conjunto de marcas filtrado) con las clases de GDEF.
//  - `kern`: los subtipos de formato 0 horizontales (version de Microsoft y de
//    Apple), sumados en orden y con la bandera de sustitucion.
//
// Si GPOS tiene consultas 'kern' para la escritura, manda GPOS y no se mira la
// tabla `kern` (lo mismo que HarfBuzz). La escritura sale de una clasificacion
// por bloques de Unicode (escrituras con kerning entre letras habituales); lo
// comun (espacios, cifras, signos) hereda la del tramo, y lo desconocido va a
// 'DFLT'. Orden de busqueda de la escritura en GPOS: su etiqueta, 'DFLT',
// 'dflt', 'latn'.
//
// Lo que no se aplica (y queda contado en `ignored_placements`): el
// desplazamiento horizontal del primer glifo (XPlacement de value1) y todo lo
// vertical. El desplazamiento del segundo glifo (XPlacement de value2) se pasa
// al avance del primero y se descuenta del avance del segundo, que es exacto
// para la posicion de todos los glifos de la linea.
//
// Todo en unidades de diseno. Una parte mal formada se descarta entera (esa
// consulta o esa tabla) y se marca en `malformed`; nunca hace fallar la cara.
#include <algorithm>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace aether::rendering::text::truetype {

class Kerning final {
public:
 enum class Source : std::uint8_t { none, kern_table, gpos };
 struct Delta { std::int32_t advance{}; }; // por glifo, en unidades de diseno
 static constexpr std::size_t max_pairs=std::size_t(1)<<20;      // pares de `kern` y de GPOS formato 1
 static constexpr std::size_t max_class_cells=std::size_t(1)<<21; // celdas de GPOS formato 2

 static std::shared_ptr<const Kerning> read(std::span<const std::uint8_t> font) noexcept;

 bool empty()const noexcept{return kern_.empty()&&lookups_.empty();}
 bool malformed()const noexcept{return malformed_;}
 bool truncated()const noexcept{return truncated_;}
 std::size_t kern_pairs()const noexcept{return kern_.size();}
 std::size_t gpos_lookups()const noexcept{return lookups_.size();}

 // Suma a `advance[i]` el ajuste de cada glifo de `glyphs` (misma cara, misma
 // escritura). `script` es la etiqueta OpenType ('latn', ...) o 0 para 'DFLT'.
 // Devuelve de donde salio el kerning de este tramo.
 Source apply(std::span<const std::uint16_t> glyphs,std::uint32_t script,std::span<std::int32_t> advance) const noexcept;
 // Cambio de la distancia entre los dos glifos de un par aislado (para pruebas).
 std::int32_t pair(std::uint16_t first,std::uint16_t second,std::uint32_t script=0) const noexcept {
  const std::uint16_t g[2]{first,second};std::int32_t a[2]{};
  apply(g,script,a);return a[0];
 }
 // Registros de valor con desplazamiento del primer glifo, que no se aplica.
 std::uint64_t ignored_placements()const noexcept{return ignored_at_load_;}

 static constexpr std::uint32_t tag(char a,char b,char c,char d) noexcept {
  return (std::uint32_t(std::uint8_t(a))<<24)|(std::uint32_t(std::uint8_t(b))<<16)|(std::uint32_t(std::uint8_t(c))<<8)|std::uint32_t(std::uint8_t(d));
 }
 // Escritura (etiqueta OpenType) de un punto de codigo, o 0 si es comun o no
 // se clasifica.
 static std::uint32_t script_of(std::uint32_t cp) noexcept;

private:
 struct Range { std::uint16_t first, last, value; };
 struct Ranges {
  std::vector<Range> r; // ordenados y sin solapes
  bool find(std::uint16_t g,std::uint16_t& v)const noexcept{
   auto it=std::upper_bound(r.begin(),r.end(),g,[](std::uint16_t x,const Range& e){return x<e.first;});
   if(it==r.begin())return false;
   --it;if(g>it->last)return false;
   v=std::uint16_t(it->value+(g-it->first));return true;
  }
  std::uint16_t klass(std::uint16_t g)const noexcept{ // clase 0 si no esta
   auto it=std::upper_bound(r.begin(),r.end(),g,[](std::uint16_t x,const Range& e){return x<e.first;});
   if(it==r.begin())return 0;
   --it;return g<=it->last?it->value:0;
  }
 };
 struct Value { std::int16_t a1{},p2{},a2{}; };
 struct PairRecord { std::uint16_t second; Value v; };
 struct Subtable {
  std::uint8_t format{};
  bool has_value2{};
  Ranges coverage;                 // glifo -> indice de cobertura (formato 1) o pertenencia
  std::vector<std::uint32_t> sets; // formato 1: inicio de cada conjunto en `pairs` (+ fin)
  std::vector<PairRecord> pairs;   // formato 1, cada conjunto ordenado por segundo glifo
  Ranges class1, class2;           // formato 2
  std::uint16_t class1_count{}, class2_count{};
  std::vector<Value> cells;        // formato 2, class1_count*class2_count
  bool match(std::uint16_t a,std::uint16_t b,Value& out)const noexcept;
 };
 struct Lookup { std::uint16_t flag{}; std::int32_t filter{-1}; std::vector<Subtable> subtables; };
 struct Script { std::uint32_t tag; std::vector<std::uint16_t> lookups; };

 bool skip(const Lookup&,std::uint16_t glyph)const noexcept;

 std::vector<std::uint64_t> kern_; // (primero<<16|segundo)<<16 | valor sin signo, ordenado
 std::vector<Lookup> lookups_;
 std::vector<Script> scripts_;
 Ranges glyph_class_, mark_class_;
 std::vector<Ranges> mark_sets_;
 bool malformed_{}, truncated_{};
 std::uint64_t ignored_at_load_{};

 friend struct KerningLoader;
};

namespace kerning_detail {
struct Bad {};
struct Reader {
 std::span<const std::uint8_t> b;
 void range(std::size_t at,std::size_t n)const{if(at>b.size()||n>b.size()-at)throw Bad{};}
 std::uint16_t u16(std::size_t at)const{range(at,2);return std::uint16_t((std::uint16_t(b[at])<<8)|b[at+1]);}
 std::int16_t s16(std::size_t at)const{return std::int16_t(u16(at));}
 std::uint32_t u32(std::size_t at)const{range(at,4);return (std::uint32_t(b[at])<<24)|(std::uint32_t(b[at+1])<<16)|(std::uint32_t(b[at+2])<<8)|b[at+3];}
 Reader at(std::size_t off)const{if(off>b.size())throw Bad{};return {b.subspan(off)};}
};
inline int value_size(std::uint16_t format) noexcept {
 int n=0;for(int bit=0;bit<8;++bit)n+=(format>>bit)&1;return n*2;
}
}

struct KerningLoader {
 using Reader=kerning_detail::Reader;
 using Bad=kerning_detail::Bad;
 Kerning& k;
 std::size_t pair_budget{Kerning::max_pairs}, cell_budget{Kerning::max_class_cells};

 static bool find_table(const Reader& r,std::uint32_t name,Reader& out){
  const auto count=r.u16(4);
  r.range(12,std::size_t(count)*16);
  bool found=false;
  for(std::size_t i=0;i<count;++i){
   const auto at=12+i*16;
   if(r.u32(at)!=name)continue;
   if(found)throw Bad{};
   const auto off=r.u32(at+8),len=r.u32(at+12);
   r.range(off,len);
   out=Reader{r.b.subspan(off,len)};found=true;
  }
  return found;
 }
 static Kerning::Ranges coverage(const Reader& r){
  Kerning::Ranges out;
  const auto format=r.u16(0);
  if(format==1){
   const auto n=r.u16(2);r.range(4,std::size_t(n)*2);
   out.r.reserve(n);
   for(std::uint16_t i=0;i<n;++i){
    const auto g=r.u16(4+std::size_t(i)*2);
    if(!out.r.empty()&&g<=out.r.back().last)throw Bad{}; // debe ir ordenada
    out.r.push_back({g,g,i});
   }
  } else if(format==2){
   const auto n=r.u16(2);r.range(4,std::size_t(n)*6);
   out.r.reserve(n);
   for(std::size_t i=0;i<n;++i){
    const auto first=r.u16(4+i*6),last=r.u16(6+i*6),start=r.u16(8+i*6);
    if(last<first||(!out.r.empty()&&first<=out.r.back().last))throw Bad{};
    if(std::uint32_t(start)+std::uint32_t(last-first)>0xFFFFu)throw Bad{};
    out.r.push_back({first,last,start});
   }
  } else throw Bad{};
  return out;
 }
 // ClassDef como rangos de clase constante (valor = clase, sin incremento):
 // se guarda un rango por glifo del formato 1 fusionando vecinos iguales.
 static Kerning::Ranges class_def(const Reader& r){
  Kerning::Ranges out;
  const auto format=r.u16(0);
  if(format==1){
   const auto start=r.u16(2),n=r.u16(4);r.range(6,std::size_t(n)*2);
   if(std::uint32_t(start)+n>0x10000u)throw Bad{};
   for(std::uint32_t i=0;i<n;++i){
    const auto g=std::uint16_t(start+i),c=r.u16(6+std::size_t(i)*2);
    if(!c)continue;
    if(!out.r.empty()&&out.r.back().value==c&&out.r.back().last+1u==g)out.r.back().last=g;
    else out.r.push_back({g,g,c});
   }
  } else if(format==2){
   const auto n=r.u16(2);r.range(4,std::size_t(n)*6);
   for(std::size_t i=0;i<n;++i){
    const auto first=r.u16(4+i*6),last=r.u16(6+i*6),c=r.u16(8+i*6);
    if(last<first||(!out.r.empty()&&first<=out.r.back().last))throw Bad{};
    if(c)out.r.push_back({first,last,c});
   }
  } else throw Bad{};
  return out;
 }
 Kerning::Value value(const Reader& r,std::size_t at,std::uint16_t format,bool first){
  Kerning::Value v{};
  std::size_t p=at;
  const auto field=[&](std::uint16_t bit)->std::int16_t{
   if(!(format&bit))return 0;
   const auto x=r.s16(p);p+=2;return x;
  };
  const auto xp=field(0x0001);field(0x0002);const auto xa=field(0x0004);field(0x0008);
  r.range(at,std::size_t(kerning_detail::value_size(format)));
  if(first){v.a1=xa;if(xp)++k.ignored_at_load_;}
  else {v.p2=xp;v.a2=xa;}
  return v;
 }
 static Kerning::Value merge(Kerning::Value a,const Kerning::Value& b){a.p2=b.p2;a.a2=b.a2;return a;}
 Kerning::Subtable pair_pos(const Reader& r){
  Kerning::Subtable s;
  s.format=std::uint8_t(r.u16(0));
  const auto vf1=r.u16(4),vf2=r.u16(6);
  if((vf1|vf2)&0xFF00)throw Bad{};
  s.has_value2=vf2!=0;
  const auto vs1=std::size_t(kerning_detail::value_size(vf1)),vs2=std::size_t(kerning_detail::value_size(vf2));
  s.coverage=coverage(r.at(r.u16(2)));
  if(s.format==1){
   const auto sets=r.u16(8);r.range(10,std::size_t(sets)*2);
   s.sets.reserve(std::size_t(sets)+1);
   for(std::size_t i=0;i<sets;++i){
    s.sets.push_back(std::uint32_t(s.pairs.size()));
    const auto set=r.at(r.u16(10+i*2));
    const auto n=set.u16(0);
    const auto rec=2+vs1+vs2;
    set.range(2,std::size_t(n)*rec);
    if(n>pair_budget){k.truncated_=true;throw Bad{};}
    pair_budget-=n;
    std::uint16_t prev=0;
    for(std::size_t j=0;j<n;++j){
     const auto at=2+j*rec;
     const auto second=set.u16(at);
     if(j&&second<=prev)throw Bad{}; // busqueda binaria: debe ir ordenado
     prev=second;
     s.pairs.push_back({second,merge(value(set,at+2,vf1,true),value(set,at+2+vs1,vf2,false))});
    }
   }
   s.sets.push_back(std::uint32_t(s.pairs.size()));
   // Cada indice de cobertura debe tener conjunto.
   for(const auto& e:s.coverage.r) if(std::size_t(e.value)+(e.last-e.first)>=sets)throw Bad{};
  } else if(s.format==2){
   s.class1=class_def(r.at(r.u16(8)));
   s.class2=class_def(r.at(r.u16(10)));
   s.class1_count=r.u16(12);s.class2_count=r.u16(14);
   const auto cells=std::size_t(s.class1_count)*s.class2_count;
   if(cells>cell_budget){k.truncated_=true;throw Bad{};}
   cell_budget-=cells;
   const auto rec=vs1+vs2;
   r.range(16,cells*rec);
   s.cells.reserve(cells);
   for(std::size_t c=0;c<cells;++c)
    s.cells.push_back(merge(value(r,16+c*rec,vf1,true),value(r,16+c*rec+vs1,vf2,false)));
  } else throw Bad{};
  return s;
 }
 void gdef(const Reader& file){
  Reader g{};
  try {
   if(!find_table(file,Kerning::tag('G','D','E','F'),g))return;
   const auto major=g.u16(0),minor=g.u16(2);
   if(major!=1)throw Bad{};
   if(const auto off=g.u16(4))k.glyph_class_=class_def(g.at(off));
   if(const auto off=g.u16(10))k.mark_class_=class_def(g.at(off));
   if(minor>=2) if(const auto off=g.u16(12)) {
    const auto sets=g.at(off);
    if(sets.u16(0)!=1)throw Bad{};
    const auto n=sets.u16(2);
    for(std::size_t i=0;i<n;++i)k.mark_sets_.push_back(coverage(sets.at(sets.u32(4+i*4))));
   }
  } catch(const Bad&) {k.glyph_class_={};k.mark_class_={};k.mark_sets_.clear();k.malformed_=true;}
 }
 void gpos(const Reader& file){
  Reader g{};
  try {
   if(!find_table(file,Kerning::tag('G','P','O','S'),g))return;
   if(g.u16(0)!=1)throw Bad{};
   const auto scripts=g.at(g.u16(4)),features=g.at(g.u16(6)),lookups=g.at(g.u16(8));
   const auto feature_count=features.u16(0);
   const auto lookup_count=lookups.u16(0);
   std::vector<std::int32_t> slot(lookup_count,-1); // indice de consulta -> posicion en lookups_
   const auto script_count=scripts.u16(0);
   for(std::size_t i=0;i<script_count&&i<512;++i){
    const auto stag=scripts.u32(2+i*6);
    const auto script=scripts.at(scripts.u16(6+i*6));
    const auto def=script.u16(0);
    if(!def)continue;
    const auto lang=script.at(def);
    std::vector<std::uint16_t> wanted;
    const auto n=lang.u16(4);
    for(std::size_t f=0;f<n;++f){
     const auto index=lang.u16(6+f*2);
     if(index>=feature_count)throw Bad{};
     if(features.u32(2+std::size_t(index)*6)!=Kerning::tag('k','e','r','n'))continue;
     const auto feature=features.at(features.u16(6+std::size_t(index)*6));
     const auto m=feature.u16(2);
     for(std::size_t l=0;l<m;++l){
      const auto li=feature.u16(4+l*2);
      if(li>=lookup_count)throw Bad{};
      wanted.push_back(li);
     }
    }
    std::sort(wanted.begin(),wanted.end());
    wanted.erase(std::unique(wanted.begin(),wanted.end()),wanted.end());
    Kerning::Script entry{stag,{}};
    for(const auto li:wanted){
     if(slot[li]==-2)continue; // ya descartada
     if(slot[li]<0){
      try {
       auto lookup=read_lookup(lookups.at(lookups.u16(2+std::size_t(li)*2)));
       if(lookup.subtables.empty()){slot[li]=-2;continue;}
       slot[li]=std::int32_t(k.lookups_.size());
       k.lookups_.push_back(std::move(lookup));
      } catch(const Bad&) {slot[li]=-2;k.malformed_=true;continue;}
     }
     entry.lookups.push_back(std::uint16_t(slot[li]));
    }
    if(!entry.lookups.empty())k.scripts_.push_back(std::move(entry));
   }
  } catch(const Bad&) {k.lookups_.clear();k.scripts_.clear();k.malformed_=true;}
 }
 Kerning::Lookup read_lookup(const Reader& l){
  Kerning::Lookup out;
  const auto type=l.u16(0);
  out.flag=l.u16(2);
  const auto n=l.u16(4);
  if(out.flag&0x0010){
   const auto set=l.u16(6+std::size_t(n)*2);
   if(set>=k.mark_sets_.size())throw Bad{};
   out.filter=set;
  }
  if(type!=2&&type!=9)return out; // no es de par: no aporta kerning
  for(std::size_t i=0;i<n;++i){
   auto sub=l.at(l.u16(6+i*2));
   if(type==9){
    if(sub.u16(0)!=1)throw Bad{};
    if(sub.u16(2)!=2)continue;
    sub=sub.at(sub.u32(4));
   }
   out.subtables.push_back(pair_pos(sub));
  }
  return out;
 }
 void kern(const Reader& file){
  Reader t{};
  std::vector<std::uint64_t> pairs;
  try {
   if(!find_table(file,Kerning::tag('k','e','r','n'),t))return;
   const bool apple=t.u16(0)==1&&t.u16(2)==0;
   if(!apple&&t.u16(0)!=0)throw Bad{};
   const std::uint32_t count=apple?t.u32(4):t.u16(2);
   std::size_t at=apple?8:4;
   for(std::uint32_t i=0;i<count&&i<64;++i){
    std::size_t length{},header{};std::uint8_t format{};bool usable{},replace{};
    if(apple){
     length=t.u32(at);const auto cov=t.u16(at+4);
     format=std::uint8_t(cov&0xFF);header=8;
     usable=!(cov&0xE000);replace=false;
    } else {
     length=t.u16(at+2);const auto cov=t.u16(at+4);
     format=std::uint8_t(cov>>8);header=6;
     usable=(cov&0x0001)&&!(cov&0x0006);replace=cov&0x0008;
    }
    if(format==0){
     const auto n=t.u16(at+header);
     const auto body=at+header+8;
     t.range(body,std::size_t(n)*6);
     if(usable){
      if(pairs.size()+n>Kerning::max_pairs){k.truncated_=true;throw Bad{};}
      std::vector<std::uint64_t> sub;sub.reserve(n);
      for(std::size_t p=0;p<n;++p){
       const auto key=(std::uint64_t(t.u16(body+p*6))<<16)|t.u16(body+p*6+2);
       sub.push_back((key<<16)|t.u16(body+p*6+4));
      }
      std::stable_sort(sub.begin(),sub.end(),[](std::uint64_t a,std::uint64_t b){return (a>>16)<(b>>16);});
      combine(pairs,sub,replace);
     }
     // La longitud de 16 bits se desborda en subtablas grandes: se usa el numero de pares.
     length=header+8+std::size_t(n)*6;
    }
    if(length<header)throw Bad{};
    at+=length;
   }
   k.kern_=std::move(pairs);
  } catch(const Bad&) {k.kern_.clear();k.malformed_=true;}
 }
 static void combine(std::vector<std::uint64_t>& acc,const std::vector<std::uint64_t>& sub,bool replace){
  std::vector<std::uint64_t> out;out.reserve(acc.size()+sub.size());
  std::size_t i=0,j=0;
  while(i<acc.size()||j<sub.size()){
   const auto ka=i<acc.size()?acc[i]>>16:~0ull,kb=j<sub.size()?sub[j]>>16:~0ull;
   if(j+1<sub.size()&&(sub[j+1]>>16)==kb){++j;continue;} // par repetido: vale el ultimo
   if(ka<kb){out.push_back(acc[i++]);}
   else if(kb<ka){out.push_back(sub[j++]);}
   else {
    const auto v=replace?std::int16_t(sub[j]&0xFFFF):std::int16_t(std::int16_t(acc[i]&0xFFFF)+std::int16_t(sub[j]&0xFFFF));
    out.push_back((ka<<16)|std::uint16_t(v));++i;++j;
   }
  }
  acc=std::move(out);
 }
};

inline std::shared_ptr<const Kerning> Kerning::read(std::span<const std::uint8_t> font) noexcept {
 try {
  auto k=std::make_shared<Kerning>();
  KerningLoader loader{*k};
  const kerning_detail::Reader r{font};
  try {r.range(0,12);} catch(const kerning_detail::Bad&) {k->malformed_=true;return k;}
  loader.gdef(r);
  loader.gpos(r);
  loader.kern(r);
  return k;
 } catch(...) {return nullptr;}
}

inline bool Kerning::Subtable::match(std::uint16_t a,std::uint16_t b,Value& out)const noexcept {
 std::uint16_t index{};
 if(!coverage.find(a,index))return false;
 if(format==1){
  if(std::size_t(index)+1>=sets.size())return false;
  const auto first=pairs.begin()+sets[index],last=pairs.begin()+sets[std::size_t(index)+1];
  const auto it=std::lower_bound(first,last,b,[](const PairRecord& p,std::uint16_t g){return p.second<g;});
  if(it==last||it->second!=b)return false;
  out=it->v;return true;
 }
 const auto c1=class1.klass(a),c2=class2.klass(b);
 if(c1>=class1_count||c2>=class2_count)return false;
 out=cells[std::size_t(c1)*class2_count+c2];
 return true;
}

inline bool Kerning::skip(const Lookup& l,std::uint16_t g)const noexcept {
 if(!(l.flag&0xFF1E))return false;
 const auto klass=glyph_class_.klass(g);
 if((l.flag&0x0002)&&klass==1)return true;
 if((l.flag&0x0004)&&klass==2)return true;
 if(klass==3){
  if(l.flag&0x0008)return true;
  if(l.filter>=0){std::uint16_t i{};return !mark_sets_[std::size_t(l.filter)].find(g,i);}
  if(const auto type=l.flag>>8)return mark_class_.klass(g)!=type;
 }
 return false;
}

inline Kerning::Source Kerning::apply(std::span<const std::uint16_t> glyphs,std::uint32_t script,std::span<std::int32_t> advance) const noexcept {
 const std::size_t n=std::min(glyphs.size(),advance.size());
 if(n<2)return Source::none;
 const Script* chosen=nullptr;
 for(const auto want:{script?script:tag('D','F','L','T'),tag('D','F','L','T'),tag('d','f','l','t'),tag('l','a','t','n')}){
  for(const auto& s:scripts_) if(s.tag==want){chosen=&s;break;}
  if(chosen)break;
 }
 if(chosen){
  for(const auto li:chosen->lookups){
   const auto& l=lookups_[li];
   std::size_t i=0;
   while(i<n){
    if(skip(l,glyphs[i])){++i;continue;}
    std::size_t j=i+1;
    while(j<n&&skip(l,glyphs[j]))++j;
    if(j>=n)break;
    std::size_t next=i+1;
    for(const auto& s:l.subtables){
     Value v{};
     if(!s.match(glyphs[i],glyphs[j],v))continue;
     advance[i]+=v.a1+v.p2;
     advance[j]+=v.a2-v.p2;
     next=s.has_value2?j+1:j;
     break;
    }
    i=next;
   }
  }
  return Source::gpos;
 }
 if(kern_.empty())return Source::none;
 for(std::size_t i=0;i+1<n;++i){
  const auto key=(std::uint64_t(glyphs[i])<<16)|glyphs[i+1];
  const auto it=std::lower_bound(kern_.begin(),kern_.end(),key,[](std::uint64_t e,std::uint64_t k){return (e>>16)<k;});
  if(it!=kern_.end()&&((*it)>>16)==key)advance[i]+=std::int16_t((*it)&0xFFFF);
 }
 return Source::kern_table;
}

inline std::uint32_t Kerning::script_of(std::uint32_t cp) noexcept {
 if((cp>='A'&&cp<='Z')||(cp>='a'&&cp<='z')||cp==0xAA||cp==0xBA||(cp>=0xC0&&cp<=0x24F&&cp!=0xD7&&cp!=0xF7)||
    (cp>=0x1E00&&cp<=0x1EFF)||(cp>=0x2C60&&cp<=0x2C7F)||(cp>=0xA720&&cp<=0xA7FF)||(cp>=0xFB00&&cp<=0xFB06)||(cp>=0xFF21&&cp<=0xFF3A)||(cp>=0xFF41&&cp<=0xFF5A))
  return tag('l','a','t','n');
 if((cp>=0x370&&cp<=0x3FF&&cp!=0x37E&&cp!=0x387)||(cp>=0x1F00&&cp<=0x1FFF))return tag('g','r','e','k');
 if((cp>=0x400&&cp<=0x52F)||(cp>=0x2DE0&&cp<=0x2DFF)||(cp>=0xA640&&cp<=0xA69F)||(cp>=0x1C80&&cp<=0x1C8F))return tag('c','y','r','l');
 if(cp>=0x531&&cp<=0x58F)return tag('a','r','m','n');
 if(cp>=0x591&&cp<=0x5FF)return tag('h','e','b','r');
 if((cp>=0x600&&cp<=0x6FF)||(cp>=0x750&&cp<=0x77F))return tag('a','r','a','b');
 if(cp>=0xE00&&cp<=0xE7F)return tag('t','h','a','i');
 if((cp>=0x10A0&&cp<=0x10FF)||(cp>=0x2D00&&cp<=0x2D2F))return tag('g','e','o','r');
 return 0;
}

}
