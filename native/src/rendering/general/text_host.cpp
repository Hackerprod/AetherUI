#include <atomic>
#include "text_host.h"
#include "../text/shaping/ot_shaper.h"
#include "../text/bidi/unicode_bidi.h"
#include "../text/emoji_props.h"
#include "../text/windows_fallback.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <new>

namespace aether::rendering::general {
namespace {
constexpr std::size_t max_faces = 64;
constexpr std::uint32_t space_mark = 0xFFFFFFFFu; // escritura de un espacio: corta el tramo de kerning
std::string lower(std::string_view s) {
 std::string out;out.reserve(s.size());
 for(unsigned char c:s)out.push_back(char(c>='A'&&c<='Z'?c+32:c));
 return out;
}
std::string_view trim(std::string_view s) noexcept {
 const auto strip=[](unsigned char c){return c==' '||c=='\t'||c=='"'||c=='\'';};
 while(!s.empty()&&strip(static_cast<unsigned char>(s.front())))s.remove_prefix(1);
 while(!s.empty()&&strip(static_cast<unsigned char>(s.back())))s.remove_suffix(1);
 return s;
}
// Redondeo "mitad hacia arriba", el mismo que usa ChromeLineMetrics en el host Direct2D.
double round_half_up(double v) noexcept {return std::floor(v+0.5);}
bool zero_width(std::uint32_t cp) noexcept {
 return cp==0x200B||cp==0x200C||cp==0x200D||cp==0xFEFF||cp==0x00AD||cp==0x2060||(cp<0x20&&cp!='\t'&&cp!='\n'&&cp!='\r')||cp==0x7F;
}
}
std::uint32_t decode_utf8(std::string_view s,std::size_t& i) noexcept {
 const auto b=[&](std::size_t k){return static_cast<unsigned char>(s[k]);};
 const unsigned char c=b(i);
 if(c<0x80){++i;return c;}
 int n=c>=0xF0&&c<0xF8?3:c>=0xE0?2:c>=0xC2&&c<0xE0?1:0;
 if(!n){++i;return 0xFFFD;}
 std::uint32_t cp=n==3?c&7u:n==2?c&15u:c&31u;
 for(int k=1;k<=n;++k){
  if(i+std::size_t(k)>=s.size()||(b(i+std::size_t(k))&0xC0)!=0x80){++i;return 0xFFFD;}
  cp=(cp<<6)|(b(i+std::size_t(k))&0x3Fu);
 }
 i+=std::size_t(n)+1;
 if(cp>0x10FFFF||(cp>=0xD800&&cp<=0xDFFF))return 0xFFFD;
 return cp;
}
namespace {
// Presentacion pedida para un caracter (UTS #51): 1 emoji (se prefiere una cara
// en color), -1 texto (una sin color), 0 sin preferencia. Manda el selector
// que le sigue; sin selector, Emoji_Presentation.
int emoji_preference(std::uint32_t cp,std::uint32_t next) noexcept {
 if(next==0xFE0E)return -1;
 if(next==0xFE0F)return 1;
 return text::emoji::presentation(cp)?1:0;
}
// Secuencias de emoji que solo una fuente en color sabe juntar con GSUB: con
// ZWJ, banderas, tonos de piel, teclas (U+20E3) y etiquetas. Una palabra con
// alguna de ellas pasa por el modelado aunque este apagado.
bool has_emoji_sequence(std::string_view s) noexcept {
 for(std::size_t i=0;i<s.size();) {
  const auto c=static_cast<unsigned char>(s[i]);
  if(c<0x80){++i;continue;}
  const auto cp=decode_utf8(s,i);
  if(cp==0x200D||cp==0x20E3||text::emoji::regional_indicator(cp)||text::emoji::skin_tone(cp)||text::emoji::tag_character(cp))return true;
 }
 return false;
}
}
std::uint64_t TextHost::next_generation() noexcept {
 static std::atomic<std::uint64_t> counter{0};
 return counter.fetch_add(1,std::memory_order_relaxed)+1;
}
TextHost::AddStatus TextHost::add_font(std::string_view family,int weight,std::vector<std::uint8_t> bytes,int style) {
 family=trim(family);
 if(family.empty()||family.size()>=64||weight<1||weight>1000||bytes.empty()||style<-1||style>2)return AddStatus::invalid;
 if(faces_.size()>=max_faces||bytes.size()>text::max_font_bytes)return AddStatus::limit;
 auto source=std::make_shared<const text::FontSource>(std::move(bytes),std::string(family));
 auto face=tt::ValidatedFace::create(source);
 if(!std::holds_alternative<std::shared_ptr<const tt::ValidatedFace>>(face))
  return std::get<tt::Error>(face)==tt::Error::out_of_memory?AddStatus::limit:AddStatus::unsupported;
 auto validated=std::get<std::shared_ptr<const tt::ValidatedFace>>(face);
 auto map=tt::UnicodeMap::create(validated);
 if(!std::holds_alternative<std::shared_ptr<const tt::UnicodeMap>>(map))return AddStatus::unsupported;
 auto vertical=tt::read_vertical_metrics(source->byte_view(),validated->units_per_em());
 if(!std::holds_alternative<tt::FontVerticalMetrics>(vertical))return AddStatus::unsupported;
 auto entry=std::make_unique<Face>();
 entry->family=lower(family);entry->weight=weight;entry->source=std::move(source);
 entry->face=std::move(validated);entry->map=std::get<std::shared_ptr<const tt::UnicodeMap>>(map);
 entry->vertical=std::get<tt::FontVerticalMetrics>(vertical);
 if(!entry->vertical.units_per_em)return AddStatus::unsupported;
 if(auto tables=tt::read_font_metrics(entry->source->byte_view());std::holds_alternative<tt::FontMetrics>(tables)) {
  entry->tables=std::get<tt::FontMetrics>(tables);entry->has_tables=true;
  // Altura x declarada en OS/2 (version >= 2), como Chrome y Firefox; sin ella,
  // la caja del glifo 'x' (lo de siempre).
  if(entry->tables.has_x_height)entry->x_height_units=double(entry->tables.x_height);
 }
 entry->variations=tt::VariationMap::read(entry->source->byte_view());
 entry->style=style>=0?style:!entry->has_tables?0:entry->tables.italic()?1:entry->tables.oblique()?2:0;
 cached_.reserve(faces_.size()+synthetic_.size()+1);
 faces_.push_back(std::move(entry));
 cached_.push_back(faces_.back().get());
 // Segoe UI Emoji entra con la cobertura de la reserva de DirectWrite, si no
 // se le dio otra: asi el modulo de Windows elige Emoji o Symbol como Direct2D.
 if(faces_.back()->family==text::windows_fallback::emoji_family&&!coverage_.count(faces_.back()->family)) {
  std::vector<CodeRange> ranges;
  for(const auto& r:text::windows_fallback::emoji_ranges)ranges.push_back({r.first,r.last});
  coverage_[faces_.back()->family]=std::move(ranges);
 }
 lines_.clear(); // otra cara puede cambiar la seleccion y el respaldo
 generation_=next_generation();
 return AddStatus::ok;
}
bool TextHost::add_alias(std::string_view alias,std::string_view family) {
 alias=trim(alias);family=trim(family);
 if(alias.empty()||family.empty()||alias.size()>=64||aliases_.size()>=256)return false;
 const auto target=lower(family);
 if(std::none_of(faces_.begin(),faces_.end(),[&](const auto& f){return f->family==target;}))return false;
 aliases_[lower(alias)]=target;
 lines_.clear(); // un alias puede cambiar la cara elegida
 generation_=next_generation();
 return true;
}
TextHost::Face* TextHost::select(std::string_view list,int weight,int style) noexcept {
 if(faces_.empty())return nullptr;
 try {
  const std::string* family=nullptr;std::string key;
  while(!list.empty()&&!family) {
   const auto comma=list.find(',');
   key=lower(trim(list.substr(0,comma)));
   list=comma==std::string_view::npos?std::string_view{}:list.substr(comma+1);
   if(key.empty())continue;
   if(const auto alias=aliases_.find(key);alias!=aliases_.end())family=&alias->second;
   else if(std::any_of(faces_.begin(),faces_.end(),[&](const auto& f){return f->family==key;}))family=&key;
  }
  const std::string& chosen=family?*family:faces_.front()->family;
  auto* best=best_face(chosen,weight,style);
  return best?best:faces_.front().get();
 } catch(...) {return faces_.front().get();}
}
namespace {
// Orden de pesos de CSS Fonts 4, 5.2 paso 4: devuelve true si `a` va antes que `b`
// para el peso pedido `w`.
bool weight_before(int w,int a,int b) noexcept {
 if(a==b)return false;
 if(a==w)return true;
 if(b==w)return false;
 // Rango de cada candidato en la secuencia de busqueda; dentro del rango,
 // el mas cercano a w primero.
 const auto rank=[w](int x)->int {
  if(w>=400&&w<=500){if(x>w&&x<=500)return 0;if(x<w)return 1;return 2;}
  if(w<400)return x<w?0:1;
  return x>w?0:1;
 };
 const int ra=rank(a),rb=rank(b);
 if(ra!=rb)return ra<rb;
 return std::abs(a-w)<std::abs(b-w);
}
}
TextHost::Face* TextHost::best_face(std::string_view family,int weight,int style) noexcept {
 // Paso 4a de CSS Fonts 4: el estilo antes que el peso.
 static constexpr int order[3][3]={{0,2,1},{1,2,0},{2,1,0}};
 const int wanted=style==1||style==2?style:0;
 Face* best=nullptr;
 for(const int candidate:order[wanted]) {
  for(const auto& f:faces_) if(f->family==family&&f->style==candidate)
   if(!best||weight_before(weight,f->weight,best->weight))best=f.get();
  if(best)break;
 }
 if(!best)return nullptr;
 // font-synthesis-style: auto. Solo se sintetiza a partir de una cara normal.
 const bool oblique=wanted!=0&&best->style==0;
 // font-synthesis-weight: auto, con el umbral de Chrome: se pide 600 o mas y
 // la cara elegida no llega a 600.
 const bool bold=weight>=600&&best->weight<600;
 return oblique||bold?synthetic_of(*best,oblique,bold):best;
}
double TextHost::synthetic_bold_radius(double size_px) noexcept {
 // Igual que la negrita falsa de Skia: un trazo de size*k alrededor del
 // contorno, con k de 1/24 a 9 px a 1/32 a 36 px (interpolado y fijo fuera).
 if(!(size_px>0)||!std::isfinite(size_px))return 0;
 const double t=std::clamp((size_px-9.0)/27.0,0.0,1.0);
 const double k=1.0/24+t*(1.0/32-1.0/24);
 return std::min(size_px*k/2,16.0);
}
TextHost::Face* TextHost::synthetic_of(Face& base,bool oblique,bool bold) noexcept {
 if(!oblique&&!bold)return &base;
 const int slot=oblique&&bold?2:bold?1:0;
 if(base.twins[slot])return base.twins[slot];
 try {
  auto twin=std::make_unique<Face>();
  twin->family=base.family;twin->weight=base.weight;twin->style=oblique?2:base.style;
  twin->synthetic_oblique=oblique;twin->synthetic_bold=bold;
  twin->source=base.source;twin->face=base.face;twin->map=base.map;twin->vertical=base.vertical;
  twin->x_height_units=base.x_height_units;twin->tables=base.tables;twin->has_tables=base.has_tables;
  twin->kerning=base.kerning;twin->kerning_read=base.kerning_read;twin->variations=base.variations;
  twin->color=base.color;twin->color_read=base.color_read;
  cached_.reserve(cached_.size()+1);
  synthetic_.push_back(std::move(twin));
  cached_.push_back(synthetic_.back().get());
  base.twins[slot]=synthetic_.back().get();
  return base.twins[slot];
 } catch(...) {return &base;} // sin memoria: la cara registrada, nunca nada
}
void TextHost::set_family_coverage(std::string_view family,std::vector<CodeRange> ranges) {
 const auto key=lower(trim(family));
 if(key.empty())return;
 std::sort(ranges.begin(),ranges.end(),[](const CodeRange& a,const CodeRange& b){return a.first<b.first;});
 if(ranges.empty())coverage_.erase(key);else coverage_[key]=std::move(ranges);
 lines_.clear();
 generation_=next_generation();
}
bool TextHost::serves(const Face& f,std::uint32_t cp)const noexcept {
 const auto it=coverage_.find(f.family);
 if(it==coverage_.end())return true;
 const auto& r=it->second;
 auto lo=std::size_t(0),hi=r.size();
 while(lo<hi){const auto mid=(lo+hi)/2;if(r[mid].last<cp)lo=mid+1;else hi=mid;}
 return lo<r.size()&&r[lo].first<=cp;
}
void TextHost::set_fallback_families(std::vector<std::string> families) {
 std::vector<std::string> clean;
 for(auto& f:families){auto t=lower(trim(f));if(!t.empty()&&t.size()<64&&clean.size()<64)clean.push_back(std::move(t));}
 if(clean==fallback_)return;
 fallback_=std::move(clean);
 lines_.clear();
 generation_=next_generation();
}
void TextHost::fallback_order(std::vector<Face*>& out,const Face& primary,std::string_view list,int style) {
 out.clear();
 // Peso con el que se busca en las otras familias: el de la cara primaria o,
 // si es una negrita sintetica, uno de negrita para que la reserva tambien lo sea.
 const int weight=primary.synthetic_bold?700:primary.weight;
 const auto add=[&](Face* f){if(f&&f!=&primary&&std::find(out.begin(),out.end(),f)==out.end())out.push_back(f);};
 const auto family=[&](std::string_view name){
  auto key=lower(trim(name));
  if(key.empty())return;
  if(const auto alias=aliases_.find(key);alias!=aliases_.end())key=alias->second;
  add(best_face(key,weight,style));
 };
 while(!list.empty()) {
  const auto comma=list.find(',');
  family(list.substr(0,comma));
  list=comma==std::string_view::npos?std::string_view{}:list.substr(comma+1);
 }
 for(const auto& f:fallback_)family(f);
 // Ultimo recurso, en orden de registro; con italic u oblique pedido, la cara
 // normal entra como su oblicua sintetica, y con negrita pedida, la ligera
 // como su negrita sintetica, como en la primera eleccion.
 for(const auto& f:faces_)add(synthetic_of(*f,style!=0&&f->style==0,weight>=600&&f->weight<600));
}
TextHost::LineMetrics TextHost::line_metrics(const Face& f,double size_px) noexcept {
 const double scale=size_px/double(f.vertical.units_per_em);
 return {round_half_up(f.vertical.ascent*scale),round_half_up(f.vertical.descent*scale),
         std::max(0.0,round_half_up(f.vertical.line_gap*scale))};
}
tt::DecorationMetrics TextHost::decoration_metrics(const Face& f,double size_px) noexcept {
 if(f.has_tables)return tt::decoration_metrics(f.tables,size_px);
 tt::FontMetrics m{};m.units_per_em=f.vertical.units_per_em;m.vertical=f.vertical;
 if(f.x_height_units>=0){m.has_x_height=true;m.x_height=std::int32_t(f.x_height_units);}
 return tt::decoration_metrics(m,size_px);
}
double TextHost::baseline_for(const LineMetrics& m,double pitch) noexcept {
 if(pitch<0)pitch=m.natural();
 return m.ascent+std::floor((pitch-(m.ascent+m.descent))/2);
}
std::uint32_t TextHost::lookup(Face& f,std::uint32_t cp) {
 if(const auto it=f.codepoints.find(cp);it!=f.codepoints.end())return it->second;
 std::uint32_t value=0;
 const auto found=f.map->lookup(cp);
 if(const auto* mapped=std::get_if<tt::Mapped>(&found)) if(mapped->glyph_id!=0)value=std::uint32_t(mapped->glyph_id)+1;
 if(f.codepoints.size()<200000)f.codepoints.emplace(cp,value);
 return value;
}
const TextHost::GlyphInfo& TextHost::glyph(Face& f,std::uint16_t id) {
 if(const auto it=f.glyphs.find(id);it!=f.glyphs.end())return it->second;
 GlyphInfo info;
 auto result=f.face->outline(id);
 if(auto* outline=std::get_if<std::shared_ptr<const tt::Outline>>(&result)) {
  info.outline=*outline;info.advance=(*outline)->metrics.advance;
  info.drawable=!(*outline)->segments.empty();info.ok=true;
 }
 return f.glyphs.emplace(id,std::move(info)).first->second;
}
void TextHost::set_kerning(bool on) noexcept {
 if(kerning_==on)return;
 kerning_=on;
 lines_.clear(); // las lineas colocadas dependen de los avances
 generation_=next_generation();
}
const tt::Kerning* TextHost::kerning_of(Face& f) noexcept {
 if(!f.kerning_read){f.kerning_read=true;f.kerning=tt::Kerning::read(f.source->byte_view());}
 return f.kerning&&!f.kerning->empty()?f.kerning.get():nullptr;
}
bool TextHost::color_glyph(Face& f,std::uint32_t cp,std::uint32_t next) {
 const auto* color=color_of(f);
 if(!color)return false;
 std::uint32_t id=0;
 if(tt::VariationMap::selector(next)&&f.variations) {
  const auto r=f.variations->find(cp,next);
  if(r.kind==tt::VariationMap::Kind::glyph)id=std::uint32_t(r.glyph)+1;
 }
 if(!id)id=lookup(f,cp);
 return id&&!color->layers(std::uint16_t(id-1)).empty();
}
const tt::ColorGlyphs* TextHost::color_of(Face& f) noexcept {
 if(!f.color_read) {
  f.color_read=true;
  try{f.color=tt::ColorGlyphs::read(f.source->byte_view());}catch(...){f.color=nullptr;}
 }
 return f.color.get();
}
void TextHost::set_shaping(bool on) noexcept {
 if(shaping_==on)return;
 shaping_=on;
 lines_.clear(); // las lineas colocadas dependen de los glifos y avances
 generation_=next_generation();
}
void TextHost::set_base_direction(BaseDirection d) noexcept {
 if(base_direction_==d)return;
 base_direction_=d;
 lines_.clear(); // el orden visual depende de la direccion base
 generation_=next_generation();
}
const text::shaping::ShapePlan& TextHost::plan_of(Face& f,std::uint32_t script,bool rtl) {
 namespace sh=text::shaping;namespace bidi=text::bidi;
 if(!f.layout)f.layout=std::make_shared<const sh::LayoutTables>(f.source->byte_view());
 const std::uint64_t key=std::uint64_t(script)|(kerning_?(std::uint64_t(1)<<32):0)|(rtl?(std::uint64_t(1)<<33):0);
 if(const auto it=f.plans.find(key);it!=f.plans.end())return *it->second;
 const std::uint32_t tags[1]={script};
 auto plan=std::make_shared<const sh::ShapePlan>(sh::make_plan(*f.layout,
  std::span<const std::uint32_t>(tags,script>sh::script_inherited?1u:0u),{},rtl,kerning_));
 return *f.plans.emplace(key,std::move(plan)).first->second;
}
// Modelado OpenType (T7.1). La cara de cada caracter se elige como en la ruta
// sin modelado (primaria, reserva, .notdef de la primaria), salvo que las marcas,
// los selectores de variacion, los unidores y los modificadores de emoji se
// quedan en la cara del caracter anterior si esta los tiene, para que el
// modelado los vea junto a su base. Cada tramo de una misma cara y escritura,
// cortado en los espacios, se modela entero.
TextHost::Line TextHost::shape_opentype(std::string_view utf8,Face& primary,double size_px,std::string_view family_list,int style) {
 namespace sh=text::shaping;namespace bidi=text::bidi;
 Line line;line.glyphs.reserve(utf8.size());
 std::vector<Face*> order;bool order_ready=false;
 const auto fallback=[&]()->const std::vector<Face*>&{
  if(!order_ready){fallback_order(order,primary,family_list,style);order_ready=true;}
  return order;
 };
 struct Item { char32_t cp; std::uint32_t cluster; Face* face; std::uint32_t script; bool attaches, invisible; };
 std::vector<Item> items;items.reserve(utf8.size());
 for(std::size_t i=0;i<utf8.size();) {
  const auto cluster=std::uint32_t(i);
  std::uint32_t cp=decode_utf8(utf8,i);
  if((cp<0x20&&cp!='\t'&&cp!='\n'&&cp!='\r')||cp==0x7F)continue;
  if(cp=='\t'||cp=='\n'||cp=='\r')cp=' ';
  // Un grupo es un caracter base y lo que se le une: marcas, selectores, ZWJ,
  // tonos de piel y etiquetas, y tambien el pictograma que sigue a un ZWJ y el
  // segundo indicador regional de una bandera (UAX #29, GB11 y GB12), para que
  // toda la secuencia de emoji salga de la misma cara.
  const bool after_zwj=!items.empty()&&items.back().cp==0x200D&&text::emoji::pictographic(cp);
  bool pairs_flag=false;
  if(text::emoji::regional_indicator(cp)){
   std::size_t run=0;for(auto k=items.size();k>0&&text::emoji::regional_indicator(items[k-1].cp);--k)++run;
   pairs_flag=run%2==1;
  }
  const bool attaches=sh::is_mark_category(sh::general_category(cp))||tt::VariationMap::selector(cp)||
   cp==0x200C||cp==0x200D||(cp>=0x1F3FB&&cp<=0x1F3FF)||(cp>=0xE0020&&cp<=0xE007F)||after_zwj||pairs_flag;
  const bool invisible=tt::VariationMap::selector(cp)||sh::is_default_ignorable(cp);
  items.push_back({char32_t(cp),cluster,nullptr,sh::script_of(cp),attaches,invisible});
 }
 // Cara de cada grupo (un caracter base y los que se le unen): la primera, en
 // el orden primaria y reserva, que tenga todos sus caracteres visibles, para
 // no partir una letra y sus marcas entre fuentes. Si ninguna los tiene todos,
 // se elige caracter a caracter.
 const auto covers=[&](Face& f,std::size_t from,std::size_t to){
  for(std::size_t k=from;k<to;++k)if(!items[k].invisible&&!lookup(f,items[k].cp))return false;
  return true;
 };
 for(std::size_t begin=0;begin<items.size();) {
  std::size_t end=begin+1;
  while(end<items.size()&&items[end].attaches)++end;
  Face* whole=nullptr;
  if(!items[begin].attaches) {
   // Presentacion pedida por el grupo (emoji: caras en color primero).
   const std::uint32_t next=begin+1<end?items[begin+1].cp:0;
   int pref=emoji_preference(items[begin].cp,next);
   bool sequence=text::emoji::regional_indicator(items[begin].cp);
   for(std::size_t k=begin+1;k<end;++k)if(items[k].cp==0x200D||items[k].cp==0x20E3||text::emoji::skin_tone(items[k].cp)||text::emoji::tag_character(items[k].cp))sequence=true;
   if(sequence&&!pref)pref=1;
   // Un caracter con su selector: cuenta el glifo que le toca; una secuencia
   // (la junta el GSUB de la fuente): cuenta que la cara tenga color.
   const auto colored=[&](Face& f){return sequence?color_of(f)!=nullptr:color_glyph(f,items[begin].cp,next);};
   const bool primary_covers=covers(primary,begin,end);
   if(primary_covers&&!(pref>0&&!colored(primary)))whole=&primary;
   else {
    // La pasada 2 olvida la cobertura de cada familia (set_family_coverage).
    for(int pass=pref?0:1;pass<3&&!whole;++pass)
     for(Face* candidate:fallback()) {
      if(pass<2&&!serves(*candidate,items[begin].cp))continue;
      if(pass==0&&colored(*candidate)!=(pref>0))continue;
      if(covers(*candidate,begin,end)){whole=candidate;break;}
     }
    if(!whole&&primary_covers)whole=&primary;
   }
  }
  for(std::size_t k=begin;k<end;++k) {
   const auto cp=items[k].cp;
   Face* face=whole;
   if(!face&&items[k].attaches&&k>0) {
    Face* previous=items[k-1].face;
    if(items[k].invisible||lookup(*previous,cp))face=previous;
   }
   if(!face&&lookup(primary,cp))face=&primary;
   for(int pass=0;pass<2&&!face;++pass)
    for(Face* candidate:fallback())if((pass||serves(*candidate,cp))&&lookup(*candidate,cp)){face=candidate;break;}
   if(!face) {
    // Sin glifo en ninguna cara: los invisibles se quedan con su vecino; el
    // resto sale como .notdef de la primaria y cuenta como ausente (salvo los
    // espacios, que el modelado sustituye por el espacio de la cara).
    face=items[k].invisible&&k>0?items[k-1].face:&primary;
    if(!items[k].invisible&&sh::general_category(cp)!=sh::gc_Zs)++line.missing;
   }
   items[k].face=face;
  }
  begin=end;
 }
 // Escritura de los caracteres comunes y heredados: la del anterior o, al
 // principio, la del siguiente.
 std::uint32_t last=sh::script_common;
 for(auto& it:items){if(it.script>sh::script_inherited)last=it.script;else if(last!=sh::script_common)it.script=last;}
 last=sh::script_common;
 for(auto it=items.rbegin();it!=items.rend();++it){if(it->script>sh::script_inherited)last=it->script;else if(it->script<=sh::script_inherited)it->script=last;}

 struct Source final : sh::GlyphSource {
  TextHost& host;Face& face;
  Source(TextHost& h,Face& f):host(h),face(f){}
  bool nominal_glyph(std::uint32_t u,std::uint32_t& g)const override {
   const auto id=host.lookup(face,u);
   if(!id||id>0x10000)return false;
   g=id-1;return true;
  }
  bool variation_glyph(std::uint32_t u,std::uint32_t vs,std::uint32_t& g)const override {
   if(!face.variations)return false;
   const auto r=face.variations->find(u,vs);
   if(r.kind==tt::VariationMap::Kind::glyph){g=r.glyph;return true;}
   if(r.kind==tt::VariationMap::Kind::default_glyph)return nominal_glyph(u,g);
   return false;
  }
 };
 // Bidireccionalidad (UAX #9, T7.2): la linea es un parrafo con la direccion
 // base del anfitrion (izquierda a derecha por defecto, la de CSS y DirectWrite).
 // Con base izquierda a derecha o la del primer fuerte solo hace falta si hay
 // algun caracter desde el hebreo en adelante: por debajo de U+0590 ninguno es
 // R, AL, AN ni un control de direccion. Con base derecha a izquierda, siempre.
 std::vector<std::uint8_t> levels;
 bool mixed=base_direction_==BaseDirection::rtl;
 if(!mixed)for(const auto& it:items)if(it.cp>=0x0590){mixed=true;break;}
 if(mixed) {
  std::vector<char32_t> cps;cps.reserve(items.size());
  for(const auto& it:items)cps.push_back(it.cp);
  const auto base=base_direction_==BaseDirection::rtl?bidi::direction::rtl:
                  base_direction_==BaseDirection::first_strong?bidi::direction::auto_ltr:bidi::direction::ltr;
  bidi::bidi_result resolved;
  if(bidi::resolve(cps,base,resolved)!=bidi::status::ok||
     bidi::line_levels(resolved,0,cps.size(),levels,bidi::removed_policy::keep)!=bidi::status::ok)levels.clear();
  mixed=false;
  for(const auto level:levels)if(level!=0){mixed=true;break;}
  if(!mixed)levels.clear();
 }
 const auto level_at=[&](std::size_t k)->std::uint8_t{return levels.empty()?0:levels[k];};

 // Tramos de una misma cara, escritura y nivel; los espacios van solos. Cada
 // tramo se modela en su direccion y sale ya en orden visual dentro de el.
 struct Run { std::size_t first, count; std::uint8_t level; };
 std::vector<Run> runs;std::vector<ShapedGlyph> glyphs;glyphs.reserve(items.size());
 std::vector<char32_t> text;std::vector<std::uint32_t> clusters;std::vector<sh::ShapedGlyph> shaped;
 for(std::size_t begin=0;begin<items.size();) {
  const auto is_space=[&](std::size_t k){return items[k].cp==U' '||items[k].cp==0x00A0;};
  std::size_t end=begin+1;
  if(!is_space(begin))
   while(end<items.size()&&!is_space(end)&&items[end].face==items[begin].face&&items[end].script==items[begin].script&&
         level_at(end)==level_at(begin))++end;
  Face& face=*items[begin].face;
  const auto level=level_at(begin);
  text.clear();clusters.clear();
  for(std::size_t k=begin;k<end;++k){text.push_back(items[k].cp);clusters.push_back(items[k].cluster);}
  const auto& plan=plan_of(face,items[begin].script,(level&1)!=0);
  const Source source(*this,face);
  const auto first=glyphs.size();
  if(sh::shape(*face.layout,source,plan,text,clusters,shaped)) {
   const double scale=size_px/double(face.vertical.units_per_em);
   for(const auto& g:shaped) {
    const auto id=std::uint16_t(g.glyph);
    const auto& info=glyph(face,id);
    const double advance=double(g.x_advance)*scale;
    glyphs.push_back({&face,id,g.cluster,advance,info.ok&&info.drawable,double(g.x_offset)*scale,double(g.y_offset)*scale});
    line.width+=advance;
   }
  }
  if(glyphs.size()>first)runs.push_back({first,glyphs.size()-first,level});
  begin=end;
 }
 if(levels.empty()){line.glyphs=std::move(glyphs);return line;}
 // Orden visual de los tramos (L2): se invierte cada secuencia de nivel k o mas,
 // de k = el mayor nivel hasta el menor impar.
 std::vector<std::uint8_t> run_levels;run_levels.reserve(runs.size());
 for(const auto& r:runs)run_levels.push_back(r.level);
 std::vector<std::uint32_t> visual;
 if(bidi::reorder_levels(run_levels,visual)!=bidi::status::ok||visual.size()!=runs.size()) {
  visual.resize(runs.size());
  for(std::size_t r=0;r<runs.size();++r)visual[r]=std::uint32_t(r);
 }
 line.glyphs.reserve(glyphs.size());
 for(const auto r:visual)
  line.glyphs.insert(line.glyphs.end(),glyphs.begin()+std::ptrdiff_t(runs[r].first),glyphs.begin()+std::ptrdiff_t(runs[r].first+runs[r].count));
 return line;
}
TextHost::Line TextHost::shape(std::string_view utf8,Face& primary,double size_px,std::string_view family_list,int style) {
 if(shaping_||has_emoji_sequence(utf8)) {
  if(shaped_generation_!=generation_){shaped_.clear();shaped_generation_=generation_;}
  auto& key=shaped_key_;key.clear();
  const auto raw=[&](const auto& v){key.append(reinterpret_cast<const char*>(&v),sizeof(v));};
  const Face* face=&primary;raw(face);raw(size_px);raw(style);
  key.append(family_list);key.push_back('\0');key.append(utf8);
  if(const auto it=shaped_.find(std::string_view(key));it!=shaped_.end()){++shaped_hits_;return it->second;}
  ++shaped_misses_;
  Line line=shape_opentype(utf8,primary,size_px,family_list,style);
  if(shaped_.size()>=max_shaped_lines)shaped_.clear();
  shaped_.emplace(key,line);
  return line;
 }
 Line line;line.glyphs.reserve(utf8.size());
 std::vector<std::uint32_t> scripts; // escritura de cada glifo, solo con kerning
 if(kerning_)scripts.reserve(utf8.size());
 std::vector<Face*> order;bool order_ready=false; // reserva, calculada solo si hace falta
 const auto fallback=[&]()->const std::vector<Face*>&{
  if(!order_ready){fallback_order(order,primary,family_list,style);order_ready=true;}
  return order;
 };
 const auto set_glyph=[&](ShapedGlyph& g,Face* face,std::uint16_t id)->bool{
  const auto& info=glyph(*face,id);
  if(!info.ok)return false;
  const double advance=double(info.advance)*size_px/double(face->vertical.units_per_em);
  line.width+=advance-g.advance;
  g.face=face;g.glyph=id;g.advance=advance;g.drawable=info.drawable;
  return true;
 };
 std::uint32_t base=0;bool has_base=false; // caracter del ultimo glifo, para los selectores
 for(std::size_t i=0;i<utf8.size();) {
  const auto cluster=std::uint32_t(i);
  std::uint32_t cp=decode_utf8(utf8,i);
  if(tt::VariationMap::selector(cp)) {
   // No se pinta ni cuenta como ausente: elige la forma del caracter anterior.
   if(has_base&&!line.glyphs.empty()) {
    auto& g=line.glyphs.back();
    const auto here=g.face->variations?g.face->variations->find(base,cp):tt::VariationMap::Result{};
    if(here.kind==tt::VariationMap::Kind::glyph)set_glyph(g,g.face,here.glyph);
    else if(here.kind==tt::VariationMap::Kind::none)
     for(std::size_t c=0;c<=fallback().size();++c) {
      Face* other=c==0?&primary:fallback()[c-1];
      if(other==g.face||!other->variations||(c>0&&!serves(*other,base)))continue;
      const auto r=other->variations->find(base,cp);
      if(r.kind==tt::VariationMap::Kind::none)continue;
      std::uint16_t id=r.glyph;
      if(r.kind==tt::VariationMap::Kind::default_glyph){const auto mapped=lookup(*other,base);if(!mapped)continue;id=std::uint16_t(mapped-1);}
      if(set_glyph(g,other,id))break;
     }
   }
   has_base=false; // un segundo selector seguido no aplica
   continue;
  }
  if(zero_width(cp))continue;
  if(cp=='\t'||cp=='\n'||cp=='\r')cp=' ';
  Face* face=&primary;std::uint32_t id=lookup(primary,cp);
  std::uint32_t next=0;
  if(i<utf8.size()){std::size_t j=i;next=decode_utf8(utf8,j);}
  const int pref=emoji_preference(cp,next);
  if(id&&pref>0&&!color_glyph(primary,cp,next)) {
   // Un emoji que la primaria solo tiene en monocromo sale de una cara de la
   // reserva que lo tenga en color, si la hay (como Chrome); si no, el de la primaria.
   for(Face* candidate:fallback())
    if(candidate!=&primary&&serves(*candidate,cp)&&color_glyph(*candidate,cp,next)){face=candidate;id=lookup(*candidate,cp);break;}
  }
  if(!id) {
   // Reserva: para un emoji, primero las caras que lo tienen en color (y para
   // U+FE0E las que lo tienen sin color), en el orden de la reserva; despues
   // cualquiera. Sin preferencia, el orden de la reserva decide, y el glifo de
   // esa cara sale en color si lo tiene (como DirectWrite).
   // La pasada 2 olvida la cobertura de cada familia (set_family_coverage).
   for(int pass=pref?0:1;pass<3&&!id;++pass)
    for(Face* candidate:fallback()) {
     if(pass<2&&!serves(*candidate,cp))continue;
     if(pass==0&&color_glyph(*candidate,cp,next)!=(pref>0))continue;
     if(const auto other=lookup(*candidate,cp)){face=candidate;id=other;break;}
    }
  }
  if(!id&&cp==0x00A0){id=lookup(primary,' ');}
  bool missing=false;
  if(!id){missing=true;id=1;} // .notdef de la cara primaria
  const auto* info=&glyph(*face,std::uint16_t(id-1));
  if(!info->ok&&!missing){missing=true;face=&primary;info=&glyph(primary,0);}
  if(missing)++line.missing;
  has_base=!missing&&info->ok;base=cp;
  if(!info->ok)continue;
  const double advance=double(info->advance)*size_px/double(face->vertical.units_per_em);
  line.glyphs.push_back({face,std::uint16_t(missing?0:id-1),cluster,advance,info->drawable});
  line.width+=advance;
  if(kerning_)scripts.push_back(cp==' '||cp==0x00A0?space_mark:tt::Kerning::script_of(cp));
 }
 if(kerning_&&line.glyphs.size()>=2)apply_kerning(line,scripts,size_px);
 return line;
}
void TextHost::apply_kerning(Line& line,std::vector<std::uint32_t>& scripts,double size_px) {
 // Lo comun (cifras, signos) toma la escritura del tramo: la anterior, o la
 // siguiente al principio de la linea. Los espacios cortan el tramo y no se
 // ajustan: el motor mide cada palabra por separado y suma los espacios, asi
 // que un par con espacio haria que la linea pintada no midiera lo medido.
 std::uint32_t last=0;
 for(auto& s:scripts){if(s==space_mark)continue;if(s)last=s;else s=last;}
 last=0;
 for(auto it=scripts.rbegin();it!=scripts.rend();++it){if(*it==space_mark)continue;if(*it)last=*it;else *it=last;}
 std::vector<std::uint16_t> ids;std::vector<std::int32_t> delta;
 for(std::size_t begin=0;begin<line.glyphs.size();) {
  std::size_t end=begin+1;
  Face* face=line.glyphs[begin].face;
  if(scripts[begin]!=space_mark)
   while(end<line.glyphs.size()&&line.glyphs[end].face==face&&scripts[end]==scripts[begin])++end;
  if(end-begin>=2) if(const auto* k=kerning_of(*face)) {
   ids.clear();delta.assign(end-begin,0);
   for(std::size_t g=begin;g<end;++g)ids.push_back(line.glyphs[g].glyph);
   k->apply(ids,scripts[begin],delta);
   const double scale=size_px/double(face->vertical.units_per_em);
   for(std::size_t g=begin;g<end;++g) if(delta[g-begin]) {
    const double d=double(delta[g-begin])*scale;
    line.glyphs[g].advance+=d;line.width+=d;
   }
  }
  begin=end;
 }
}
namespace {
// Negrita sintetica: union de la forma desplazada a las cuatro esquinas de un
// cuadrado de lado 2r, con el mismo rasterizador y fases de 1/64 de pixel. En
// un pixel atravesado por un solo borde la cobertura es lineal en el
// desplazamiento, asi que su maximo en el cuadrado esta en una esquina: el
// maximo de las cuatro mascaras es la forma engrosada r por cada lado (lo que
// hace el trazo de la negrita falsa de Skia), salvo en trazos mas finos que un
// pixel. La mascara crece; el avance no cambia, igual que en Chrome. Si algo
// falla, la mascara sin engrosar.
std::shared_ptr<const text::GlyphMaskA8> bold_mask(const std::shared_ptr<const tt::Outline>& outline,
  const std::shared_ptr<const text::FontInstance>& font,unsigned phase_x,double r) noexcept {
 const auto plain=[&]()->std::shared_ptr<const text::GlyphMaskA8>{
  auto raster=tt::rasterize(outline,font,phase_x,0);
  if(auto* output=std::get_if<tt::RasterOutput>(&raster))return output->mask;
  return nullptr;
 };
 const int step=int(std::lround(r*64));
 if(step<=0)return plain();
 try {
  struct Shifted { std::shared_ptr<const text::GlyphMaskA8> mask; int dx,dy; };
  Shifted parts[4];int count=0;
  for(const int sy:{-step,step})for(const int sx:{-step,step}) {
   const int tx=int(phase_x)+sx,ty=sy; // en 1/64 de pixel; y hacia abajo
   const int ix=tx>=0?tx/64:-((63-tx)/64),iy=ty>=0?ty/64:-((63-ty)/64);
   auto raster=tt::rasterize(outline,font,unsigned(tx-ix*64),unsigned(ty-iy*64));
   auto* output=std::get_if<tt::RasterOutput>(&raster);
   // Demasiado grande: va por baldosas (mask_tiles), que tambien engrosan.
   if(!output)return std::get<tt::RasterError>(raster)==tt::RasterError::budget_exceeded?nullptr:plain();
   parts[count++]={output->mask,ix,iy};
  }
  // Caja comun en pixeles de dispositivo (x a la derecha, y hacia abajo).
  long left=0,top=0,right=0,bottom=0;bool any=false;
  for(int i=0;i<count;++i){const auto& m=*parts[i].mask;if(!m.width)continue;
   const long l=long(m.bearing_left)+parts[i].dx,t=-long(m.bearing_top)+parts[i].dy;
   if(!any){left=l;top=t;right=l+long(m.width);bottom=t+long(m.height);any=true;}
   else{left=std::min(left,l);top=std::min(top,t);right=std::max(right,l+long(m.width));bottom=std::max(bottom,t+long(m.height));}}
  if(!any)return parts[0].mask;
  const auto w=std::uint32_t(right-left),h=std::uint32_t(bottom-top);
  if(w>2048||h>2048)return nullptr;
  std::vector<std::uint8_t> bytes(std::size_t(w)*h,0);
  for(int i=0;i<count;++i){const auto& m=*parts[i].mask;if(!m.width)continue;
   const long ox=long(m.bearing_left)+parts[i].dx-left,oy=-long(m.bearing_top)+parts[i].dy-top;
   for(std::uint32_t y=0;y<m.height;++y)for(std::uint32_t x=0;x<m.width;++x){
    auto& out=bytes[std::size_t(oy+long(y))*w+std::size_t(ox+long(x))];
    out=std::max(out,m.bytes[std::size_t(y)*m.stride+x]);}}
  return std::make_shared<const text::GlyphMaskA8>(font,parts[0].mask->glyph_id,font->raster_flags,phase_x,0u,w,h,w,
   std::int32_t(left),std::int32_t(-top),std::move(bytes));
 } catch(...) {return plain();}
}
}
std::shared_ptr<const text::FontInstance> TextHost::instance(Face& f,std::int32_t size_26_6) {
 if(const auto it=f.instances.find(size_26_6);it!=f.instances.end()){it->second.used=frame_;return it->second.font;}
 // Salvaguarda dentro de un cuadro con muchisimos tamanos: vacia esta cara.
 // Es seguro a mitad de cuadro porque la instancia nueva es otro objeto y la
 // clave de mascara del nucleo incluye la instancia.
 if(f.instances.size()>=1024){
  for(const auto& [k,m]:f.masks)mask_bytes_-=m.bytes;
  f.instances.clear();f.masks.clear();lines_.clear();
 }
 auto font=std::make_shared<const text::FontInstance>(f.source,0u,size_26_6,tt::q1_unhinted|(f.synthetic_oblique?tt::q1_synthetic_oblique:0u)|(f.synthetic_bold?tt::q1_synthetic_bold:0u));
 f.instances.emplace(size_26_6,Face::CachedInstance{font,frame_});
 return font;
}
std::shared_ptr<const text::GlyphMaskA8> TextHost::mask(Face& f,const std::shared_ptr<const text::FontInstance>& font,std::uint16_t id,unsigned phase_x) {
 const std::uint64_t key=(std::uint64_t(std::uint32_t(font->size_26_6))<<24)|(std::uint64_t(id)<<8)|(phase_x&63u);
 if(const auto it=f.masks.find(key);it!=f.masks.end()){it->second.used=frame_;return it->second.mask;}
 const auto& info=glyph(f,id);
 std::shared_ptr<const text::GlyphMaskA8> result;
 if(info.ok&&info.outline) {
  if(f.synthetic_bold)result=bold_mask(info.outline,font,phase_x&63u,synthetic_bold_radius(double(font->size_26_6)/64));
  else {
   auto raster=tt::rasterize(info.outline,font,phase_x&63u,0);
   if(auto* output=std::get_if<tt::RasterOutput>(&raster))result=output->mask;
  }
 }
 const std::size_t bytes=(result?result->bytes.size():0)+128;
 mask_bytes_+=bytes;
 f.masks.emplace(key,Face::CachedMask{result,frame_,bytes});
 return result;
}
bool TextHost::mask_tiles(Face& f,const std::shared_ptr<const text::FontInstance>& font,std::uint16_t id,unsigned phase_x,
                          tt::RasterWindow visible,std::vector<std::shared_ptr<const text::GlyphMaskA8>>& out) {
 const auto& info=glyph(f,id);
 if(!info.ok||!info.outline)return false;
 phase_x&=63u;
 const auto outline=info.outline;
 auto box=tt::raster_box(*outline,*font,phase_x,0);
 if(box.right<=box.left)return false;
 // Negrita sintetica: la union de cuatro copias, como en bold_mask.
 const int step=f.synthetic_bold?int(std::lround(synthetic_bold_radius(double(font->size_26_6)/64)*64)):0;
 const int grow=(step+63)/64;
 box.left-=grow;box.top-=grow;box.right+=grow;box.bottom+=grow;
 const int columns=(box.right-box.left+glyph_tile-1)/glyph_tile,rows=(box.bottom-box.top+glyph_tile-1)/glyph_tile;
 if(std::int64_t(columns)*rows>=65535)return false;
 const auto cell=[](std::int64_t at,std::int64_t origin){return (at-origin)/glyph_tile;};
 const std::int64_t l=std::max(visible.left,box.left),t=std::max(visible.top,box.top),r=std::min(visible.right,box.right),b=std::min(visible.bottom,box.bottom);
 if(l>=r||t>=b)return true; // no se ve nada de ella
 const int c0=int(cell(l,box.left)),c1=int(cell(r-1,box.left)),r0=int(cell(t,box.top)),r1=int(cell(b-1,box.top));
 const auto key=[&](int row,int column){return (std::uint64_t(row)*std::uint64_t(columns)+std::uint64_t(column)+1)<<44|
  (std::uint64_t(std::uint32_t(font->size_26_6))<<24)|(std::uint64_t(id)<<8)|phase_x;};
 for(int row=r0;row<=r1;++row) {
  // Las que faltan de esta fila, de la primera a la ultima, de una pasada.
  int first=c1+1,last=c0-1;
  for(int c=c0;c<=c1;++c)if(!f.masks.contains(key(row,c))){first=std::min(first,c);last=c;}
  if(first<=last) {
   const tt::RasterWindow band{box.left+first*glyph_tile,box.top+row*glyph_tile,
    std::min(box.right,box.left+(last+1)*glyph_tile),std::min(box.bottom,box.top+(row+1)*glyph_tile)};
   const std::size_t w=std::size_t(band.right-band.left),h=std::size_t(band.bottom-band.top);
   std::vector<std::uint8_t> bytes;
   for(int copy=0;copy<(step?4:1);++copy) {
    const int tx=int(phase_x)+(step?(copy&1?step:-step):0),ty=step?(copy&2?step:-step):0;
    const int ix=tx>=0?tx/64:-((63-tx)/64),iy=ty>=0?ty/64:-((63-ty)/64);
    auto raster=tt::rasterize_window(outline,font,unsigned(tx-ix*64),unsigned(ty-iy*64),{band.left-ix,band.top-iy,band.right-ix,band.bottom-iy});
    auto* output=std::get_if<tt::RasterOutput>(&raster);
    if(!output)return false;
    if(bytes.empty())bytes=output->mask->bytes;
    else for(std::size_t k=0;k<bytes.size();++k)bytes[k]=std::max(bytes[k],output->mask->bytes[k]);
   }
   for(int c=first;c<=last;++c) {
    if(f.masks.contains(key(row,c)))continue;
    const std::size_t x0=std::size_t(c-first)*glyph_tile,tw=std::min<std::size_t>(glyph_tile,w-x0);
    std::vector<std::uint8_t> part(tw*h);bool ink=false;
    for(std::size_t y=0;y<h;++y)for(std::size_t x=0;x<tw;++x){const auto v=bytes[y*w+x0+x];part[y*tw+x]=v;ink=ink||v;}
    std::shared_ptr<const text::GlyphMaskA8> mask; // sin tinta: se guarda que no hay nada
    if(ink)mask=std::make_shared<const text::GlyphMaskA8>(font,std::uint32_t(id)|std::uint32_t(row*columns+c+1)<<16,font->raster_flags,phase_x,0u,
     std::uint32_t(tw),std::uint32_t(h),std::uint32_t(tw),band.left+int(x0),-band.top,std::move(part));
    const std::size_t size=(mask?mask->bytes.size():0)+128;
    mask_bytes_+=size;f.masks.emplace(key(row,c),Face::CachedMask{std::move(mask),frame_,size});
   }
  }
  for(int c=c0;c<=c1;++c){auto& kept=f.masks.at(key(row,c));kept.used=frame_;if(kept.mask)out.push_back(kept.mask);}
 }
 return true;
}
std::size_t TextHost::cached_instances() const noexcept {
 std::size_t n=0;
 for(const auto* face:cached_)n+=face->instances.size();
 return n;
}
void TextHost::trim_caches() noexcept {
 // Solo entre frames: dentro de un frame cada clave de mascara debe resolver
 // siempre al mismo objeto, porque el rasterizador rechaza claves duplicadas.
 for(auto it=lines_.begin();it!=lines_.end();)it=it->second.used+1<frame_?lines_.erase(it):std::next(it);
 if(mask_bytes_>mask_limit_||cached_instances()>instance_limit_) {
  try {evict();}
  catch(...) {
   // Sin memoria para ordenar: se vuelve al vaciado total de antes.
   for(auto* face:cached_){face->masks.clear();face->instances.clear();}
   mask_bytes_=0;lines_.clear();++evictions_;
  }
 }
 ++frame_;
}
void TextHost::evict() {
 // Uso efectivo de cada mascara: su ultimo uso directo o el de una linea
 // conservada que la usa (una linea reutilizada no vuelve a pedir mascaras).
 std::unordered_map<const void*,std::uint64_t> line_use;
 for(const auto& [key,line]:lines_)for(const auto& m:line.masks){auto& u=line_use[m.get()];u=std::max(u,line.used);}
 struct Entry { std::uint64_t used; std::size_t face; std::uint64_t key; std::size_t bytes; };
 std::vector<Entry> masks;
 std::vector<Entry> instances; // key = size_26_6, bytes = suma de sus mascaras
 for(std::size_t f=0;f<cached_.size();++f) {
  auto& face=*cached_[f];
  std::unordered_map<std::int32_t,std::pair<std::uint64_t,std::size_t>> per_size;
  for(auto& [key,m]:face.masks) {
   std::uint64_t used=m.used;
   if(const auto it=line_use.find(m.mask.get());it!=line_use.end())used=std::max(used,it->second);
   m.used=used;
   masks.push_back({used,f,key,m.bytes});
   auto& s=per_size[std::int32_t(key>>24&0xfffff)];s.first=std::max(s.first,used);s.second+=m.bytes;
  }
  for(auto& [size,inst]:face.instances) {
   std::uint64_t used=inst.used;std::size_t bytes=0;
   if(const auto it=per_size.find(size);it!=per_size.end()){used=std::max(used,it->second.first);bytes=it->second.second;}
   inst.used=used;
   instances.push_back({used,f,std::uint64_t(std::uint32_t(size)),bytes});
  }
 }
 const auto older=[](const Entry& a,const Entry& b){return a.used!=b.used?a.used<b.used:a.face!=b.face?a.face<b.face:a.key<b.key;};
 std::sort(instances.begin(),instances.end(),older);
 std::sort(masks.begin(),masks.end(),older);
 PointerSet gone;
 const auto drop_mask=[&](Face& face,std::unordered_map<std::uint64_t,Face::CachedMask>::iterator it) {
  if(it->second.mask)gone.insert(it->second.mask.get());
  mask_bytes_-=it->second.bytes;
  face.masks.erase(it);
 };
 // Instancias por numero: cada una se lleva sus mascaras, cuya clave incluye
 // el tamano y cuyo objeto apunta a la instancia.
 std::size_t count=instances.size();
 const std::size_t instance_target=instance_limit_/4*3;
 for(const auto& e:instances) {
  if(count<=instance_target)break;
  auto& face=*cached_[e.face];
  const auto size=std::int32_t(std::uint32_t(e.key));
  for(auto it=face.masks.begin();it!=face.masks.end();)
   if(std::int32_t(it->first>>24&0xfffff)==size){auto next=std::next(it);drop_mask(face,it);it=next;}else ++it;
  face.instances.erase(size);--count;
 }
 // Mascaras por bytes, de la menos usada recientemente a la mas.
 const std::size_t mask_target=mask_limit_/4*3;
 for(const auto& e:masks) {
  if(mask_bytes_<=mask_target)break;
  auto& face=*cached_[e.face];
  if(const auto it=face.masks.find(e.key);it!=face.masks.end())drop_mask(face,it);
 }
 // Lineas que usan algo desalojado: fuera, para no mezclar el objeto viejo
 // con el que se rasterice de nuevo bajo la misma clave.
 if(gone.size()) {
  for(auto it=lines_.begin();it!=lines_.end();) {
   bool stale=false;
   for(const auto& m:it->second.masks)if(gone.contains(m.get())){stale=true;break;}
   it=stale?lines_.erase(it):std::next(it);
  }
 }
 ++evictions_;
}
const TextHost::PlacedLine* TextHost::find_line(std::string_view key) noexcept {
 const auto it=lines_.find(key);
 if(it==lines_.end())return nullptr;
 it->second.used=frame_;
 return &it->second;
}
void TextHost::keep_line(std::string_view key,PlacedLine line) {
 if(lines_.size()>=max_placed_lines)return;
 line.used=frame_;
 lines_.insert_or_assign(std::string(key),std::move(line));
}
aether_text_metrics_t TextHost::measure(const char* text,const aether_computed_style_t* style,float used_line_height,float max_width) noexcept {
 aether_text_metrics_t out{0,0,0};
 if(!style)return out;
 try {
  const char* used=style->font_used_family;
  const auto family=used[0]?std::string_view(used,strnlen(used,sizeof(style->font_used_family)))
                           :std::string_view(style->font_family,strnlen(style->font_family,sizeof(style->font_family)));
  const double size=std::isfinite(style->font_size)&&style->font_size>0?double(style->font_size):16.0;
  auto* face=select(family,style->font_weight);
  if(!face) {
   // Sin fuentes: metrica sintetica estable para que el layout no colapse.
   const double pitch=used_line_height>=0?double(used_line_height):std::round(size*1.2);
   out.width=float(text?double(std::strlen(text))*size*0.5:0.0);out.height=float(pitch);out.baseline=float(std::round(size*0.8)+std::floor((pitch-std::round(size))/2));
   return out;
  }
  const auto metrics=line_metrics(*face,size);
  const double pitch=used_line_height>=0&&std::isfinite(used_line_height)?double(used_line_height):metrics.natural();
  double width=0;std::size_t lines=1;
  if(text&&*text) {
   const std::string_view view(text);
   auto line=shape(view,*face,size,family);
   width=line.width;
   if(max_width>0&&std::isfinite(max_width)&&width>double(max_width)) {
    // Ajuste codicioso por espacios, solo para el contrato heredado con ancho
    // maximo. La ruta general del motor mide tokens con max_width 0.
    double current=0,widest=0,word=0,space=0;
    for(const auto& g:line.glyphs) {
     const bool is_space=view[g.cluster]==' '||view[g.cluster]=='\t'||view[g.cluster]=='\n';
     if(is_space) {
      if(current>0&&current+space+word>double(max_width)){widest=std::max(widest,current);current=word;++lines;}
      else current+=(current>0?space:0)+word;
      word=0;space=g.advance;
     } else word+=g.advance;
    }
    if(word>0) {
     if(current>0&&current+space+word>double(max_width)){widest=std::max(widest,current);current=word;++lines;}
     else current+=(current>0?space:0)+word;
    }
    width=std::max(widest,current);
   }
  }
  out.width=float(std::min(width,65536.0));
  out.height=float(double(lines)*pitch);
  out.baseline=float(baseline_for(metrics,pitch));
  return out;
 } catch(...) {return out;}
}
bool TextHost::font_metrics(const aether_computed_style_t* style,aether_font_metrics_t* out) noexcept {
 if(!style||!out)return false;
 try {
  const char* used=style->font_used_family;
  const auto family=used[0]?std::string_view(used,strnlen(used,sizeof(style->font_used_family)))
                           :std::string_view(style->font_family,strnlen(style->font_family,sizeof(style->font_family)));
  auto* face=select(family,style->font_weight);
  if(!face||!(style->font_size>0))return false;
  const double size=double(style->font_size);
  const auto metrics=line_metrics(*face,size);
  if(face->x_height_units<0) {
   face->x_height_units=0;
   if(const auto id=lookup(*face,'x')) {
    const auto& info=glyph(*face,std::uint16_t(id-1));
    if(info.ok&&info.outline)face->x_height_units=std::max(0.0,double(info.outline->bounds.y_max));
   }
  }
  out->ascent=float(metrics.ascent);out->descent=float(metrics.descent);
  out->x_height=float(face->x_height_units*size/double(face->vertical.units_per_em));
  return true;
 } catch(...) {return false;}
}
}
