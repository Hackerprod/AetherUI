#ifdef NDEBUG
#error assertions required
#endif
// Texto y estilo prestado del elemento, en la lista publica:
//  1. Opacidad: un fragmento de texto cuyo elemento tiene caja no vuelve a
//     aplicar la opacidad de ese elemento (0.6 salia 0.36), ni plegada en los
//     comandos ni con grupos de opacidad. El de un elemento en linea, que no
//     tiene caja, si lleva la suya, multiplicada por la de su contenedor.
//  2. background-clip: text: el degradado es el de la caja del elemento, no uno
//     por palabra. Cada comando lleva su trozo, con las paradas en su propio
//     rectangulo: se comprueba el color en varios puntos de cada palabra contra
//     el degradado de la caja entera, con paradas duras, translucidas, en px,
//     en diagonal y en varias lineas.
//  3. El degradado llega al texto de los descendientes (en linea, bloques, flex,
//     tablas), que heredan `transparent`; no al de los posicionados con absolute
//     o fixed. Con color propio, encima. Igual al rehacer solo un nodo.
// argv[1] = DejaVuSans.ttf (fixture del repo).
#include <aether/aether.h>
#include <aether/aether_text_host.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#define CHECK(x) do{ if(!(x)){std::fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);std::exit(1);} }while(0)
#define OK(x) CHECK((x)==AETHER_OK)
using Color=std::array<double,4>;                       // premultiplicado
struct Stop { double at; Color color; };
struct Item { int tag{}; std::string text; double alpha{}; aether_rectf rect{}; double dx{},dy{}; std::vector<Stop> stops; };
static aether_text_host_t host;
static std::vector<Item> list_of(const std::string& html,const std::string& css,bool groups=false,const char* node=nullptr) {
 aether_doc_t doc{};aether_style_runtime_t runtime{};aether_style_map_t styles{};aether_layout_engine_t engine{};aether_layout_result_t layout{};
 aether_display_list_builder_t builder{};aether_display_list_t list{};
 OK(aether_doc_create(&doc));OK(aether_doc_parse_html(doc,html.c_str()));
 aether_style_runtime_options_t options{};aether_style_environment_t env{400,300,1,16,0,0,0};int64_t sheet=0;aether_style_update_t* updates=nullptr;
 OK(aether_style_runtime_create(&options,&env,nullptr,nullptr,&runtime));
 OK(aether_style_runtime_add_stylesheet(runtime,"*{margin:0;padding:0;border:0;}html,body,div,p{display:block;}span,b{display:inline;}body{font-family:sans-serif;font-size:16px;color:#000}",0,"reset",&sheet,nullptr));
 OK(aether_style_runtime_add_stylesheet(runtime,css.c_str(),2,"consumer",&sheet,nullptr));
 const auto count=aether_style_runtime_resolve_subtree(runtime,aether_doc_get_document_element(doc),&updates);CHECK(count>=0);aether_style_updates_free(updates,count);
 OK(aether_style_runtime_create_resolved_style_map(runtime,doc,&styles));OK(aether_layout_create(aether_text_host_measure,host,&engine));
 OK(aether_layout_layout(engine,doc,styles,400,300,nullptr,nullptr,&layout));
 OK(aether_display_list_builder_create(aether_text_host_measure,host,&builder));
 if(groups)OK(aether_display_list_builder_set_opacity_groups(builder,AETHER_TRUE));
 if(node)OK(aether_display_list_build_node_with_styles(builder,layout,styles,aether_doc_get_element_by_id(doc,node),nullptr,&list));
 else OK(aether_display_list_build(builder,layout,nullptr,&list));
 std::vector<Item> out;
 for(int i=0;i<aether_display_list_get_count(list);++i) {
  aether_paint_command_t c{};OK(aether_display_list_get_command(list,i,&c));Item item;item.tag=int(c.tag);
  if(c.tag==AETHER_PAINT_DRAW_TEXT){item.text=c.data.draw_text.text;item.alpha=c.data.draw_text.color.a;item.rect=c.data.draw_text.rect;}
  else if(c.tag==AETHER_PAINT_DRAW_TEXT_SHADOW){item.text=c.data.draw_text_shadow.text;item.alpha=c.data.draw_text_shadow.shadow.color.a;}
  else if(c.tag==AETHER_PAINT_FILL_ROUNDED_RECT)item.alpha=c.data.fill_rounded_rect.color.a;
  else if(c.tag==AETHER_PAINT_BEGIN_OPACITY_GROUP)item.alpha=c.data.opacity_group.opacity;
  else if(c.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT) {
   const auto& t=c.data.draw_text_gradient;item.text=t.text;item.alpha=t.opacity;item.rect=t.rect;item.dx=t.gradient.direction_x;item.dy=t.gradient.direction_y;
   double last=0;
   for(int k=0;k<t.gradient.stop_count;++k){const auto& s=t.gradient.stops[k];const double a=s.color.a;
    CHECK(s.offset>=last&&s.offset<=1);last=s.offset;item.stops.push_back({s.offset,{s.color.r*a,s.color.g*a,s.color.b*a,a}});}
   CHECK(item.stops.size()>=2);
  }
  aether_paint_command_free(&c);out.push_back(std::move(item));
 }
 aether_display_list_destroy(list);aether_display_list_builder_destroy(builder);aether_layout_result_destroy(layout);aether_layout_destroy(engine);
 aether_style_map_destroy(styles);aether_style_runtime_destroy(runtime);aether_doc_destroy(doc);
 return out;
}
static double alpha_of(const std::vector<Item>& items,const char* text,int tag=AETHER_PAINT_DRAW_TEXT) {
 for(const auto& i:items)if(i.tag==tag&&i.text==text)return i.alpha;
 std::fprintf(stderr,"falta '%s'\n",text);std::exit(1);
}
static bool near(double a,double b,double e=1e-4){return std::abs(a-b)<=e;}

static void opacity() {
 for(const bool groups:{false,true}) {
  // Con grupos, la opacidad de los elementos con caja vive en el grupo.
  const auto boxed=[&](double folded){return groups?1.0:folded;};
  auto l=list_of("<body><p>uno dos</p></body>","p{opacity:.6;background:#f00;text-shadow:1px 1px #000}",groups);
  CHECK(near(alpha_of(l,"uno"),boxed(.6))&&near(alpha_of(l,"dos"),boxed(.6))&&near(alpha_of(l,"uno",AETHER_PAINT_DRAW_TEXT_SHADOW),boxed(.6)));
  CHECK(std::any_of(l.begin(),l.end(),[&](const Item& i){return i.tag==AETHER_PAINT_FILL_ROUNDED_RECT&&near(i.alpha,boxed(.6));}));
  l=list_of("<body><div><p>uno</p></div></body>","div,p{opacity:.5}",groups);CHECK(near(alpha_of(l,"uno"),boxed(.25)));
  l=list_of("<body><div><p>uno</p></div></body>","div{opacity:.5}",groups);CHECK(near(alpha_of(l,"uno"),boxed(.5)));
  l=list_of("<body><p>uno <span>dos</span></p></body>","span{opacity:.5}",groups);CHECK(near(alpha_of(l,"uno"),1)&&near(alpha_of(l,"dos"),.5));
  l=list_of("<body><p>uno <span>dos</span></p></body>","p,span{opacity:.5}",groups);CHECK(near(alpha_of(l,"uno"),boxed(.5))&&near(alpha_of(l,"dos"),groups?.5:.25));
  l=list_of("<body><p>uno <span>dos</span></p></body>","span{display:inline-block;opacity:.5}",groups);CHECK(near(alpha_of(l,"uno"),1)&&near(alpha_of(l,"dos"),boxed(.5)));
  l=list_of("<body><div>uno<p>dos</p>tres</div></body>","div{opacity:.5}",groups);
  CHECK(near(alpha_of(l,"uno"),boxed(.5))&&near(alpha_of(l,"dos"),boxed(.5))&&near(alpha_of(l,"tres"),boxed(.5)));
  l=list_of("<body><div>uno<p>dos</p></div></body>","div{display:flex;opacity:.5}",groups);CHECK(near(alpha_of(l,"uno"),boxed(.5))&&near(alpha_of(l,"dos"),boxed(.5)));
 }
 const auto l=list_of("<body><p>uno</p></body>","p{opacity:.6;background:linear-gradient(90deg,#f00,#00f);background-clip:text}");
 CHECK(near(alpha_of(l,"uno",AETHER_PAINT_DRAW_TEXT_GRADIENT),.6));
}

static Color ramp(const std::vector<Stop>& s,double t) {
 if(t<=s.front().at)return s.front().color;
 for(std::size_t i=1;i<s.size();++i)if(t<s[i].at){const double k=(t-s[i-1].at)/(s[i].at-s[i-1].at);Color c;for(int j=0;j<4;++j)c[j]=s[i-1].color[j]+(s[i].color[j]-s[i-1].color[j])*k;return c;}
 return s.back().color;
}
static double along(aether_rectf r,double dx,double dy,double x,double y) {
 return ((x-r.x-r.width/2.)*dx+(y-r.y-r.height/2.)*dy)/(std::abs(r.width*dx)+std::abs(r.height*dy))+.5;
}
// Cada palabra de `items`, en una rejilla de puntos, contra las paradas de `area`.
static void same_ramp(const std::vector<Item>& items,aether_rectf area,const std::vector<Stop>& stops,int words) {
 int seen=0;double worst=0;
 for(const auto& i:items) {
  if(i.tag!=AETHER_PAINT_DRAW_TEXT_GRADIENT)continue;
  ++seen;
  for(int k=0;k<=20;++k)for(int j=0;j<=4;++j) {
   const double x=i.rect.x+i.rect.width*(k+.013)/20.03,y=i.rect.y+i.rect.height*(j+.017)/4.04;
   const double t=along(area,i.dx,i.dy,x,y);
   // Justo en una parada dura el redondeo decide el lado.
   bool edge=false;for(std::size_t s=1;s<stops.size();++s)edge|=stops[s].at==stops[s-1].at&&std::abs(t-stops[s].at)<1e-4;
   if(edge)continue;
   const auto want=ramp(stops,t),got=ramp(i.stops,along(i.rect,i.dx,i.dy,x,y));
   for(int c=0;c<4;++c)worst=std::max(worst,std::abs(want[c]-got[c]));
  }
 }
 CHECK(seen==words);
 if(worst>=1.0/1024){std::fprintf(stderr,"peor diferencia %f\n",worst);std::exit(1);}
}
static void gradient() {
 const Color red{1,0,0,1},blue{0,0,1,1},green{0,1,0,1},glass{0,.5,0,.5};
 const char* const clip=";background-clip:text;color:transparent;";
 const auto css=[&](const char* box,const char* image){return std::string(box)+"background:"+image+clip+"}";};
 // El area es la caja de relleno: dentro del borde, con el padding.
 auto l=list_of("<body><p>uno dos tres</p></body>",css("p{width:200px;padding:0 10px;border:2px solid #0f0;","linear-gradient(90deg,#f00,#00f)"));
 same_ramp(l,{2,2,220,l[3].rect.height},{{0,red},{1,blue}},5);
 l=list_of("<body><p>uno dos tres</p></body>",css("p{width:160px;height:60px;","linear-gradient(200deg,#f00 10%,#0f0 10%,rgba(0,255,0,.5) 40%,#00f 40%,#f00 90%)"));
 same_ramp(l,{0,0,160,60},{{.1,red},{.1,green},{.4,glass},{.4,blue},{.9,red}},5);
 // Paradas en px, dos lineas y diagonal.
 l=list_of("<body><p>uno dos tres cuatro</p></body>",css("p{width:90px;height:50px;","linear-gradient(to bottom right,#f00 10px,#00f 50px)"));
 CHECK(std::any_of(l.begin(),l.end(),[](const Item& i){return i.text=="tres"&&i.rect.y>10;}));
 const double length=(90+50)*std::sqrt(.5);same_ramp(l,{0,0,90,50},{{10/length,red},{50/length,blue}},6);
 // Fuera de la rampa queda un color liso.
 l=list_of("<body><p>uno dos</p></body>",css("p{width:390px;","linear-gradient(90deg,#f00 80%,#00f 90%)"));
 same_ramp(l,{0,0,390,20},{{.8,red},{.9,blue}},3);
 // En linea: sus fragmentos, uno detras de otro, tambien al partirse en lineas.
 l=list_of("<body><p>uno <span>dos tres</span></p></body>",css("span{","linear-gradient(90deg,#f00,#00f)"));
 double left=1e9,right=0;for(const auto& i:l)if(i.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT){left=std::min(left,double(i.rect.x));right=std::max(right,double(i.rect.x)+i.rect.width);}
 CHECK(left>20);same_ramp(l,{float(left),0,float(right-left),20},{{0,red},{1,blue}},3);
 l=list_of("<body><p>uno <span>dos tres cuatro</span></p></body>",css("p{width:75px}span{","linear-gradient(90deg,#f00,#00f)"));
 double previous=1;int lines=1;float y=-1;
 for(const auto& i:l)if(i.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT) {
  if(y>=0&&i.rect.y>y)++lines;
  y=i.rect.y;
  CHECK(near(i.stops.front().color[0],previous,2e-3));previous=i.stops.back().color[0]; // sigue donde acabo la anterior
 }
 CHECK(lines>=2&&near(previous,0,1e-3));
}
static void descendants() {
 const std::vector<Stop> stops{{0,{1,0,0,1}},{1,{0,0,1,1}}};
 const std::string clip="background:linear-gradient(90deg,#f00,#00f);background-clip:text;color:transparent;",wide="{width:200px;"+clip;
 const auto plain=[](const std::vector<Item>& l,const char* t){return std::any_of(l.begin(),l.end(),[&](const Item& i){return i.tag==AETHER_PAINT_DRAW_TEXT&&i.text==t;});};
 const auto painted=[](const std::vector<Item>& l,const char* t){return std::any_of(l.begin(),l.end(),[&](const Item& i){return i.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT&&i.text==t;});};
 struct Case{const char* html;std::string css;int words;};
 for(const auto& c:std::vector<Case>{
  {"<p>uno <b>dos</b> tres</p>","p"+wide+"}",5},
  {"<p>uno <span>dos <b>tres</b></span></p>","p"+wide+"}",5},
  {"<div><p>uno</p><p>dos <b>tres</b></p></div>","div"+wide+"}",4},
  {"<p>uno <b>dos</b></p>","p"+wide+"}b{display:inline-block}",3},
  {"<p>uno <b>dos</b></p>","p"+wide+"}b{position:relative}",3},
  {"<div>uno<p>dos</p></div>","div"+wide+"display:flex}",2},
  {"<table><tr><td>uno</td><td>dos</td></tr></table>","table"+wide+"display:table}tr{display:table-row}td{display:table-cell}",2}}) {
  const auto l=list_of(std::string("<body>")+c.html+"</body>",c.css);
  same_ramp(l,{0,0,200,20},stops,c.words);CHECK(!plain(l,"uno")&&!plain(l,"dos")&&!plain(l,"tres"));
 }
 // El degradado es de un elemento en linea: el nieto y el inline-block siguen su linea.
 for(const char* extra:{"","b{display:inline-block}"}) {
  const auto l=list_of("<body><p>uno <span>dos <b>tres</b></span></p></body>","span{"+clip+"}"+extra);
  double left=1e9,right=0;for(const auto& i:l)if(i.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT){left=std::min(left,double(i.rect.x));right=std::max(right,double(i.rect.x)+i.rect.width);}
  CHECK(left>20&&plain(l,"uno"));same_ramp(l,{float(left),0,float(right-left),20},stops,3);
 }
 // Color propio: opaco lo tapa; translucido va encima.
 auto l=list_of("<body><p>uno <b>dos</b></p></body>","p"+wide+"}b{color:#0f0}");CHECK(near(alpha_of(l,"dos"),1)&&!painted(l,"dos")&&painted(l,"uno"));
 l=list_of("<body><p>uno <b>dos</b></p></body>","p"+wide+"}b{color:rgba(0,255,0,.5)}");CHECK(near(alpha_of(l,"dos"),.5)&&painted(l,"dos")&&l[l.size()-3].tag==AETHER_PAINT_DRAW_TEXT);
 // Fuera del flujo no llega; su propio degradado gana al de fuera.
 for(const char* position:{"absolute","fixed"}){l=list_of("<body><p>uno <b>dos</b></p></body>","p"+wide+"}b{position:"+position+"}");CHECK(painted(l,"uno")&&!painted(l,"dos"));}
 l=list_of("<body><p>uno <b>dos</b></p></body>","p"+wide+"}b{background:linear-gradient(90deg,#0f0,#0f0);background-clip:text}");
 for(const auto& i:l)if(i.text=="dos")CHECK(i.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT&&near(i.stops[0].color[1],1)&&near(i.stops[0].color[0],0));
 // Opacidad: la del padre y la del hijo, una vez cada una.
 l=list_of("<body><div><p>uno</p></div></body>","div"+wide+"opacity:.5}p{opacity:.5}");CHECK(near(alpha_of(l,"uno",AETHER_PAINT_DRAW_TEXT_GRADIENT),.25));
 // Un nodo suelto (los trozos que rehace un :hover) sale como en la lista entera.
 for(const char* css:{"","#b{position:relative}"}) {
  const std::string html="<body><div><p>uno</p><p id='b'>dos <b>tres</b></p></div></body>",sheet="div"+wide+"padding-left:30px}"+css;
  const auto all=list_of(html,sheet),one=list_of(html,sheet,false,"b");
  same_ramp(one,{0,0,230,20},stops,3);
  for(const auto& i:one)if(i.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT)CHECK(std::any_of(all.begin(),all.end(),[&](const Item& a){return a.text==i.text&&a.rect.x==i.rect.x&&a.stops.size()==i.stops.size()&&a.stops[0].color==i.stops[0].color;}));
 }
 l=list_of("<body><div><p id='b'>dos</p></div></body>","div"+wide+"}#b{position:absolute}",false,"b");CHECK(!painted(l,"dos"));
}
int main(int argc,char** argv) {
 CHECK(argc>=2);std::ifstream f(argv[1],std::ios::binary);const std::vector<unsigned char> font{std::istreambuf_iterator<char>(f),{}};CHECK(!font.empty());
 OK(aether_text_host_create(&host));OK(aether_text_host_add_font(host,"DejaVu Sans",400,font.data(),font.size()));OK(aether_text_host_add_alias(host,"sans-serif","DejaVu Sans"));
 opacity();gradient();descendants();aether_text_host_destroy(host);
 std::puts("aether.text-opacity-gradient: OK");
}
