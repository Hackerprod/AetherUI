#ifdef NDEBUG
#error assertions required
#endif
// Render propio, T4.9: filtro de fondo en la CPU (blur, brightness, contrast y
// saturate del fondo ya pintado, recortado a la forma del elemento).
// Parte 1: contra una referencia escrita aqui de otra manera: gaussiana en doble
//  precision con bordes repetidos y colores de CSS sobre valores sin
//  premultiplicar. Tolerancia: 2 de 255 con desenfoque; sin el, medio nivel con la
//  forma entera y 1,5 en el borde (dos redondeos mas).
// Parte 2: propiedades exactas: fuera de la forma no cambia nada, una cadena
//  neutra no pinta, el cuadro no depende de como se recorte, y el fondo de un
//  filtro dentro de un grupo de opacidad.
// Parte 3: secuencias al azar con cambios, scroll, grupos y filtros: mismos
//  bytes que el repintado entero y que el oraculo, con la verificacion encendida
//  y con lo guardado entre cuadros en uso.
// Parte 4: lo que se rechaza.
// Mutaciones comprobadas a mano: no ampliar el dano a la zona de lectura, dar
//  por bueno lo guardado sin comparar los dibujos anteriores, buscar el relleno
//  opaco mas alla del filtro y guardar una capa que lee lo de debajo la hacen fallar.
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <random>
#include <vector>
namespace p=aether::rendering::preparation;
namespace r=aether::rendering;
namespace resolved=aether::rendering::resolved;
namespace sw=aether::rendering::software;
namespace k=aether::rendering::software::render_kernel;
#define CHECK(x) do{ if(!(x)){std::cerr<<"FAIL "<<__LINE__<<": "#x"\n";return 1;} }while(0)
using Bytes=std::vector<unsigned char>;
using Commands=std::vector<p::Command>;
static p::Radii radii(float q){return p::Radii{q,q,q,q,q,q,q,q};}
static std::shared_ptr<p::PreparedFrame> prepare(Commands c) {
 auto f=p::prepare(p::Snapshot{std::move(c)});
 if(!std::holds_alternative<p::PreparedFrame>(f)){const auto& e=std::get<p::Error>(f);std::cerr<<"preparacion: codigo "<<int(e.code)<<" en "<<(e.index?int(*e.index):-1)<<"\n";return nullptr;}
 return std::make_shared<p::PreparedFrame>(std::move(std::get<p::PreparedFrame>(f)));
}
static Bytes pixels(r::FrameStore& store){std::optional<r::Frame> f;assert(store.copy_confirmed(f)==r::FrameStatus::ok&&f);return f->pixels;}
static bool render(const Commands& c,int w,int h,Bytes& out,bool reference=false,float dpi=1) {
 const auto f=prepare(c);if(!f)return false;
 r::FrameStore s;if(s.resize({w,h,dpi})!=r::FrameStatus::ok)return false;
 const auto q=sw::render_general(s,*f,{},nullptr,reference,0,0);
 if(q.status!=sw::Status::ok){std::cerr<<"estado "<<int(q.status)<<" motivo "<<resolved::refusal_name(q.refused)<<" orden "<<q.command_index<<"\n";return false;}
 out=pixels(s);return true;
}
static p::BackdropFilter filter(p::Rect rect,float radius,std::vector<p::FilterStep> steps){return {rect,radii(radius),std::move(steps)};}
enum {blur=0,brightness=1,contrast=2,saturate=3};
// Fondo con zonas lisas, un borde duro, un degradado y una zona translucida.
static Commands background(int w,int h,bool holes) {
 Commands c;
 if(!holes)c.push_back(p::Fill{{0,0,float(w),float(h)},{},{.93f,.96f,.9f,1}});
 p::LinearGradientFill g{};g.rect={4,3,float(w)*.6f,float(h)*.5f};g.gradient_rect=g.rect;g.direction_x=1;g.stops={{0,{1,.1f,.1f,1}},{1,{.1f,.2f,1,1}}};c.push_back(g);
 c.push_back(p::Fill{{float(w)*.45f,float(h)*.3f,float(w)*.4f,float(h)*.6f},radii(6),{.05f,.5f,.2f,holes?.6f:1.f}});
 for(int x=3;x<w;x+=11)c.push_back(p::Fill{{float(x),float(h)*.55f,3,float(h)*.3f},{},{x%2?.9f:.1f,.1f,.1f,1}});
 c.push_back(p::Fill{{0,float(h)-6,float(w),6},{},{0,0,0,1}});
 return c;
}
// La referencia: imagen en doble precision, premultiplicada, en 0..1.
struct Image { int w{},h{};std::vector<double> v; };
static Image image_of(const Bytes& b,int w,int h){Image i{w,h,std::vector<double>(b.size())};for(std::size_t n=0;n<b.size();++n)i.v[n]=b[n]/255.0;return i;}
static Image gaussian(const Image& in,double sigma) {
 const int n=int(std::ceil(5*sigma));std::vector<double> w(std::size_t(2*n+1));double sum=0;
 for(int i=-n;i<=n;++i)sum+=w[std::size_t(i+n)]=std::exp(-i*i/(2*sigma*sigma));
 for(auto& x:w)x/=sum;
 Image a=in,b=in;
 for(int y=0;y<in.h;++y)for(int x=0;x<in.w;++x)for(int c=0;c<4;++c){double s=0;for(int i=-n;i<=n;++i)s+=w[std::size_t(i+n)]*in.v[std::size_t((y*in.w+std::clamp(x+i,0,in.w-1))*4+c)];a.v[std::size_t((y*in.w+x)*4+c)]=s;}
 for(int y=0;y<in.h;++y)for(int x=0;x<in.w;++x)for(int c=0;c<4;++c){double s=0;for(int i=-n;i<=n;++i)s+=w[std::size_t(i+n)]*a.v[std::size_t((std::clamp(y+i,0,in.h-1)*in.w+x)*4+c)];b.v[std::size_t((y*in.w+x)*4+c)]=s;}
 return b;
}
static void color(Image& i,int kind,double q) {
 for(std::size_t n=0;n<i.v.size();n+=4) {
  const double a=i.v[n+3];if(a<=0)continue;
  double c[3]={i.v[n+2]/a,i.v[n+1]/a,i.v[n]/a},o[3]; // r, g, b sin premultiplicar
  if(kind==brightness)for(int j=0;j<3;++j)o[j]=c[j]*q;
  else if(kind==contrast)for(int j=0;j<3;++j)o[j]=(c[j]-.5)*q+.5;
  else {const double l[3]={.213,.715,.072},y=c[0]*l[0]+c[1]*l[1]+c[2]*l[2];for(int j=0;j<3;++j)o[j]=y+(c[j]-y)*q;}
  for(int j=0;j<3;++j)i.v[n+std::size_t(2-j)]=std::clamp(o[j],0.0,1.0)*a;
 }
}
static Image reference(const Bytes& base,int w,int h,const std::vector<p::FilterStep>& steps) {
 Image i=image_of(base,w,h);
 for(const auto& s:steps){if(s.kind==blur){if(s.amount>0)i=gaussian(i,double(s.amount)/2);}else color(i,s.kind,double(s.amount));}
 return i;
}
static std::vector<double> coverage(const Commands& shape,int w,int h,bool& ok){Bytes b;ok=render(shape,w,h,b);std::vector<double> c(std::size_t(w)*std::size_t(h));if(ok)for(std::size_t n=0;n<c.size();++n)c[n]=b[n*4+3]/255.0;return c;}

struct Element { int kind{};p::Rect rect{};float radius{};p::Color color{};std::vector<p::FilterStep> steps;int group{};bool clipped{}; };
struct Scene { std::vector<Element> e;float opacity[3]{1,.6f,.8f};int first{},count{};double sy{};p::Rect view{}; };
static Commands commands(const Scene& s) {
 Commands c;int open=0;std::uint64_t id=0;
 const auto close=[&]{if(open)c.push_back(p::EndOpacity{id});open=0;};
 for(std::size_t i=0;i<s.e.size();++i) {
  const auto& e=s.e[i];
  if(s.count&&int(i)==s.first){close();c.push_back(p::PushClip{s.view,{}});c.push_back(p::PushScroll{1,0,s.sy});}
  if(e.group!=open){close();if(e.group){c.push_back(p::BeginOpacity{++id,0,s.opacity[e.group]});open=e.group;}}
  if(e.clipped)c.push_back(p::PushClip{{e.rect.x+2,e.rect.y-1,e.rect.width,e.rect.height},radii(std::min({3.f,e.rect.width/2,e.rect.height/2}))});
  const float q=std::min({e.radius,e.rect.width/2-.5f,e.rect.height/2-.5f});
  if(e.kind==0)c.push_back(p::Fill{e.rect,radii(std::max(0.f,q)),e.color});
  else if(e.kind==1){p::BoxShadow b{};b.rect=e.rect;b.shadow.offset_y=2;b.shadow.blur_radius=4;b.shadow.color=e.color;c.push_back(b);}
  else c.push_back(filter(e.rect,std::max(0.f,q),e.steps));
  if(e.clipped)c.push_back(p::PopClip{});
  if(s.count&&int(i)==s.first+s.count-1){close();c.push_back(p::PopScroll{});c.push_back(p::PopClip{});}
 }
 close();return c;
}
static Element random_element(std::mt19937& g,int w,int h,int kinds=4) {
 std::uniform_real_distribution<float> u(0,1);Element e;
 e.kind=int(g()%unsigned(kinds));if(e.kind==3)e.kind=2;
 e.rect={std::floor(u(g)*float(w-4)*2)/2,std::floor(u(g)*float(h-4)*2)/2,3+std::floor(u(g)*float(w)/2),3+std::floor(u(g)*float(h)/2)};
 e.radius=g()%3?0:float(g()%5);e.color={u(g),u(g),u(g),g()%3?1.f:.5f};e.group=g()%4?0:1+int(g()%2);e.clipped=g()%6==0;
 if(e.kind==2){const float sizes[]={0,1,3,6,9,20};
  if(g()%5)e.steps.push_back({blur,sizes[g()%6]});
  if(g()%3==0)e.steps.push_back({int(1+g()%3),.25f+u(g)*2});
  if(g()%6==0)e.steps.push_back({blur,2});
  if(e.steps.empty())e.steps.push_back({brightness,.5f});}
 return e;
}
int main() {
 // --- Parte 1 ---------------------------------------------------------------
 {
  const int W=72,H=56;
  struct Case { const char* what;p::BackdropFilter f;double tolerance; };
  const std::vector<Case> cases{
   {"blur 1px",filter({10,8,50,40},0,{{blur,1}}),2},{"blur 4px redondeado",filter({10,8,50,40},12,{{blur,4}}),2},
   {"blur 7.9px",filter({10.5f,8.25f,50,40},9,{{blur,7.9f}}),2},{"blur 8px",filter({10,8,50,40},12,{{blur,8}}),2},
   {"blur 20px",filter({10,8,50,40},12,{{blur,20}}),2},{"blur 60px a sangre",filter({0,0,72,56},0,{{blur,60}}),2},
   {"blur fuera de la superficie",filter({-20,-10,60,40},8,{{blur,10}}),2},
   {"brightness 1.5",filter({10,8,50,40},12,{{brightness,1.5f}}),1.5},{"brightness 0",filter({10,8,50,40},12,{{brightness,0}}),1.5},
   {"contrast 0.4",filter({10,8,50,40},12,{{contrast,.4f}}),1.5},{"contrast 2",filter({10,8,50,40},12,{{contrast,2}}),1.5},
   {"saturate 0",filter({10,8,50,40},12,{{saturate,0}}),1.5},{"saturate 1.8",filter({10,8,50,40},12,{{saturate,1.8f}}),1.5},
   {"blur y saturate",filter({10,8,50,40},12,{{blur,12},{saturate,1.8f}}),2.6},{"los cuatro",filter({10,8,50,40},12,{{brightness,1.2f},{blur,10},{contrast,.8f},{saturate,1.4f}}),2.6},
   {"dos blur",filter({10,8,50,40},12,{{blur,6},{saturate,.5f},{blur,8}}),2.6}};
  double worst=0;
  for(const bool holes:{false,true})for(const auto& c:cases) {
   auto all=background(W,H,holes);Bytes base,got,oracle;CHECK(render(all,W,H,base));
   all.push_back(c.f);CHECK(render(all,W,H,got));CHECK(render(all,W,H,oracle,true));
   if(got!=oracle){std::cerr<<"FAIL "<<c.what<<": el oraculo no coincide\n";return 1;}
   bool ok;const auto cover=coverage({p::Fill{c.f.rect,c.f.radii,{1,1,1,1}}},W,H,ok);CHECK(ok);
   const auto want=reference(base,W,H,c.f.steps);
   double big=0;bool changed=false;
   for(std::size_t n=0;n<got.size();++n){const double q=cover[n/4],off=std::abs(got[n]-(want.v[n]*255*q+base[n]*(1-q)));big=std::max(big,off);
    if(c.tolerance==1.5&&q==1&&off>.51){std::cerr<<"FAIL "<<c.what<<": diferencia "<<off<<" con la forma entera\n";return 1;}
    if(q==0&&got[n]!=base[n]){std::cerr<<"FAIL "<<c.what<<": pinta fuera de su forma\n";return 1;}
    if(got[n]>got[n|3]){std::cerr<<"FAIL "<<c.what<<": color mayor que el alfa\n";return 1;}
    changed=changed||got[n]!=base[n];}
   if(big>c.tolerance||!changed){std::cerr<<"FAIL "<<c.what<<(holes?" (con huecos)":"")<<": diferencia "<<big<<"\n";return 1;}
   worst=std::max(worst,big);
  }
  std::cout<<"ok referencia: "<<cases.size()*2<<" casos, diferencia maxima "<<worst<<" de 255\n";
 }
 // --- Parte 2 ---------------------------------------------------------------
 {
  const int W=64,H=48;const auto base_commands=background(W,H,false);Bytes base;CHECK(render(base_commands,W,H,base));
  const auto with=[&](Commands extra){auto c=base_commands;c.insert(c.end(),extra.begin(),extra.end());return c;};
  Bytes a,b;
  CHECK(render(with({filter({8,8,40,30},6,{{blur,0},{brightness,1},{contrast,1},{saturate,1}})}),W,H,a));CHECK(a==base);
  CHECK(render(with({filter({80,8,40,30},6,{{blur,8}})}),W,H,a));CHECK(a==base);
  // Un recorte recto quita pixeles, no cambia los que quedan.
  const auto f=filter({8,8,40,30},6,{{blur,9},{saturate,2}});
  CHECK(render(with({f}),W,H,a));CHECK(render(with({p::PushClip{{20,12,13,11},{}},f,p::PopClip{}}),W,H,b));
  for(int y=0;y<H;++y)for(int x=0;x<W;++x){const bool in=x>=20&&x<33&&y>=12&&y<23;const auto n=std::size_t(y*W+x)*4;CHECK(!std::memcmp(&b[n],in?&a[n]:&base[n],4));}
  // En su propio grupo de opacidad el fondo es lo de debajo: con opacidad 1, lo mismo que sin grupo.
  const auto grouped=[&](float o,Commands inner){Commands c{p::BeginOpacity{1,0,o}};c.insert(c.end(),inner.begin(),inner.end());c.push_back(p::EndOpacity{1});return with(c);};
  const p::Fill tint{f.rect,f.radii,{1,1,1,.25f}};
  CHECK(render(with({f,tint}),W,H,a));CHECK(render(grouped(1,{f,tint}),W,H,b));
  int most=0;for(std::size_t n=0;n<a.size();++n)most=std::max(most,std::abs(int(a[n])-int(b[n])));
  CHECK(most<=2);
  Bytes half;CHECK(render(grouped(.5f,{f,tint}),W,H,half));
  most=0;for(std::size_t n=0;n<a.size();++n)most=std::max(most,std::abs(int(half[n])-int(std::lround((b[n]+base[n])/2.0))));
  CHECK(most<=1);
  // Dentro del grupo de un antepasado solo se filtra lo del grupo.
  const p::Fill card{{4,4,50,40},{},{.2f,.4f,.9f,1}};
  CHECK(render(grouped(1,{card,filter({12,10,30,20},0,{{saturate,0}})}),W,H,a));
  Bytes alone;CHECK(render({card,filter({12,10,30,20},0,{{saturate,0}})},W,H,alone));
  for(int y=10;y<30;++y)for(int x=12;x<42;++x){const auto n=std::size_t(y*W+x)*4;CHECK(!std::memcmp(&a[n],&alone[n],4));}
  std::cout<<"ok propiedades\n";
 }
 // --- Parte 3 ---------------------------------------------------------------
#ifndef AETHER_RESOLVED_PLAN
 {
  k::damage_verify=true;
  const int sequences=std::getenv("FILTRO_SECUENCIAS")?std::atoi(std::getenv("FILTRO_SECUENCIAS")):1500;
  std::mt19937 g(4909);std::uint64_t frames=0,partial=0,composed=0,filters=0;
  const auto uses=k::kept_backdrop_hits;const auto wrong=k::damage_verify_mismatches;
  const auto content=k::min_kept_content;const auto area=k::min_kept_area;
  for(int seq=0;seq<sequences;++seq) {
   k::damage_force_scroll=seq%2;k::min_kept_content=seq%3?content:1;k::min_kept_area=seq%3?area:1;
   const int W=32+int(g()%60),H=28+int(g()%50);Scene s;
   if(g()%4)s.e.push_back({0,{0,0,float(W),float(H)},0,{.9f,.9f,.95f,1},{},0,false});
   for(int n=3+int(g()%6);n>0;--n)s.e.push_back(random_element(g,W,H));
   if(g()%2){s.first=int(g()%s.e.size());s.count=1+int(g()%(s.e.size()-std::size_t(s.first)));s.sy=6;
    s.view=g()%2?p::Rect{4,4,float(W)-8,float(H)-8}:p::Rect{float(g()%8),float(g()%8),float(W)/2,float(H)/2};}
   if(g()%3==0)s.e.push_back({0,{0,0,float(W),float(H)},0,{.2f,.9f,.2f,g()%2?1.f:.3f},{},0,false});
   const int count=s.count,first=s.first;
   r::FrameStore used;CHECK(used.resize({W,H,1})==r::FrameStatus::ok);std::shared_ptr<p::PreparedFrame> previous;
   for(int step=0;step<6;++step) {
    if(step)switch(g()%7) {
     case 0:s.e[g()%s.e.size()].color.r=float(g()%256)/255;break;
     case 1:{auto& e=s.e[g()%s.e.size()];e.rect.x+=float(int(g()%5)-2);e.rect.y+=float(int(g()%3)-1);break;}
     case 2:s.opacity[1+g()%2]=.2f+float(g()%80)/100;break;
     case 3:s.sy=std::max(0.0,s.sy+double(int(g()%13)-6));break;
     case 4:{auto& e=s.e[g()%s.e.size()];if(e.kind==2)e.steps[0].amount=float(g()%12);else e.color.g=.5f;break;}
     case 5:if(!count){s.e.insert(s.e.begin()+std::ptrdiff_t(g()%(s.e.size()+1)),random_element(g,W,H));}else s.e.back().color.b=.3f;break;
     default:break;
    }
    s.count=count;s.first=first;
    const auto f=prepare(commands(s));CHECK(f);
    const auto q=sw::render_general(used,*f,{},nullptr,false,std::uint64_t(step+1),std::uint64_t(step));
    CHECK(q.status==sw::Status::ok);
    Bytes fresh,oracle;const auto got=pixels(used);
    {r::FrameStore n;CHECK(n.resize({W,H,1})==r::FrameStatus::ok);CHECK(sw::render_general(n,*f,{},nullptr,false,0,0).status==sw::Status::ok);fresh=pixels(n);}
    if(seq%4==0){r::FrameStore n;CHECK(n.resize({W,H,1})==r::FrameStatus::ok);CHECK(sw::render_general(n,*f,{},nullptr,true,0,0).status==sw::Status::ok);oracle=pixels(n);}
    if(got!=fresh||(!oracle.empty()&&oracle!=fresh)||q.damage_mismatch) {
     std::cerr<<"FAIL secuencia "<<seq<<" paso "<<step<<": bytes distintos (nuevo="<<(got==fresh)<<" oraculo="<<(oracle.empty()||oracle==fresh)<<" verificado="<<!q.damage_mismatch<<" parcial="<<q.partial_paint<<" scroll="<<q.scroll_composed<<")\n";return 1;}
    ++frames;partial+=q.partial_paint;composed+=q.scroll_composed;previous=f;
   }
   for(const auto& e:s.e)filters+=e.kind==2;
  }
  // El fondo de un filtro cambia de sitio sin que cambie nada cerca: el grupo deja
  // de ser el suyo porque otro dibujo, lejos, pasa a precederlo.
  {
   const auto scene=[](bool far){Commands c{p::Fill{{0,0,120,60},{},{1,1,1,1}},p::Fill{{10,10,30,30},{},{1,0,0,1}},p::BeginOpacity{1,0,.9f}};
    if(far)c.push_back(p::Fill{{100,40,10,10},{},{0,0,1,1}});
    c.push_back(filter({14,14,30,30},0,{{blur,6}}));c.push_back(p::EndOpacity{1});return prepare(std::move(c));};
   r::FrameStore used;CHECK(used.resize({120,60,1})==r::FrameStatus::ok);const auto a=scene(false),b=scene(true);CHECK(a&&b);
   CHECK(sw::render_general(used,*a,{},nullptr,false,1,0).status==sw::Status::ok);
   const auto q=sw::render_general(used,*b,{},nullptr,false,2,1);CHECK(q.status==sw::Status::ok&&!q.damage_mismatch);
  }
  k::damage_force_scroll=false;k::min_kept_content=content;k::min_kept_area=area;k::damage_verify=false;
  CHECK(k::damage_verify_mismatches==wrong);
  std::cout<<"ok azar: "<<sequences<<" secuencias con "<<filters<<" filtros, "<<frames<<" cuadros, "<<partial<<" parciales, "<<composed<<" con scroll compuesto, "<<(k::kept_backdrop_hits-uses)<<" usos de un filtro guardado\n";
  CHECK(partial*4>=frames);CHECK(composed>0);CHECK(k::kept_backdrop_hits>uses+std::uint64_t(sequences)/4);
 }
#endif
 // --- Parte 4 ---------------------------------------------------------------
 {
  auto caps=sw::capabilities();CHECK(caps.backdrop_filters);caps.backdrop_filters=false;
  const auto f=prepare({filter({2,2,20,20},0,{{blur,4}})});CHECK(f);
  r::FrameStore s;CHECK(s.resize({32,32,1})==r::FrameStatus::ok);
  const auto q=sw::render(s,*f,caps);CHECK(q.status==sw::Status::unsupported&&q.refused==resolved::Refusal::backdrop);
  const auto wide=prepare({filter({2,2,20,20},15,{{blur,4}})});CHECK(wide);
  const auto q2=sw::render(s,*wide);CHECK(q2.status==sw::Status::unsupported&&q2.refused==resolved::Refusal::radii);
  const float nan=std::numeric_limits<float>::quiet_NaN();
  for(const p::FilterStep bad:{p::FilterStep{blur,-1},p::FilterStep{blur,nan},p::FilterStep{7,1},p::FilterStep{contrast,-1}})
   CHECK(std::holds_alternative<p::Error>(p::prepare(p::Snapshot{{filter({2,2,20,20},0,{bad})}})));
  CHECK(std::holds_alternative<p::Error>(p::prepare(p::Snapshot{{filter({2,2,20,20},0,std::vector<p::FilterStep>(17,{brightness,1}))}})));
  std::cout<<"ok rechazos\n";
 }
 {
  // Los filtros tienen su propio tope: 16 ventanas leidas por cuadro.
  r::FrameStore s;CHECK(s.resize({256,256,1})==r::FrameStatus::ok);
  Commands many(16,p::Command{filter({0,0,256,256},0,{{brightness,.9f}})});
  auto f=prepare(many);CHECK(f&&sw::render(s,*f).status==sw::Status::ok);
  many.push_back(many[0]);f=prepare(many);CHECK(f&&sw::render(s,*f).status==sw::Status::limit_exceeded);
 }
 std::cout<<"PASS filtro de fondo\n";
}
