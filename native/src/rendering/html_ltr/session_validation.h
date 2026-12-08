#pragma once
#include "session.h"
#include "admission.h"
#include "../../layout/layout_internal.h"
#include "../../css/computed_style_handle.h"
#include <map>
#include <string_view>
namespace aether::rendering::html_ltr::session_validation {
inline void require(bool v){if(!v)throw Error{AETHER_ERROR_INTERNAL};}
inline void core(aether_status_t s){if(s!=AETHER_OK)throw Error{s==AETHER_ERROR_OUT_OF_MEMORY?s:AETHER_ERROR_INTERNAL};}
inline constexpr const char* ua=
 "html,body,div,h1,p,img {display:block;position:static;box-sizing:content-box;width:auto;height:auto;margin-top:0px;margin-right:0px;margin-bottom:0px;margin-left:0px;padding-top:0px;padding-right:0px;padding-bottom:0px;padding-left:0px;border-width:0px;border-style:none;overflow:visible;opacity:1;background-color:transparent;}"
 "html {overflow-x:clip;overflow-y:clip;font-family:AetherLTR;font-size:16px;font-weight:400;line-height:24px;color:#202020;white-space:nowrap;text-align:start;direction:ltr;writing-mode:horizontal-tb;}";
inline aether_color_rgba color(unsigned rgb){return {float((rgb>>16)&255)/255,float((rgb>>8)&255)/255,float(rgb&255)/255,1};}
inline bool same(aether_color_rgba a,aether_color_rgba b){return a.r==b.r&&a.g==b.g&&a.b==b.b&&a.a==b.a;}
inline unsigned number(const std::string& s){unsigned n=0;for(char c:s){if(c<'0'||c>'9')break;n=n*10+unsigned(c-'0');}return n;}
inline unsigned rgb(const std::string& s){unsigned n=0;for(size_t i=1;i<s.size();++i){char c=s[i];n=n*16+unsigned(c<='9'?c-'0':(c|32)-'a'+10);}return n;}
inline Inventory admit_startup(std::string_view html,size_t font_bytes,uint32_t profile,uint32_t scale_quarters){
 if(font_bytes>16u*1024u*1024u||html.size()>65536)throw Error{AETHER_ERROR_LIMIT_EXCEEDED};
 // Reserve a conservative 1 MiB inventory/session allowance before recognition.
 // Together with copied inputs this is below the 32 MiB logical session quota;
 // FontProvider receives the same reservation before any subsequent H work.
 if(font_bytes+html.size()+1024u*1024u>32u*1024u*1024u)throw Error{AETHER_ERROR_LIMIT_EXCEEDED};
 HTML_LTR_STAGE(inventory);
 auto inventory=admit(html,profile);
 // Ciclo 16 (Cambio M3): admit() valida CSS puro (font-size 8..48,
 // line-height 8..96, lh>=fs); aqui se escala el inventario a fisico
 // para que verify_style y measure() comparen escalado contra escalado.
 // B0 no usa admit_startup.
 // Ciclo 17 (M3f): half-up entero (v*q+2)/4, la misma formula del
 // viewport; identica a std::round(v*q/4) para enteros positivos.
 // La division entera anterior (factor=quarters/4) truncaba a 1 para 5/6.
 for(auto& node:inventory.nodes){
   node.inherited.font_size=(node.inherited.font_size*scale_quarters+2)/4;
   node.inherited.line_height=(node.inherited.line_height*scale_quarters+2)/4;
 }
 return inventory;
}
inline bool trivia_same(std::string_view authored,std::string_view parsed) {
 // The HTML parser normalizes CRLF and bare CR to LF. Trivia has no visible
 // semantics, but its position and normalized whitespace must still match.
 size_t j=0;
 for(size_t i=0;i<authored.size();++i){char c=authored[i];
  if(c!=' '&&c!='\t'&&c!='\r'&&c!='\n')return false;
  if(c=='\r'){if(i+1<authored.size()&&authored[i+1]=='\n')++i;c='\n';}
  if(j==parsed.size()||parsed[j++]!=c)return false;
 }
 return j==parsed.size();
}
struct Flat {aether_computed_style_t s{};~Flat(){aether_computed_style_free(&s);}};
inline void verify_style(aether_style_map_t map,aether_node_t node,const Node& authored,uint32_t scale_quarters){
 auto handle=aether_style_map_get(map,node);require(handle);
 // LAY-01: aether_computed_style_copy now projects private measure state neutrally instead of refusing it. This profile
 // keeps its own refusal (same condition as b0_source_session.cpp), in addition to the admission.cpp whitelist.
 if(handle->measures&&(!handle->measures->contextual_lengths().empty()||!handle->measures->intrinsic_keywords().empty()||handle->measures->scalars().flex_order!=0||handle->measures->scalars().direction_rtl||handle->measures->scalars().writing_mode!=0||handle->measures->scalars().word_break!=0||handle->measures->scalars().overflow_wrap!=0||handle->measures->scalars().text_overflow!=0||!handle->measures->scalars().scrollbar.standard_default()||!handle->measures->scalars().table_style.initial()||handle->measures->scalars().box_flags!=0)){aether_computed_style_handle_destroy(handle);throw Error{AETHER_ERROR_INTERNAL};}
 Flat flat;auto code=aether_computed_style_copy(handle,&flat.s);aether_computed_style_handle_destroy(handle);core(code);const auto& s=flat.s;
 const auto& e=authored.inherited;
 require(s.font_size==e.font_size&&s.font_weight==int(e.font_weight)&&s.line_height==e.line_height&&same(s.color,color(e.color_rgb))&&std::string_view(s.font_family)=="AetherLTR");
 require(s.display==AETHER_DISPLAY_BLOCK&&s.position==AETHER_POSITION_STATIC&&s.box_sizing==AETHER_BOX_SIZING_CONTENT_BOX&&((authored.tag=="img")?s.height.unit==AETHER_CSS_UNIT_PX:(s.height.unit==AETHER_CSS_UNIT_AUTO||(authored.tag!="html"&&authored.tag!="body"&&authored.tag!="input"&&authored.tag!="button"&&s.height.unit==AETHER_CSS_UNIT_PX)))&&s.visible&&s.white_space==AETHER_WHITE_SPACE_NOWRAP&&s.text_align==AETHER_TEXT_ALIGN_START&&s.text_transform==AETHER_TEXT_TRANSFORM_NONE&&s.letter_spacing==0.f&&((authored.tag=="html")?(s.overflow_x==AETHER_OVERFLOW_CLIP&&s.overflow_y==AETHER_OVERFLOW_CLIP):((s.overflow_x==AETHER_OVERFLOW_VISIBLE||s.overflow_x==AETHER_OVERFLOW_HIDDEN||s.overflow_x==AETHER_OVERFLOW_AUTO||s.overflow_x==AETHER_OVERFLOW_SCROLL||s.overflow_x==AETHER_OVERFLOW_CLIP)&&(s.overflow_y==AETHER_OVERFLOW_VISIBLE||s.overflow_y==AETHER_OVERFLOW_HIDDEN||s.overflow_y==AETHER_OVERFLOW_AUTO||s.overflow_y==AETHER_OVERFLOW_SCROLL||s.overflow_y==AETHER_OVERFLOW_CLIP))));
 // Ciclo 15 (Cambio 2): overflow admitido por valores COMPUTADOS (tras
 // normalize_overflow_axes, style_runtime_core.cpp:445-463): horizontal y
 // vertical en {visible,hidden,auto,scroll,clip}. `height` px admitida
 // en cajas de bloque no-raiz (el rango 1..2048 lo garantiza css(),
 // Cambio 1); `img` sigue exigiendo PX; html/body/input/button siguen
 // exigiendo AUTO. html sigue exigiendo CLIP en ambos ejes. `body` con
 // cualquier eje != VISIBLE se rechaza en css() (Cambio 1 del ciclo 14,
 // Q3), no aqui.
 require(!s.has_text_gradient&&(s.background_layers.count==0||(s.background_layers.count==1&&((s.background_layers.items[0].kind==AETHER_BACKGROUND_LAYER_IMAGE_URL&&s.background_layers.items[0].image_source&&*s.background_layers.items[0].image_source)||s.background_layers.items[0].kind==AETHER_BACKGROUND_LAYER_LINEAR_GRADIENT)))&&!s.backdrop_filters.count&&!s.transition_properties&&!s.transition_duration&&!s.transition_delay&&s.z_index_kind==AETHER_Z_INDEX_AUTO);
 // Ciclo 04 (Cambio 2): box_shadows admitidas exigiendo inset == FALSE por
 // sombra (sin re-chequeo de topes: los garantiza css(), §2.5). `inset` es
 // el único caso de pérdida silenciosa en el builder; si una futura
 // modificación lo admitiera en css(), la página fallaría en voz alta aquí.
 for(int32_t i=0;i<s.box_shadows.count;++i)require(s.box_shadows.items[i].inset==AETHER_FALSE);
 // Ciclo 13 (Cambio 2): text_shadows admitidas exigiendo
 // inset == FALSE y spread == 0 por sombra (sin re-chequeo de
 // topes: los garantiza css(), §2.5). inset y spread son los dos
 // casos de perdida silenciosa en el runtime (shadow_list_parse
 // con box=false los rechaza y la declaracion se perderia sin
 // que nadie lo notara); si una futura modificacion los admitiera
 // en css(), la pagina fallaria en voz alta aqui.
 for(int32_t i=0;i<s.text_shadows.count;++i)require(s.text_shadows.items[i].inset==AETHER_FALSE&&s.text_shadows.items[i].spread_radius==0);
 // Ciclo 05 (Cambio 2): transforms admitidas exigiendo kind TRANSLATE por
 // operación (sin re-chequeo de topes: los garantiza css(), §2.5). Cualquier
 // otro kind parsea bien en el runtime pero el kernel lo rechaza.
 for(int32_t i=0;i<s.transforms.count;++i)require(s.transforms.items[i].kind==AETHER_TRANSFORM_TRANSLATE);
 // Ciclo 07 (Cambio 2): opacity admitida en [0,1]. Es defensa en
 // profundidad, no admisión: css() garantiza el texto (§2.4) y el runtime
 // clampa el valor, asi que este require es inalcanzable por CSS declarado
 // (su fallo indicaria un bug del runtime, no un error del autor, y por
 // eso va por require() -> INTERNAL, no por unsupported()). Sin
 // re-chequeo de topes y SIN comparacion con lo declarado: el valor
 // computado es el clampado (2 -> 1, -1 -> 0). La forma de comparacion
 // rechaza NaN sin necesitar isfinite (NaN>=0 es falso).
 require(s.opacity>=0&&s.opacity<=1);
 const auto zero_radius=[](aether_corner_radius r){return r.horizontal.value==0&&r.vertical.value==0;};
 require(zero_radius(s.border_radii.top_left)&&zero_radius(s.border_radii.top_right)&&zero_radius(s.border_radii.bottom_left)&&zero_radius(s.border_radii.bottom_right));
 std::map<std::string,std::string> ds(authored.declarations.begin(),authored.declarations.end());
 // Ciclo 16 (M9, Rev 4): el plano es físico (:2125/:991/M7) y lo declarado es CSS;
 // comparar sin escalar da -14 a escala 2 (Defecto 1: 200 != 100). El factor es
 // exacto en enteros (lo declarado es px entero o auto; pixels(), admission.cpp:38-45).
 const float factor=float(scale_quarters)/4.f;
 const auto length=[&](const std::string& key,aether_css_length actual,bool aut=false){auto it=ds.find(key);if((it==ds.end()&&aut)||(it!=ds.end()&&it->second=="auto")){require(actual.unit==AETHER_CSS_UNIT_AUTO);return;}require(actual.unit==AETHER_CSS_UNIT_PX&&actual.value==(it==ds.end()?0:float(number(it->second)))*factor);};
 length("width",s.width,true);
 length("height",s.height,true);
 const auto edges=[&](const char* prefix,aether_css_edges x){length(std::string(prefix)+"-top",x.top);length(std::string(prefix)+"-right",x.right);length(std::string(prefix)+"-bottom",x.bottom);length(std::string(prefix)+"-left",x.left);};
 edges("margin",s.margin);edges("padding",s.padding);
 for(auto x:{s.border_width.top,s.border_width.right,s.border_width.bottom,s.border_width.left})length("border-width",x);
 auto bg=ds.find("background-color");require(same(s.background_color,bg==ds.end()||bg->second=="transparent"?aether_color_rgba{0,0,0,0}:color(rgb(bg->second))));
 auto bs=ds.find("border-style");const int border=bs!=ds.end()&&bs->second=="solid"?AETHER_BORDER_STYLE_SOLID:AETHER_BORDER_STYLE_NONE;
 require(s.border_styles.top==border&&s.border_styles.right==border&&s.border_styles.bottom==border&&s.border_styles.left==border);
 if(auto bc=ds.find("border-color");bc!=ds.end()){auto col=color(rgb(bc->second));require(same(s.border_colors.top,col)&&same(s.border_colors.right,col)&&same(s.border_colors.bottom,col)&&same(s.border_colors.left,col));}
}

inline void verify_dom(aether_doc_t doc,const Inventory& inventory,std::vector<aether_node_t>& nodes){
  nodes.resize(inventory.nodes.size());std::vector<std::pair<aether_node_t,size_t>> pending{{aether_doc_get_document_element(doc),0}};
  while(!pending.empty()){auto [node,idx]=pending.back();pending.pop_back();const auto& authored=inventory.nodes[idx];require(node&&node->type==AETHER_NODE_ELEMENT&&node->tag_name==authored.tag&&!node->is_generated);nodes[idx]=node;
   if(authored.tag=="input"||authored.tag=="button"){
    const auto attribute=[&](const char* name){auto it=node->attributes.find(name);return it==node->attributes.end()?std::string():it->second;};
    require(attribute("type")==authored.type&&attribute("value")==authored.value&&attribute("placeholder")==authored.placeholder);
    if(authored.tag=="input"){require(node->children.empty());continue;}
   }
   // Ciclo 12 (Cambio 3, Edición 3): <img> espeja la rama input/button.
   // El cross-check `src` ata el DOM parseado con el inventario admitido.
   if(authored.tag=="img"){
    const auto attribute=[&](const char* name){auto it=node->attributes.find(name);return it==node->attributes.end()?std::string():it->second;};
    require(attribute("src")==authored.src);
    require(node->children.empty());
   }
   if(authored.leaf()){require(node->children.size()==(authored.text.empty()?0u:1u));if(!authored.text.empty())require(node->children[0]->type==AETHER_NODE_TEXT&&node->children[0]->text==authored.text);continue;}
   size_t child=0,trivia=0;
   for(auto* n:node->children){if(n->type==AETHER_NODE_TEXT){require(trivia<authored.trivia.size()&&authored.trivia[trivia].before_child==child&&trivia_same(authored.trivia[trivia].text,n->text));++trivia;}else{require(n->type==AETHER_NODE_ELEMENT&&child<authored.children.size());pending.push_back({n,authored.children[child++]});}}
   require(child==authored.children.size()&&trivia==authored.trivia.size());
  }
  for(auto n:nodes)require(n);
  require(aether_doc_get_body(doc)==nodes[1]);
 }
}
