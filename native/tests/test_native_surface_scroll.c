/* Ciclo 14: contenedores de scroll horizontal, offset 0, por la API publica
   de superficie. Espejo de test_native_surface_text_shadow.c (helpers
   CHECK/expected/pixel/save/capture/fails/succeeds; superficie 200x100).
   BGRA en los .bgra y en las aserciones. Contenedor de referencia: 60x40
   (o 100x40 donde se indica), hijo rojo 200x40 (padding 20+20); el
   contenedor es transparente salvo que se indique lo contrario, asi que
   el total es el del hijo recortado mas el chrome. Conteos y anclas
   MEDIDOS con el metodo del gemelo (§0.4 del plan). S-11: los dos anclas
   de doble blend son derivados (§0.2.5) y se miden en §4.0e (regla ±1
   o STOP). S-10 usa perfil 2 (controles). Total 36 checks (17 exito +
   2 guardias + 17 conteos) tras el Cambio 10 del ciclo 15 (S-2/S-5/
   S-6/S-7/S-15 pasan de guardias a exitos; quedan 2 guardias: S-12,
   S-13). Rev 3: S-2 pasa de exito a guardia y pierde
   su conteo; los anclas de track (36,36,220,255) y (87,87,170,255) son
   falsos — el chrome pinta SOLO el thumb (.55); px(50,36) es rojo y
   px(30,36) de S-11 es (70,70,185,255) [thumb exterior sobre rojo].
   S-11 px(12,36) es el valor MEDIDO (102,102,153,255), no el derivado
   (102,102,154,255): dif. 1 en R, dentro de ±1 (regla R1, desviacion
   D1 de redondeo). */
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

int main(int argc,char** argv){
 size_t regular_size,bold_size;uint8_t* regular;uint8_t* bold;aether_surface_t s=NULL;aether_html_ltr_options o;const char* prefix;Saved c;
 CHECK(argc==4);prefix=argv[3];regular=read_file(argv[1],&regular_size);bold=read_file(argv[2],&bold_size);
 memset(&o,0,sizeof(o));o.struct_size=sizeof(o);o.profile=AETHER_HTML_LTR_PROFILE_1;o.regular_font=regular;o.regular_font_size=regular_size;o.bold_font=bold;o.bold_font_size=bold_size;
 CHECK(aether_abi_version()==AETHER_ABI_VERSION_CURRENT&&AETHER_ABI_VERSION_GET_MINOR(aether_abi_version())==38);CHECK(aether_html_ltr_options_size()==sizeof(o));CHECK(sizeof(o)==72);CHECK(offsetof(aether_html_ltr_options,images)==56);
 OK(aether_surface_create(200,100,&s));
 /* S-1: overflow-x:scroll, hijo rojo 200x40 -> total 2400 MEDIDO (W1
  * + chrome: thumb [W2] en x=0..23; NO hay track [W5, Rev 3]: el chrome
  * pinta SOLO el thumb, px(50,36) es rojo). */
 {const char* p="<html><body><div style=\"width:60px;overflow-x:scroll;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-1 scroll");c=capture(s);expect_count(&c,0,0,200,100,2400,"S-1 T");pixel(&c,12,36,70,70,185,255);pixel(&c,50,36,0,0,255,255);save(prefix,"s1",&c);release(&c);}
 /* S-2 (flip, ciclo 15): overflow:scroll (shorthand) -> rc=0. El
  * shorthand computa (scroll,scroll): ambos thumbs + esquina. */
 {const char* p="<html><body><div style=\"width:60px;overflow:scroll;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-2 scroll shorthand");c=capture(s);expect_count(&c,0,0,200,100,2400,"S-2 T");pixel(&c,12,36,70,70,185,255);pixel(&c,56,12,70,70,185,255);pixel(&c,56,36,36,36,220,255);pixel(&c,50,36,0,0,255,255);pixel(&c,50,10,0,0,255,255);save(prefix,"s2",&c);release(&c);}
 /* S-3: overflow-x:auto + desborde -> igual que S-1 (auto publica chrome
  * con desborde). */
 {const char* p="<html><body><div style=\"width:60px;overflow-x:auto;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-3 auto overflow");c=capture(s);expect_count(&c,0,0,200,100,2400,"S-3 T");pixel(&c,12,36,70,70,185,255);pixel(&c,50,36,0,0,255,255);save(prefix,"s3",&c);release(&c);}
 /* S-4: overflow-x:hidden -> total 2400, sin chrome (rojo en y=36). */
 {const char* p="<html><body><div style=\"width:60px;overflow-x:hidden;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-4 hidden");c=capture(s);expect_count(&c,0,0,200,100,2400,"S-4 T");pixel(&c,12,36,0,0,255,255);pixel(&c,50,36,0,0,255,255);save(prefix,"s4",&c);release(&c);}
 /* S-5 (flip, ciclo 15): overflow:scroll hidden -> rc=0. Computa
  * (scroll,hidden): solo thumb horizontal, sin vertical ni esquina. */
 {const char* p="<html><body><div style=\"width:60px;overflow:scroll hidden;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-5 scroll hidden");c=capture(s);expect_count(&c,0,0,200,100,2400,"S-5 T");pixel(&c,12,36,70,70,185,255);pixel(&c,56,12,0,0,255,255);pixel(&c,56,36,0,0,255,255);save(prefix,"s5",&c);release(&c);}
 /* S-6 (flip, ciclo 15): overflow-y:scroll -> rc=0. Computa
  * (auto,scroll): ambos thumbs + esquina (igual que S-2). */
 {const char* p="<html><body><div style=\"width:60px;overflow-y:scroll;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-6 overflow-y scroll");c=capture(s);expect_count(&c,0,0,200,100,2400,"S-6 T");pixel(&c,12,36,70,70,185,255);pixel(&c,56,12,70,70,185,255);pixel(&c,56,36,36,36,220,255);pixel(&c,50,36,0,0,255,255);pixel(&c,50,10,0,0,255,255);save(prefix,"s6",&c);release(&c);}
 /* S-7 (flip, ciclo 15): overflow-y:hidden -> rc=0. Computa
  * (auto,hidden): solo thumb horizontal (igual que S-5). */
 {const char* p="<html><body><div style=\"width:60px;overflow-y:hidden;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-7 overflow-y hidden");c=capture(s);expect_count(&c,0,0,200,100,2400,"S-7 T");pixel(&c,12,36,70,70,185,255);pixel(&c,56,12,0,0,255,255);pixel(&c,56,36,0,0,255,255);save(prefix,"s7",&c);release(&c);}
 /* S-8: overflow:visible -> total 8000 (sin recorte); rojo en x=100. */
 {const char* p="<html><body><div style=\"width:60px;overflow:visible;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-8 visible");c=capture(s);expect_count(&c,0,0,200,100,8000,"S-8 T");pixel(&c,100,20,0,0,255,255);save(prefix,"s8",&c);release(&c);}
 /* S-9: overflow-x:scroll + overflow-y:auto (2 longhands) -> igual
  * que S-1. */
 {const char* p="<html><body><div style=\"width:60px;overflow-x:scroll;overflow-y:auto;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-9 scroll+auto");c=capture(s);expect_count(&c,0,0,200,100,2400,"S-9 T");pixel(&c,12,36,70,70,185,255);pixel(&c,50,36,0,0,255,255);save(prefix,"s9",&c);release(&c);}
 /* S-10: contenedor 100x40 overflow-x:scroll; hijo rojo 200x40 con
  * <button type="button">ok</button> dentro; perfil 2. El boton va
  * DENTRO del div rojo (padding-top:0, padding-bottom:16): si fuera
  * despues, caeria en y=40 y desbordaria verticalmente. El boton mide
  * 24 px (medido §4.0b), asi que 0+24+16 = 40: el div es 200x40 y el
  * chrome cae en y=34..37 (medido por sonda propia
  * build-probe-rev2/probe_rev2_s10.c: V2 200x40/total 4000).
  * Thumb {0,34,50,4} (contenido 200 en contenedor 100). */
 {aether_html_ltr_options p2=o;p2.profile=AETHER_HTML_LTR_PROFILE_STATIC_CONTROLS_2;
  const char* p="<html><body><div style=\"width:100px;overflow-x:scroll;\"><div style=\"background-color:#ff0000;width:200px;padding-top:0px;padding-bottom:16px;\"><button type=\"button\">ok</button></div></div></body></html>";
  succeeds(s,p,&p2,"S-10 button in scroll");c=capture(s);expect_count(&c,0,0,200,100,4000,"S-10 T");pixel(&c,11,5,15,15,153,255);pixel(&c,30,36,70,70,185,255);pixel(&c,50,36,0,0,255,255);save(prefix,"s10",&c);release(&c);}
 /* S-11: anidado: exterior 100x40 overflow-x:scroll, interior 60x40
  * overflow-x:scroll, nieto rojo 200x40. Total 2560 = 2400 rojo + 160
  * thumb exterior sobre transparente en x=60..99, y=34..37. Los dos
  * anclas de doble blend son derivados (§0.2.5) y se miden en §4.0e
  * (regla ±1 o STOP). px(12,36) pinnea el valor MEDIDO
  * (102,102,153,255), no el derivado (102,102,154,255) — dif. 1 en R,
  * desviacion D1 de redondeo. px(30,36) es thumb exterior sobre rojo
  * (70,70,185,255) [Rev 3: no hay track]. */
 {const char* p="<html><body><div style=\"width:100px;overflow-x:scroll;\"><div style=\"width:60px;overflow-x:scroll;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></div></body></html>";
  succeeds(s,p,&o,"S-11 nested scroll");c=capture(s);expect_count(&c,0,0,200,100,2560,"S-11 T");pixel(&c,6,13,0,0,255,255);pixel(&c,12,36,102,102,153,255);pixel(&c,30,36,70,70,185,255);pixel(&c,70,36,70,70,70,140);pixel(&c,95,10,0,0,0,0);save(prefix,"s11",&c);release(&c);}
 /* S-12 (guardia): overflow-x:scroll en body -> -10 (guardia Q3) +
  * frame preservado (fails/unchanged). */
 {const char* p="<html><body style=\"overflow-x:scroll;\"><div style=\"background-color:#ff0000;width:60px;padding-top:20px;padding-bottom:20px;\"></div></body></html>";
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"S-12 body scroll");}
 /* S-13 (guardia): overflow en html -> -10 (guardia :373) + frame
  * preservado. */
 {const char* p="<html style=\"overflow:scroll;\"><body><div style=\"background-color:#ff0000;width:60px;padding-top:20px;padding-bottom:20px;\"></div></body></html>";
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"S-13 html overflow");}
 /* S-14: contenedor 100x40 overflow-x:scroll; texto W4 en (0,0) + div
  * rojo 200x16 debajo (altura total 24+16=40, sin desborde vertical).
  * Texto region (0,0)-(100,24) = 553 [P2]; total (0,0)-(100,100) = 2153
  * [P2]. Thumb {0,34,50,4} (contenido 200). */
 {const char* p="<html><body><div style=\"width:100px;overflow-x:scroll;\"><p style=\"transform:translate(0.5px,0px);\">ab ab ab ab ab ab ab ab</p><div style=\"background-color:#ff0000;width:200px;padding-top:8px;padding-bottom:8px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-14 scroll+text");c=capture(s);expect_count(&c,0,0,100,24,553,"S-14 text");expect_count(&c,0,0,100,100,2153,"S-14 T");pixel(&c,6,13,5,5,5,36);pixel(&c,30,36,70,70,185,255);pixel(&c,50,36,0,0,255,255);save(prefix,"s14",&c);release(&c);}
 /* S-15 (flip, ciclo 15): div con height:40px + overflow-y:auto ->
  * rc=0; total 0 (div vacio, nada que pintar; la cobertura real de
  * `height` vive en el test nuevo S-V1–S-V20). */
 {const char* p="<html><body><div style=\"height:40px;overflow-y:auto;\"></div></body></html>";
  succeeds(s,p,&o,"S-15 height div");c=capture(s);expect_count(&c,0,0,200,100,0,"S-15 T");save(prefix,"s15",&c);release(&c);}
 /* S-16: overflow-x:clip -> total 2400, sin chrome (rojo en y=36). */
 {const char* p="<html><body><div style=\"width:60px;overflow-x:clip;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-16 clip");c=capture(s);expect_count(&c,0,0,200,100,2400,"S-16 T");pixel(&c,12,36,0,0,255,255);save(prefix,"s16",&c);release(&c);}
 /* S-17: overflow:scroll visible (shorthand) -> igual que S-1
  * (y=visible admitida). */
 {const char* p="<html><body><div style=\"width:60px;overflow:scroll visible;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-17 scroll visible");c=capture(s);expect_count(&c,0,0,200,100,2400,"S-17 T");pixel(&c,12,36,70,70,185,255);pixel(&c,50,36,0,0,255,255);save(prefix,"s17",&c);release(&c);}
 /* S-18: overflow-x:auto SIN desborde (hijo rojo 40x40 en contenedor
  * 60x40) -> total 1600; rojo en y=36 (auto sin desborde NO publica
  * chrome). */
 {const char* p="<html><body><div style=\"width:60px;overflow-x:auto;\"><div style=\"background-color:#ff0000;width:40px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-18 auto no overflow");c=capture(s);expect_count(&c,0,0,200,100,1600,"S-18 T");pixel(&c,12,36,0,0,255,255);save(prefix,"s18",&c);release(&c);}
 succeeds(s,"<html><body><div style=\"width:60px;overflow-x:scroll;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>",&o,"final recovery");
 free(regular);free(bold);c=capture(s);save(prefix,"final",&c);release(&c);OK(aether_surface_destroy(s));printf("PASS surface scroll checks=%u\n",checks);return 0;
}
