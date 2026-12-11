/* External C11 surface translate consumer: public header + production DSO only.
   Ciclo 05: translate por la API pública de superficie (Etapa 3).
   Espejo de test_native_surface_box_shadow.c (helpers CHECK/expected/
   pixel/save/capture/fails/succeeds). BGRA en los .bgra y en las aserciones.
   Div azul #0000ff para contraste máximo. */
#include <aether/aether.h>
#include <aether/aether_b0_source.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#define CHECK(x) do { if(!(x)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);exit(1);} } while(0)
#define OK(x) CHECK((x)==AETHER_OK)
static unsigned checks;
static void expected(aether_status_t got,aether_status_t want,const char* label){++checks;if(got!=want)fprintf(stderr,"FAIL %s: got %d expected %d\n",label,got,want);CHECK(got==want);}
static uint8_t* read_file(const char* path,size_t* size){FILE* f=fopen(path,"rb");long n;uint8_t* bytes;CHECK(f);CHECK(fseek(f,0,SEEK_END)==0);n=ftell(f);CHECK(n>0);CHECK(fseek(f,0,SEEK_SET)==0);*size=(size_t)n;bytes=(uint8_t*)malloc(*size);CHECK(bytes);CHECK(fread(bytes,1,*size,f)==*size);CHECK(fclose(f)==0);return bytes;}
static aether_surface_frame_info info(void){aether_surface_frame_info i;memset(&i,0xa5,sizeof(i));i.struct_size=sizeof(i);return i;}
static aether_surface_frame_info query(aether_surface_t s){aether_surface_frame_info i=info();OK(aether_surface_copy_frame(s,&i,NULL,0));return i;}
static uint64_t sequence_or_zero(aether_surface_t s){aether_surface_frame_info i=info();aether_status_t st=aether_surface_copy_frame(s,&i,NULL,0);if(st==AETHER_ERROR_NO_FRAME)return 0;CHECK(st==AETHER_OK);return i.sequence;}
static void metadata(aether_surface_frame_info i,int w,int h,uint64_t seq){CHECK(i.struct_size==sizeof(i)&&i.width==w&&i.height==h&&i.stride==(uint64_t)w*4&&i.byte_count==(uint64_t)w*h*4&&i.sequence==seq&&i.format==AETHER_PIXEL_FORMAT_BGRA8_PREMULTIPLIED);}
typedef struct {aether_surface_frame_info i;uint8_t* pixels;} Saved;
static Saved capture(aether_surface_t s){Saved r;r.i=query(s);r.pixels=(uint8_t*)malloc((size_t)r.i.byte_count);CHECK(r.pixels);OK(aether_surface_copy_frame(s,&r.i,r.pixels,(size_t)r.i.byte_count));return r;}
static void unchanged(aether_surface_t s,const Saved* old){Saved now=capture(s);metadata(now.i,old->i.width,old->i.height,old->i.sequence);CHECK(now.i.byte_count==old->i.byte_count&&!memcmp(now.pixels,old->pixels,(size_t)now.i.byte_count));free(now.pixels);}
static void release(Saved* s){free(s->pixels);s->pixels=NULL;}
static void pixel(const Saved* s,int x,int y,unsigned b,unsigned g,unsigned r,unsigned a){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;const uint8_t* p=s->pixels+at;CHECK(x>=0&&y>=0&&x<s->i.width&&y<s->i.height);if(!(p[0]==b&&p[1]==g&&p[2]==r&&p[3]==a))fprintf(stderr,"pixel %d,%d got %u,%u,%u,%u expected %u,%u,%u,%u\n",x,y,p[0],p[1],p[2],p[3],b,g,r,a);CHECK(p[0]==b&&p[1]==g&&p[2]==r&&p[3]==a);}
static void save(const char* prefix,const char* suffix,const Saved* s){char path[4096];FILE* f;CHECK(snprintf(path,sizeof(path),"%s-%s.bgra",prefix,suffix)>0);f=fopen(path,"wb");CHECK(f);CHECK(fwrite(s->pixels,1,(size_t)s->i.byte_count,f)==(size_t)s->i.byte_count);CHECK(fclose(f)==0);}
static int count_region(const Saved* s,int x0,int y0,int x1,int y1){int n=0;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;if(s->pixels[at+3]!=0)++n;}return n;}
static void expect_count(const Saved* s,int x0,int y0,int x1,int y1,int expected,const char* label){int n=count_region(s,x0,y0,x1,y1);if(n!=expected)fprintf(stderr,"count %s: got %d expected %d\n",label,n,expected);++checks;CHECK(n==expected);}
static aether_status_t render(aether_surface_t s,const char* html,const aether_html_ltr_options* o){return aether_surface_render_html_ltr(s,html,strlen(html),o);}
static void fails(aether_surface_t s,const char* html,const aether_html_ltr_options* o,aether_status_t want,const char* label){Saved before=capture(s);expected(render(s,html,o),want,label);unchanged(s,&before);release(&before);}
static void succeeds(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const char* label){uint64_t seq=sequence_or_zero(s);expected(render(s,html,o),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}

/* G1: div 480x84 en (24,24) con translate(50px,30px) -> (74,54,554,138). */
static const char* g1_page="<html><body style=\"background-color:#f4f6fa;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#0000ff;transform:translate(50px,30px);padding-left:16px;padding-top:12px;padding-bottom:12px\"><h1 style=\"font-size:24px;font-weight:700;line-height:36px;color:#244466\">Iniciar sesión</h1><p>Correo electrónico</p></div></body></html>";
/* G2: translate(-20px,-10px) -> (4,14,484,98). */
static const char* g2_page="<html><body style=\"background-color:#f4f6fa;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#0000ff;transform:translate(-20px,-10px);padding-left:16px;padding-top:12px;padding-bottom:12px\"><h1 style=\"font-size:24px;font-weight:700;line-height:36px;color:#244466\">Iniciar sesión</h1><p>Correo electrónico</p></div></body></html>";
/* G3: translateX(100px) -> (124,24,604,108). */
static const char* g3_page="<html><body style=\"background-color:#f4f6fa;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#0000ff;transform:translateX(100px);padding-left:16px;padding-top:12px;padding-bottom:12px\"><h1 style=\"font-size:24px;font-weight:700;line-height:36px;color:#244466\">Iniciar sesión</h1><p>Correo electrónico</p></div></body></html>";
/* G4: translateY(50px) -> (24,74,504,158). */
static const char* g4_page="<html><body style=\"background-color:#f4f6fa;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#0000ff;transform:translateY(50px);padding-left:16px;padding-top:12px;padding-bottom:12px\"><h1 style=\"font-size:24px;font-weight:700;line-height:36px;color:#244466\">Iniciar sesión</h1><p>Correo electrónico</p></div></body></html>";
/* G5: anidadas. Exterior rojo translate(20px,10px) (24,24,504,132) ->
 * (44,34,524,142); interior azul translate(30px,40px) (40,36,488,120) ->
 * (90,86,538,170). El exterior lleva padding-right:16px para que su
 * contenido mida 448 de ancho (40..488), igual que el interior. */
static const char* g5_page="<html><body style=\"background-color:#f4f6fa;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#ff0000;transform:translate(20px,10px);padding-left:16px;padding-top:12px;padding-bottom:12px;padding-right:16px\"><div style=\"background-color:#0000ff;transform:translate(30px,40px);padding-left:16px;padding-top:12px;padding-bottom:12px\"><h1 style=\"font-size:24px;font-weight:700;line-height:36px;color:#244466\">Iniciar sesión</h1><p>Correo electrónico</p></div></div></body></html>";
/* G6: translateZ(0) (identidad) -> div sin desplazar. */
static const char* g6_page="<html><body style=\"background-color:#f4f6fa;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#0000ff;transform:translateZ(0);padding-left:16px;padding-top:12px;padding-bottom:12px\"><h1 style=\"font-size:24px;font-weight:700;line-height:36px;color:#244466\">Iniciar sesión</h1><p>Correo electrónico</p></div></body></html>";
/* G8 área cero: div vacío sin padding (480x0) con translate. */
static const char* g8_zero_page="<html><body style=\"background-color:#ffffff;padding-left:24px;padding-top:24px;width:480px\"><div style=\"transform:translate(50px,30px)\"></div></body></html>";
/* G8 decimal: misma página que div_page pero con h1/p VACÍOS (sin runs de
 * texto). Desviación D3: con texto, translate(50.5px,30px) da -14:
 * `finalize` rasteriza las máscaras solo para las fases del layout
 * (`paint_finalize.cpp:308`) y render busca la fase desplazada
 * (`missing_mask`, `render_kernel.h:417-418`); la sesión lo mapea a
 * INTERNAL (`aether_surface.cpp:131-132`). Sin texto el Fill
 * fraccionario renderiza (sonda probe_decimal: rc=0) y la geometría es la
 * misma (84 de alto) si el strut de h1/p vacíos se mantiene — lo fijan los
 * píxeles (300,100) azul y (30,30) fondo. La primera versión de la página
 * (h1/p vacíos) no conserva la geometría: el h1/p vacío colapsa y el div
 * mide 24 de alto, así que (300,100) cae fuera. La página final usa 3 divs
 * hijos vacíos con padding 12+12 (24 cada uno, sin texto ni strut): el div
 * mide 96 de alto (24,24,504,120) → (74.5,54,554.5,150), geometría cierta
 * por padding. */
static const char* g8_decimal_page="<html><body style=\"background-color:#f4f6fa;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#0000ff;transform:translate(50.5px,30px);padding-left:16px;padding-top:12px;padding-bottom:12px\"><div style=\"padding-top:12px;padding-bottom:12px\"></div><div style=\"padding-top:12px;padding-bottom:12px\"></div><div style=\"padding-top:12px;padding-bottom:12px\"></div></div></body></html>";
/* G8 transform en <html>: no es propiedad heredada, se rechaza. */
static const char* g8_html_page="<html style=\"transform:translate(50px,30px)\"><body style=\"background-color:#f4f6fa;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#0000ff;padding-left:16px;padding-top:12px;padding-bottom:12px\"><h1 style=\"font-size:24px;font-weight:700;line-height:36px;color:#244466\">Iniciar sesión</h1><p>Correo electrónico</p></div></body></html>";
/* G-B0: misma página que la sonda probe_b0_shadow, con transform. */
static const char* g_b0_page=
    "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
    "<title>bg translate</title><style>"
    "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
    "color:#202020;white-space:nowrap}"
    "body{display:block}"
    ".box{display:block;width:100px;padding-top:20px;padding-bottom:20px;"
    "background-color:#0000ff;transform:translate(50px,30px)}"
    "</style></head><body><div class=\"box\"></div></body></html>";

static char* div_page(const char* div_style){char* html=(char*)malloc(4096);CHECK(html);CHECK(snprintf(html,4096,"<html><body style=\"background-color:#f4f6fa;padding-left:24px;padding-top:24px;width:480px\"><div style=\"%s\"><h1 style=\"font-size:24px;font-weight:700;line-height:36px;color:#244466\">Iniciar sesión</h1><p>Correo electrónico</p></div></body></html>",div_style)>0);return html;}
static char* div_with_transform(const char* transform_value){char* style=(char*)malloc(1024);CHECK(style);CHECK(snprintf(style,1024,"background-color:#0000ff;transform:%s;padding-left:16px;padding-top:12px;padding-bottom:12px",transform_value)>0);return style;}
static char* div_with_extra(const char* extra){char* style=(char*)malloc(1024);CHECK(style);CHECK(snprintf(style,1024,"background-color:#0000ff;transform:translate(50px,30px);padding-left:16px;padding-top:12px;padding-bottom:12px;%s",extra)>0);return style;}
/* Ciclo 05 (Cambio 5, m13): g8_admitted toma las coordenadas del píxel
 * como parámetro (firma generalizada), NO el ayudante del ciclo 04 que
 * fija el píxel en (24,24) — con translate(50px,30px) el (24,24) es fondo,
 * no azul. */
static void g8_admitted(aether_surface_t s,const aether_html_ltr_options* o,const char* html,const char* label,int x,int y,unsigned br,unsigned bg,unsigned rr){Saved c;succeeds(s,html,o,label);c=capture(s);pixel(&c,x,y,br,bg,rr,255);release(&c);}
static void g8_rejected(aether_surface_t s,const aether_html_ltr_options* o,const char* html,const char* label){fails(s,html,o,AETHER_ERROR_UNSUPPORTED,label);}

int main(int argc,char** argv){
 size_t regular_size,bold_size;uint8_t* regular;uint8_t* bold;aether_surface_t s=NULL;aether_html_ltr_options o,v1;const char* prefix;Saved c;
 CHECK(argc==4);prefix=argv[3];regular=read_file(argv[1],&regular_size);bold=read_file(argv[2],&bold_size);
 memset(&o,0,sizeof(o));o.struct_size=sizeof(o);o.profile=AETHER_HTML_LTR_PROFILE_1;o.regular_font=regular;o.regular_font_size=regular_size;o.bold_font=bold;o.bold_font_size=bold_size;
 CHECK(aether_abi_version()==AETHER_ABI_VERSION_CURRENT&&AETHER_ABI_VERSION_GET_MINOR(aether_abi_version())==39);CHECK(aether_html_ltr_options_size()==sizeof(o));CHECK(sizeof(o)==72);CHECK(offsetof(aether_html_ltr_options,images)==56);
 v1=o;v1.struct_size=(uint32_t)offsetof(aether_html_ltr_options,images);
 OK(aether_surface_create(640,320,&s));
 /* G1 — translate(50px,30px). */
 succeeds(s,g1_page,&o,"G1 translate 50,30");c=capture(s);pixel(&c,74,54,255,0,0,255);pixel(&c,80,70,255,0,0,255);pixel(&c,300,130,255,0,0,255);pixel(&c,550,70,255,0,0,255);pixel(&c,553,137,255,0,0,255);pixel(&c,30,30,250,246,244,255);pixel(&c,554,70,250,246,244,255);pixel(&c,60,40,250,246,244,255);save(prefix,"g1",&c);release(&c);
 /* G2 — translate(-20px,-10px). */
 succeeds(s,g2_page,&o,"G2 translate -20,-10");c=capture(s);pixel(&c,4,14,255,0,0,255);pixel(&c,10,50,255,0,0,255);pixel(&c,483,97,255,0,0,255);pixel(&c,484,50,250,246,244,255);pixel(&c,500,50,250,246,244,255);pixel(&c,24,24,255,0,0,255);pixel(&c,0,0,250,246,244,255);save(prefix,"g2",&c);release(&c);
 /* G3 — translateX(100px). */
 succeeds(s,g3_page,&o,"G3 translateX 100");c=capture(s);pixel(&c,124,24,255,0,0,255);pixel(&c,130,70,255,0,0,255);pixel(&c,603,100,255,0,0,255);pixel(&c,604,100,250,246,244,255);pixel(&c,30,30,250,246,244,255);pixel(&c,600,50,255,0,0,255);save(prefix,"g3",&c);release(&c);
 /* G4 — translateY(50px). */
 succeeds(s,g4_page,&o,"G4 translateY 50");c=capture(s);pixel(&c,24,74,255,0,0,255);pixel(&c,30,120,255,0,0,255);pixel(&c,500,157,255,0,0,255);pixel(&c,500,158,250,246,244,255);pixel(&c,100,30,250,246,244,255);pixel(&c,495,150,255,0,0,255);save(prefix,"g4",&c);release(&c);
 /* G5 — anidadas: exterior rojo + interior azul, composición por suma. */
 succeeds(s,g5_page,&o,"G5 nested");c=capture(s);pixel(&c,90,86,255,0,0,255);pixel(&c,537,169,255,0,0,255);pixel(&c,50,50,0,0,255,255);pixel(&c,100,100,255,0,0,255);pixel(&c,30,30,250,246,244,255);pixel(&c,524,50,250,246,244,255);save(prefix,"g5",&c);release(&c);
 /* G6 — translateZ(0): identidad, sin desplazamiento. */
 succeeds(s,g6_page,&o,"G6 translateZ 0");c=capture(s);pixel(&c,24,24,255,0,0,255);pixel(&c,503,107,255,0,0,255);pixel(&c,504,107,250,246,244,255);pixel(&c,100,100,255,0,0,255);save(prefix,"g6",&c);release(&c);
 /* G7 — compatibilidad v1 y perfil 2 (la traslación no necesita imágenes). */
 {aether_html_ltr_options p2=o;p2.profile=AETHER_HTML_LTR_PROFILE_STATIC_CONTROLS_2;succeeds(s,g1_page,&v1,"G7a g1 v1");c=capture(s);pixel(&c,80,70,255,0,0,255);release(&c);succeeds(s,g1_page,&p2,"G7b g1 profile 2");c=capture(s);pixel(&c,80,70,255,0,0,255);save(prefix,"g7",&c);release(&c);}
 /* G8 — coherencia admisión/compilador. */
 {char* style=div_with_transform("none");char* html=div_page(style);g8_admitted(s,&o,html,"G8 none",24,24,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("translate(50px,30px)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 translate 50,30",80,70,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("translate(50px)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 translate 1 arg",80,70,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("translateX(50px)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 translateX",80,70,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("translateY(30px)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 translateY",30,70,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("translateZ(0)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 translateZ 0",24,24,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("translateZ(0px)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 translateZ 0px",24,24,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("translate(0,0)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 translate 0,0",24,24,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("translate(0px,0px)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 translate 0px,0px",24,24,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("translate(50px,30px) translateX(10px)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 composed",84,54,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("translate(-20px,-10px)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 negative",10,50,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("translate(65032px,0px)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 edge 65032",399,50,250,246,244);free(style);free(html);}
 {succeeds(s,g8_decimal_page,&o,"G8 decimal 50.5px");c=capture(s);pixel(&c,300,100,255,0,0,255);pixel(&c,30,30,250,246,244,255);release(&c);}
 {char* style=div_with_transform("translate(50px, 30px)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 spaces around comma",80,70,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("translate( 50px , 30px )");char* html=div_page(style);g8_admitted(s,&o,html,"G8 spaces inside parens",80,70,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("TRANSLATE(50px,30px)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 uppercase",80,70,255,0,0);free(style);free(html);}
 {char* style=div_with_transform("translate(+50px,+30px)");char* html=div_page(style);g8_admitted(s,&o,html,"G8 explicit plus",80,70,255,0,0);free(style);free(html);}
 {const char* bad_transforms[]={"scale(2)","scale(1.5,1.5)","rotate(45deg)","skewX(10deg)","skewY(10deg)","matrix(1,0,0,1,50,30)","translate(50%,30%)","translate(1em,0px)","translate(50px,30px) scale(2)","translate()","translate(50px,30px,10px)","translate(50px 30px)","translate(50,30)","translate(65537px,0px)","translate(65033px,0px)","translateZ(50px)","translateZ(1em)","translate(50px,30px) foo(1)","translate(50px,30px","translate (50px,30px)"};
  for(size_t k=0;k<sizeof(bad_transforms)/sizeof(bad_transforms[0]);++k){char* style=div_with_transform(bad_transforms[k]);char* html=div_page(style);char label[64];snprintf(label,sizeof(label),"G8 bad transform %zu",k);g8_rejected(s,&o,html,label);free(style);free(html);}}
 /* G8 bad transform 14 (ciclo 19, D3): translate(40000px,0px)
  * translate(40000px,0px) sale del bucle: el rango de raíz ≈79900 >
  * 65536 dispara el chequeo de rango de build_scroll antes que la
  * validación de transform acumulado -> -14 (AETHER_ERROR_INTERNAL). */
 {char* style=div_with_transform("translate(40000px,0px) translate(40000px,0px)");char* html=div_page(style);fails(s,html,&o,AETHER_ERROR_INTERNAL,"G8 bad transform 14");free(style);free(html);}
 {char* style=div_with_extra("transform-origin:0% 0%");char* html=div_page(style);g8_rejected(s,&o,html,"G8 transform-origin");free(style);free(html);}
 g8_rejected(s,&o,g8_html_page,"G8 transform on html");
 {char* style=div_with_extra("transform:");char* html=div_page(style);fails(s,html,&o,AETHER_ERROR_INVALID_ARGUMENT,"G8 empty value");free(style);free(html);}
 {succeeds(s,g8_zero_page,&o,"G8 zero area");c=capture(s);pixel(&c,24,24,255,255,255,255);save(prefix,"g8-zero",&c);release(&c);}
 /* G-B0 — ciclo 10: la ruta B0 YA admite translate.
  * El ciclo 05 fijó aquí el rechazo (CSS_LOSS); el Cambio 1–2 de este ciclo
  * lo abre, así que la fila pasa a exigir éxito con los píxeles canónicos
  * de B-T1 del test b0-translate (misma página: .box 100x40 en (0,0),
  * background-color:#0000ff, translate(50px,30px), 200x100). */
 {
  aether_b0_source_options_v2 bo;memset(&bo,0,sizeof(bo));bo.struct_size=sizeof(bo);bo.version=2;bo.regular_font=regular;bo.regular_font_size=regular_size;bo.bold_font=bold;bo.bold_font_size=bold_size;
  aether_b0_source_diagnostic_v1 d;memset(&d,0,sizeof(d));d.struct_size=sizeof(d);d.version=1;
  aether_b0_source_t bs=NULL;
  int rc=aether_b0_source_create_v2(200,100,g_b0_page,strlen(g_b0_page),&bo,&bs,&d);
  fprintf(stderr,"G-B0 diag: rc=%d status=%d stage=%u reason=%u\n",rc,d.status,d.stage,d.reason);
  CHECK(rc==AETHER_OK&&bs!=NULL);
  CHECK(d.status==AETHER_OK&&d.stage==0&&d.reason==0);
  OK(aether_b0_source_render(bs,&d));
  aether_b0_source_frame_info_v1 fi;memset(&fi,0,sizeof(fi));fi.struct_size=sizeof(fi);fi.version=1;
  OK(aether_b0_source_copy_frame(bs,&fi,NULL,0));
  CHECK(fi.width==200&&fi.height==100&&fi.stride==800&&fi.byte_count==80000&&fi.sequence==1&&fi.format==AETHER_PIXEL_FORMAT_BGRA8_PREMULTIPLIED);
  {Saved b0;memset(&b0,0,sizeof(b0));b0.i.struct_size=sizeof(b0.i);b0.i.width=fi.width;b0.i.height=fi.height;b0.i.format=fi.format;b0.i.stride=fi.stride;b0.i.byte_count=fi.byte_count;b0.i.sequence=fi.sequence;
   b0.pixels=(uint8_t*)malloc((size_t)fi.byte_count);CHECK(b0.pixels);
   OK(aether_b0_source_copy_frame(bs,&fi,b0.pixels,(size_t)fi.byte_count));
   ++checks;pixel(&b0,60,40,255,0,0,255);pixel(&b0,10,10,0,0,0,0);pixel(&b0,149,69,255,0,0,255);
   save(prefix,"g-b0",&b0);release(&b0);}
  OK(aether_b0_source_destroy(bs));
 }
 /* G9 — ciclo 11: texto + translate fraccionario en superficie.
  * Páginas sin <head> (patrón de la sonda del planificador, probe_plan_text.c):
  * la ruta de superficie usa por defecto la misma fuente AetherB0 16px /
  * line-height 24 que el <head> de B0. Regiones: D desplazada (40,28)-(90,60),
  * O origen (0,0)-(40,28), T total (0,0)-(640,320). Conteos y anclas MEDIDOS
  * (§0.4 del plan). +26 checks -> 78. */
 {
  /* S-T1: translate(50.5px,30px) -> 138 px MEDIDO. */
  const char* t1="<html><body><p style=\"transform:translate(50.5px,30px);\">ab</p></body></html>";
  succeeds(s,t1,&o,"S-T1 text 50.5,30");c=capture(s);expect_count(&c,40,28,90,60,138,"S-T1 D");expect_count(&c,0,0,40,28,0,"S-T1 O");pixel(&c,57,42,32,32,32,253);save(prefix,"t1",&c);release(&c);
  /* S-T2: translate(50.25px,30px) -> 132 px MEDIDO. */
  const char* t2="<html><body><p style=\"transform:translate(50.25px,30px);\">ab</p></body></html>";
  succeeds(s,t2,&o,"S-T2 text 50.25,30");c=capture(s);expect_count(&c,40,28,90,60,132,"S-T2 D");expect_count(&c,0,0,40,28,0,"S-T2 O");pixel(&c,57,42,32,32,32,254);save(prefix,"t2",&c);release(&c);
  /* S-T3: translate(0.5px,0px) solo-X -> 138 px de texto + 2560 px de
   * thumb horizontal de raíz (ciclo 19, D2: rango de raíz 0.5px) = 2698. */
  const char* t3="<html><body><p style=\"transform:translate(0.5px,0px);\">ab</p></body></html>";
  succeeds(s,t3,&o,"S-T3 text 0.5,0");c=capture(s);expect_count(&c,0,0,640,320,2698,"S-T3 T");pixel(&c,7,12,32,32,32,253);pixel(&c,320,315,70,70,70,140);save(prefix,"t3",&c);release(&c);
  /* S-T4: translate(50px,30.5px) solo-Y -> 136 px MEDIDO. */
  const char* t4="<html><body><p style=\"transform:translate(50px,30.5px);\">ab</p></body></html>";
  succeeds(s,t4,&o,"S-T4 text 50,30.5");c=capture(s);expect_count(&c,40,28,90,60,136,"S-T4 D");expect_count(&c,0,0,40,28,0,"S-T4 O");pixel(&c,57,42,32,32,32,255);save(prefix,"t4",&c);release(&c);
  /* S-T5: anidadas div (10.5,10) + p (20.25,10) = total (30.75,20) ->
   * 131 px MEDIDO. Texto en x 30.75..50.75, y 25..37. */
  const char* t5="<html><body><div style=\"transform:translate(10.5px,10px);\"><p style=\"transform:translate(20.25px,10px);\">ab</p></div></body></html>";
  succeeds(s,t5,&o,"S-T5 nested text");c=capture(s);expect_count(&c,30,20,55,40,131,"S-T5");expect_count(&c,0,0,25,24,0,"S-T5 origin");pixel(&c,37,32,32,32,32,252);save(prefix,"t5",&c);release(&c);
  /* S-T6: translate(-0.5px,0px) negativo -> 138 px MEDIDO (derivado de
   * las máscaras medidas de P1, §0.4 del plan; la `b` cae en x=10..18). */
  const char* t6="<html><body><p style=\"transform:translate(-0.5px,0px);\">ab</p></body></html>";
  succeeds(s,t6,&o,"S-T6 text -0.5,0");c=capture(s);expect_count(&c,0,0,640,320,138,"S-T6 T");pixel(&c,6,12,32,32,32,253);save(prefix,"t6",&c);release(&c);
  /* S-T7 (ciclo 17, Rev 2): input value=ab + translate(50.5px,30px) -> el clip
   * del control ya no rechaza (K2, decision (a)): renderiza el texto "ab"
   * (138 px MEDIDO, mismo ancla que S-T1; la caja del control no aporta
   * pixeles no-transparentes en esta pagina). */
  {aether_html_ltr_options p2=o;p2.profile=AETHER_HTML_LTR_PROFILE_STATIC_CONTROLS_2;
   const char* t7="<html><body><input type=\"text\" value=\"ab\" style=\"width:100px;transform:translate(50.5px,30px);\"></body></html>";
   succeeds(s,t7,&p2,"S-T7 input");c=capture(s);expect_count(&c,40,28,90,60,138,"S-T7 D");expect_count(&c,0,0,40,28,0,"S-T7 O");pixel(&c,57,42,32,32,32,253);save(prefix,"t7",&c);release(&c);}
  /* S-T8 (ciclo 17, Rev 2): gradiente g1 + translate(50.5px,30px) -> el clip
   * del fondo ya no rechaza (K2, decision (a)): renderiza el gradiente
   * (4040 px MEDIDO = 101x40: 99 columnas opacas + 2 al 50%).
   * Anclas MEDIDAS (BGRA): borde izq/rojo, centro, borde der/azul, y las
   * dos columnas al 50% de cobertura. */
  {const char* t8="<html><body><div style=\"background-image:linear-gradient(in srgb 90deg, red, blue);background-repeat:no-repeat;width:100px;padding-top:20px;padding-bottom:20px;transform:translate(50.5px,30px);\"></div></body></html>";
   succeeds(s,t8,&o,"S-T8 gradient");c=capture(s);expect_count(&c,0,0,640,320,4040,"S-T8 T");pixel(&c,51,50,3,0,252,255);pixel(&c,100,50,128,0,127,255);pixel(&c,149,50,252,0,3,255);pixel(&c,50,50,0,0,127,128);pixel(&c,150,50,127,0,0,128);save(prefix,"t8",&c);release(&c);}
  /* S-T9 (guardia): translate(50.1px,30px) no múltiplo de 1/64 ->
   * grid() rechaza. */
  {const char* t9="<html><body><p style=\"transform:translate(50.1px,30px);\">ab</p></body></html>";
   fails(s,t9,&o,AETHER_ERROR_UNSUPPORTED,"S-T9 non-1/64");}
  /* S-T10: dos <p> con 50.5 y 50.25 -> 270 = 138+132 MEDIDO, sin solape
   * (p1 y 35..47, p2 y 59..71) + 2374 px de thumb horizontal de raíz
   * (ciclo 19, D2: translate +50.5px, rango 50.5, thumb 593.2) = 2644. */
  const char* t10="<html><body><p style=\"transform:translate(50.5px,30px);\">ab</p><p style=\"transform:translate(50.25px,30px);\">ab</p></body></html>";
  succeeds(s,t10,&o,"S-T10 two paragraphs");c=capture(s);expect_count(&c,0,0,640,320,2644,"S-T10 T");expect_count(&c,0,0,40,52,0,"S-T10 origin");pixel(&c,300,315,70,70,70,140);save(prefix,"t10",&c);release(&c);
  /* S-T11: opacity .5 + translate(50.5px,30px) -> 138 px MEDIDO;
   * ancla (57,42) = (16,16,16,127) MEDIDO (alfa 253 x 0.5 = 126.5 -> 127). */
  const char* t11="<html><body><p style=\"opacity:.5;transform:translate(50.5px,30px);\">ab</p></body></html>";
  succeeds(s,t11,&o,"S-T11 opacity text");c=capture(s);expect_count(&c,40,28,90,60,138,"S-T11 D");expect_count(&c,0,0,40,28,0,"S-T11 O");pixel(&c,57,42,16,16,16,127);save(prefix,"t11",&c);release(&c);
  /* S-T12: box-shadow + translate(50.5px,30px) -> ancla MEDIDO, sin
   * conteos (la sombra añade píxeles y su halo llega al origen). */
  const char* t12="<html><body><p style=\"box-shadow:4px 4px 8px #000000;transform:translate(50.5px,30px);\">ab</p></body></html>";
  succeeds(s,t12,&o,"S-T12 shadow text");c=capture(s);pixel(&c,57,42,32,32,32,253);save(prefix,"t12",&c);release(&c);
 }
 succeeds(s,g1_page,&o,"final recovery");
 free(regular);free(bold);c=capture(s);save(prefix,"final",&c);release(&c);OK(aether_surface_destroy(s));printf("PASS surface translate checks=%u\n",checks);return 0;
}
