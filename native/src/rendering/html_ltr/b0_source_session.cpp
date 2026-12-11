#include "b0_source_session.h"
#include "image_registry.h"
#include "../../style_runtime/dom_stylesheet.h"
#include "../../css/style_c_export.h"
#include "../../css/border_radii.h"
#include "session_validation.h"
#include "admission.h"
#include "measure_bridge.h"
#include "paint_finalize.h"
#include "raster_coordinate.h"
#include "control_presentation.h"
#include "b2_session_provenance.h"
#include "../../layout/inline_text.h"
#include "../../layout/form_controls.h"
#include "../../layout/layout_internal.h"
#include "../preparation/native_command_source.h"
#include <map>
#include <set>
#include <optional>
#include <thread>
namespace aether::rendering::html_ltr {
using namespace session_validation;

/* Ciclo 25 (Cambio 6): paseo de hilado de capitalize por IFC
   (D-CAP-THREAD, plan §0.4.1). Misma forma que el Cambio 5, con las reglas
   B2 de D8 (el camino B0 usa append_inline_node): solo-blancos actualiza
   el estado; out-of-flow se ignora sin tocar el estado; bloque resetea
   tras él y su contenido es su propio IFC; comentario/texto vacío no
   actualizan. El colapso es el legacy de collect_source_units (la trampa
   solo compara en el camino no-B2): espacio = ' ', '\r', '\n' (con salto
   de '\n' tras '\r'); la racha colapsada se atribuye al owner del primer
   espacio y solo se emite si hay contenido previo en el segmento. */
template <typename TtOf>
static std::map<aether_node_t, std::string> cap_build_expected(
    aether_style_map_t map, aether_node_t root, TtOf&& tt_of) {
    struct Walk {
        aether_style_map_t map;
        TtOf tt_of;
        std::map<aether_node_t, std::string> expected;
        bool starts_word = true;
        bool line_content = false;
        bool pending_space = false;
        aether_node_t pending_owner = nullptr;
        bool previous_cr = false;

        std::optional<aether::layout::BoxStyleSnapshot> style_of(aether_node_t node) {
            auto record = map->current->backing()->find_owner(node);
            if (!record) return std::nullopt;
            return aether::layout::BoxStyleSnapshot(record->style(), record->measures());
        }
        static bool is_space_byte(unsigned char c) {
            return c == ' ' || c == '\r' || c == '\n';
        }
        void flush_pending() {
            if (!pending_space) return;
            expected[pending_owner] += ' ';
            pending_space = false;
            pending_owner = nullptr;
        }
        void discard_pending() {
            pending_space = false;
            pending_owner = nullptr;
        }
        void append_text(const std::string& transformed, aether_node_t owner) {
            for (const unsigned char uc : transformed) {
                const char c = static_cast<char>(uc);
                if (c == '\n' && previous_cr) { previous_cr = false; continue; }
                previous_cr = (c == '\r');
                if (is_space_byte(uc)) {
                    if (line_content && !pending_space) {
                        pending_space = true;
                        pending_owner = owner;
                    }
                    continue;
                }
                flush_pending();
                expected[owner] += c;
                line_content = true;
            }
        }
        void child(aether_node_t node) {
            if (node->type == AETHER_NODE_TEXT) {
                auto* owner = node->parent;
                const std::string transformed =
                    aether_apply_text_transform(node->text, tt_of(owner), starts_word);
                append_text(transformed, owner);
                if (!transformed.empty())
                    cap_note_byte(starts_word, static_cast<unsigned char>(transformed.back()));
                return;
            }
            if (node->type != AETHER_NODE_ELEMENT) return;  // comentario: sin efecto
            expected[node];  // tocar: todo owner tiene entrada (aunque vacía)
            const auto st_opt = style_of(node);
            if (!st_opt) return;  // sin registro: verify_style ya lo habría rechazado
            const auto& st = *st_opt;
            if (st.display == AETHER_DISPLAY_NONE) return;
            if (st.position == AETHER_POSITION_ABSOLUTE || st.position == AETHER_POSITION_FIXED) return;
            if (st.display == AETHER_DISPLAY_LINE_BREAK) {
                discard_pending();
                line_content = false;
                previous_cr = false;
                starts_word = true;
                return;
            }
            if (aether_form_control_is_opaque_single_line(node) ||
                st.display == AETHER_DISPLAY_INLINE_BLOCK) {
                starts_word = true;  // atómico: solo resetea el estado
                return;
            }
            if (st.display == AETHER_DISPLAY_BLOCK || st.display == AETHER_DISPLAY_FLEX ||
                st.display == AETHER_DISPLAY_TABLE) {
                discard_pending();
                line_content = false;
                previous_cr = false;
                ifc(node);
                starts_word = true;
                line_content = false;
                previous_cr = false;
                return;
            }
            children(node);  // inline: mismo IFC, estado compartido
        }
        void children(aether_node_t parent) {
            for (auto* c : parent->children) child(c);
        }
        void ifc(aether_node_t block) {
            starts_word = true;
            line_content = false;
            pending_space = false;
            pending_owner = nullptr;
            previous_cr = false;
            children(block);
            discard_pending();
        }
    };
    Walk w{map, tt_of};
    w.ifc(root);
    return w.expected;
}

struct B0SourceSession::State {
 struct Owner {size_t ordinal; aether::style::FrozenNodeRef record;std::shared_ptr<const FontProduct> whole;std::shared_ptr<const ControlPresentation> control;};
 struct Occurrence {std::shared_ptr<const text::ShapedRun> run;std::shared_ptr<const FontProduct> product;aether_node_s* owner;uint64_t id;};
 bool b2_enabled=false;std::unique_ptr<B2Provenance> provenance;
 uint32_t profile=2;std::string html;FontProvider fonts;Viewport viewport;
 uint32_t stage=AETHER_B0_STAGE_INPUT;uint64_t diagnostic_node=AETHER_B0_NO_INDEX;uint64_t diagnostic_command_index=AETHER_B0_NO_INDEX;
 std::map<aether_node_t,std::string> visible;std::vector<aether_node_t> styles;
 aether_doc_t doc{};aether_style_runtime_t runtime{};aether_style_revision_t revision{};aether_style_map_t map{};aether_layout_engine_t engine{};aether_layout_result_t layout{};aether_display_list_builder_t builder{};
 std::vector<aether_node_t> nodes;std::map<aether_node_t,Owner> owners;std::map<const text::ShapedRun*,Occurrence> occurrences;std::unique_ptr<NativePaintList> paint;std::shared_ptr<const ImageRegistry> registry;
 std::vector<aether_scroll_container_offset_t> scrolls_;
 std::vector<std::shared_ptr<const text::GlyphMaskA8>> masks;std::optional<preparation::PreparedFrame> prepared;
 uint64_t epoch{},nonstate{},serial{};std::thread::id thread=std::this_thread::get_id();aether_status_t bridge_error=AETHER_OK;
 State(std::string h,std::vector<uint8_t> r,std::vector<uint8_t> b,Viewport v):html(std::move(h)),fonts(std::move(r),std::move(b),2),viewport(v){fonts.reserve_payload(html.size()+1024*1024);if(!fonts.has_bold())throw Error{AETHER_ERROR_INVALID_ARGUMENT};}

 ~State(){provenance.reset();prepared.reset();masks.clear();paint.reset();aether_display_list_builder_destroy(builder);aether_layout_result_destroy(layout);aether_layout_destroy(engine);aether_style_map_destroy(map);aether_style_revision_destroy(revision);aether_style_runtime_destroy(runtime);aether_doc_destroy(doc);}
 void valid()const {require(thread==std::this_thread::get_id()&&doc&&doc->identity->alive&&doc->identity->structure_epoch==epoch&&doc->identity->non_state_epoch==nonstate&&aether_style_map_structure_valid(map)&&aether_style_map_inputs_current(map));}
 template<class F> decltype(auto) guarded(F&& f){try{return f();}catch(const Error& e){bridge_error=e.status;throw;}catch(const BoundaryError& e){bridge_error=e.status;throw;}catch(const aether::layout::b2::LimitExceeded&){bridge_error=AETHER_ERROR_LIMIT_EXCEEDED;throw;}catch(const aether::layout::b2::InvalidLedger&){bridge_error=AETHER_ERROR_INTERNAL;throw;}}
 struct Bridge final:HtmlLtrMeasureBridge {State* s;explicit Bridge(State* p):s(p){}
  bool b2_inline_policy()const noexcept override{return s->b2_enabled;}
  bool b2_inline_owner(aether_node_s* n)const noexcept override{return s->b2_enabled&&n&&!State::control(n);}
  B2TranslationSink* b2_translation_sink()noexcept override{return s->provenance.get();}
  std::pmr::memory_resource* b2_resource()override{return s->guarded([&](){s->valid();require(bool(s->provenance));return s->provenance->resource();});}
  void b2_work(B2Work w,size_t n)override{return s->guarded([&](){s->valid();s->provenance->work(w,n);s->valid();});}
  bool b2_begin_collection(const B2InlineResult& r)override{return s->guarded([&](){s->valid();const auto first=s->provenance->begin_collection(r);s->valid();return first;});}
  void b2_preflight(const B2InlineResult& r,size_t t,size_t v)override{return s->guarded([&](){s->valid();s->provenance->preflight(r,t,v);s->valid();});}
  void b2_inline_result(const B2InlineResult& r)override{return s->guarded([&](){s->valid();s->provenance->inline_result(r);s->valid();});}
  std::shared_ptr<const ControlPresentation> control(aether_node_s* node,const aether::layout::BoxStyleSnapshot& st) override {
   s->valid();require(s->profile==2&&s->owners.contains(node));const auto& o=s->owners.at(node);require(o.control&&st.style_owner()==o.record->style());s->check_control(o.control,node,st);return o.control;
  }
  uint64_t occurrence(const text::ShapedRun* run) const override {s->valid();require(s->occurrences.contains(run));return s->occurrences.at(run).id;}

  text::Measurement measure(const char* raw,const aether::layout::BoxStyleSnapshot& st,float width,aether_node_s* node,bool transport)override {
   try{return s->measure(raw,st,width,node,transport);}catch(const Error& e){s->bridge_error=e.status;throw;}catch(const BoundaryError& e){s->bridge_error=e.status;throw;}catch(const aether::layout::b2::LimitExceeded&){s->bridge_error=AETHER_ERROR_LIMIT_EXCEEDED;throw;}catch(const aether::layout::b2::InvalidLedger&){s->bridge_error=AETHER_ERROR_INTERNAL;throw;}
  }
 };
 text::Measurement measure(const char* raw,const aether::layout::BoxStyleSnapshot& st,float width,aether_node_s* node,bool transport){
  valid();if(provenance)provenance->counters().charge(aether::layout::b2::Quota::bridge_calls);require(raw&&std::isfinite(width)&&width==0&&owners.contains(node));const auto& owner=owners.at(node);
  require(node->identity==owner.record->node_lifetime()&&node->identity->alive&&node->identity->attached&&node->identity->owner==node&&st.style_owner()==owner.record->style());
  if(owner.control){check_control(owner.control,node,st);require(std::string_view(raw)==owner.control->text);}else require(b2_enabled||visible.contains(node));
  aether::layout::BoxStyleSnapshot exp(owner.record->style(),owner.record->measures());require(st.font_size==exp.font_size&&st.font_weight==exp.font_weight&&st.font_style==exp.font_style&&st.line_height==exp.line_height&&same(st.color,exp.color));
  HTML_LTR_STAGE(occurrence);
  auto product=std::make_shared<const FontProduct>(fonts.product(raw,int(exp.font_size),exp.font_weight,int(exp.line_height),exp.font_style));
  if(!transport)return {product->metrics,{}};
  require(*raw);fonts.reserve_payload(sizeof(Occurrence)+sizeof(text::ShapedRun)+product->glyphs.size()*sizeof(text::Glyph)+std::strlen(raw));
  validate_run_transport(raw,product->glyphs,product->metrics.width,product->metrics.height,product->metrics.baseline);
  auto run=std::make_shared<const text::ShapedRun>(product->binding->font(),raw,product->glyphs,product->metrics);
  occurrences.emplace(run.get(),Occurrence{run,product,node,++serial});if(provenance&&!control(node))provenance->record_measurement(run,node,st.style_owner().get());valid();return {product->metrics,run};
 }
 void check_control(const std::shared_ptr<const ControlPresentation>& c,aether_node_s* node,const aether::layout::BoxStyleSnapshot& st){
  valid();require(profile==2&&c&&c->profile==profile&&c->epoch==epoch&&c->nonstate==nonstate&&c->ordinal<nodes.size()&&nodes[c->ordinal]==node&&owners.contains(node));
  const auto& o=owners.at(node);require(o.control==c&&o.record==c->record&&c->record->style()==st.style_owner()&&node->identity==c->record->node_lifetime()&&node->identity->alive&&node->identity->attached&&node->identity->owner==node);
  require(o.whole&&c->text==o.whole->source);
  aether::layout::BoxStyleSnapshot expected(o.record->style(),o.record->measures());
  require(st.font_size==expected.font_size&&st.font_weight==expected.font_weight&&st.line_height==expected.line_height&&same(st.color,expected.color));
  require(node->tag_name=="input"&&attribute(node,"type")==c->type&&c->shows_placeholder==attribute(node,"value").empty());
  const auto kind=c->text.empty()?ControlKind::empty:(c->shows_placeholder?ControlKind::placeholder:ControlKind::value);require(c->kind==kind);
  require(same(c->color,c->shows_placeholder?aether_color_rgba{0.42f,0.45f,0.5f,1.f}:expected.color));
 }

 // DOM and style validators below.
 static constexpr const char* b0_ua=
 "html,head,title,style,meta,body,div,main,section,aside,h1,h2,p,form,label,input,button,img {display:block;position:static;box-sizing:content-box;width:auto;height:auto;margin-top:0px;margin-right:0px;margin-bottom:0px;margin-left:0px;padding-top:0px;padding-right:0px;padding-bottom:0px;padding-left:0px;border-width:0px;border-style:none;overflow:visible;opacity:1;background-color:transparent;}"
 "html {overflow-x:visible;overflow-y:visible;font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;color:#202020;white-space:nowrap;text-align:start;direction:ltr;writing-mode:horizontal-tb;}"
 "head,title,style,meta {display:none;}"
 "span,strong,a,br {position:static;box-sizing:content-box;width:auto;height:auto;margin-top:0px;margin-right:0px;margin-bottom:0px;margin-left:0px;padding-top:0px;padding-right:0px;padding-bottom:0px;padding-left:0px;border-width:0px;border-style:none;overflow:visible;opacity:1;background-color:transparent;}"
 "span,strong,a {display:inline;}strong {font-weight:700;}input,button{white-space:nowrap;text-align:start;}";
 [[noreturn]] void fail(uint32_t reason=AETHER_B0_REASON_UNSUPPORTED,aether_status_t status=AETHER_ERROR_UNSUPPORTED)const{throw B0SourceError{status,stage,reason,diagnostic_node};}
 static const std::string& attribute(aether_node_t node,const char* name){static const std::string empty;auto i=node->attributes.find(name);return i==node->attributes.end()?empty:i->second;}
 static bool metadata(aether_node_t node){return node->tag_name=="head"||node->tag_name=="title"||node->tag_name=="style"||node->tag_name=="meta";}
 static bool leaf(aether_node_t node){return node->tag_name=="h1"||node->tag_name=="h2"||node->tag_name=="p"||node->tag_name=="label"||node->tag_name=="button";}
 static bool container(aether_node_t node){const auto& t=node->tag_name;return t=="body"||t=="div"||t=="form"||t=="main"||t=="section"||t=="aside";}
 static bool control(aether_node_t node){return node->tag_name=="input"||node->tag_name=="button";}
 // Ciclo 12 (Cambio 4, Edición 2): clasificador <img>.
 static bool image(aether_node_t node){return node->tag_name=="img";}
 static bool inline_node(aether_node_t n){return n->tag_name=="span"||n->tag_name=="strong"||n->tag_name=="a";}
 static bool br(aether_node_t n){return n->tag_name=="br";}
 static bool paragraph(aether_node_t n){return leaf(n)&&!control(n);}
 static bool trivia(std::string_view s){for(char c:s)if(c!=' '&&c!='\t'&&c!='\r'&&c!='\n')return false;return true;}
 // Ciclo 20 (Cambios 2(c)/2(d)): recorta espacios en blanco ASCII en
 // ambos extremos de una vista.
 static std::string_view trim_ws(std::string_view v){while(!v.empty()&&(v.front()==' '||v.front()=='\t'||v.front()=='\n'||v.front()=='\r'))v.remove_prefix(1);while(!v.empty()&&(v.back()==' '||v.back()=='\t'||v.back()=='\n'||v.back()=='\r'))v.remove_suffix(1);return v;}
 // Ciclo 20 (Cambios 2(c)/2(d)): true si `decls` (lista de declaraciones
 // separadas por `;`) contiene una declaracion overflow/overflow-x/
 // overflow-y cuyo valor contiene la palabra `clip`. Solo valores
 // autorados en minuscula (el subset exige minusculas, como css()).
 static bool overflow_clip_declared(std::string_view decls){
  while(!decls.empty()){
   const size_t semi=decls.find(';');
   const std::string_view decl=trim_ws(semi==std::string_view::npos?decls:decls.substr(0,semi));
   decls=semi==std::string_view::npos?std::string_view{}:decls.substr(semi+1);
   const size_t colon=decl.find(':');
   if(colon==std::string_view::npos)continue;
   const std::string_view prop=trim_ws(decl.substr(0,colon));
   if(prop!="overflow"&&prop!="overflow-x"&&prop!="overflow-y")continue;
   std::string_view value=trim_ws(decl.substr(colon+1));
   while(!value.empty()){
    const size_t sp=value.find_first_of(" \t\n\r");
    const std::string_view word=trim_ws(sp==std::string_view::npos?value:value.substr(0,sp));
    if(word=="clip")return true;
    if(sp==std::string_view::npos)break;
    value=value.substr(sp+1);
   }
  }
  return false;
 }
 size_t scalars(std::string_view s,bool simple){size_t count=0;bool space=false;for(size_t i=0;i<s.size();){auto cp=decode_scalar_utf8(s,i);if(!repertoire_scalar(cp))fail();if(simple&&(cp==32&&(count==0||space||i==s.size())))fail();space=cp==32;++count;}return count;}
 void verify_dom(){
  auto* root=aether_doc_get_document_element(doc);if(!root||root->tag_name!="html"||!aether_doc_get_body(doc))fail();
  // Inspect decoded DOM once before deciding whether legacy text admission applies.
  std::vector<aether_node_t> scan{root};size_t dom_count=0,text_count=0,comment_count=0,bytes=0;
  while(!scan.empty()) {auto* n=scan.back();scan.pop_back();
   if(++dom_count>1024)fail(AETHER_B0_REASON_LIMIT,AETHER_ERROR_LIMIT_EXCEEDED);
   if(n->type==AETHER_NODE_TEXT||n->type==AETHER_NODE_COMMENT){
    if(n->text.size()>65536-bytes)fail(AETHER_B0_REASON_LIMIT,AETHER_ERROR_LIMIT_EXCEEDED);
    bytes+=n->text.size();
    if(n->type==AETHER_NODE_TEXT&&++text_count>512)fail(AETHER_B0_REASON_LIMIT,AETHER_ERROR_LIMIT_EXCEEDED);
    if(n->type==AETHER_NODE_COMMENT&&++comment_count>256)fail(AETHER_B0_REASON_LIMIT,AETHER_ERROR_LIMIT_EXCEEDED);
    if(n->type==AETHER_NODE_TEXT&&n->parent&&!metadata(n->parent)&&!control(n->parent)){
     if(container(n->parent)&&!trivia(n->text))b2_enabled=true;
     if(paragraph(n->parent)) {bool previous=false;for(size_t i=0;i<n->text.size();++i){const unsigned char c=n->text[i];if(c=='\v')b2_enabled=true;const bool ws=aether_b2_inline_space_byte(c);if(ws&&(c!=' '||i==0||i+1==n->text.size()||previous))b2_enabled=true;previous=ws;}}
    }
   }
   if(inline_node(n)||br(n))b2_enabled=true;
   for(auto* c:n->children)scan.push_back(c);
  }
  std::vector<std::pair<aether_node_t,size_t>> pending{{root,1}};size_t controls=0,total=0,heads=0,bodies=0,viewports=0;
  while(!pending.empty()){
   auto [node,depth]=pending.back();pending.pop_back();diagnostic_node=nodes.size();
   if(node->type!=AETHER_NODE_ELEMENT||node->is_generated)fail();
   if(depth>16||nodes.size()>=256)fail(AETHER_B0_REASON_LIMIT,AETHER_ERROR_LIMIT_EXCEEDED);
   const auto& t=node->tag_name;auto* parent=node->parent;
   if(t!="html"&&!metadata(node)&&!container(node)&&!leaf(node)&&!control(node)&&!inline_node(node)&&!br(node)&&!image(node))fail();
   if(t=="html"&&node!=root)fail();
   if(t=="head"){if(parent!=root||++heads!=1)fail();}
   if(t=="body"){if(parent!=root||++bodies!=1)fail();}
   if(t=="meta"||t=="title"||t=="style"){if(!parent||parent->tag_name!="head")fail();}
   if(parent==root&&t!="head"&&t!="body")fail();
   if(parent&&parent->tag_name=="head"&&!metadata(node))fail();
   if((container(node)&&t!="body")||paragraph(node)||control(node)||image(node))if(!parent||!container(parent))fail();
   if(inline_node(node)||br(node))if(!parent||!(container(parent)||paragraph(parent)||inline_node(parent)))fail();
   if(t=="a")for(auto* a=parent;a;a=a->parent)if(a->tag_name=="a")fail();
   for(const auto& [key,value]:node->attributes){
    bool ok=key=="id"||key=="class"||(!br(node)&&(key=="lang"||key=="style"));
    ok=ok||(t=="a"&&key=="href")||(t=="label"&&key=="for")||(t=="input"&&(key=="type"||key=="value"||key=="placeholder"))||(t=="button"&&key=="type")||(t=="img"&&(key=="src"||key=="alt"))||(t=="meta"&&(key=="charset"||key=="name"||key=="content"));
    if(!ok)fail();
    if(t=="a"&&key=="href"){
     const auto alpha=[](unsigned char c){return(c>='A'&&c<='Z')||(c>='a'&&c<='z');};
     if(value.size()<2||value.size()>65||value[0]!='#'||!alpha(value[1]))fail();
     for(size_t k=2;k<value.size();++k){const unsigned char c=value[k];if(!alpha(c)&&!(c>='0'&&c<='9')&&c!='_'&&c!='-')fail();}
    }
   }
   if(t=="meta"){
    const bool charset=node->attributes.size()==1&&attribute(node,"charset")=="utf-8";
    const bool viewport=node->attributes.size()==2&&attribute(node,"name")=="viewport"&&attribute(node,"content")=="width=device-width, initial-scale=1";
    if(!charset&&!viewport)fail();
    if(viewport&&++viewports!=1)fail();
   }
   if(control(node)&&++controls>32)fail(AETHER_B0_REASON_LIMIT,AETHER_ERROR_LIMIT_EXCEEDED);
   if(t=="input"){
    if(attribute(node,"type")!="text"&&attribute(node,"type")!="password")fail();
    if(!node->children.empty())fail();
    size_t count=scalars(attribute(node,"value"),false),placeholder=scalars(attribute(node,"placeholder"),false);
    if(count>256||placeholder>256)fail(AETHER_B0_REASON_LIMIT,AETHER_ERROR_LIMIT_EXCEEDED);
    total+=count?count:placeholder;
   }
   if(br(node)&&!node->children.empty())fail();
   // Ciclo 12 (Cambio 4, Edición 6): <img> void — src obligatorio no vacío, sin hijos.
   if(t=="img"){
    if(attribute(node,"src").empty())fail();
    if(!node->children.empty())fail();
   }
   if(t=="button"&&attribute(node,"type")!="button")fail();
   std::string text;bool pure=leaf(node);
   for(auto it=node->children.rbegin();it!=node->children.rend();++it){auto* child=*it;
    if(child->type==AETHER_NODE_ELEMENT){pure=false;if(metadata(node)&&t!="head")fail();if(t=="button")fail();pending.emplace_back(child,depth+1);}
    else if(child->type==AETHER_NODE_TEXT){if(t=="html"||t=="head"||t=="meta")if(!trivia(child->text))fail();}
    else if(child->type!=AETHER_NODE_COMMENT)fail();
   }
   if(pure){for(auto* child:node->children)if(child->type==AETHER_NODE_TEXT)text+=child->text;
    if(t=="button"){const auto count=scalars(text,true);if(t=="button"&&count>256)fail(AETHER_B0_REASON_LIMIT,AETHER_ERROR_LIMIT_EXCEEDED);total+=count;}
    visible.emplace(node,std::move(text));
   }
   if(total>4096)fail(AETHER_B0_REASON_LIMIT,AETHER_ERROR_LIMIT_EXCEEDED);
   nodes.push_back(node);if(t=="style")styles.push_back(node);
  }
  if(bodies!=1)fail();
 }
 void verify_style(aether_node_t node){
  auto record=map->current->backing()->find_owner(node);require(bool(record));
  const auto& measures=record->measures();
  if(measures&&(!measures->contextual_lengths().empty()||!measures->intrinsic_keywords().empty()||measures->scalars().flex_order!=0||measures->scalars().direction_rtl||measures->scalars().writing_mode!=0))fail();
  Flat flat;core(aether::style::export_owned_flat(record->style_view(),&flat.s));const auto& s=flat.s;
  // Ciclo 16 (M10, Rev 4): los valores planos son físicos (:2125/:991/M7) y los
  // topes de este gate son rangos CSS; sin escalarlos, un valor CSS válido
  // rechaza a escala 2 (misma familia que el Defecto 1 en superficie).
  // factor 1 o 2, exacto: lo declarado es px entero (puerta 1, :588-708).
  const float factor=float(viewport.dpi);
  const auto supported=[&](bool v){if(!v)fail();};
  supported(std::string_view(s.font_family)=="AetherB0"&&std::isfinite(s.font_size)&&s.font_size>=8*factor&&s.font_size<=48*factor&&std::floor(s.font_size)==s.font_size&&(s.font_weight==400||s.font_weight==700)&&(s.font_style==AETHER_FONT_STYLE_NORMAL||s.font_style==AETHER_FONT_STYLE_ITALIC||s.font_style==AETHER_FONT_STYLE_OBLIQUE)&&std::isfinite(s.line_height)&&s.line_height>=s.font_size&&s.line_height<=96*factor&&std::floor(s.line_height)==s.line_height);
  supported(s.display==(metadata(node)?AETHER_DISPLAY_NONE:br(node)?AETHER_DISPLAY_LINE_BREAK:inline_node(node)?AETHER_DISPLAY_INLINE:AETHER_DISPLAY_BLOCK)&&s.position==AETHER_POSITION_STATIC&&s.box_sizing==AETHER_BOX_SIZING_CONTENT_BOX&&(image(node)?(s.width.unit==AETHER_CSS_UNIT_PX&&s.height.unit==AETHER_CSS_UNIT_PX):(s.height.unit==AETHER_CSS_UNIT_AUTO||(!control(node)&&s.height.unit==AETHER_CSS_UNIT_PX&&s.height.value>=1*factor&&s.height.value<=2048*factor)))&&s.visible&&(s.white_space==AETHER_WHITE_SPACE_NOWRAP||(!control(node)&&s.white_space==AETHER_WHITE_SPACE_NORMAL))&&(s.text_align==AETHER_TEXT_ALIGN_START||(!control(node)&&s.text_align==AETHER_TEXT_ALIGN_CENTER))&&(s.text_transform==AETHER_TEXT_TRANSFORM_NONE||s.text_transform==AETHER_TEXT_TRANSFORM_UPPERCASE||s.text_transform==AETHER_TEXT_TRANSFORM_LOWERCASE||s.text_transform==AETHER_TEXT_TRANSFORM_CAPITALIZE)&&((node->tag_name=="html")?((s.overflow_x==AETHER_OVERFLOW_VISIBLE||s.overflow_x==AETHER_OVERFLOW_HIDDEN||s.overflow_x==AETHER_OVERFLOW_AUTO||s.overflow_x==AETHER_OVERFLOW_SCROLL||s.overflow_x==AETHER_OVERFLOW_CLIP)&&(s.overflow_y==AETHER_OVERFLOW_VISIBLE||s.overflow_y==AETHER_OVERFLOW_HIDDEN||s.overflow_y==AETHER_OVERFLOW_AUTO||s.overflow_y==AETHER_OVERFLOW_SCROLL||s.overflow_y==AETHER_OVERFLOW_CLIP)):((s.overflow_x==AETHER_OVERFLOW_VISIBLE||s.overflow_x==AETHER_OVERFLOW_HIDDEN||s.overflow_x==AETHER_OVERFLOW_AUTO||s.overflow_x==AETHER_OVERFLOW_SCROLL||s.overflow_x==AETHER_OVERFLOW_CLIP)&&(s.overflow_y==AETHER_OVERFLOW_VISIBLE||s.overflow_y==AETHER_OVERFLOW_HIDDEN||s.overflow_y==AETHER_OVERFLOW_AUTO||s.overflow_y==AETHER_OVERFLOW_SCROLL||s.overflow_y==AETHER_OVERFLOW_CLIP))));
 // Ciclo 21 (Cambio 4(c)): entero fisico condicionado para la altura
 // (mismo chequeo que 4(b)): cuando s.height es PX y su procedencia es
 // rem/em, el valor fisico debe ser entero. El rango 1..2048xfactor
 // de la linea :223 sigue intacto. Para img el chequeo tambien corre,
 // pero 4(d) rechaza igualmente por procedencia (mismo triple).
 if(s.height.unit==AETHER_CSS_UNIT_PX&&measures&&(measures->dependency("height")&(MEASURE_SELF_FONT|MEASURE_ROOT_FONT|MEASURE_VIEWPORT)))supported(std::floor(s.height.value)==s.height.value);
 // Ciclo 21 (Cambio 4(d)): `img` con width/height desde rem/em rechaza
 // por procedencia (M6). El aplicador generico fija las flags desde el
 // valor autorado (measure_source_dependencies, measure_state.h:242-251;
 // builtin_properties.cpp:2051) para TODA propiedad con campo, incluido
 // width/height en img, y verify_style ya tiene measures en scope
 // (:213). Cubre ambos vehiculos (estilo en linea y reglas <style>)
 // sin parsear ni cambiar firmas. El triple es (-10,4,3) (puerta 2),
 // no (-10,3,4): el rechazo viene de verify_style, no de la puerta 1.
 if(image(node)&&measures&&((measures->dependency("width")|measures->dependency("height"))&(MEASURE_SELF_FONT|MEASURE_ROOT_FONT|MEASURE_VIEWPORT)))fail();
 // Ciclo 14 (Cambio 4, Q3): overflow `clip` computado en <body> se rechaza
 // aqui (el subset es tag-blind, como text-shadow en controles, ciclo 13
 // Cambio 4). Ciclo 20 (Cambio 2(b)): la regla pasa a ser "body admite
 // visible/hidden/auto/scroll; `clip` computado rechaza; `clip` autorado
 // mixto lo caza 2(c)". Los casos computados que conservan CLIP —
 // (clip,clip), (clip,visible), (visible,clip) (C7) — se cazan aqui con
 // el rechazo limpio STYLE/UNSUPPORTED (-10/4/3). Los casos mixtos
 // normalizados a `hidden` ((scroll,clip) etc.) NO se cazan aqui: los
 // caza 2(c). Sin esta regla el observable seria create -14/7/7
 // (TRANSPORT/INVARIANT): el chrome de la raiz lo rechaza build_scroll
 // (display_list_builder.cpp:1400-1413) y core() lo convierte en INTERNAL.
 // En verify_style el rechazo es limpio: STYLE/UNSUPPORTED (-10/4/3).
 // Espejo de if(node->tag_name=="body")supported(s.opacity==1); (:211).
 if(node->tag_name=="body")supported(s.overflow_x!=AETHER_OVERFLOW_CLIP&&s.overflow_y!=AETHER_OVERFLOW_CLIP);
 // Ciclo 20 (Cambio 2(c)): guarda autorado de `clip` en el atributo
 // `style` en linea (html/body). verify_style ve valores COMPUTADOS,
 // donde los pares mixtos (scroll,clip) ya normalizaron a `hidden`
 // (C7); solo el valor autorado distingue `clip` de `hidden`. El fallo
 // es el limpio de verify_style: STYLE/UNSUPPORTED (-10/4/3). Cubre el
 // vehiculo en linea completo (shorthand, un eje, mixto). No toca
 // ningun otro nodo: `clip` en un `div` sigue admitido (ciclo 14,
 // S-V19).
 if(node->tag_name=="html"||node->tag_name=="body"){
  const std::string& style=attribute(node,"style");
  if(!style.empty()&&overflow_clip_declared(style))fail();
 }
  supported(!s.has_text_gradient&&!s.backdrop_filters.count&&!s.transition_properties&&!s.transition_duration&&!s.transition_delay&&s.z_index_kind==AETHER_Z_INDEX_AUTO&&(s.background_layers.count==0||(s.background_layers.count==1&&((s.background_layers.items[0].kind==AETHER_BACKGROUND_LAYER_IMAGE_URL&&s.background_layers.items[0].image_source&&*s.background_layers.items[0].image_source)||s.background_layers.items[0].kind==AETHER_BACKGROUND_LAYER_LINEAR_GRADIENT))));
  const auto color_ok=[](aether_color_rgba c,bool transparent){return std::isfinite(c.r)&&std::isfinite(c.g)&&std::isfinite(c.b)&&c.r>=0&&c.r<=1&&c.g>=0&&c.g<=1&&c.b>=0&&c.b<=1&&(c.a==1||(transparent&&c.a==0));};
  supported(color_ok(s.color,false)&&color_ok(s.background_color,true));
  if(node->tag_name=="html")supported(s.background_color.a==0);
  // Ciclo 08 (Cambio 2): opacity admitida en [0,1] en la ruta B0. La
  // comprobacion de rango es defensa en profundidad (la puerta 1 admite
  // exactamente lo que el runtime acepta y el runtime clampa a [0,1],
  // asi que es inalcanzable por CSS declarado; si disparase, seria un
  // bug del runtime y el rechazo es STYLE/UNSUPPORTED, no INTERNAL).
  // NaN falla ambas comparaciones sin necesitar isfinite.
  supported(s.opacity>=0&&s.opacity<=1);
  // Ciclo 08 (Cambio 2, Q2): opacity en <body> se rechaza aqui. Sin esta
  // regla el observable es -14/7/7 (verificado por ejecucion, sonda
  // temporal §4.0a): validate_native_root (display_list_builder.cpp:805-
  // 818) lanza "canvas opacity unsupported" si html o body tienen opacity
  // != 1, antes de que paint_box llegue al :429 ("root opacity
  // unsupported", que daria el mismo triple pero nunca se alcanza para
  // body); aether_display_list_build_with_styles lo caza (:1086-1087) y
  // devuelve INVALID_STATE; core() lo convierte en INTERNAL (B0: -14/7/7,
  // §2.1). En verify_style el rechazo es limpio: STYLE/UNSUPPORTED (-10/4/3).
  if(node->tag_name=="body")supported(s.opacity==1);
  // Ciclo 08 (Cambio 2, Q3): opacity en <html> se rechaza aqui, espejo
  // de la superficie (css() la rechaza por inherited_property). Sin esta
  // regla el observable es -14/7/7, NO rc=0 como preveia el plan: el
  // mismo validate_native_root (display_list_builder.cpp:805-818) tambien
  // comprueba html, asi que "canvas opacity unsupported" dispara igual
  // (sonda temporal §4.0b, implementation.md D4). La regla se anade en
  // cualquier caso (Q3) y con ella B8 da -10/4/3.
  if(node->tag_name=="html")supported(s.opacity==1);
  const float radius=s.border_radii.top_left.horizontal.value;
  for(const auto corner:{s.border_radii.top_left,s.border_radii.top_right,s.border_radii.bottom_left,s.border_radii.bottom_right})
   for(const auto component:{corner.horizontal,corner.vertical})
    supported(component.unit==AETHER_CSS_UNIT_PX&&std::isfinite(component.value)&&component.value==radius&&radius>=0&&radius<=32*factor&&std::floor(radius)==radius);
  if(radius>0)supported(!metadata(node)&&!inline_node(node)&&!br(node)&&node->tag_name!="html"&&node->tag_name!="body");
  // B0 e2e solo admite imágenes en cajas de radio 0 (§2.7.2, m2): el radio se
  // evalúa aquí, tras el bucle de radios, no en la línea de background_layers.
  // El rechazo es en etapa STYLE, no en validate_controls (m7).
  if(s.background_layers.count==1&&s.background_layers.items[0].kind==AETHER_BACKGROUND_LAYER_IMAGE_URL)supported(radius==0);
  // Ciclo 06 (Cambio 2b/2c): espejo exacto de la línea de imagen para el
  // gradiente (radio 0) + regla de tamaño (espejo del Cambio 3 del ciclo 03
  // en superficie): gradiente solo auto|cover|contain; tamaño explícito ->
  // STYLE/UNSUPPORTED. Sin la regla, size:0.001px + gradiente llegaría al
  // validate y lanzaría ("native gradient geometry unsupported", ratio
  // 100/0.001 > max_tiles) -> INTERNAL / TRANSPORT / INVARIANT.
  if(s.background_layers.count==1&&s.background_layers.items[0].kind==AETHER_BACKGROUND_LAYER_LINEAR_GRADIENT)supported(radius==0);
  if(s.background_layers.count==1&&s.background_layers.items[0].kind==AETHER_BACKGROUND_LAYER_LINEAR_GRADIENT)supported(s.background_layers.items[0].size_kind!=AETHER_BACKGROUND_SIZE_EXPLICIT);
  // Ciclo 09 (Cambio 2a): box-shadow admitida solo en cajas de radio 0,
  // espejo exacto de las lineas de imagen (:221) y gradiente (:228).
  // Sin esta regla, radio != 0 llegaria al kernel y fallaria en RENDER
  // (-10/9/3, render_kernel.h:374-377; medido K-R8/K-R8N/K-R32, §0.1),
  // no en prepare: el observable seria create rc=0 + render -10/9/3.
  // En verify_style el rechazo es limpio: STYLE/UNSUPPORTED (-10/4/3).
  if(s.box_shadows.count)supported(radius==0);
  // Ciclo 09 (Cambio 2b): caps de defensa en profundidad sobre los
  // valores resueltos (la puerta 1 ya los garantiza; si disparasen,
  // seria un bug del runtime y el rechazo seguiria siendo
  // STYLE/UNSUPPORTED, no RASTER). NaN falla las comparaciones sin
  // necesitar isfinite (patron del ciclo 08, :194).
  for(int32_t i=0;i<s.box_shadows.count;++i){
   const auto& item=s.box_shadows.items[i];
   supported(item.inset==AETHER_FALSE);
   supported(item.blur_radius==0||(item.blur_radius>=1*factor&&item.blur_radius<=64*factor));
   supported(std::fabs(item.offset_x)<=8192*factor&&std::fabs(item.offset_y)<=8192*factor&&std::fabs(item.spread_radius)<=8192*factor);
  }
  // Ciclo 13 (Cambio 4): caps de defensa en profundidad sobre los
  // valores resueltos (la puerta 1 ya los garantiza; si disparasen,
  // seria un bug del runtime y el rechazo seguiria siendo
  // STYLE/UNSUPPORTED, no RASTER). NaN falla las comparaciones sin
  // necesitar isfinite (patron del ciclo 08, :194).
  for(int32_t i=0;i<s.text_shadows.count;++i){
   const auto& item=s.text_shadows.items[i];
   supported(item.inset==AETHER_FALSE);
   supported(item.blur_radius==0);
   supported(std::fabs(item.offset_x)<=8192*factor&&std::fabs(item.offset_y)<=8192*factor);
   supported(item.spread_radius==0);
  }
  // Ciclo 13 (Cambio 4): text-shadow en controles (input/button) se
  // rechaza aqui (el subset es tag-blind): la ruta atomica no emite
  // sombras y la legacy queda fuera del slice.
  if(control(node))supported(!s.text_shadows.count);
  // Ciclo 10 (Cambio 2): transforms admitidas exigiendo kind TRANSLATE
  // y topes por componente (espejo de verify_style de superficie,
  // session_validation.h:52, que solo exige el kind porque css()
  // garantiza los topes; aqui la puerta 1 los garantiza y esto es
  // defensa en profundidad, patron del ciclo 09, :237-247). La suma
  // acumulada NO se comprueba aqui: la resuelve el builder
  // (transform_matrix.cpp:58-78) y la guarda validate_controls
  // (paint_finalize.cpp:127-128). La unidad debe ser PX: el runtime
  // normaliza el 0 sin unidad a {PX,0} (transforms.cpp:128-133,
  // css_length.cpp:369-372), asi que el cero pasa; %/em/rem nunca
  // llegan por la puerta 1 y fallarian aqui si llegasen. NaN falla las
  // comparaciones sin necesitar isfinite (patron del ciclo 08, :194).
  for(int32_t i=0;i<s.transforms.count;++i){
   const auto& op=s.transforms.items[i];
   supported(op.kind==AETHER_TRANSFORM_TRANSLATE);
   supported(op.x.unit==AETHER_CSS_UNIT_PX&&std::isfinite(op.x.value)&&std::fabs(op.x.value)<=65536*factor);
   supported(op.y.unit==AETHER_CSS_UNIT_PX&&std::isfinite(op.y.value)&&std::fabs(op.y.value)<=65536*factor);
  }
  // Ciclo 10 (Cambio 2, Q3): transform en <html> se rechaza aqui,
  // espejo de la superficie (css() la rechaza por inherited_property,
  // admission.cpp:314) y de la regla opacity-html (:212). Sin esta
  // regla el observable seria rc=0 con la transformada ignorada en
  // silencio: el builder pinta desde layout->root, que es body
  // (layout_engine.cpp:2716-2717; display_list_builder.cpp:1078), y
  // validate_native_root (:805-818) solo comprueba opacity, no
  // transforms. En verify_style el rechazo es limpio:
  // STYLE/UNSUPPORTED (-10/4/3).
  if(node->tag_name=="html")supported(!s.transforms.count);
  // Ciclo 21 (Cambio 4(b)): entero fisico condicionado a la procedencia
  // rem/em. La lambda gana el nombre de la propiedad y exige ademas
  // floor(x.value)==x.value cuando measures->dependency(nombre)
  // (FrozenMeasures::dependency, frozen_style.h:142) incluye
  // MEASURE_SELF_FONT (1) o MEASURE_ROOT_FONT (2), es decir, cuando el
  // valor se resolvio desde em/rem (measure_source_dependencies,
  // measure_state.h:242-251). Sin la procedencia, el chequeo no se
  // aplica: width:1.5px sigue OK en B0 (B9, P-B3) y width:1.6px
  // seguiria OK.
  const auto length=[&](const char* name,aether_css_length x,bool aut=false,float max=8192){
   supported((aut&&x.unit==AETHER_CSS_UNIT_AUTO)||(x.unit==AETHER_CSS_UNIT_PX&&std::isfinite(x.value)&&x.value>=0&&x.value<=max*factor));
   if(measures&&(measures->dependency(name)&(MEASURE_SELF_FONT|MEASURE_ROOT_FONT|MEASURE_VIEWPORT)))supported(std::floor(x.value)==x.value);
  };
  length("width",s.width,true);
  length("margin-top",s.margin.top);length("margin-right",s.margin.right);length("margin-bottom",s.margin.bottom);length("margin-left",s.margin.left);
  length("padding-top",s.padding.top);length("padding-right",s.padding.right);length("padding-bottom",s.padding.bottom);length("padding-left",s.padding.left);
  // Ciclo 21 (Cambio 4(b), M5): el bucle de border-width consulta
  // "border-top-width": border-width es un shorthand, nunca se almacena
  // como clave; los cuatro lados son iguales por el supported() de
  // igualdad ya existente abajo, asi que basta un longhand.
  for(auto x:{s.border_width.top,s.border_width.right,s.border_width.bottom,s.border_width.left})length("border-top-width",x,false,128);
  supported(s.border_width.top.value==s.border_width.right.value&&s.border_width.top.value==s.border_width.bottom.value&&s.border_width.top.value==s.border_width.left.value);
  supported((s.border_styles.top==AETHER_BORDER_STYLE_NONE||s.border_styles.top==AETHER_BORDER_STYLE_SOLID)&&s.border_styles.top==s.border_styles.right&&s.border_styles.top==s.border_styles.bottom&&s.border_styles.top==s.border_styles.left);
  supported(color_ok(s.border_colors.top,false)&&same(s.border_colors.top,s.border_colors.right)&&same(s.border_colors.top,s.border_colors.bottom)&&same(s.border_colors.top,s.border_colors.left));
  if(s.white_space==AETHER_WHITE_SPACE_NORMAL||s.text_align==AETHER_TEXT_ALIGN_CENTER)b2_enabled=true;
  if(inline_node(node)||br(node)){
   supported(s.width.unit==AETHER_CSS_UNIT_AUTO&&s.background_color.a==0);
   for(auto x:{s.margin.top,s.margin.right,s.margin.bottom,s.margin.left,s.padding.top,s.padding.right,s.padding.bottom,s.padding.left,s.border_width.top,s.border_width.right,s.border_width.bottom,s.border_width.left})supported(x.value==0);
   supported(s.border_styles.top==AETHER_BORDER_STYLE_NONE);
   auto* block=node->parent;while(block&&inline_node(block))block=block->parent;require(block);
   auto block_record=map->current->backing()->find_owner(block);require(bool(block_record));aether::layout::BoxStyleSnapshot bs(block_record->style(),block_record->measures());
   supported(s.white_space==bs.white_space&&s.text_align==bs.text_align);
   if(br(node)){
    auto pr=map->current->backing()->find_owner(node->parent);require(bool(pr));aether::layout::BoxStyleSnapshot ps(pr->style(),pr->measures());
    supported(s.font_size==ps.font_size&&s.font_weight==ps.font_weight&&s.line_height==ps.line_height&&same(s.color,ps.color));
   }
  }

 }


 void run(){
  require(!prepared);
  // Ciclo 16 (M2b): el viewport solo admite dpi 1, 1.25, 1.5 o 2 (A1/A2 lo
  // garantizan en la ruta publica; esto es defensa para la
  // construccion directa).
  if(viewport.dpi!=1&&viewport.dpi!=1.25&&viewport.dpi!=1.5&&viewport.dpi!=2)fail();
  stage=AETHER_B0_STAGE_DOM;core(aether_doc_create(&doc));core(aether_doc_parse_html(doc,html.c_str()));verify_dom();
  stage=AETHER_B0_STAGE_CSS;diagnostic_node=AETHER_B0_NO_INDEX;
  // Ciclo 16 (Cambio M2): el env lleva la escala del viewport (dpi 1 o 2,
  // M2b) y la raiz escalada (16*s) para que REM resuelva en fisico.
  const float scale = float(viewport.dpi);
  aether_style_runtime_options_t options{};aether_style_environment_t env{float(viewport.width),float(viewport.height),scale,16.f*scale,0,0,0};core(aether_style_runtime_create(&options,&env,nullptr,nullptr,&runtime));int64_t id{};
  core(aether_style_runtime_add_stylesheet(runtime,b0_ua,0,"private-b0-source-v1",&id,nullptr));
  // Ciclo 20 (Cambio 2(d)): guarda autorado de `clip` en bloques
  // `<style>` (etapa CSS). Antes de add_dom_stylesheet (:350), para cada
  // nodo `<style>` del vector `styles`: tomar su texto (hijos de texto
  // concatenados, como dom_style_source), quitar comentarios `/* */`,
  // dividir en reglas por `}`, dividir cada regla en selector/
  // declaraciones por el primer `{`, y rechazar con fail() (-10/3/3:
  // stage CSS (3), reason UNSUPPORTED (3); ver §0.0 M1) si la lista de
  // selectores — dividida por `,`, con trim — contiene exactamente
  // `html` o `body`, Y el bloque de declaraciones contiene una
  // declaracion `overflow`/`overflow-x`/`overflow-y` cuyo valor contiene
  // la palabra `clip`. Selectores complejos (`html body`, `body > div`)
  // NO los casa este escaneo: hueco residual documentado en §6 (el
  // guarda computado 2(b) sigue cazando sus formas
  // (clip,clip)/(clip,visible)/(visible,clip); solo las formas mixtas
  // normalizadas a `hidden` via selector complejo quedan sin guarda).
  // Mecanismo del triple: fail() usa el `stage` miembro actual; run()
  // fija stage=CSS (3) en :344 y no lo cambia a STYLE (4) hasta :357.
  // No fijar stage=STYLE antes del fail(): el rechazo es genuinamente CSS.
  for(size_t si=0;si<styles.size();++si){
   std::string source;
   for(auto* child:styles[si]->children)if(child->type==AETHER_NODE_TEXT)source+=child->text;
   std::string stripped;
   for(size_t i=0;i<source.size();){
    if(i+1<source.size()&&source[i]=='/'&&source[i+1]=='*'){
     const size_t end=source.find("*/",i+2);
     if(end==std::string::npos)break;
     i=end+2;
    }else{stripped+=source[i];++i;}
   }
   std::string_view rest(stripped);
   while(!rest.empty()){
    const size_t brace=rest.find('}');
    const std::string_view rule=brace==std::string_view::npos?rest:rest.substr(0,brace);
    rest=brace==std::string_view::npos?std::string_view{}:rest.substr(brace+1);
    const size_t open=rule.find('{');
    if(open==std::string_view::npos)continue;
    const std::string_view selectors=rule.substr(0,open);
    const std::string_view decls=rule.substr(open+1);
    bool root_selector=false;
    std::string_view srest=selectors;
    while(!srest.empty()){
     const size_t comma=srest.find(',');
     const std::string_view sel=trim_ws(comma==std::string_view::npos?srest:srest.substr(0,comma));
     if(sel=="html"||sel=="body")root_selector=true;
     if(comma==std::string_view::npos)break;
     srest=srest.substr(comma+1);
    }
    if(!root_selector)continue;
    if(overflow_clip_declared(decls))fail();
   }
  }
  for(size_t i=0;i<styles.size();++i)core(aether::style::add_dom_stylesheet(runtime,doc,styles[i],i,&id));
  if(!aether::style::b0_source_stylesheets_accepted(runtime))fail(AETHER_B0_REASON_CSS_LOSS);
  aether_style_transaction_t tx{};core(aether_style_runtime_prepare_revision(runtime,nodes[0],&env,&tx));const auto committed=aether_style_runtime_commit_revision(runtime,tx,&revision);aether_style_transaction_destroy(tx);core(committed);core(aether_style_revision_create_map(revision,&map));
  epoch=doc->identity->structure_epoch;nonstate=doc->identity->non_state_epoch;
  for(size_t i=0;i<nodes.size();++i){auto record=map->current->backing()->find_owner(nodes[i]);require(bool(record));
   if(!record->typography()||!record->typography()->inputs||!aether::style::b0_source_accounting_accepted(*record->typography()->inputs))fail(AETHER_B0_REASON_CSS_LOSS);
  }
  stage=AETHER_B0_STAGE_STYLE;
  for(size_t i=0;i<nodes.size();++i){diagnostic_node=i;verify_style(nodes[i]);}
  if(!b2_enabled){
   stage=AETHER_B0_STAGE_DOM;size_t count=0;for(const auto& [n,t]:visible)count+=scalars(t,true);
   for(auto* n:nodes)if(n->tag_name=="input")count+=scalars(attribute(n,"value").empty()?attribute(n,"placeholder"):attribute(n,"value"),false);
   if(count>4096)fail(AETHER_B0_REASON_LIMIT,AETHER_ERROR_LIMIT_EXCEEDED);
  }
  stage=AETHER_B0_STAGE_TEXT;
  if(b2_enabled){
   for(auto* n:nodes)if(!metadata(n)&&!control(n))for(auto* c:n->children)if(c->type==AETHER_NODE_TEXT)if(!aether_b2_inline_text_supported(c->text))fail();
   provenance=std::make_unique<B2Provenance>(doc,map,fonts.regular_source(),fonts.bold_source());
  }
  core(aether_layout_create(nullptr,nullptr,&engine));B0SourceSession::install(engine,std::make_shared<Bridge>(this));
  // Ciclo 16 (Cambio L1): el motor resuelve longitudes en fisico.
  engine->scale_quarters = uint32_t(viewport.dpi * 4.0);
  if(provenance){
   size_t controls_visible=0;for(auto* n:nodes)if(control(n)){
    const auto& value=n->tag_name=="button"?visible.at(n):(attribute(n,"value").empty()?attribute(n,"placeholder"):attribute(n,"value"));
    for(size_t at=0;at<value.size();){(void)decode_scalar_utf8(value,at);++controls_visible;}
   }
   provenance->counters().charge(aether::layout::b2::Quota::visible_scalars,controls_visible);
   aether_b2_preflight_document(engine,doc,map);
  }
  for(size_t i=0;i<nodes.size();++i){diagnostic_node=i;auto* node=nodes[i];if(visible.contains(node)||node->tag_name=="input"||(b2_enabled&&!metadata(node))){
   auto record=map->current->backing()->find_owner(node);require(bool(record));std::shared_ptr<const ControlPresentation> presentation;
   aether::layout::BoxStyleSnapshot st(record->style(),record->measures());
   std::string shown=visible.contains(node)?visible.at(node):std::string();
   if(node->tag_name=="input"){
    fonts.reserve_payload(sizeof(ControlPresentation)+sizeof(AtomicControlPlacement)*4+sizeof(NativeControlEntry)*4+4096);
    shown=aether_opaque_control_display_text(node,st.scalars());
    const bool placeholder=attribute(node,"value").empty();
    if(placeholder)require(shown==aether_apply_text_transform(attribute(node,"placeholder"), st.text_transform));
    else if(attribute(node,"type")=="text")require(shown==aether_apply_text_transform(attribute(node,"value"), st.text_transform));
    else {
     // Validate masking before any FontProduct or ShapedRun can own the text.
     size_t count=0;const auto& value=attribute(node,"value");
     for(size_t at=0;at<value.size();){(void)decode_scalar_utf8(value,at);++count;}
     size_t bullets=0;for(size_t at=0;at<shown.size();){require(decode_scalar_utf8(shown,at)==0x2022);++bullets;}
     require(bullets==count);
    }
    auto c=std::make_shared<ControlPresentation>();c->profile=2;c->ordinal=i;c->record=record;c->epoch=epoch;c->nonstate=nonstate;c->type=attribute(node,"type");c->kind=shown.empty()?ControlKind::empty:(placeholder?ControlKind::placeholder:ControlKind::value);c->text=shown;c->shows_placeholder=placeholder;c->color=placeholder?aether_color_rgba{0.42f,0.45f,0.5f,1.f}:st.color;presentation=std::move(c);
   }
   std::shared_ptr<const FontProduct> whole;
   try {if(!b2_enabled||control(node))whole=std::make_shared<const FontProduct>(fonts.product(shown,int(st.font_size),st.font_weight,int(st.line_height),st.font_style));}
   catch(const Error& e){if(e.status==AETHER_ERROR_UNSUPPORTED)fail(AETHER_B0_REASON_GLYPH_MISSING);throw;}
   owners.emplace(node,Owner{i,record,whole,presentation});
  }}
  stage=AETHER_B0_STAGE_LAYOUT;diagnostic_node=AETHER_B0_NO_INDEX;
  HTML_LTR_STAGE(layout);
  auto status=aether_layout_layout(engine,doc,map,float(viewport.width),float(viewport.height),nullptr,nullptr,&layout);
  if(status!=AETHER_OK){if(status==AETHER_ERROR_LIMIT_EXCEEDED)throw Error{status};if(bridge_error!=AETHER_OK)throw Error{bridge_error};core(status);}valid();
  #ifdef AETHER_HTML_LTR_TESTING
  testing::inspect(layout,nullptr);
#endif
  FinalTexts final;FinalControls controls;std::map<aether_node_t,std::string> collected;std::map<aether_node_t,float> baselines;std::vector<const aether_layout_box_s*> todo{layout->root};size_t placed=0;
  while(!todo.empty()){auto* box=todo.back();todo.pop_back();require(box);auto r=box->content_box;for(double d:{double(r.x),double(r.y),double(r.width),double(r.height)})if(!std::isfinite(d))throw Error{AETHER_ERROR_INTERNAL};
   if(box->is_atomic_control){
    require(profile==2&&owners.contains(box->element));const auto& o=owners.at(box->element);const auto& a=box->atomic_control;check_control(a.presentation,box->element,box->style);require(a.presentation==o.control&&box->control_display_text==o.control->text&&box->control_shows_placeholder==o.control->shows_placeholder);
    require(std::isfinite(r.width)&&std::isfinite(r.height)&&r.width>=0&&r.height>=0);
    aether_rectf rr{};if(o.control->text.empty()){require(!a.text.run&&!a.occurrence&&a.text.baseline==0);}else{
     const auto run=a.text.run;require(run&&occurrences.contains(run.get()));const auto& occ=occurrences.at(run.get());require(occ.owner==box->element&&occ.id==a.occurrence&&run->source==o.control->text&&a.text.baseline==run->metrics.baseline);
     rr={r.x,r.y+std::max(0.f,(r.height-run->metrics.height)/2.f),run->metrics.width,run->metrics.height};
     reserve_count(placed,run->glyphs.size(),16384);require(final.emplace(run.get(),FinalText{run,occ.product,rr,o.control->color,true}).second);
    }
    require(controls.emplace(box->element,FinalControl{a,r,rr}).second);collected[box->element]=o.control->text;
   }else {require(!box->atomic_control.presentation&&!box->atomic_control.text.run&&!box->atomic_control.occurrence);}
   if(box->kind==LAYOUT_BOX_TEXT){auto run=box->native_text.run;require(run&&occurrences.contains(run.get()));const auto& occurrence=occurrences.at(run.get());require(occurrence.owner==box->element&&run->source==box->text&&run->metrics.width==r.width&&run->metrics.height==r.height&&run->metrics.baseline==box->native_text.baseline);require(owners.at(box->element).record->style()==box->style.style_owner());
    const float baseline=r.y+run->metrics.baseline;if(!b2_enabled||control(box->element)){if(baselines.contains(box->element))require(baselines.at(box->element)==baseline);else baselines.emplace(box->element,baseline);}
    reserve_count(placed,run->glyphs.size(),16384);collected[box->element]+=box->text;require(final.emplace(run.get(),FinalText{run,occurrence.product,r,box->style.color,true}).second);
   }
   for(auto it=box->children.rbegin();it!=box->children.rend();++it)todo.push_back(*it);
  }
  for(size_t i=1;i<nodes.size();++i)if(!metadata(nodes[i])&&!inline_node(nodes[i])&&!br(nodes[i]))require(aether_layout_result_find_primary_box(layout,nodes[i]));
  // Ciclo 25 (Cambio 6): el esperado se construye con el paseo de hilado
  // (reglas B2 de D8). El camino B2 (con span) no se cubre aquí — el
  // require se salta cuando b2 está activo; lo cubren la puerta
  // (Cambio 7(a)) y el ledger (Cambio 7(b)).
  const auto expected=cap_build_expected(map,nodes[0],[&](aether_node_t owner)->int32_t{
    auto record=map->current->backing()->find_owner(owner);
    if(!record)return AETHER_TEXT_TRANSFORM_NONE;
    aether::layout::BoxStyleSnapshot st(record->style(),record->measures());
    return static_cast<int32_t>(st.text_transform);});
  for(const auto& [node,owner]:owners){if(owner.control)require(controls.contains(node));if(!b2_enabled||control(node)){aether::layout::BoxStyleSnapshot st(owner.record->style(),owner.record->measures());require(collected[node]==(owner.control?owner.control->text:expected.at(node)));}}
  // Validate used (normalized) geometry, including transparent/empty boxes which
  // might emit no paint command. Never test the declared radius against a border.
  for(size_t i=0;i<nodes.size();++i){
   auto* node=nodes[i];auto record=map->current->backing()->find_owner(node);require(bool(record));
   aether::layout::BoxStyleSnapshot st(record->style(),record->measures());
   if(st.border_radii.top_left.horizontal.value==0)continue;
   diagnostic_node=i;auto* box=aether_layout_result_find_primary_box(layout,node);require(box);
   const auto b=box->border_box;
   if(!std::isfinite(b.width)||!std::isfinite(b.height))throw Error{AETHER_ERROR_INTERNAL};
   if(b.width<=0||b.height<=0)fail();
   const auto radii=aether_border_radii_resolve(st.border_radii,b,st.font_size, 4); // M11, Rev 4: radios del snapshot físicos (:991)
   const float radius=radii.top_left_x;
   if(!std::isfinite(radius))throw Error{AETHER_ERROR_INTERNAL};
   if(radius<=0||2*double(radius)>std::min(b.width,b.height))fail();
   const auto border=box->used_border;
   if(!std::isfinite(border.top)||!std::isfinite(border.right)||!std::isfinite(border.bottom)||!std::isfinite(border.left))throw Error{AETHER_ERROR_INTERNAL};
   if(border.top!=border.right||border.top!=border.bottom||border.top!=border.left||border.top<0||border.top>8||border.top>radius)fail();
  }
  diagnostic_node=AETHER_B0_NO_INDEX;diagnostic_command_index=AETHER_B0_NO_INDEX;
  if(provenance)provenance->validate_final(layout);
  stage=AETHER_B0_STAGE_TRANSPORT;
  core(aether_display_list_builder_create(nullptr,nullptr,&builder));
  if(registry)aether_display_list_builder_set_image_dimensions_callback(builder,&ImageRegistry::dimensions,const_cast<ImageRegistry*>(registry.get()));
  std::unique_ptr<NativePaintList> paint2;
  if(scrolls_.empty()){
   core(build_native_opacity(builder,layout,map,nullptr,paint));valid();
  }else{
   // Ciclo 18 (Cambio 4): enumeracion en dos pasadas, espejo del
   // Cambio 3. Los nodes propios de B0 (b0_source_session.cpp:179)
   // dan el orden de documento; nodes[0]=html, nodes[1]=head (DFS
   // pre-orden con pila, :121, :165-168, :179). El barrido por vector
   // sigue dando el orden de documento (head no tiene contenedores de
   // scroll), asi que la enumeracion por ordinal no se ve afectada.
   core(build_native_opacity(builder,layout,map,nullptr,paint));valid();
   std::vector<std::int64_t> by_ordinal;
   {
    std::set<std::int64_t> ids;
    for(const auto& s:paint->scroll)ids.insert(s.id);
    for(size_t i=1;i<nodes.size();++i){
     auto* box=aether_layout_result_find_primary_box(layout,nodes[i]);
     if(!box||!box->element)continue;
     if(ids.count(box->element->style_node_id))by_ordinal.push_back(box->element->style_node_id);
    }
   }
   // Mecanismo de error exacto (D-ERR, M2): ordinal fuera de rango ->
   // fail(INVARIANT, INTERNAL) -> (-14, 7, 7); duplicado ->
   // fail(INVARIANT, INVALID_ARGUMENT) -> (-6, 7, 7). El stage es
   // TRANSPORT (fijado arriba, leido por diagnostic_stage()).
   std::vector<char> seen(by_ordinal.size(),0);
   for(const auto& req:scrolls_){
    if(req.container_ordinal>=by_ordinal.size())fail(AETHER_B0_REASON_INVARIANT,AETHER_ERROR_INTERNAL);
    if(seen[req.container_ordinal])fail(AETHER_B0_REASON_INVARIANT,AETHER_ERROR_INVALID_ARGUMENT);
    seen[req.container_ordinal]=1;
   }
   // Escalado: physical = css * double(viewport.dpi) (dpi =
   // scale_quarters/4.0, puesto por create_impl). Pasada 2 con un
   // NativeScrollInput con EXACTAMENTE una entrada por id; las no
   // pedidas llevan 0,0.
   NativeScrollInput input;
   const double dpi=double(viewport.dpi);
   for(size_t k=0;k<by_ordinal.size();++k){
    double x=0,y=0;
    for(const auto& req:scrolls_)if(req.container_ordinal==k){x=req.x*dpi;y=req.y*dpi;}
    input.push_back({by_ordinal[k],x,y});
   }
   core(build_native_opacity(builder,layout,map,nullptr,input,paint2));valid();
  }
  NativePaintList& active=paint2?*paint2:*paint;
  #ifdef AETHER_HTML_LTR_TESTING
  testing::inspect(layout,&active);
#endif
  for(const auto& [node,o]:owners)if(o.control){aether::layout::BoxStyleSnapshot st(o.record->style(),o.record->measures());check_control(o.control,node,st);}
  if(registry)registry->attach(NativeListAccess::list(active),active);
  masks=finalize_paint(active,final,fonts,controls,profile,"AetherB0",BoxPaintPolicy::source_rounded);valid();HTML_LTR_STAGE(snapshot);auto snapshot=preparation::snapshot_native_opacity(active);
  if(auto e=std::get_if<preparation::Error>(&snapshot)) {
   if(e->code==preparation::ErrorCode::UNSUPPORTED_TAG) {
    stage=AETHER_B0_STAGE_PREPARATION;
    if(e->index)diagnostic_command_index=*e->index;
    throw Error{AETHER_ERROR_UNSUPPORTED};
   }
   throw Error{e->code==preparation::ErrorCode::OUT_OF_MEMORY?AETHER_ERROR_OUT_OF_MEMORY:e->code==preparation::ErrorCode::LIMIT_EXCEEDED?AETHER_ERROR_LIMIT_EXCEEDED:AETHER_ERROR_INTERNAL};
  }
  stage=AETHER_B0_STAGE_PREPARATION;HTML_LTR_STAGE(preparation);auto frame=preparation::prepare(std::get<preparation::Snapshot>(snapshot));if(auto e=std::get_if<preparation::Error>(&frame))throw Error{e->code==preparation::ErrorCode::OUT_OF_MEMORY?AETHER_ERROR_OUT_OF_MEMORY:e->code==preparation::ErrorCode::LIMIT_EXCEEDED?AETHER_ERROR_LIMIT_EXCEEDED:AETHER_ERROR_INTERNAL};valid();prepared.emplace(std::get<preparation::PreparedFrame>(std::move(frame)));
 }
};
void B0SourceSession::install(aether_layout_engine_s* e,std::shared_ptr<HtmlLtrMeasureBridge> b){require(e&&!e->layout_in_progress&&!e->html_ltr_bridge_&&!e->text_selection_&&!e->synthetic_text_policy_&&!e->text_measurer&&!e->contextual_text_measurer);e->html_ltr_bridge_=std::move(b);}
B0SourceSession::B0SourceSession(std::string h,std::vector<uint8_t> r,std::vector<uint8_t> b,Viewport v):state_(std::make_unique<State>(std::move(h),std::move(r),std::move(b),v)){}
void B0SourceSession::set_image_registry(std::shared_ptr<const ImageRegistry> registry){state_->registry=std::move(registry);}
void B0SourceSession::set_scroll_offsets(const aether_scroll_container_offset_t* scrolls, std::size_t count){state_->scrolls_.assign(scrolls,scrolls+count);}
B0SourceSession::~B0SourceSession()=default;
const preparation::PreparedFrame& B0SourceSession::prepare(){try{state_->run();return *state_->prepared;}catch(const aether::layout::b2::LimitExceeded&){throw B0SourceError{AETHER_ERROR_LIMIT_EXCEEDED,state_->stage,AETHER_B0_REASON_LIMIT,state_->diagnostic_node};}catch(const aether::layout::b2::InvalidLedger&){throw B0SourceError{AETHER_ERROR_INTERNAL,state_->stage,AETHER_B0_REASON_INVARIANT,state_->diagnostic_node};}catch(const Error& e){throw B0SourceError{e.status,state_->stage,e.status==AETHER_ERROR_LIMIT_EXCEEDED?AETHER_B0_REASON_LIMIT:e.status==AETHER_ERROR_OUT_OF_MEMORY?AETHER_B0_REASON_ALLOCATION:e.status==AETHER_ERROR_UNSUPPORTED?AETHER_B0_REASON_UNSUPPORTED:AETHER_B0_REASON_INVARIANT,state_->diagnostic_node,state_->diagnostic_command_index};}}
const std::vector<std::shared_ptr<const text::GlyphMaskA8>>& B0SourceSession::masks()const noexcept{return state_->masks;}
uint32_t B0SourceSession::diagnostic_stage()const noexcept{return state_->stage;}
uint64_t B0SourceSession::diagnostic_node()const noexcept{return state_->diagnostic_node;}
}
