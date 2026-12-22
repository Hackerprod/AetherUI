#ifdef NDEBUG
#error assertions required
#endif
// Render propio, T2.5 y T5.2, dano por rectangulos: el nucleo alinea la lista de
// dibujo nueva con la del cuadro anterior y repinta solo las cajas de los
// dibujos sin pareja (hasta 8 rectangulos, filas y columnas recortadas); el
// resto se copia del cuadro confirmado. Esta prueba trabaja por debajo de la
// lista publica, con capas de opacidad anidadas, recortes, bordes, sombras y
// degradados, y exige los mismos bytes que pintar el cuadro entero.
// Parte 1: casos con su resultado esperado (rectangulo, varias cajas, capa).
// Parte 2: 10.000 secuencias al azar (semilla fija) de 4 cuadros; cada cuadro
// se compara con un repintado entero en superficie nueva, y uno de cada 25 con
// el oraculo. El modo de verificacion va encendido y no puede fallar nunca.
// Parte 3: el modo de verificacion ve un dano roto (se tiran las cajas) y
// publica el cuadro entero.
// Parte 4: scroll por composicion (T5.4). Parte 5: capas guardadas (T5.3),
// un caso fijo y secuencias al azar con cambios de opacidad, tambien con un
// presupuesto de memoria pequeno que obliga a soltar capas.
// Mutaciones comprobadas (3.000 secuencias): no partir del cuadro confirmado, no
// borrar la ventana, empezar las columnas de un dibujo en x0 o no recortarlas
// hacen fallar esta prueba. Siguen vivas, y son equivalentes (solo cambian el
// coste): no recortar las columnas de una capa (fuera de la ventana la capa
// vale 0 y componerla es la identidad), quitar la firma de capa del hash o la
// comparacion de la caja del evento de capa (un cambio dentro de la capa ya
// deja sin pareja al dibujo que cambia, y los eventos de capa sin pareja
// danan toda su extension) y saltar la parte bajo la caja de una sombra solo
// al llegar a su borde (alli la cobertura es 0 exacta y no pinta).
#include "../src/rendering/software/software_renderer.h"
#include "../src/rendering/software/render_kernel.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <functional>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <random>
#include <vector>
namespace p=aether::rendering::preparation;
namespace r=aether::rendering;
namespace sw=aether::rendering::software;
namespace k=aether::rendering::software::render_kernel;
#ifdef AETHER_RESOLVED_PLAN
constexpr bool plan_cache_enabled=false;
#else
constexpr bool plan_cache_enabled=true;
#endif
#define CHECK(x) do{ if(!(x)){std::cerr<<"FAIL "<<__LINE__<<": "#x"\n";return 1;} }while(0)
static std::vector<unsigned char> pixels(r::FrameStore& store){std::optional<r::Frame> f;assert(store.copy_confirmed(f)==r::FrameStatus::ok&&f);return f->pixels;}
// Elemento de una escena: un dibujo, opcionalmente dentro de un grupo de
// opacidad (los seguidos con el mismo grupo van juntos) y con su recorte.
struct Element { int kind{}; float x{},y{},w{},h{}; p::Color color{}; float radius{}; int group{}; bool clipped{}; float cx{},cy{},cw{},ch{}; };
// T5.4: los elementos [first, first+count) van dentro de un recorte (el
// contenedor) y un desplazamiento de scroll (sx, sy).
struct Scene { std::vector<Element> elements; float opacity[4]{1,.5f,.75f,.3f}; int nested{}; bool scroll{}; float cx{},cy{},cw{},ch{}; double sx{},sy{}; int first{},count{}; };
static p::Radii radii(float r){return p::Radii{r,r,r,r,r,r,r,r};}
static void emit(const Element& source,std::vector<p::Command>& out) {
 // Radios que caben en la caja (y en el hueco del borde): si no, el nucleo rechaza.
 Element e=source;
 if(e.kind==4){e.w=std::max(e.w,5.f);e.h=std::max(e.h,5.f);} // hueco no vacio
 e.radius=std::clamp(std::floor(std::min(e.w,e.h)/2)-2,0.f,e.radius);
 const p::Rect rect{e.x,e.y,e.w,e.h};
 if(e.clipped)out.push_back(p::PushClip{{e.cx,e.cy,e.cw,e.ch},{}});
 switch(e.kind) {
  case 0: out.push_back(p::Fill{rect,radii(e.radius),e.color});break;
  case 1: out.push_back(p::Stroke{rect,radii(e.radius),1.5f,e.color});break;
  case 2: {p::BoxShadow s{};s.rect=rect;s.radii=radii(e.radius);s.shadow.offset_x=1;s.shadow.offset_y=2;s.shadow.blur_radius=3;s.shadow.color=e.color;out.push_back(s);break;}
  case 3: {p::LinearGradientFill g{};g.rect=rect;g.gradient_rect=rect;g.radii=radii(e.radius);g.direction_x=e.radius>0?.8f:1;g.direction_y=e.radius>0?.6f:0;
           g.stops={{0,e.color},{1,{e.color.b,e.color.r,e.color.g,1}}};out.push_back(g);break;}
  default: {p::BorderGroup b{};b.outer=rect;b.inner={e.x+2,e.y+2,std::max(0.f,e.w-4),std::max(0.f,e.h-4)};b.outer_radii=radii(e.radius);
            b.inner_radii=radii(std::max(0.f,e.radius-2));for(int s=0;s<4;++s)b.sides[std::size_t(s)]={true,AETHER_BORDER_STYLE_SOLID,e.color};
            b.sides[3].color={e.color.g,e.color.b,e.color.r,e.color.a};out.push_back(b);break;}
 }
 if(e.clipped)out.push_back(p::PopClip{});
}
// Los identificadores de grupo crecen a lo largo del cuadro (lo exige prepare).
static p::Snapshot snapshot(const Scene& s) {
 p::Snapshot out;int open=0;std::uint64_t next_id=0,outer=0,inner=0;
 const auto close=[&]{
  if(!open)return;
  if(inner)out.commands.push_back(p::EndOpacity{inner});
  out.commands.push_back(p::EndOpacity{outer});
  open=0;inner=0;
 };
 for(std::size_t i=0;i<s.elements.size();++i) {
  const auto& e=s.elements[i];
  const bool begins=s.scroll&&s.count>0&&int(i)==s.first,ends=s.scroll&&s.count>0&&int(i)==s.first+s.count-1;
  if(begins){close();out.commands.push_back(p::PushClip{{s.cx,s.cy,s.cw,s.ch},{}});out.commands.push_back(p::PushScroll{1,s.sx,s.sy});}
  if(e.group!=open) {
   close();
   if(e.group) {
    outer=++next_id;out.commands.push_back(p::BeginOpacity{outer,0,s.opacity[e.group]});
    if(s.nested==e.group){inner=++next_id;out.commands.push_back(p::BeginOpacity{inner,outer,.6f});}
    open=e.group;
   }
  }
  emit(e,out.commands);
  if(ends){close();out.commands.push_back(p::PopScroll{});out.commands.push_back(p::PopClip{});}
 }
 close();
 return out;
}
static std::shared_ptr<p::PreparedFrame> prepare(const Scene& s) {
 const auto snap=snapshot(s);
 auto f=p::prepare(snap);
 if(!std::holds_alternative<p::PreparedFrame>(f)) {
  const auto& e=std::get<p::Error>(f);
  std::cerr<<"preparacion: codigo "<<int(e.code)<<" en "<<(e.index?int(*e.index):-1)<<" tipo "<<(e.index?int(snap.commands[*e.index].index()):-1)<<"\n";
  return nullptr;
 }
 return std::make_shared<p::PreparedFrame>(std::move(std::get<p::PreparedFrame>(f)));
}
static sw::Result paint(r::FrameStore& store,const p::PreparedFrame& f,bool reference=false,std::uint64_t identity=0,std::uint64_t previous=0) {
 return sw::render_general(store,f,{},nullptr,reference,identity,previous);
}
// Pinta en `used` con identidades (dano parcial) y en una superficie nueva.
struct Painted { sw::Result result; std::vector<unsigned char> used,fresh,oracle; };
static bool frame(r::FrameStore& used,int w,int h,const p::PreparedFrame& f,std::uint64_t id,std::uint64_t previous,bool with_oracle,Painted& out) {
 out.result=paint(used,f,false,id,previous);
 if(out.result.status!=sw::Status::ok){std::cerr<<"estado "<<int(out.result.status)<<" motivo "<<int(out.result.refused)<<" orden "<<out.result.command_index<<"\n";return false;}
 r::FrameStore fresh;if(fresh.resize({w,h,1})!=r::FrameStatus::ok)return false;
 const auto b=paint(fresh,f);if(b.status!=sw::Status::ok||b.partial_paint)return false;
 out.used=pixels(used);out.fresh=pixels(fresh);
 if(with_oracle){r::FrameStore o;if(o.resize({w,h,1})!=r::FrameStatus::ok)return false;const auto c=paint(o,f,true);if(c.status!=sw::Status::ok)return false;out.oracle=pixels(o);}
 return true;
}
static Element random_element(std::mt19937& rng,int w,int h) {
 std::uniform_real_distribution<float> u(0,1);
 Element e;e.kind=int(rng()%5);
 e.x=std::floor(u(rng)*float(w-4)*4)/4;e.y=std::floor(u(rng)*float(h-4)*4)/4;
 e.w=2+std::floor(u(rng)*float(w)/2*4)/4;e.h=2+std::floor(u(rng)*float(h)/2*4)/4;
 e.color={u(rng),u(rng),u(rng),rng()%3?1.f:.25f+u(rng)/2};
 e.radius=rng()%3==0?float(rng()%4):0;
 e.group=rng()%3==0?int(1+rng()%3):0;
 if(rng()%5==0){e.clipped=true;e.cx=e.x+1;e.cy=e.y-1;e.cw=e.w;e.ch=e.h;}
 return e;
}
static void mutate(std::mt19937& rng,Scene& s,int w,int h) {
 std::uniform_real_distribution<float> u(0,1);
 if(s.elements.empty()){s.elements.push_back(random_element(rng,w,h));return;}
 auto& e=s.elements[rng()%s.elements.size()];
 switch(rng()%11) {
  case 0: e.color.r=u(rng);break;
  case 1: e.x+=float(int(rng()%9)-4)/4;e.y+=float(int(rng()%9)-4)/4;break;
  case 2: e.w=std::max(1.f,e.w+float(int(rng()%9)-4)/2);break;
  case 3: s.elements.erase(s.elements.begin()+std::ptrdiff_t(rng()%s.elements.size()));break;
  case 4: s.elements.insert(s.elements.begin()+std::ptrdiff_t(rng()%(s.elements.size()+1)),random_element(rng,w,h));break;
  case 5: s.opacity[1+rng()%3]=.1f+u(rng)*.9f;break;
  case 6: e.group=int(rng()%4);break;
  case 7: if(s.elements.size()>1){const auto i=rng()%(s.elements.size()-1);std::swap(s.elements[i],s.elements[i+1]);}break;
  case 8: e.radius=float(rng()%5);break;
  case 9: s.nested=s.nested?0:int(1+rng()%3);break;
  default: break; // misma escena en un cuadro preparado nuevo
 }
}
int main() {
 if(!plan_cache_enabled){std::cout<<"SKIP sin cache de plan (AETHER_RESOLVED_PLAN)\n";return 0;}
 k::damage_verify=true;
 // --- Parte 1 ---------------------------------------------------------------
 {
  const int W=96,H=64;
  Scene base;
  base.elements={{0,0,0,96,64,{.95f,.95f,.97f,1}},{0,4,4,20,10,{.2f,.3f,.8f,1}},{0,70,50,20,10,{.8f,.3f,.2f,1}},
                 {0,40,20,16,16,{.1f,.7f,.3f,1},0,1},{1,40,40,30,12,{0,0,0,1},2},{2,10,30,14,14,{0,0,0,.5f}}};
  struct Case { const char* what; int boxes_min,boxes_max; int l_min,t_min,r_max,b_max; std::function<void(Scene&)> change; };
  const std::vector<Case> cases{
   {"color de una caja",1,1,4,4,24,14,[](Scene& s){s.elements[1].color.g=.31f;}},
   {"dos cajas lejanas",2,2,4,4,90,60,[](Scene& s){s.elements[1].color.g=.32f;s.elements[2].color.g=.31f;}},
   {"opacidad de la capa",1,1,40,20,56,36,[](Scene& s){s.opacity[1]=.55f;}},
   {"dibujo dentro de la capa",1,1,40,20,56,36,[](Scene& s){s.elements[3].color.r=.15f;}},
   {"sombra movida",1,2,0,20,40,64,[](Scene& s){s.elements[5].x=12;}},
   {"caja quitada",1,1,38,38,72,54,[](Scene& s){s.elements.erase(s.elements.begin()+4);}},
  };
  for(const auto& c:cases) {
   r::FrameStore used;CHECK(used.resize({W,H,1})==r::FrameStatus::ok);
   Scene next=base;c.change(next);
   const auto a=prepare(base),b=prepare(next);CHECK(a&&b);
   Painted first,second;
   CHECK(frame(used,W,H,*a,1,0,true,first));CHECK(!first.result.partial_paint);
   CHECK(frame(used,W,H,*b,2,1,true,second));
   if(second.used!=second.fresh||second.used!=second.oracle){std::cerr<<"FAIL "<<c.what<<": bytes distintos\n";return 1;}
   const auto& q=second.result;
   if(!q.partial_paint||q.damage_boxes<c.boxes_min||q.damage_boxes>c.boxes_max||q.damage_left<c.l_min||q.damage_top<c.t_min||q.damage_right>c.r_max||q.damage_bottom>c.b_max||
      !q.damage_verified||q.damage_mismatch) {
    std::cerr<<"FAIL "<<c.what<<": parcial="<<q.partial_paint<<" cajas="<<q.damage_boxes<<" caja "<<q.damage_left<<","<<q.damage_top<<".."<<q.damage_right<<","<<q.damage_bottom
             <<" verificado="<<q.damage_verified<<" fallo="<<q.damage_mismatch<<"\n";return 1;}
   std::cout<<"ok "<<c.what<<": "<<q.damage_boxes<<" caja(s), "<<q.damage_pixels<<" de "<<W*H<<" pixeles\n";
  }
 }
 // --- Parte 2 ---------------------------------------------------------------
 const int sequences=std::getenv("DANO_SECUENCIAS")?std::atoi(std::getenv("DANO_SECUENCIAS")):10000;
 std::mt19937 rng(20261218);
 std::uint64_t frames=0,partial=0,aged=0,boxes=0,area=0,full_area=0,changed=0;
 const auto verified_before=k::damage_verified_frames;
 for(int seq=0;seq<sequences;++seq) {
  const int W=24+int(rng()%40),H=16+int(rng()%32);
  Scene s;const int n=2+int(rng()%8);for(int i=0;i<n;++i)s.elements.push_back(random_element(rng,W,H));
  r::FrameStore used;CHECK(used.resize({W,H,1})==r::FrameStatus::ok);
  std::shared_ptr<p::PreparedFrame> previous;
  std::vector<unsigned char> before; // bytes del cuadro anterior, para el area cambiada de verdad
  for(int step=0;step<4;++step) {
   if(step)for(int m=int(1+rng()%2);m>0;--m)mutate(rng,s,W,H);
   auto f=prepare(s);
   if(!f){std::cerr<<"FAIL secuencia "<<seq<<" paso "<<step<<": no se prepara\n";return 1;}
   Painted out;
   const std::uint64_t id=std::uint64_t(step+1);
   if(!frame(used,W,H,*f,id,step?id-1:0,seq%25==0,out)){std::cerr<<"FAIL secuencia "<<seq<<" paso "<<step<<": render\n";return 1;}
   if(out.used!=out.fresh||(!out.oracle.empty()&&out.used!=out.oracle)) {
    std::cerr<<"FAIL secuencia "<<seq<<" paso "<<step<<": bytes distintos (parcial="<<out.result.partial_paint<<" cajas="<<out.result.damage_boxes<<")\n";return 1;}
   if(out.result.damage_mismatch){std::cerr<<"FAIL secuencia "<<seq<<" paso "<<step<<": la verificacion vio una diferencia\n";return 1;}
   ++frames;partial+=out.result.partial_paint;aged+=out.result.damage_aged;
   if(out.result.partial_paint) {
    boxes+=std::uint64_t(out.result.damage_boxes);area+=out.result.damage_pixels;full_area+=std::uint64_t(W)*std::uint64_t(H);
    for(std::size_t i=0;i+4<=out.fresh.size()&&before.size()==out.fresh.size();i+=4)changed+=std::memcmp(&out.fresh[i],&before[i],4)!=0;
   }
   before=out.fresh;
   previous=std::move(f); // el cuadro anterior sigue vivo durante el siguiente
  }
 }
 CHECK(k::damage_verify_mismatches==0);
 CHECK(partial*2>=frames-std::uint64_t(sequences)); // la mayoria de los cuadros tras el primero
 CHECK(aged*3>=partial); // la edad del bufer se usa en buena parte de los parciales
 std::cout<<"azar: "<<sequences<<" secuencias, "<<frames<<" cuadros, "<<partial<<" parciales ("<<(k::damage_verified_frames-verified_before)<<" verificados, "<<aged<<" sin copiar el confirmado), "
          <<(partial?double(boxes)/double(partial):0)<<" cajas de media, "<<(full_area?100.0*double(area)/double(full_area):0)<<" % del area repintada, "<<(full_area?100.0*double(changed)/double(full_area):0)<<" % cambiada de verdad\n";
 // --- Parte 3 ---------------------------------------------------------------
 {
  Scene a;a.elements={{0,0,0,32,32,{1,1,1,1}},{0,4,4,8,8,{0,0,1,1}}};
  Scene b=a;b.elements[1].color={1,0,0,1};
  const auto fa=prepare(a),fb=prepare(b);CHECK(fa&&fb);
  r::FrameStore used;CHECK(used.resize({32,32,1})==r::FrameStatus::ok);
  Painted x,y;CHECK(frame(used,32,32,*fa,1,0,false,x));
  k::damage_drop_boxes=true;
  const bool painted=frame(used,32,32,*fb,2,1,false,y);
  k::damage_drop_boxes=false;
  CHECK(painted);
  CHECK(y.result.partial_paint&&y.result.damage_verified&&y.result.damage_mismatch);
  CHECK(y.used==y.fresh);
  std::cout<<"ok verificacion: un dano roto se detecta y se publica el cuadro entero\n";
 }
 // --- Parte 4: scroll por composicion (T5.4) ----------------------------------
 for(int pass=0;pass<2;++pass) {
  const int scrolls=std::getenv("SCROLL_SECUENCIAS")?std::atoi(std::getenv("SCROLL_SECUENCIAS")):3000;
  std::mt19937 rs(54);
  std::uniform_real_distribution<float> u(0,1);
  std::uint64_t sframes=0,composed=0,copied=0,repainted=0,area_total=0;
  const auto mismatches_before=k::damage_verify_mismatches;
  for(int seq=0;seq<scrolls;++seq) {
   const int W=32+int(rs()%48),H=32+int(rs()%48);
   Scene s;s.scroll=true;
   s.sy=double(rs()%20);
   s.cx=std::floor(u(rs)*float(W)/4);s.cy=std::floor(u(rs)*float(H)/4);s.cw=float(W)/2+std::floor(u(rs)*float(W)/3);s.ch=float(H)/2+std::floor(u(rs)*float(H)/3);
   if(rs()%3==0){s.cx+=.5f;s.ch-=.25f;} // contenedor con bordes fraccionarios
   // Fondo de la pagina y del contenedor (relleno liso, a veces translucido).
   if(rs()%4)s.elements.push_back({0,0,0,float(W),float(H),{.9f,.9f,.95f,1}});
   if(rs()%3)s.elements.push_back({0,s.cx-1,s.cy-1,s.cw+2,s.ch+2,{u(rs),u(rs),u(rs),rs()%2?1.f:.6f}});
   for(int k=int(rs()%3);k>0;--k)s.elements.push_back(random_element(rs,W,H)); // debajo, fuera del scroll
   s.first=int(s.elements.size());
   const int items=3+int(rs()%10);
   for(int k=0;k<items;++k) {
    Element e=random_element(rs,W,H);
    e.x=s.cx+std::floor(u(rs)*s.cw*4)/4-2;e.y=s.cy+std::floor(u(rs)*s.ch*3*4)/4-4; // contenido mas alto que el contenedor
    s.elements.push_back(e);
   }
   s.count=items;
   for(int k=int(rs()%3);k>0;--k){Element e=random_element(rs,W,H);e.group=0;s.elements.push_back(e);} // encima: fijos, barra
   r::FrameStore used;CHECK(used.resize({W,H,1})==r::FrameStatus::ok);
   std::shared_ptr<p::PreparedFrame> previous;
   for(int step=0;step<6;++step) {
    if(step) {
     const int kind=int(rs()%11);
     if(kind<6)s.sy+=double(int(rs()%31)-15);                    // scroll vertical entero
     else if(kind==6){s.sx+=double(int(rs()%11)-5);s.sy+=double(int(rs()%11)-5);}
     else if(kind==7)s.sy+=.5;                                    // fraccionario: no se compone
     else if(kind==8){s.sy+=double(int(rs()%9)-4);auto& e=s.elements[rs()%s.elements.size()];e.color.g=u(rs);} // scroll y otro cambio
     else if(kind==9){s.sy+=double(int(rs()%9)-4);s.elements.back().y+=1;}   // scroll y un fijo que se mueve
     else {s.sy+=double(int(rs()%31)-15);s.opacity[1+rs()%3]=.1f+u(rs)*.9f;}  // scroll y una capa que cambia de opacidad
    }
    s.sx=std::max(0.0,s.sx);s.sy=std::max(0.0,s.sy); // la lista no admite desplazamientos negativos
    auto f=prepare(s);
    if(!f){std::cerr<<"FAIL scroll "<<seq<<" paso "<<step<<": no se prepara\n";return 1;}
    Painted out;
    const std::uint64_t id=std::uint64_t(step+1);
    if(!frame(used,W,H,*f,id,step?id-1:0,seq%10==0,out)){std::cerr<<"FAIL scroll "<<seq<<" paso "<<step<<": render\n";return 1;}
    if(out.used!=out.fresh||(!out.oracle.empty()&&out.used!=out.oracle)) {
     std::cerr<<"FAIL scroll "<<seq<<" paso "<<step<<": bytes distintos (compuesto="<<out.result.scroll_composed<<" d="<<out.result.scroll_dx<<","<<out.result.scroll_dy<<")\n";return 1;}
    if(out.result.damage_mismatch){std::cerr<<"FAIL scroll "<<seq<<" paso "<<step<<": la verificacion vio una diferencia\n";return 1;}
    ++sframes;composed+=out.result.scroll_composed;
    if(out.result.scroll_composed){copied+=out.result.scroll_copy_pixels;repainted+=out.result.damage_pixels;area_total+=std::uint64_t(W)*std::uint64_t(H);}
    previous=std::move(f);
   }
  }
  std::cout<<"scroll: "<<scrolls<<" secuencias, "<<sframes<<" cuadros, "<<composed<<" compuestos, "
           <<(area_total?100.0*double(copied)/double(area_total):0)<<" % del area copiada movida y "<<(area_total?100.0*double(repainted)/double(area_total):0)<<" % repintada en ellos\n";
  CHECK(k::damage_verify_mismatches==mismatches_before);
  CHECK(composed*50>=sframes); // con la regla de coste se compone una parte (en escenas tan pequenas, poca)
  if(pass==0){k::damage_force_scroll=true;continue;}
  k::damage_force_scroll=false;
  CHECK(composed*2>=sframes); // forzada: la mayoria de los scrolls enteros se componen
 }
 // --- Parte 5: capas guardadas (T5.3) ---------------------------------------
 // Una capa de opacidad pintada entera se guarda (sus dibujos sobre
 // transparente); si el cuadro siguiente trae la misma capa con los mismos
 // dibujos dentro, se compone lo guardado con la opacidad nueva. Mismos bytes
 // que el repintado entero y que el oraculo, con la verificacion encendida.
 {
  // Caso fijo: cinco dibujos en una capa de 100x80 cuya opacidad cambia.
  const int W=160,H=120;
  Scene s;s.elements={{0,0,0,160,120,{.95f,.95f,.97f,1}}};
  for(int i=0;i<5;++i)s.elements.push_back({int(i%5),float(20+i*14),float(20+i*9),40,30,{.2f*float(i),.5f,.8f,i%2?.6f:1.f},2,1});
  r::FrameStore used;CHECK(used.resize({W,H,1})==r::FrameStatus::ok);
  std::shared_ptr<p::PreparedFrame> previous;
  const auto hits_before=k::kept_layer_hits,stores_before=k::kept_layer_stores;
  for(int step=0;step<5;++step) {
   s.opacity[1]=.2f+.15f*float(step);
   if(step==3)s.elements[0].color.g=.9f; // un cambio fuera de la capa
   auto f=prepare(s);CHECK(f);
   Painted out;const std::uint64_t id=std::uint64_t(step+1);
   CHECK(frame(used,W,H,*f,id,step?id-1:0,true,out));
   if(out.used!=out.fresh||out.used!=out.oracle){std::cerr<<"FAIL capa guardada paso "<<step<<": bytes distintos\n";return 1;}
   CHECK(!out.result.damage_mismatch);
   previous=std::move(f);
  }
  CHECK(k::kept_layer_stores>stores_before);
  CHECK(k::kept_layer_hits>=hits_before+4); // pasos 1 a 4 componen lo guardado
  std::cout<<"ok capa guardada: "<<(k::kept_layer_hits-hits_before)<<" usos, "<<(k::kept_layer_stores-stores_before)<<" guardadas\n";
 }
 {
  // Una capa guardada que el scroll lleva bajo el borde fraccionario de su
  // contenedor: la caja en pixeles mide lo mismo, pero ahora esta cortada.
  const auto content=k::min_kept_content;const auto area=k::min_kept_area;k::min_kept_content=1;k::min_kept_area=1;
  Scene s;s.scroll=true;s.cx=2;s.cy=3;s.cw=27.5f;s.ch=23.5f;s.sy=6;s.first=1;s.count=1;
  s.elements={{0,0,0,55,47,{.9f,.9f,.95f,1}},{0,10.5f,20,4,12,{.8f,.7f,.2f,.5f},0,1}};
  r::FrameStore used;CHECK(used.resize({55,47,1})==r::FrameStatus::ok);
  const auto a=prepare(s);s.sy=5;const auto b=prepare(s);CHECK(a&&b);Painted out;
  CHECK(frame(used,55,47,*a,1,0,false,out));CHECK(frame(used,55,47,*b,2,1,false,out));
  k::min_kept_content=content;k::min_kept_area=area;
  CHECK(out.used==out.fresh&&!out.result.damage_mismatch);
 }
 {
  // Al azar, con umbrales al minimo para que se guarden capas pequenas, y con
  // un presupuesto pequeno para que se suelten. Cambios de opacidad frecuentes.
  const auto saved_content=k::min_kept_content;const auto saved_area=k::min_kept_area;const auto saved_budget=k::kept_layer_budget;
  k::min_kept_content=1;k::min_kept_area=1;
  for(int pass=0;pass<2;++pass) {
   if(pass==1)k::kept_layer_budget=4096;
   const int kept_sequences=std::getenv("CAPAS_SECUENCIAS")?std::atoi(std::getenv("CAPAS_SECUENCIAS")):3000;
   std::mt19937 rk(5300+pass);std::uniform_real_distribution<float> u(0,1);
   const auto hits_before=k::kept_layer_hits,stores_before=k::kept_layer_stores,evictions_before=k::kept_layer_evictions,mismatches_before=k::damage_verify_mismatches,moved_before=k::kept_layer_moved;
   std::uint64_t kframes=0;
   for(int seq=0;seq<kept_sequences;++seq) {
    const int W=24+int(rk()%56),H=16+int(rk()%48);
    Scene s;const int n=3+int(rk()%10);
    for(int i=0;i<n;++i){Element e=random_element(rk,W,H);if(rk()%2)e.group=1+int(rk()%3);s.elements.push_back(e);}
    if(rk()%3==0)s.nested=1+int(rk()%3);
    r::FrameStore used;CHECK(used.resize({W,H,1})==r::FrameStatus::ok);
    std::shared_ptr<p::PreparedFrame> previous;
    for(int step=0;step<5;++step) {
     if(step) {
      const int what=int(rk()%3);
      if(what==0)s.opacity[1+rk()%3]=.1f+u(rk)*.9f;
      else if(what==1) {
       // Un grupo entero se mueve un numero entero de pixeles (como en un scroll),
       // a veces cambiando tambien su opacidad.
       const float gx=float(int(rk()%7)-3),gy=float(int(rk()%7)-3);const int g=1+int(rk()%3);
       for(auto& e:s.elements)if(e.group==g){e.x+=gx;e.y+=gy;if(e.clipped){e.cx+=gx;e.cy+=gy;}}
       if(rk()%2)s.opacity[g]=.1f+u(rk)*.9f;
      }
      else for(int m=int(1+rk()%2);m>0;--m)mutate(rk,s,W,H);
     }
     auto f=prepare(s);
     if(!f){std::cerr<<"FAIL capas "<<seq<<" paso "<<step<<": no se prepara\n";return 1;}
     Painted out;const std::uint64_t id=std::uint64_t(step+1);
     if(!frame(used,W,H,*f,id,step?id-1:0,seq%20==0,out)){std::cerr<<"FAIL capas "<<seq<<" paso "<<step<<": render\n";return 1;}
     if(out.used!=out.fresh||(!out.oracle.empty()&&out.used!=out.oracle)){std::cerr<<"FAIL capas "<<seq<<" paso "<<step<<" (presupuesto "<<k::kept_layer_budget<<"): bytes distintos\n";return 1;}
     if(out.result.damage_mismatch){std::cerr<<"FAIL capas "<<seq<<" paso "<<step<<": la verificacion vio una diferencia\n";return 1;}
     ++kframes;previous=std::move(f);
    }
   }
   std::cout<<"capas (presupuesto "<<k::kept_layer_budget<<"): "<<kept_sequences<<" secuencias, "<<kframes<<" cuadros, "<<(k::kept_layer_stores-stores_before)<<" guardadas, "
            <<(k::kept_layer_hits-hits_before)<<" usos, "<<(k::kept_layer_evictions-evictions_before)<<" soltadas, "<<(k::kept_layer_moved-moved_before)<<" movidas\n";
   CHECK(k::damage_verify_mismatches==mismatches_before);
   CHECK(k::kept_layer_hits>hits_before+std::uint64_t(kept_sequences)/10);
   if(pass==1)CHECK(k::kept_layer_evictions>evictions_before);
   CHECK(k::kept_layer_moved>moved_before); // T5.4: capas guardadas que se movieron con su grupo
  }
  k::min_kept_content=saved_content;k::min_kept_area=saved_area;k::kept_layer_budget=saved_budget;
 }
 std::cout<<"PASS dano por rectangulos\n";
}
