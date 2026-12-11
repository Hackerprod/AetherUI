/* Ciclo 15: contenedores de scroll vertical, offset 0, + `height` px en
   cajas de bloque no-raiz, por la API publica de superficie. Espejo de
   test_native_surface_scroll.c (helpers CHECK/expected/pixel/save/
   capture/fails/succeeds; superficie 200x100). BGRA en los .bgra y en
   las aserciones. Contenedor de referencia: 100x40, 3 parrafos
   <p>ab</p> con fondo rojo (line-height 24 -> contenido 72px). Con
   `height:40px` el desborde vertical es 32px; el thumb vertical ocupa
   x=94..98, y=0..24 (track 40, thumb min(40,max(24,40*40/72))=24).
   Sin `height` no hay desborde. Conteos y anclas MEDIDOS con el metodo
   del gemelo (§0.4 del plan). S-V9/B-V9: el ancla de doble blend es
   MEDIDO (102,102,153,255) en §4.0e (desviacion D1; el derivado era
   (102,102,154,255)).
   S-V10 y S-V14 usan perfil 2 (controles). Total 35 checks (15 exito
   + 6 guardias + 14 conteos). */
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
static const char* kParas =
    "<p style=\"background-color:#ff0000;\">ab</p>"
    "<p style=\"background-color:#ff0000;\">ab</p>"
    "<p style=\"background-color:#ff0000;\">ab</p>";

int main(int argc,char** argv){
 size_t regular_size,bold_size;uint8_t* regular;uint8_t* bold;aether_surface_t s=NULL;aether_html_ltr_options o;const char* prefix;Saved c;
 CHECK(argc==4);prefix=argv[3];regular=read_file(argv[1],&regular_size);bold=read_file(argv[2],&bold_size);
 memset(&o,0,sizeof(o));o.struct_size=sizeof(o);o.profile=AETHER_HTML_LTR_PROFILE_1;o.regular_font=regular;o.regular_font_size=regular_size;o.bold_font=bold;o.bold_font_size=bold_size;
 CHECK(aether_abi_version()==AETHER_ABI_VERSION_CURRENT&&AETHER_ABI_VERSION_GET_MINOR(aether_abi_version())==39);CHECK(aether_html_ltr_options_size()==sizeof(o));CHECK(sizeof(o)==72);CHECK(offsetof(aether_html_ltr_options,images)==56);
 OK(aether_surface_create(200,100,&s));
 /* S-V1: height:40px + overflow-y:scroll, 3 parrafos rojos -> total
  * 4000 MEDIDO (W2v + contenido recortado: thumb [W2v] en x=94..98,
  * y=0..24; NO hay track [W5v negativo]: el chrome pinta SOLO el
  * thumb, px(95,30) es rojo). */
 {char p[4096];CHECK(snprintf(p,sizeof(p),"<html><body><div style=\"width:100px;height:40px;overflow-y:scroll;\">%s</div></body></html>",kParas)>0);
  succeeds(s,p,&o,"S-V1 scroll vertical");c=capture(s);expect_count(&c,0,0,200,100,4000,"S-V1 T");pixel(&c,96,12,70,70,185,255);pixel(&c,95,30,0,0,255,255);pixel(&c,50,30,0,0,255,255);save(prefix,"sv1",&c);release(&c);}
 /* S-V2: height:40px + overflow-y:auto -> igual que S-V1 (auto publica
  * chrome con desborde). */
 {char p[4096];CHECK(snprintf(p,sizeof(p),"<html><body><div style=\"width:100px;height:40px;overflow-y:auto;\">%s</div></body></html>",kParas)>0);
  succeeds(s,p,&o,"S-V2 auto");c=capture(s);expect_count(&c,0,0,200,100,4000,"S-V2 T");pixel(&c,96,12,70,70,185,255);pixel(&c,95,30,0,0,255,255);pixel(&c,50,30,0,0,255,255);save(prefix,"sv2",&c);release(&c);}
 /* S-V3: height:40px + overflow-y:hidden -> total 4000, sin chrome
  * (rojo en x=96). */
 {char p[4096];CHECK(snprintf(p,sizeof(p),"<html><body><div style=\"width:100px;height:40px;overflow-y:hidden;\">%s</div></body></html>",kParas)>0);
  succeeds(s,p,&o,"S-V3 hidden");c=capture(s);expect_count(&c,0,0,200,100,4000,"S-V3 T");pixel(&c,96,12,0,0,255,255);pixel(&c,50,30,0,0,255,255);save(prefix,"sv3",&c);release(&c);}
 /* S-V4: height:40px + overflow-y:clip -> igual que S-V3 (clip puro,
  * sin chrome). */
 {char p[4096];CHECK(snprintf(p,sizeof(p),"<html><body><div style=\"width:100px;height:40px;overflow-y:clip;\">%s</div></body></html>",kParas)>0);
  succeeds(s,p,&o,"S-V4 clip");c=capture(s);expect_count(&c,0,0,200,100,4000,"S-V4 T");pixel(&c,96,12,0,0,255,255);pixel(&c,50,30,0,0,255,255);save(prefix,"sv4",&c);release(&c);}
 /* S-V5: height:40px sola (puerta 8 aislada) -> total 7200 (pinta mas
  * alla); rojo en y=50. */
 {char p[4096];CHECK(snprintf(p,sizeof(p),"<html><body><div style=\"width:100px;height:40px;\">%s</div></body></html>",kParas)>0);
  succeeds(s,p,&o,"S-V5 height sola");c=capture(s);expect_count(&c,0,0,200,100,7200,"S-V5 T");pixel(&c,50,50,0,0,255,255);pixel(&c,95,50,0,0,255,255);save(prefix,"sv5",&c);release(&c);}
 /* S-V6: height:40px + overflow:visible -> igual que S-V5. */
 {char p[4096];CHECK(snprintf(p,sizeof(p),"<html><body><div style=\"width:100px;height:40px;overflow:visible;\">%s</div></body></html>",kParas)>0);
  succeeds(s,p,&o,"S-V6 visible");c=capture(s);expect_count(&c,0,0,200,100,7200,"S-V6 T");pixel(&c,50,50,0,0,255,255);pixel(&c,95,50,0,0,255,255);save(prefix,"sv6",&c);release(&c);}
 /* S-V7: height:40px + overflow-y:scroll, fondo rojo en el contenedor,
  * 1 parrafo (cabe) -> total 4000; thumb de track entero sobre rojo
  * (W2v en y=12 y en y=30). El parrafo no lleva fondo: el rojo que se
  * ve es el del contenedor. */
 {const char* p="<html><body><div style=\"width:100px;height:40px;overflow-y:scroll;background-color:#ff0000;\"><p>ab</p></div></body></html>";
  succeeds(s,p,&o,"S-V7 scroll sin desborde");c=capture(s);expect_count(&c,0,0,200,100,4000,"S-V7 T");pixel(&c,96,12,70,70,185,255);pixel(&c,96,30,70,70,185,255);pixel(&c,50,30,0,0,255,255);save(prefix,"sv7",&c);release(&c);}
 /* S-V8: overflow-y:scroll SIN height, 3 parrafos -> total 7200; el
  * thumb llena el track entero (72px): px(96,60) es thumb. */
 {char p[4096];CHECK(snprintf(p,sizeof(p),"<html><body><div style=\"width:100px;overflow-y:scroll;\">%s</div></body></html>",kParas)>0);
  succeeds(s,p,&o,"S-V8 scroll sin height");c=capture(s);expect_count(&c,0,0,200,100,7200,"S-V8 T");pixel(&c,96,12,70,70,185,255);pixel(&c,96,60,70,70,185,255);save(prefix,"sv8",&c);release(&c);}
 /* S-V9: anidado: exterior 100x40 overflow-y:scroll, interior 100x40
  * overflow-y:scroll, 3 parrafos rojos dentro. Total 4000. El thumb
  * exterior es todo el track (contenido 40 = altura 40); el interior
  * es {94,0,4,24}. El ancla de doble blend es MEDIDO (102,102,153,255)
  * en §4.0e (desviacion D1; el derivado era (102,102,154,255)). */
 {char p[4096];CHECK(snprintf(p,sizeof(p),"<html><body><div style=\"width:100px;height:40px;overflow-y:scroll;\"><div style=\"width:100px;height:40px;overflow-y:scroll;\">%s</div></div></body></html>",kParas)>0);
  succeeds(s,p,&o,"S-V9 nested vertical");c=capture(s);expect_count(&c,0,0,200,100,4000,"S-V9 T");pixel(&c,96,12,102,102,153,255);pixel(&c,96,30,70,70,185,255);pixel(&c,50,30,0,0,255,255);pixel(&c,50,10,0,0,255,255);save(prefix,"sv9",&c);release(&c);}
 /* S-V10: contenedor 100x40 overflow-y:scroll; hijo rojo 100x40
  * (padding-top:0, padding-bottom:16) con <button type="button">ok
  * </button> dentro; perfil 2. El boton mide 24 px, asi que 0+24+16
  * = 40: el div rojo es 100x40 y el thumb es de track entero (sin
  * desborde vertical). El ancla px(11,5)=(15,15,153,255) es el glifo
  * 'k' sobre rojo, medido en §4.0b del ciclo 14 en ambas rutas
  * (byte-identico). */
 {aether_html_ltr_options p2=o;p2.profile=AETHER_HTML_LTR_PROFILE_STATIC_CONTROLS_2;
  const char* p="<html><body><div style=\"width:100px;height:40px;overflow-y:scroll;\"><div style=\"background-color:#ff0000;width:100px;padding-top:0px;padding-bottom:16px;\"><button type=\"button\">ok</button></div></div></body></html>";
  succeeds(s,p,&p2,"S-V10 button in vertical scroll");c=capture(s);expect_count(&c,0,0,200,100,4000,"S-V10 T");pixel(&c,11,5,15,15,153,255);pixel(&c,96,12,70,70,185,255);pixel(&c,96,30,70,70,185,255);save(prefix,"sv10",&c);release(&c);}
 /* S-V11: contenedor 100x40 overflow-y:scroll con fondo rojo; texto
  * W4v en (0,0) + div rojo 100x40 debajo (altura total 24+40=64,
  * desborde vertical 24). Thumb {94,0,4,25}. El total 4000 es el
  * fondo rojo del contenedor; un clip roto anadiria pixeles (el
  * gemelo W4v pinta 554 mas alla de x=100, maxx=194). px(180,13)
  * pinnea el clip donde el gemelo SI pinta un glifo ((21,21,21,167)).
  * Los dos anclas de glifo son los discriminadores de fase; el total
  * y px(180,13) son los de clip. */
 {const char* p="<html><body><div style=\"width:100px;height:40px;overflow-y:scroll;background-color:#ff0000;\"><p style=\"transform:translate(0px,0.5px);\">ab ab ab ab ab ab ab ab</p><div style=\"background-color:#ff0000;width:100px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  succeeds(s,p,&o,"S-V11 scroll+text vertical");c=capture(s);expect_count(&c,0,0,200,100,4000,"S-V11 T");pixel(&c,6,13,21,21,105,255);pixel(&c,8,13,11,11,176,255);pixel(&c,96,12,70,70,185,255);pixel(&c,96,30,0,0,255,255);pixel(&c,180,13,0,0,0,0);pixel(&c,50,30,0,0,255,255);save(prefix,"sv11",&c);release(&c);}
 /* S-V12 (P0-01a, Cambio 10): height:40px en body -> rc=0, rojo 4000
  * (la puerta 9 se levanto, D-BODY-HEIGHT); marco byte-identico al
  * gemelo sin height (R-D4). */
 {const char* p="<html><body style=\"height:40px;\"><div style=\"background-color:#ff0000;width:100px;padding-top:20px;padding-bottom:20px;\"></div></body></html>";
  succeeds(s,p,&o,"S-V12 body height");c=capture(s);expect_count(&c,0,0,200,100,4000,"S-V12 T");pixel(&c,50,20,0,0,255,255);pixel(&c,50,39,0,0,255,255);save(prefix,"sv12",&c);release(&c);}
 /* S-V13 (P0-01a, Cambio 10): height:40px en html -> rc=0, rojo 4000
  * (igual que S-V12); marco byte-identico al gemelo sin height (R-D4). */
 {const char* p="<html style=\"height:40px;\"><body><div style=\"background-color:#ff0000;width:100px;padding-top:20px;padding-bottom:20px;\"></div></body></html>";
  succeeds(s,p,&o,"S-V13 html height");c=capture(s);expect_count(&c,0,0,200,100,4000,"S-V13 T");pixel(&c,50,20,0,0,255,255);pixel(&c,50,39,0,0,255,255);save(prefix,"sv13",&c);release(&c);}
 /* S-V14 (guardia): contenedor 100x40 height:40px + overflow-y:scroll
  * con <input type="text" value="ab" style="height:40px"> dentro;
  * perfil 2 -> -10 (guardia puerta 8, controles) + frame preservado. */
 {aether_html_ltr_options p2=o;p2.profile=AETHER_HTML_LTR_PROFILE_STATIC_CONTROLS_2;
  const char* p="<html><body><div style=\"width:100px;height:40px;overflow-y:scroll;\"><input type=\"text\" value=\"ab\" style=\"height:40px\"></div></body></html>";
  fails(s,p,&p2,AETHER_ERROR_UNSUPPORTED,"S-V14 input height");}
 /* S-V15 (guardia): height:0px + overflow-y:scroll -> -11
  * LIMIT_EXCEEDED (guardia Q6) + frame preservado. */
 {char p[4096];CHECK(snprintf(p,sizeof(p),"<html><body><div style=\"width:100px;height:0px;overflow-y:scroll;\">%s</div></body></html>",kParas)>0);
  fails(s,p,&o,AETHER_ERROR_LIMIT_EXCEEDED,"S-V15 height 0px");}
 /* S-V16 (guardia): height:2049px + overflow-y:scroll -> -11
  * LIMIT_EXCEEDED (guardia Q6) + frame preservado. */
 {char p[4096];CHECK(snprintf(p,sizeof(p),"<html><body><div style=\"width:100px;height:2049px;overflow-y:scroll;\">%s</div></body></html>",kParas)>0);
  fails(s,p,&o,AETHER_ERROR_LIMIT_EXCEEDED,"S-V16 height 2049px");}
 /* S-V17 (guardia): height:8193px + overflow-y:scroll -> -11
  * LIMIT_EXCEEDED (guardia Q6) + frame preservado. */
 {char p[4096];CHECK(snprintf(p,sizeof(p),"<html><body><div style=\"width:100px;height:8193px;overflow-y:scroll;\">%s</div></body></html>",kParas)>0);
  fails(s,p,&o,AETHER_ERROR_LIMIT_EXCEEDED,"S-V17 height 8193px");}
 /* S-V18: overflow:scroll (shorthand, ambos ejes): contenedor 60x40,
  * hijo rojo 200x40 + 2 parrafos. Total 2400; track vertical
  * {54,0,4,34} y horizontal {0,34,54,4}; esquina {54,34,4,4}. */
 {const char* p="<html><body><div style=\"width:60px;height:40px;overflow:scroll;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div><p style=\"background-color:#ff0000;\">ab</p><p style=\"background-color:#ff0000;\">ab</p></div></body></html>";
  succeeds(s,p,&o,"S-V18 scroll both axes");c=capture(s);expect_count(&c,0,0,200,100,2400,"S-V18 T");pixel(&c,56,12,70,70,185,255);pixel(&c,12,36,70,70,185,255);pixel(&c,56,36,36,36,220,255);pixel(&c,50,36,0,0,255,255);pixel(&c,50,10,0,0,255,255);save(prefix,"sv18",&c);release(&c);}
 /* S-V19: overflow:scroll clip (computa (scroll,hidden)): mismo
  * contenedor que S-V18. Solo thumb horizontal, sin vertical ni
  * esquina. Track horizontal {0,34,60,4} (sin reserva vertical). */
 {const char* p="<html><body><div style=\"width:60px;height:40px;overflow:scroll clip;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div><p style=\"background-color:#ff0000;\">ab</p><p style=\"background-color:#ff0000;\">ab</p></div></body></html>";
  succeeds(s,p,&o,"S-V19 scroll clip");c=capture(s);expect_count(&c,0,0,200,100,2400,"S-V19 T");pixel(&c,12,36,70,70,185,255);pixel(&c,56,12,0,0,255,255);pixel(&c,56,36,0,0,255,255);pixel(&c,50,10,0,0,255,255);save(prefix,"sv19",&c);release(&c);}
 /* S-V20: overflow-y:auto SIN height, 3 parrafos (control ciclo 14)
  * -> total 7200; auto sin desborde NO publica chrome (rojo en
  * x=96). */
 {char p[4096];CHECK(snprintf(p,sizeof(p),"<html><body><div style=\"width:100px;overflow-y:auto;\">%s</div></body></html>",kParas)>0);
  succeeds(s,p,&o,"S-V20 auto sin height");c=capture(s);expect_count(&c,0,0,200,100,7200,"S-V20 T");pixel(&c,96,12,0,0,255,255);pixel(&c,50,50,0,0,255,255);save(prefix,"sv20",&c);release(&c);}
 succeeds(s,"<html><body><div style=\"width:100px;height:40px;overflow-y:scroll;\"><p style=\"background-color:#ff0000;\">ab</p><p style=\"background-color:#ff0000;\">ab</p><p style=\"background-color:#ff0000;\">ab</p></div></body></html>",&o,"final recovery");
 free(regular);free(bold);c=capture(s);save(prefix,"final",&c);release(&c);OK(aether_surface_destroy(s));printf("PASS surface scroll vertical checks=%u\n",checks);return 0;
}
