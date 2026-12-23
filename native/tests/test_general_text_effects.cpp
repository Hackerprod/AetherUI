#ifdef NDEBUG
#error assertions required
#endif
// Render propio, T4.8 y T4.5 (texto): sombra de texto con desenfoque y texto
// con degradado en la ruta general.
//  1. El desenfoque de text_effects contra la integral exacta de la gaussiana
//     (la misma de la sombra de caja): bloques de tinta, sigma de 0,05 a 200,
//     los dos caminos (directo y por bloques), y recortado a una parte.
//  2. Sombra de texto en un cuadro real, a varias escalas y desenfoques: el
//     texto sin desenfocar da la tinta y cada píxel se compara con la
//     convolución exacta en doble precisión.
//  3. Texto con degradado en un cuadro real: cada píxel contra el degradado
//     promediado con 16x16 muestras (la definición de los rellenos) por la tinta. Ángulos, paradas duras y
//     translúcidas, opacidad del elemento y escalas. Ningún color medio.
//  4. Decoraciones: dentro del degradado y de la sombra; con color propio, aparte.
//  5. Rápido == oráculo; giros, recortes con radio y grupos sin incidencias.
//  6. Caché: el mismo cuadro movido píxeles enteros no recalcula nada y pinta
//     lo mismo que una superficie nueva; un cambio de decoración o de parada sí.
//  7. Lo inválido se rechaza con su motivo.
// argv[1] = DejaVuSans.ttf, argv[2] = DejaVuSans-Bold.ttf (fixtures del repo).
#include "gpu_pages.h"
#include "../src/rendering/display_list_types.h"
#include "../src/rendering/general/general_render.h"
#include "../src/rendering/general/text_effects.h"
#include "../src/rendering/general/text_host_handle.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <tuple>
#include <vector>
namespace r=aether::rendering;
namespace g=aether::rendering::general;
namespace fx=aether::rendering::general::text_effects;
namespace sm=aether::rendering::software::shadow_math;
#define CHECK(x) do{ if(!(x)){std::cerr<<"FAIL "<<__LINE__<<": "#x"\n";std::exit(1);} }while(0)
#define OK(x) CHECK((x)==AETHER_OK)
static std::vector<unsigned char> slurp(const char* path){std::ifstream f(path,std::ios::binary);CHECK(f.good());return {std::istreambuf_iterator<char>(f),{}};}

struct Shot {
 bool ok{};std::optional<r::preparation::Error> preparation;g::Report report;int w{},h{};std::vector<std::uint8_t> px;
 const std::uint8_t* at(int x,int y)const{return px.data()+(std::size_t(y)*std::size_t(w)+std::size_t(x))*4;}
};
using Edit=std::function<void(std::vector<aether_paint_command_t>&)>;
static Shot paint(r::FrameStore& store,aether_display_list_t list,g::TextHost* th,float scale,std::uint32_t flags=0) {
 Shot s;const auto out=g::render_display_list(store,list,th,flags,scale,s.report);
 s.preparation=out.preparation;s.ok=!out.preparation&&out.render.status==r::software::Status::ok;
 if(!s.ok)return s;
 std::optional<r::Frame> frame;CHECK(store.copy_confirmed(frame)==r::FrameStatus::ok&&frame);
 r::Viewport v;CHECK(store.current_viewport(v)==r::FrameStatus::ok);
 s.w=v.width;s.h=v.height;s.px=frame->pixels;CHECK(s.px.size()==std::size_t(s.w)*std::size_t(s.h)*4);
 return s;
}
static Shot shoot(aether_display_list_t list,g::TextHost* th,int w,int h,float scale=1,const Edit& edit={},std::uint32_t flags=0) {
 auto& commands=list->commands;const auto saved=commands;if(edit)edit(commands);
 r::FrameStore store;CHECK(store.resize({int(std::lround(w*scale)),int(std::lround(h*scale)),scale})==r::FrameStatus::ok);
 auto s=paint(store,list,th,scale,flags);commands=saved;return s;
}
static int count_tag(aether_display_list_t list,int tag){int n=0;for(const auto& c:list->commands)n+=int(c.tag)==tag;return n;}
static Edit only(int tag){return [tag](std::vector<aether_paint_command_t>& cs){for(auto& c:cs){
 if(c.tag==AETHER_PAINT_DRAW_TEXT&&tag!=AETHER_PAINT_DRAW_TEXT)c.data.draw_text.color.a=0;
 if(c.tag==AETHER_PAINT_DRAW_TEXT_SHADOW&&tag!=AETHER_PAINT_DRAW_TEXT_SHADOW)c.data.draw_text_shadow.shadow.color.a=0;}};}
static aether_text_decoration lines(std::uint32_t which,std::int32_t style,aether_color_rgba color,float thickness){aether_text_decoration d{};d.lines=which;d.style=style;d.color=color;d.thickness=thickness;return d;}

// ---- 1 -----------------------------------------------------------------------------
static void blur_reference() {
 fx::Ink ink;
 ink.pieces={{{3,2,40,6},false},{{3,6,9,44},false},{{30,12,33,41},false},{{60,20,61,21},false},{{70,3,95,44},false}};
 const auto extent=ink.bounds();
 double worst=0;
 for(const double sigma:{.05,.2,.45,.5,1.,2.5,5.,7.9,8.1,12.,16.1,24.1,40.,75.,200.}) {
  const auto soft=fx::blur(ink,sigma,extent.inflate(fx::blur_reach(sigma)));
  const auto part=fx::PixelBox{20,-9,71,33};
  const auto cut=fx::blur(ink,sigma,part);
  CHECK(cut.box.r<=part.r&&cut.box.l>=part.l&&cut.box.t>=part.t&&cut.box.b<=part.b);
  const int w=soft.box.r-soft.box.l,cw=cut.box.r-cut.box.l;double local=0,part_error=0;
  const int step=sigma>20?3:1;
  for(int y=soft.box.t;y<soft.box.b;y+=step)for(int x=soft.box.l;x<soft.box.r;x+=step) {
   double exact=0;
   for(const auto& q:ink.pieces)exact+=sm::integral(x,x+1.0,q.box.l,q.box.r,sigma)*sm::integral(y,y+1.0,q.box.t,q.box.b,sigma);
   const double got=soft.values[std::size_t(y-soft.box.t)*std::size_t(w)+std::size_t(x-soft.box.l)];
   local=std::max(local,std::abs(got-exact));
   if(x>=cut.box.l&&x<cut.box.r&&y>=cut.box.t&&y<cut.box.b)
    part_error=std::max(part_error,std::abs(got-double(cut.values[std::size_t(y-cut.box.t)*std::size_t(cw)+std::size_t(x-cut.box.l)])));
  }
  std::printf("desenfoque sigma %6.2f: error maximo %.6f, recortado %.6f\n",sigma,local,part_error);
  CHECK(local<1.0/4000);   // menos de una decima de nivel de 8 bits
  CHECK(part_error<2e-4);
  worst=std::max(worst,local);
 }
 std::printf("desenfoque: peor error %.6f (%.3f niveles de 8 bits)\n",worst,worst*255);
}

// Un efecto enorme se recorta a lo que se ve: los mismos bytes que entero. La
// misma tinta, con y sin un trozo lejano que dispara el recorte.
static void cropped_effects() {
 fx::Ink near;near.pieces={{{40,30,900,700},false},{{1000,100,1300,130},false}};
 fx::Ink far=near;far.pieces.push_back({{40,9000,60,9010},false});
 r::preparation::LinearGradientFill g;g.gradient_rect={0,0,1400,800};g.direction_x=.6f;g.direction_y=.8f;g.opacity=.9f;
 g.stops={{0,{1,0,0,1}},{.4f,{0,1,0,.5f}},{.4f,{1,1,0,1}},{1,{0,0,1,1}}};
 const fx::PixelBox view{300,200,1250,650};
 CHECK(near.bounds().area()<=fx::whole_area&&far.bounds().area()>fx::whole_area);
 const auto whole=fx::gradient(near,g,3.25,-7.5,view,nullptr),part=fx::gradient(far,g,3.25,-7.5,view,nullptr);
 const auto flat=[&](const auto& tiles,int step,auto bytes){std::vector<std::uint8_t> out(std::size_t(view.area())*std::size_t(step));
  for(const auto& t:tiles){const auto [w,h,data,stride]=bytes(t);for(int y=0;y<h;++y)for(int x=0;x<w;++x){const int X=t.x+40-view.l+x,Y=t.y+30-view.t+y;if(X<0||Y<0||X>=view.r-view.l||Y>=view.b-view.t)continue;
   std::memcpy(out.data()+(std::size_t(Y)*std::size_t(view.r-view.l)+std::size_t(X))*std::size_t(step),data+std::size_t(y)*stride+std::size_t(x)*std::size_t(step),std::size_t(step));}}
  return out;};
 const auto image=[](const fx::Effect::GradientTile& t){return std::tuple{int(t.image->width),int(t.image->height),t.image->pixels.data(),std::size_t(t.image->width)*4};};
 const auto a=flat(whole->gradient,4,image),b=flat(part->gradient,4,image);
 CHECK(a==b&&std::count(a.begin(),a.end(),std::uint8_t(0))<std::ptrdiff_t(a.size())/2+std::ptrdiff_t(a.size())/3);
 for(const double sigma:{3.,20.}) {
  const auto s0=fx::shadow(near,sigma,16*64,view,nullptr),s1=fx::shadow(far,sigma,16*64,view,nullptr);
  const auto mask=[](const fx::Effect::ShadowTile& t){return std::tuple{int(t.mask->width),int(t.mask->height),t.mask->bytes.data(),std::size_t(t.mask->stride)};};
  // Las baldosas cuentan desde la esquina de la tinta, que es la misma en las dos.
  const auto m0=flat(s0->shadow,1,mask),m1=flat(s1->shadow,1,mask);
  int worst=0;for(std::size_t i=0;i<m0.size();++i)worst=std::max(worst,std::abs(int(m0[i])-int(m1[i])));
  CHECK(worst<=1&&*std::max_element(m0.begin(),m0.end())==255);
  for(const auto& t:s1->shadow)CHECK(int(t.mask->width)<=fx::shadow_tile_width&&int(t.mask->height)<=fx::shadow_tile_height);
 }
 CHECK(!fx::shadow(near,3,16*64,{5000,5000,5100,5100},nullptr)&&!fx::gradient(near,g,0,0,{-500,0,-400,100},nullptr));
}

// ---- 2 -----------------------------------------------------------------------------
static const char* const shadow_html="<body><p>Hígado&amp;Ñandú,42</p></body>";
static std::string shadow_css(const char* shadow,const char* extra=""){return std::string("body{font-family:sans-serif;font-size:22px;background:#ffffff;color:#000000}p{white-space:nowrap;margin:60px 60px;text-shadow:")+shadow+";"+extra+"}";}
static void shadow_frames(aether_text_host_t host) {
 auto* th=&host->host;const int W=328,H=152;
 struct Case{const char* shadow;double blur;int dx,dy;};
 for(const Case c:{Case{"4px 3px 1px #000",1,4,3},{"4px 3px 0.5px #000",.5,4,3},{"0 0 4px #000",4,0,0},{"-6px 8px 13px #000",13,-6,8},{"2px 0 30px #000",30,2,0},{"0 4px 70px #000",70,0,4}})
 for(const float scale:{1.f,1.25f,2.f}) {
  gpu_pages::Scene s;gpu_pages::build(s,host,shadow_html,shadow_css(c.shadow).c_str(),W,H);
  CHECK(count_tag(s.list,AETHER_PAINT_DRAW_TEXT_SHADOW)==1); // una palabra: un solo redondeo de máscara y otro al componer
  const int words=count_tag(s.list,AETHER_PAINT_DRAW_TEXT_SHADOW);
  // La tinta: la misma sombra sin desenfoque, palabra a palabra.
  const auto sigma=c.blur*double(scale)/2;
  const auto soft=shoot(s.list,th,W,H,scale,only(AETHER_PAINT_DRAW_TEXT_SHADOW));
  CHECK(soft.ok&&soft.report.issue_count==0&&soft.report.degraded==0);
  std::vector<double> expect(std::size_t(soft.w)*std::size_t(soft.h),1.0); // luz que pasa
  for(int k=0;k<words;++k) {
   const auto one=shoot(s.list,th,W,H,scale,[&](std::vector<aether_paint_command_t>& cs){only(AETHER_PAINT_DRAW_TEXT_SHADOW)(cs);int n=0;for(auto& q:cs)if(q.tag==AETHER_PAINT_DRAW_TEXT_SHADOW){q.data.draw_text_shadow.shadow.blur_radius=0;if(n++!=k)q.data.draw_text_shadow.shadow.color.a=0;}});
   CHECK(one.ok);
   const int reach=int(std::ceil(6*sigma))+1;std::vector<double> w(std::size_t(reach)+1);
   // Doble promedio de la gaussiana (píxel de tinta y píxel de destino) por cuadratura.
   for(int d=0;d<=reach;++d){double v=0;for(int i=0;i<64;++i){const double lo=d+i/64.0;v+=sm::integral(lo,lo+1.0/64,0,1,sigma);}w[std::size_t(d)]=v;}
   const int ow=one.w,oh=one.h;std::vector<double> ink(std::size_t(ow)*std::size_t(oh)),mid(ink.size()),out(ink.size());
   for(std::size_t i=0;i<ink.size();++i)ink[i]=(255-one.px[i*4])/255.0;
   for(int y=0;y<oh;++y)for(int x=0;x<ow;++x){const double a=ink[std::size_t(y)*std::size_t(ow)+std::size_t(x)];if(a==0)continue;for(int q=std::max(0,x-reach);q<=std::min(ow-1,x+reach);++q)mid[std::size_t(y)*std::size_t(ow)+std::size_t(q)]+=a*w[std::size_t(std::abs(q-x))];}
   for(int y=0;y<oh;++y){bool any=false;for(int x=0;x<ow&&!any;++x)any=mid[std::size_t(y)*std::size_t(ow)+std::size_t(x)]!=0;if(!any)continue;
    for(int q=std::max(0,y-reach);q<=std::min(oh-1,y+reach);++q)for(int x=0;x<ow;++x)out[std::size_t(q)*std::size_t(ow)+std::size_t(x)]+=mid[std::size_t(y)*std::size_t(ow)+std::size_t(x)]*w[std::size_t(std::abs(q-y))];}
   for(std::size_t i=0;i<out.size();++i)expect[i]*=1-out[i];
  }
  int worst=0;double darkest=1;
  for(std::size_t i=0;i<expect.size();++i){worst=std::max(worst,int(std::ceil(std::abs(soft.px[i*4]-255*expect[i])-.5)));darkest=std::min(darkest,expect[i]);CHECK(soft.px[i*4+3]==255);}
  std::printf("sombra '%s' x%.2f: como mucho %d/255 de la referencia (mas oscuro %.2f)\n",c.shadow,double(scale),worst,darkest);

  CHECK(worst<=1);CHECK(darkest<.99);
 }
}

// ---- 3 -----------------------------------------------------------------------------
struct Stop{double at,R,G,B,A;};
static void gradient_frames(aether_text_host_t host) {
 auto* th=&host->host;const int W=300,H=92;
 struct Case{const char* css;double angle;std::vector<Stop> stops;double opacity;};
 const std::vector<Case> cases{
  {"linear-gradient(90deg,#ff0000,#0000ff)",90,{{0,1,0,0,1},{1,0,0,1,1}},1},
  {"linear-gradient(180deg,#ff0000,#00ff00 40%,#0000ff)",180,{{0,1,0,0,1},{.4,0,1,0,1},{1,0,0,1,1}},1},
  {"linear-gradient(37deg,#ff0000 20%,#00ff00 20%,#00ff00 61%,#0000ff 61%)",37,{{.2,1,0,0,1},{.2,0,1,0,1},{.61,0,1,0,1},{.61,0,0,1,1}},1},
  {"linear-gradient(90deg,#ff0000 33.3%,#0000ff 33.3%)",90,{{.333,1,0,0,1},{.333,0,0,1,1}},1},
  {"linear-gradient(-70deg,rgba(255,0,0,.2),rgba(0,0,255,.9))",-70,{{0,1,0,0,.2},{1,0,0,1,.9}},.6}};
 // La caja se ciñe a la palabra: el degradado es el mismo si se resuelve para una que para otra.
 for(const auto& c:cases)for(const float scale:{1.f,1.25f,2.f}) {
  const std::string css=std::string("body{font-family:sans-serif;font-size:26px;font-weight:700;background:#ffffff}p{display:inline-block;white-space:nowrap;margin:20px 17.3px;background:")+c.css+";background-clip:text;color:transparent;opacity:"+std::to_string(c.opacity)+"}";
  gpu_pages::Scene s;gpu_pages::build(s,host,"<body><p>Degradado</p></body>",css.c_str(),W,H);
  CHECK(count_tag(s.list,AETHER_PAINT_DRAW_TEXT_GRADIENT)==1);
  const auto got=shoot(s.list,th,W,H,scale);
  CHECK(got.ok&&got.report.issue_count==0&&got.report.degraded==0&&got.report.first_issue_index<0);
  // La tinta: el mismo comando como texto negro.
  aether_rectf box{};double opacity=0; // la del comando: el motor la reparte a su manera
  const auto ink=shoot(s.list,th,W,H,scale,[&](std::vector<aether_paint_command_t>& cs){for(auto& q:cs)if(q.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT){
   const auto d=q.data.draw_text_gradient;box=d.rect;opacity=d.opacity;aether_paint_command_t t{};t.tag=AETHER_PAINT_DRAW_TEXT;t.data.draw_text.text=d.text;t.data.draw_text.rect=d.rect;std::memcpy(t.data.draw_text.font_family,d.font_family,64);
   t.data.draw_text.font_size=d.font_size;t.data.draw_text.font_weight=d.font_weight;t.data.draw_text.text_align=d.text_align;t.data.draw_text.color={0,0,0,1};q=t;}});
  CHECK(ink.ok);
  const double rad=c.angle*std::acos(-1.0)/180,ux=std::sin(rad),uy=-std::cos(rad);
  const double gw=double(box.width)*double(scale),gh=double(box.height)*double(scale),gx=double(box.x)*double(scale)+gw/2,gy=double(box.y)*double(scale)+gh/2,length=std::abs(gw*ux)+std::abs(gh*uy);
  const auto color=[&](double x,double y,double* out) {
   const double t=.5+((x-gx)*ux+(y-gy)*uy)/length;const auto& st=c.stops;std::size_t k=0;while(k<st.size()&&st[k].at<=t)++k;
   const Stop& a=k?st[k-1]:st[0];const Stop& b=k<st.size()?st[k]:st.back();const double u=k&&k<st.size()?(t-a.at)/(b.at-a.at):0;
   out[0]=a.B*a.A+(b.B*b.A-a.B*a.A)*u;out[1]=a.G*a.A+(b.G*b.A-a.G*a.A)*u;out[2]=a.R*a.A+(b.R*b.A-a.R*a.A)*u;out[3]=a.A+(b.A-a.A)*u;
  };
  int worst=0,inked=0;double least[3]{1,1,1},most[3]{};std::size_t two=0;
  for(int y=0;y<got.h;++y)for(int x=0;x<got.w;++x) {
   const double m=(255-ink.at(x,y)[0])/255.0;double mean[4]{};
   if(m>0)for(int j=0;j<16;++j)for(int i=0;i<16;++i){double q[4];color(x+(i+.5)/16,y+(j+.5)/16,q);for(int k=0;k<4;++k)mean[k]+=q[k]/256;}
   for(int k=0;k<3;++k) {
    const double want=255*(1-mean[3]*opacity*m)+255*mean[k]*opacity*m;
    const int d=int(std::ceil(std::abs(got.at(x,y)[k]-want)-.5));worst=std::max(worst,d);two+=d>1;
   }
   if(m>.99){++inked;for(int k=0;k<3;++k){least[k]=std::min(least[k],got.at(x,y)[k]/255.0);most[k]=std::max(most[k],got.at(x,y)[k]/255.0);}}
  }
  std::printf("degradado %s x%.2f: como mucho %d/255 (%zu canales a mas de 1); rojo %.2f-%.2f, azul %.2f-%.2f\n",c.css,double(scale),worst,two,least[2],most[2],least[0],most[0]);
  // Una muestra que cae justo en una parada dura puede quedar a un lado u otro
  // por el redondeo de la caja en float: 1/256 del salto, un nivel más.
  CHECK(inked>200&&worst<=2&&two*200<=std::size_t(inked));
  if(c.stops[0].at==0)CHECK(worst<=1);
  // Nada de color medio: los extremos de rojo y azul se ven en la misma palabra.
  const double seen=opacity==1?.25:.05;CHECK(most[0]-least[0]>seen&&most[2]-least[2]>seen);
 }
}

// ---- 4 a 7 ---------------------------------------------------------------------------
static const char* const effects_css=
 "body{font-family:sans-serif;font-size:24px;background:#f4f4f8;color:#123}"
 ".a{margin:14px 12.3px 0;background:linear-gradient(80deg,#ff3d00,#ffd000 45%,#5b2bd6);background-clip:text;color:transparent;text-shadow:0 2px 6px rgba(20,20,60,.55)}"
 ".b{margin:10px 12.3px 0;text-shadow:1px 1px 0 #fff,0 3px 9.5px rgba(200,0,80,.8)}";
static const char* const effects_html="<body><p class='a'>Título con dos efectos</p><p class='b'>Sombra doble</p></body>";
static void effects(aether_text_host_t host) {
 auto* th=&host->host;const int W=360,H=120;
 gpu_pages::Scene s;gpu_pages::build(s,host,effects_html,effects_css,W,H);
 CHECK(count_tag(s.list,AETHER_PAINT_DRAW_TEXT_GRADIENT)>0&&count_tag(s.list,AETHER_PAINT_DRAW_TEXT_SHADOW)>0);
 // Rápido y oráculo, byte a byte.
 for(const float scale:{1.f,1.25f,1.5f,2.f}) {
  const auto fast=shoot(s.list,th,W,H,scale),slow=shoot(s.list,th,W,H,scale,{},g::reference_flag);
  if(fast.px!=slow.px){int n=0,first=-1;for(std::size_t i=0;i<fast.px.size();++i)if(fast.px[i]!=slow.px[i]){++n;if(first<0)first=int(i);}std::printf("x%.2f: %d bytes distintos, el primero en (%d,%d)\n",double(scale),n,first/4%fast.w,first/4/fast.w);}
  if(!fast.ok||!slow.ok)std::printf("x%.2f: rapido %d, oraculo %d (motivo %d)\n",double(scale),fast.ok,slow.ok,int(slow.ok?fast.report.first_issue_reason:slow.report.first_issue_reason));
  CHECK(fast.ok&&slow.ok&&fast.report.issue_count==0&&fast.px==slow.px);
 }
 const auto plain=shoot(s.list,th,W,H);
 // Decoraciones: el subrayado del degradado lleva el degradado y el de la sombra
 // se desenfoca; con color propio va aparte, liso.
 const aether_color_rgba none{0,0,0,0},green{0,1,0,1};
 const auto with=[&](aether_text_decoration d,int tag)->Edit{return [=](std::vector<aether_paint_command_t>& cs){for(auto& c:cs){
  if(c.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT&&tag==c.tag)c.data.draw_text_gradient.decoration=d;
  if(c.tag==AETHER_PAINT_DRAW_TEXT_SHADOW&&tag==c.tag)c.data.draw_text_shadow.decoration=d;}};};
 const auto count_green=[](const Shot& q){int n=0;for(std::size_t i=0;i<q.px.size();i+=4)n+=q.px[i]==0&&q.px[i+1]==255&&q.px[i+2]==0;return n;};
 const auto changed=[&](const Shot& q){int n=0;for(std::size_t i=0;i<q.px.size();i+=4)n+=std::memcmp(&q.px[i],&plain.px[i],4)!=0;return n;};
 for(const int tag:{int(AETHER_PAINT_DRAW_TEXT_GRADIENT),int(AETHER_PAINT_DRAW_TEXT_SHADOW)})
  for(const int style:{AETHER_TEXT_DECORATION_STYLE_SOLID,AETHER_TEXT_DECORATION_STYLE_DOTTED}) {
   const auto inside=shoot(s.list,th,W,H,1,with(lines(AETHER_TEXT_DECORATION_UNDERLINE,style,none,4),tag));
   const auto apart=shoot(s.list,th,W,H,1,with(lines(AETHER_TEXT_DECORATION_UNDERLINE|AETHER_TEXT_DECORATION_LINE_THROUGH,style,green,4),tag));
   CHECK(inside.ok&&apart.ok&&inside.report.issue_count==0&&apart.report.issue_count==0);
   CHECK(changed(inside)>100&&count_green(inside)==0);
   CHECK(tag==AETHER_PAINT_DRAW_TEXT_GRADIENT?count_green(apart)>200:changed(apart)>200);
   CHECK(shoot(s.list,th,W,H,1,with(lines(AETHER_TEXT_DECORATION_UNDERLINE,style,none,4),tag),g::reference_flag).px==inside.px);
  }
 // Giro, recorte con radio y grupo de opacidad: sin incidencias y con tinta.
 {
  const std::string css=std::string(effects_css)+".a{transform:rotate(7deg)}.c{width:150px;height:40px;overflow:hidden;border-radius:18px}";
  gpu_pages::Scene q;gpu_pages::build(q,host,"<body><p class='a'>Girado</p><div class='c'><p class='b'>Recortado largo</p></div></body>",css.c_str(),W,160);
  const auto a=shoot(q.list,th,W,160),b=shoot(q.list,th,W,160,1,{},g::reference_flag);
  CHECK(a.ok&&b.ok&&a.report.issue_count==0&&a.px==b.px);
 }
 // Caché: la página movida píxeles enteros.
 {
  r::FrameStore store;CHECK(store.resize({W,H,1})==r::FrameStatus::ok);
  const auto first=paint(store,s.list,th,1);CHECK(first.ok);
  const auto before=g::text_effect_counts(store);CHECK(before.stores>0);
  const auto shift=[](float dy)->Edit{return [dy](std::vector<aether_paint_command_t>& cs){aether_paint_command_t push{};push.tag=AETHER_PAINT_PUSH_TRANSFORM;push.data.push_transform.matrix={1,0,0,1,0,dy};cs.insert(cs.begin(),push);aether_paint_command_t pop{};pop.tag=AETHER_PAINT_POP_TRANSFORM;cs.push_back(pop);};};
  auto& commands=s.list->commands;const auto saved=commands;
  for(const float dy:{-3.f,-17.f,-40.f}) {
   shift(dy)(commands);const auto moved=paint(store,s.list,th,1);commands=saved;
   CHECK(moved.ok);const auto fresh=shoot(s.list,th,W,H,1,shift(dy));CHECK(fresh.ok&&moved.px==fresh.px);
  }
  const auto after=g::text_effect_counts(store);
  std::printf("cache: %llu calculados en el primer cuadro, %llu despues de tres desplazamientos (%llu aciertos)\n",(unsigned long long)before.stores,(unsigned long long)after.stores,(unsigned long long)after.hits);
  CHECK(after.stores==before.stores&&after.hits>2*before.stores);
  // Un cambio que solo está en la decoración o en una parada no reutiliza el cuadro.
  const auto again=paint(store,s.list,th,1);CHECK(again.px==first.px);
  with(lines(AETHER_TEXT_DECORATION_UNDERLINE,AETHER_TEXT_DECORATION_STYLE_SOLID,none,4),AETHER_PAINT_DRAW_TEXT_GRADIENT)(commands);
  const auto lined=paint(store,s.list,th,1);commands=saved;CHECK(lined.ok&&!lined.report.reused_preparation&&lined.px!=first.px);
  for(auto& c:commands)if(c.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT){auto& stop=c.data.draw_text_gradient.gradient.stops[0];const auto keep=stop.color;stop.color={0,1,1,1};const auto cyan=paint(store,s.list,th,1);stop.color=keep;CHECK(cyan.ok&&!cyan.report.reused_preparation&&cyan.px!=first.px);break;}
 }
 // Fuera de la superficie, enormes y transparentes.
 {
  const auto far=shoot(s.list,th,W,H,1,[](std::vector<aether_paint_command_t>& cs){for(auto& c:cs)if(c.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT)c.data.draw_text_gradient.rect.y=5000;else if(c.tag==AETHER_PAINT_DRAW_TEXT_SHADOW)c.data.draw_text_shadow.shadow.offset_y=6000;});
  CHECK(far.ok&&far.report.issue_count==0);
  const auto huge=shoot(s.list,th,W,H,2,[](std::vector<aether_paint_command_t>& cs){for(auto& c:cs)if(c.tag==AETHER_PAINT_DRAW_TEXT_SHADOW)c.data.draw_text_shadow.shadow.blur_radius=1500;});
  CHECK(huge.ok&&huge.report.issue_count==0);
 }
 // Rechazos con motivo.
 {
  const auto one=shoot(s.list,th,W,H,1,[](std::vector<aether_paint_command_t>& cs){for(auto& c:cs)if(c.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT)c.data.draw_text_gradient.gradient.stop_count=1;});
  CHECK(!one.ok&&one.report.first_issue_reason==g::Reason::text_gradient);
  const auto nan=shoot(s.list,th,W,H,1,[](std::vector<aether_paint_command_t>& cs){for(auto& c:cs)if(c.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT)c.data.draw_text_gradient.opacity=std::nanf("");});
  CHECK(!nan.ok&&nan.report.first_issue_reason==g::Reason::invalid_payload);
  for(const std::uint32_t flags:{0u,g::diagnostic_flag}) {
   const auto spread=shoot(s.list,th,W,H,1,[](std::vector<aether_paint_command_t>& cs){for(auto& c:cs)if(c.tag==AETHER_PAINT_DRAW_TEXT_SHADOW)c.data.draw_text_shadow.shadow.spread_radius=2;},flags);
   CHECK(spread.ok==(flags!=0)&&spread.report.first_issue_reason==g::Reason::text_shadow_blur);
  }
  const auto empty=shoot(s.list,th,W,H,1,[](std::vector<aether_paint_command_t>& cs){for(auto& c:cs)if(c.tag==AETHER_PAINT_DRAW_TEXT_GRADIENT)c.data.draw_text_gradient.rect.width=0;});
  CHECK(empty.ok&&empty.report.issue_count==0);
  const auto hostless=shoot(s.list,nullptr,W,H);
  CHECK(!hostless.ok&&hostless.report.first_issue_reason==g::Reason::text_not_resolved);
 }
}

int main(int argc,char** argv) {
 CHECK(argc>=3);
 const auto regular=slurp(argv[1]),bold=slurp(argv[2]);
 aether_text_host_t host=nullptr;OK(aether_text_host_create(&host));
 OK(aether_text_host_add_font(host,"DejaVu Sans",400,regular.data(),regular.size()));
 OK(aether_text_host_add_font(host,"DejaVu Sans",700,bold.data(),bold.size()));
 OK(aether_text_host_add_alias(host,"sans-serif","DejaVu Sans"));
 blur_reference();
 cropped_effects();
 shadow_frames(host);
 gradient_frames(host);
 effects(host);
 aether_text_host_destroy(host);
 std::puts("aether.text-effects: OK");
 return 0;
}
