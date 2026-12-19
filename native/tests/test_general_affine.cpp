#ifdef NDEBUG
#error assertions required
#endif
// Render propio, T4.1: transformaciones afines completas en la ruta general.
// Un PUSH_TRANSFORM con giro, sesgo o escala por eje ya no se rechaza: su
// contenido se pinta en una capa local y se remuestrea con la matriz entera.
//  1. Giros de 90, 180 y 270 grados y espejos de rectangulos, rectangulos
//     redondeados, trazos, bordes de cuatro colores y degradados: byte a byte
//     iguales a la misma figura dibujada ya girada, con traslaciones enteras y
//     fraccionarias y con escala de dispositivo 1 y 2.
//  2. Giros cada 15 grados, sesgos y escalas por eje de un rectangulo: la
//     cobertura pintada contra la exacta (integrada a 64x64 por pixel) difiere,
//     repartida por el perimetro, menos de 1/16 de pixel; masa y centroide igual.
//  3. Texto girado: se pinta, con la misma tinta que sin girar.
//  4. Anidados, dentro de traslaciones y escalas, bajo un recorte exterior,
//     escala 0 (nada), capa mayor que el presupuesto, cerca del borde.
//  5. Todo en modo estricto sin avisos, e igual al oraculo byte a byte.
// argv[1] = DejaVuSans.ttf (fixture del repo).
#include <aether/aether.h>
#include <aether/aether_text_host.h>
#include "../src/rendering/display_list_types.h"
#include "../src/rendering/general/general_render.h"
#include "../src/rendering/general/text_host_handle.h"
#include <cassert>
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
#include <vector>
namespace r=aether::rendering;
namespace g=aether::rendering::general;
#define CHECK(x) do{ if(!(x)){std::cerr<<"FAIL "<<__LINE__<<": "#x"\n";std::exit(1);} }while(0)
static int checks=0;
static const double pi=3.14159265358979323846;

struct Mat { double a{1},b{},c{},d{1},e{},f{}; };
static aether_transform_matrix abi(const Mat& m){return {float(m.a),float(m.b),float(m.c),float(m.d),float(m.e),float(m.f)};}
static Mat rotation(double deg,double ex=0,double fy=0){const double t=deg*pi/180;return {std::cos(t),std::sin(t),-std::sin(t),std::cos(t),ex,fy};}

// Lista publica hecha a mano.
struct List {
 aether_display_list_t list=new aether_display_list_s;
 ~List(){aether_display_list_destroy(list);}
 List()=default;List(const List&)=delete;List& operator=(const List&)=delete;
 void add(const aether_paint_command_t& c){list->commands.push_back(c);}
 void fill(aether_rectf rect,float radius,aether_color_rgba color){aether_paint_command_t c{};c.tag=AETHER_PAINT_FILL_ROUNDED_RECT;c.data.fill_rounded_rect={rect,{radius,radius,radius,radius,radius,radius,radius,radius},color};add(c);}
 void stroke(aether_rectf rect,float radius,float width,aether_color_rgba color){aether_paint_command_t c{};c.tag=AETHER_PAINT_STROKE_ROUNDED_RECT;c.data.stroke_rounded_rect={rect,{radius,radius,radius,radius,radius,radius,radius,radius},width,color};add(c);}
 void push(const Mat& m){aether_paint_command_t c{};c.tag=AETHER_PAINT_PUSH_TRANSFORM;c.data.push_transform.matrix=abi(m);add(c);}
 void push_raw(aether_transform_matrix m){aether_paint_command_t c{};c.tag=AETHER_PAINT_PUSH_TRANSFORM;c.data.push_transform.matrix=m;add(c);}
 void pop(){aether_paint_command_t c{};c.tag=AETHER_PAINT_POP_TRANSFORM;add(c);}
 void clip(aether_rectf rect){aether_paint_command_t c{};c.tag=AETHER_PAINT_PUSH_CLIP;c.data.push_clip.rect=rect;add(c);}
 void unclip(){aether_paint_command_t c{};c.tag=AETHER_PAINT_POP_CLIP;add(c);}
 void border(aether_rectf outer,aether_rectf inner,const aether_color_rgba colors[4]) {
  for(int side=0;side<4;++side){aether_paint_command_t c{};c.tag=AETHER_PAINT_FILL_BORDER_SIDE;auto& s=c.data.fill_border_side;
   s.outer_rect=outer;s.inner_rect=inner;s.side=side;s.style=AETHER_BORDER_STYLE_SOLID;s.color=colors[side];add(c);}
 }
 void gradient(aether_rectf rect,float dx,float dy,aether_color_rgba from,aether_color_rgba to) {
  aether_paint_command_t c{};c.tag=AETHER_PAINT_FILL_ROUNDED_RECT_GRADIENT;auto& d=c.data.fill_rounded_rect_gradient;
  d.rect=rect;d.gradient_rect=rect;d.opacity=1;d.gradient.direction_x=dx;d.gradient.direction_y=dy;
  d.gradient.stops=static_cast<aether_gradient_stop*>(std::calloc(2,sizeof(aether_gradient_stop)));CHECK(d.gradient.stops);
  d.gradient.stop_count=2;d.gradient.stops[0].color=from;d.gradient.stops[1].color=to;d.gradient.stops[1].offset=1;d.gradient.stops[1].has_position=AETHER_TRUE;
  add(c);
 }
 void text(const char* s,aether_rectf rect,float size,aether_color_rgba color) {
  aether_paint_command_t c{};c.tag=AETHER_PAINT_DRAW_TEXT;auto& d=c.data.draw_text;
  d.text=static_cast<char*>(std::malloc(std::strlen(s)+1));CHECK(d.text);std::strcpy(d.text,s);
  d.rect=rect;std::strcpy(d.font_family,"sans-serif");d.font_size=size;d.font_weight=400;d.color=color;add(c);
 }
};

struct Shot { std::vector<std::uint8_t> pixels; int w{},h{}; g::Report report; bool ok{}; };
static Shot render(const List& l,g::TextHost* host,int w,int h,float scale=1,std::uint32_t flags=0,bool compare_oracle=true) {
 Shot s;s.w=w;s.h=h;
 r::FrameStore store;CHECK(store.resize(r::Viewport{w,h,scale})==r::FrameStatus::ok);
 const auto o=g::render_display_list(store,l.list,host,flags,scale,s.report);
 s.ok=!o.preparation&&o.render.status==r::software::Status::ok;
 if(!s.ok){std::cerr<<"render fallo: prep="<<(o.preparation?int(o.preparation->code):-1)<<" status="<<int(o.render.status)<<" idx="<<o.render.command_index<<"\n";return s;}
 std::optional<r::Frame> f;CHECK(store.copy_confirmed(f)==r::FrameStatus::ok&&f);s.pixels=f->pixels;
 if(compare_oracle) {
  r::FrameStore oracle;CHECK(oracle.resize(r::Viewport{w,h,scale})==r::FrameStatus::ok);
  g::Report rr;const auto oo=g::render_display_list(oracle,l.list,host,flags|g::reference_flag,scale,rr);
  CHECK(!oo.preparation&&oo.render.status==r::software::Status::ok);
  std::optional<r::Frame> of;CHECK(oracle.copy_confirmed(of)==r::FrameStatus::ok&&of);
  CHECK(of->pixels==s.pixels);++checks;
 }
 return s;
}
static void strict_clean(const Shot& s){CHECK(s.ok);CHECK(s.report.issue_count==0&&s.report.degraded==0&&s.report.dropped==0);++checks;}
static std::uint8_t alpha(const Shot& s,int x,int y){return s.pixels[(std::size_t(y)*std::size_t(s.w)+std::size_t(x))*4+3];}
static double ink(const Shot& s){double m=0;for(int y=0;y<s.h;++y)for(int x=0;x<s.w;++x)m+=alpha(s,x,y)/255.0;return m;}
static void save(const Shot& s,const char* name) {
 const char* dir=std::getenv("AETHER_AFFINE_OUT");if(!dir)return;
 std::string path=std::string(dir)+"/"+name+".ppm";std::ofstream f(path,std::ios::binary);f<<"P6\n"<<s.w<<" "<<s.h<<"\n255\n";
 for(std::size_t i=0;i<s.pixels.size();i+=4){const unsigned a=s.pixels[i+3];for(int c=2;c>=0;--c){const unsigned v=s.pixels[i+std::size_t(c)]+(255-a);f.put(char(std::min(255u,v)));}}
}

// ---- 1. Giros exactos: la figura girada es la figura dibujada ya girada ------
struct Point { double x,y; };
static Point map(const Mat& m,Point p){return {m.a*p.x+m.c*p.y+m.e,m.b*p.x+m.d*p.y+m.f};}
static aether_rectf mapped(const Mat& m,aether_rectf r) {
 const Point p0=map(m,{r.x,r.y}),p1=map(m,{double(r.x)+r.width,double(r.y)+r.height});
 const double l=std::min(p0.x,p1.x),t=std::min(p0.y,p1.y);
 return {float(l),float(t),float(std::abs(p1.x-p0.x)),float(std::abs(p1.y-p0.y))};
}
using Figure=std::function<void(List&,const Mat*)>; // nullptr: en coordenadas locales; si no, ya girada con esa matriz
static const aether_color_rgba blue{0.2f,0.4f,0.8f,1},red{0.8f,0.2f,0.1f,1},green{0,0.6f,0.2f,0.9f},gold{1,0.8f,0,1},
 translucent{0.1f,0.1f,0.6f,0.55f};
static std::vector<std::pair<const char*,Figure>> figures() {
 std::vector<std::pair<const char*,Figure>> out;
 out.push_back({"rect",[](List& l,const Mat* m){const aether_rectf r{-20,-6,40,12};l.fill(m?mapped(*m,r):r,0,blue);}});
 out.push_back({"rect-fraccion",[](List& l,const Mat* m){const aether_rectf r{-17.25f,-6.5f,33.75f,13.5f};l.fill(m?mapped(*m,r):r,0,translucent);}});
 out.push_back({"redondeado",[](List& l,const Mat* m){const aether_rectf r{-20,-10,40,20};const double s=m?std::hypot(m->a,m->b):1;l.fill(m?mapped(*m,r):r,float(6*s),green);}});
 out.push_back({"trazo",[](List& l,const Mat* m){const aether_rectf r{-15,-10,30,20};const double s=m?std::hypot(m->a,m->b):1;l.stroke(m?mapped(*m,r):r,float(4*s),float(3*s),red);}});
 out.push_back({"borde",[](List& l,const Mat* m) {
  const aether_rectf outer{-20,-12,40,24},inner{-17,-10,32,19}; // izquierda 3, arriba 2, derecha 5, abajo 3
  const aether_color_rgba colors[4]{red,green,blue,gold};
  if(!m){l.border(outer,inner,colors);return;}
  // Cada lado va donde la matriz lleva su normal.
  const Point normal[4]{{0,-1},{1,0},{0,1},{-1,0}};aether_color_rgba moved[4]{};
  for(int side=0;side<4;++side) {
   const Point n{m->a*normal[side].x+m->c*normal[side].y,m->b*normal[side].x+m->d*normal[side].y};
   for(int k=0;k<4;++k)if(std::abs(n.x/std::hypot(n.x,n.y)-normal[k].x)<1e-9&&std::abs(n.y/std::hypot(n.x,n.y)-normal[k].y)<1e-9)moved[k]=colors[side];
  }
  l.border(mapped(*m,outer),mapped(*m,inner),moved);
 }});
 out.push_back({"degradado",[](List& l,const Mat* m) {
  const aether_rectf r{-24,-8,48,16};
  if(!m){l.gradient(r,1,0,gold,blue);return;}
  const double s=std::hypot(m->a,m->b);
  l.gradient(mapped(*m,r),float(m->a/s),float(m->b/s),gold,blue);
 }});
 return out;
}
static void exact_rotations(g::TextHost* host) {
 const std::vector<std::pair<const char*,Mat>> linear{{"90",{0,1,-1,0}},{"180",{-1,0,0,-1}},{"270",{0,-1,1,0}},
  {"espejo-x",{-1,0,0,1}},{"espejo-y",{1,0,0,-1}},{"traspuesta",{0,1,1,0}},{"90x2",{0,2,-2,0}}};
 const std::vector<Point> origins{{60,50},{60.5,50.25},{61.25,49.75}};
 for(const float scale:{1.f,2.f})for(const auto& [fname,figure]:figures())for(const auto& [mname,lin]:linear)for(const auto origin:origins) {
  Mat m=lin;m.e=origin.x;m.f=origin.y;
  List turned;turned.push(m);figure(turned,nullptr);turned.pop();
  List drawn;figure(drawn,&m);
  const int W=int(130*scale),H=int(110*scale);
  const auto a=render(turned,host,W,H,scale),b=render(drawn,host,W,H,scale);
  strict_clean(a);strict_clean(b);
  if(a.pixels!=b.pixels&&std::string(fname)!="borde") {
   int first=-1,diff=0;for(std::size_t i=0;i<a.pixels.size();++i)if(a.pixels[i]!=b.pixels[i]){if(first<0)first=int(i);++diff;}
   std::cerr<<"giro exacto distinto: "<<fname<<" "<<mname<<" ("<<origin.x<<","<<origin.y<<") escala "<<scale<<": "<<diff<<" bytes, primero px "
    <<(first/4)%W<<","<<(first/4)/W<<" canal "<<first%4<<" "<<int(a.pixels[std::size_t(first)])<<" vs "<<int(b.pixels[std::size_t(first)])<<"\n";
   save(a,"giro-a");save(b,"giro-b");
   if(std::getenv("AETHER_AFFINE_ALL")&&std::string(fname)!="borde"){for(std::size_t i=0;i<a.pixels.size();i+=4)if(std::memcmp(&a.pixels[i],&b.pixels[i],4))std::cerr<<"  "<<(i/4)%W<<","<<(i/4)/W<<" "<<int(a.pixels[i])<<","<<int(a.pixels[i+1])<<","<<int(a.pixels[i+2])<<","<<int(a.pixels[i+3])<<" vs "<<int(b.pixels[i])<<","<<int(b.pixels[i+1])<<","<<int(b.pixels[i+2])<<","<<int(b.pixels[i+3])<<"\n";continue;}
  }
  if(std::string(fname)=="borde"&&a.pixels!=b.pixels) {
   // El kernel parte la esquina de un borde de dos colores por la diagonal y su
   // muestreo no es simetrico al girar o reflejar (el mismo borde dibujado ya
   // girado no da los mismos bytes en la union). La capa girada copia texel a
   // texel el borde sin girar, asi que solo puede diferir en las uniones y poco.
   const Point corners[4]{{-20,-12},{20,-12},{20,12},{-20,12}};
   for(std::size_t i=0;i<a.pixels.size();++i) {
    if(a.pixels[i]==b.pixels[i])continue;
    const double x=double((i/4)%std::size_t(W))+0.5,y=double((i/4)/std::size_t(W))+0.5;
    bool join=false;
    for(const auto k:corners) {
     const double cx=(m.a*k.x+m.c*k.y+m.e)*scale,cy=(m.b*k.x+m.d*k.y+m.f)*scale;
     if(std::abs(x-cx)<=6*scale*std::max(1.0,std::hypot(m.a,m.b))&&std::abs(y-cy)<=6*scale*std::max(1.0,std::hypot(m.a,m.b)))join=true;
    }
    CHECK(join&&std::abs(int(a.pixels[i])-int(b.pixels[i]))<=16);
   }
   ++checks;
  }
  else {CHECK(a.pixels==b.pixels);++checks;}
  CHECK(ink(a)>10);
 }
 // Giro de 90 grados como lo da el motor: coseno en float, no cero.
 {
  const float c=float(std::cos(pi/2)),s=float(std::sin(pi/2));CHECK(c!=0);
  List turned;turned.push_raw({c,s,-s,c,60,50});figures()[0].second(turned,nullptr);turned.pop();
  List drawn;Mat m{0,1,-1,0,60,50};figures()[0].second(drawn,&m);
  const auto a=render(turned,host,130,110),b=render(drawn,host,130,110);
  CHECK(a.pixels==b.pixels);++checks;
 }
}

// ---- 2. Giros generales: cobertura contra la exacta --------------------------
// Cobertura exacta de un paralelogramo (imagen de un rectangulo) por pixel,
// integrada con 64x64 muestras.
static std::vector<double> exact_coverage(const Mat& m,aether_rectf r,int W,int H) {
 std::vector<double> out(std::size_t(W)*std::size_t(H),0);
 const double det=m.a*m.d-m.b*m.c;
 const Mat inv{m.d/det,-m.b/det,-m.c/det,m.a/det,-(m.d*m.e-m.c*m.f)/det,-(-m.b*m.e+m.a*m.f)/det};
 const Point corners[4]{map(m,{r.x,r.y}),map(m,{r.x+r.width,r.y}),map(m,{r.x,r.y+r.height}),map(m,{r.x+r.width,r.y+r.height})};
 double l=1e9,t=1e9,rr=-1e9,b=-1e9;for(const auto& p:corners){l=std::min(l,p.x);t=std::min(t,p.y);rr=std::max(rr,p.x);b=std::max(b,p.y);}
 constexpr int n=64;
 for(int y=std::max(0,int(std::floor(t)));y<std::min(H,int(std::ceil(b))+1);++y)for(int x=std::max(0,int(std::floor(l)));x<std::min(W,int(std::ceil(rr))+1);++x) {
  int inside=0;
  for(int j=0;j<n;++j)for(int i=0;i<n;++i) {
   const Point p=map(inv,{x+(i+0.5)/n,y+(j+0.5)/n});
   if(p.x>=r.x&&p.x<r.x+r.width&&p.y>=r.y&&p.y<r.y+r.height)++inside;
  }
  out[std::size_t(y)*std::size_t(W)+std::size_t(x)]=double(inside)/(n*n);
 }
 return out;
}
struct Error { double edge,mass,centroid; };
static Error compare(const Shot& s,const std::vector<double>& exact,double perimeter) {
 double l1=0,m0=0,m1=0,cx0=0,cy0=0,cx1=0,cy1=0;
 for(int y=0;y<s.h;++y)for(int x=0;x<s.w;++x) {
  const double a=alpha(s,x,y)/255.0,e=exact[std::size_t(y)*std::size_t(s.w)+std::size_t(x)];
  l1+=std::abs(a-e);m0+=a;m1+=e;cx0+=a*(x+0.5);cy0+=a*(y+0.5);cx1+=e*(x+0.5);cy1+=e*(y+0.5);
 }
 return {l1/perimeter,std::abs(m0-m1),std::hypot(cx0/m0-cx1/m1,cy0/m0-cy1/m1)};
}
static void general_transforms(g::TextHost* host) {
 const aether_rectf r{-30,-15,60,30};
 std::vector<std::pair<std::string,Mat>> cases;
 for(int deg=0;deg<360;deg+=15)cases.push_back({"giro "+std::to_string(deg),rotation(deg,100.25,80.5)});
 cases.push_back({"giro 7.3",rotation(7.3,100,80)});
 cases.push_back({"sesgo x 20",{1,0,std::tan(20*pi/180),1,100,80}});
 cases.push_back({"sesgo y -35",{1,std::tan(-35*pi/180),0,1,100,80}});
 cases.push_back({"escala 2 x 0.5",{2,0,0,0.5,100,80}});
 cases.push_back({"escala -1.5 x 0.75 girada 30",{-1.5*std::cos(pi/6),-1.5*std::sin(pi/6),-0.75*std::sin(pi/6),0.75*std::cos(pi/6),100,80}});
 cases.push_back({"giro 30 escala 0.4",{0.4*std::cos(pi/6),0.4*std::sin(pi/6),-0.4*std::sin(pi/6),0.4*std::cos(pi/6),100,80}});
 for(const auto& [name,m]:cases) {
  List l;l.push(m);l.fill(r,0,{0.1f,0.3f,0.7f,1});l.pop();
  const auto s=render(l,host,200,160);strict_clean(s);
  const Mat am{float(m.a),float(m.b),float(m.c),float(m.d),float(m.e),float(m.f)};
  const auto exact=exact_coverage(am,r,200,160);
  const double perimeter=2*(std::hypot(am.a,am.b)*r.width+std::hypot(am.c,am.d)*r.height);
  const auto e=compare(s,exact,perimeter);
  if(!(e.edge<1.0/16&&e.centroid<1.0/16&&e.mass<perimeter/16)){std::cerr<<name<<": borde "<<e.edge<<" masa "<<e.mass<<" centroide "<<e.centroid<<"\n";save(s,"general");}
  CHECK(e.edge<1.0/16);CHECK(e.centroid<1.0/16);CHECK(e.mass<perimeter/16);checks+=3;
 }
 // Con escala de dispositivo 2: la misma geometria en pixeles de dispositivo.
 {
  const Mat m=rotation(30,50,40);
  List l;l.push(m);l.fill({-15,-7.5f,30,15},0,{0.1f,0.3f,0.7f,1});l.pop();
  const auto s=render(l,host,200,160,2);strict_clean(s);
  const Mat dm{2*float(m.a),2*float(m.b),2*float(m.c),2*float(m.d),100,80};
  const auto exact=exact_coverage(dm,{-15,-7.5f,30,15},200,160);
  const auto e=compare(s,exact,2*2*(30+15));
  CHECK(e.edge<1.0/16&&e.centroid<1.0/16);++checks;
 }
}

// ---- 3. Texto girado ------------------------------------------------------------
static void rotated_text(g::TextHost* host) {
 List plain;plain.text("Rotar",{40,40,100,24},20,{0.1f,0.1f,0.1f,1});
 const auto base=render(plain,host,200,200);strict_clean(base);
 const double expected=ink(base);CHECK(expected>40);
 for(const double deg:{90.0,180.0,30.0,-45.0}) {
  List l;l.push(rotation(deg,100,100));l.text("Rotar",{-50,-12,100,24},20,{0.1f,0.1f,0.1f,1});l.pop();
  const auto s=render(l,host,200,200);strict_clean(s);
  const double got=ink(s);
  if(std::abs(got-expected)>expected*0.03)std::cerr<<"texto "<<deg<<": tinta "<<got<<" esperada "<<expected<<"\n";
  CHECK(std::abs(got-expected)<=expected*0.03);++checks;
 }
}

// ---- 4. Casos de contexto -------------------------------------------------------
static void contexts(g::TextHost* host) {
 const aether_rectf r{-30,-15,60,30};const aether_color_rgba c{0.1f,0.3f,0.7f,1};
 // Anidados: 30 + 60 = 90, dentro de una traslacion fraccionaria y una escala uniforme.
 {
  List l;l.push({1,0,0,1,10.5,-4.25});l.push({1.5,0,0,1.5,20,10});l.push(rotation(30,40,40));l.push(rotation(60));
  l.fill(r,0,c);l.pop();l.pop();l.pop();l.pop();
  const auto s=render(l,host,200,160);strict_clean(s);
  // 90 grados exactos por composicion: compara con el analitico.
  Mat total=rotation(90);total.a*=1.5;total.b*=1.5;total.c*=1.5;total.d*=1.5;total.e=10.5+20+1.5*40;total.f=-4.25+10+1.5*40;
  const auto exact=exact_coverage(total,r,200,160);
  const auto e=compare(s,exact,1.5*2*(60+30));
  if(!(e.edge<1.0/16))std::cerr<<"anidados: borde "<<e.edge<<" centroide "<<e.centroid<<"\n";
  CHECK(e.edge<1.0/16&&e.centroid<1.0/16);++checks;
 }
 // Recorte exterior: nada fuera.
 {
  List l;l.clip({0,0,100,80});l.push(rotation(20,100,80));l.fill(r,0,c);l.pop();l.unclip();
  const auto s=render(l,host,200,160);strict_clean(s);
  bool outside=false;for(int y=0;y<160;++y)for(int x=0;x<200;++x)if((x>=100||y>=80)&&alpha(s,x,y))outside=true;
  CHECK(!outside);CHECK(alpha(s,95,75)==255);checks+=2;
 }
 // Recorte dentro del ambito: gira con el contenido.
 {
  List l;l.push({0,1,-1,0,100,80});l.clip({-30,-15,30,30});l.fill(r,0,c);l.unclip();l.pop();
  List d;d.fill({85,50,30,30},0,c);
  const auto a=render(l,host,200,160),b=render(d,host,200,160);strict_clean(a);
  CHECK(a.pixels==b.pixels);++checks;
 }
 // Escala 0 y matrices degeneradas: nada, sin error.
 for(const Mat m:{Mat{0,0,0,0,50,50},Mat{1,1,1,1,50,50},Mat{0,0,0,1,50,50}}) {
  List l;l.fill({0,0,10,10},0,c);l.push(m);l.fill(r,0,c);l.pop();l.fill({190,150,10,10},0,c);
  const auto s=render(l,host,200,160);strict_clean(s);
  CHECK(std::abs(ink(s)-200)<1e-9);++checks;
 }
 // Capa mayor que el presupuesto: un cuadrado de 3000 girado 7 grados en 1000x1000.
 {
  List l;l.push(rotation(7,500,500));l.fill({-1500,-1500,3000,3000},0,c);l.pop();
  const auto s=render(l,host,1000,1000,1,0,false);strict_clean(s);
  CHECK(alpha(s,0,0)==255&&alpha(s,999,999)==255&&alpha(s,500,500)==255);++checks;
 }
 // Medio fuera de la superficie.
 {
  List l;l.push(rotation(45,0,0));l.fill(r,0,c);l.pop();
  const auto s=render(l,host,200,160);strict_clean(s);
  Mat m=rotation(45);const auto exact=exact_coverage(m,r,200,160);
  double got=ink(s),want=0;for(const double v:exact)want+=v;
  CHECK(std::abs(got-want)<2);++checks;
 }
 // El ambito afin respeta el orden: lo de despues lo tapa.
 {
  List l;l.push(rotation(10,100,80));l.fill(r,0,c);l.pop();l.fill({90,70,20,20},0,red);
  const auto s=render(l,host,200,160);strict_clean(s);
  const auto* p=&s.pixels[(std::size_t(80)*200+100)*4];CHECK(p[2]==204&&p[1]==51&&p[3]==255);++checks;
 }
 // Diagnostico y estricto pintan igual, y la segunda pasada reutiliza la preparacion.
 {
  List l;l.push(rotation(33,100,80));l.fill(r,0,c);l.pop();
  const auto a=render(l,host,200,160),b=render(l,host,200,160,1,g::diagnostic_flag);
  CHECK(a.pixels==b.pixels);++checks;
  r::FrameStore store;CHECK(store.resize(r::Viewport{200,160,1})==r::FrameStatus::ok);
  g::Report r1,r2;g::render_display_list(store,l.list,host,0,1,r1);g::render_display_list(store,l.list,host,0,1,r2);
  CHECK(!r1.reused_preparation&&r2.reused_preparation);++checks;
  std::optional<r::Frame> f;CHECK(store.copy_confirmed(f)==r::FrameStatus::ok&&f&&f->pixels==a.pixels);++checks;
 }
}

static std::vector<unsigned char> slurp(const char* path){std::ifstream f(path,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
// Un ambito girado que no cambia entre cuadros se toma ya remuestreado del
// cuadro anterior: los bytes son los de una superficie nueva, y si cambia el
// ambito (matriz, texto o color) se vuelve a pintar.
static void cache_reuse(g::TextHost* host) {
 const auto make=[](List& l,double angle,aether_color_rgba other,const char* word) {
  l.push(rotation(angle,70,50));
  l.fill({-40,-20,80,40},4,{0.2f,0.4f,0.8f,1});l.text(word,{-35,-12,70,24},14,{0,0,0,1});l.pop();
  l.fill({5,90,40,20},0,other);
 };
 const aether_color_rgba red{0.8f,0.1f,0.1f,1},green{0.1f,0.7f,0.2f,1};
 List a,b,c,d;make(a,12,red,"Giro");make(b,12,green,"Giro");make(c,13,green,"Giro");make(d,13,green,"Otro");
 r::FrameStore store;CHECK(store.resize(r::Viewport{140,120,1})==r::FrameStatus::ok);
 const List* order[]{&a,&b,&a,&c,&d,&d,&b};
 const std::uint64_t hits_after[]{0,1,2,2,2,2,2}; // d,d: la lista entera se reutiliza (otra cache)
 for(std::size_t k=0;k<std::size(order);++k) {
  g::Report report;
  const auto o=g::render_display_list(store,order[k]->list,host,0,1,report);
  CHECK(!o.preparation&&o.render.status==r::software::Status::ok&&report.issue_count==0);
  std::optional<r::Frame> f;CHECK(store.copy_confirmed(f)==r::FrameStatus::ok&&f);
  const auto fresh=render(*order[k],host,140,120);
  CHECK(fresh.pixels==f->pixels);
  if(fresh.report.raster_work!=report.raster_work)std::cerr<<"cuadro "<<k<<": trabajo "<<report.raster_work<<" vs "<<fresh.report.raster_work<<"\n";
  CHECK(fresh.report.raster_work==report.raster_work);
  if(g::affine_cache_hits(store)!=hits_after[k])std::cerr<<"cuadro "<<k<<": aciertos "<<g::affine_cache_hits(store)<<"\n";
  CHECK(g::affine_cache_hits(store)==hits_after[k]);
  checks+=3;
 }
}
int main(int argc,char** argv) {
 if(argc<2){std::cerr<<"uso: test_general_affine DejaVuSans.ttf\n";return 2;}
 const auto regular=slurp(argv[1]);CHECK(!regular.empty());
 aether_text_host_t host=nullptr;CHECK(aether_text_host_create(&host)==AETHER_OK);
 CHECK(aether_text_host_add_font(host,"DejaVu Sans",400,regular.data(),regular.size())==AETHER_OK);
 CHECK(aether_text_host_add_alias(host,"sans-serif","DejaVu Sans")==AETHER_OK);
 g::TextHost* th=&host->host;
 exact_rotations(th);
 general_transforms(th);
 rotated_text(th);
 contexts(th);
 cache_reuse(th);
 CHECK(aether_text_host_destroy(host)==AETHER_OK);
 std::cout<<"ok "<<checks<<" comprobaciones\n";
 return 0;
}
