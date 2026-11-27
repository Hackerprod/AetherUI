/* Ciclo 13: text-shadow (blur == 0) por la API pública de superficie.
   Espejo de test_native_surface_translate.c (helpers CHECK/expected/
   pixel/save/capture/fails/succeeds; superficie 640x320). BGRA en los
   .bgra y en las aserciones. Texto "ab" 16px #202020 en todas las filas
   salvo que se indique otro color. Páginas <html><body>... sin padding
   en body (ancladas al origen; los píxeles del §0.4 del plan aplican sin
   cambio porque el frame fuera del texto es transparente).
   Conteos y anclas MEDIDOS con el método del gemelo (§0.4 del plan).
   S-TS25 (span inline) lo decide la sonda §4.0b: guardia (superficie
   -10; el control sin sombra tambien da -10: la ruta rechaza el span
   en general). Total 40 checks (27 exito + 13 guardias). */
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
 OK(aether_surface_create(640,320,&s));
 /* S-TS1: text-shadow:2px 2px 0 #ff0000 -> 220 px MEDIDO (W1). */
 {const char* p="<html><body><p style=\"text-shadow:2px 2px 0 #ff0000;\">ab</p></body></html>";
  succeeds(s,p,&o,"S-TS1 shadow 2,2");c=capture(s);expect_count(&c,0,0,640,320,220,"S-TS1 T");pixel(&c,4,11,0,0,254,254);pixel(&c,8,15,11,11,47,126);pixel(&c,6,13,7,7,7,56);save(prefix,"ts1",&c);release(&c);}
 /* S-TS2: text-shadow:-2px -2px 0 #ff0000 -> 210 px MEDIDO (W2). */
 {const char* p="<html><body><p style=\"text-shadow:-2px -2px 0 #ff0000;\">ab</p></body></html>";
  succeeds(s,p,&o,"S-TS2 shadow -2,-2");c=capture(s);expect_count(&c,0,0,640,320,210,"S-TS2 T");pixel(&c,2,7,0,0,208,208);pixel(&c,6,13,7,7,77,126);save(prefix,"ts2",&c);release(&c);}
 /* S-TS3: text-shadow:2.5px 2px 0 #ff0000 -> 224 px MEDIDO (W3). */
 {const char* p="<html><body><p style=\"text-shadow:2.5px 2px 0 #ff0000;\">ab</p></body></html>";
  succeeds(s,p,&o,"S-TS3 shadow 2.5,2");c=capture(s);expect_count(&c,0,0,640,320,224,"S-TS3 T");pixel(&c,20,18,0,0,148,148);pixel(&c,4,11,0,0,216,216);save(prefix,"ts3",&c);release(&c);}
 /* S-TS4: dos sombras -> 265 px MEDIDO (W4). */
 {const char* p="<html><body><p style=\"text-shadow:2px 2px 0 #ff0000, -2px -2px 0 #0000ff;\">ab</p></body></html>";
  succeeds(s,p,&o,"S-TS4 two shadows");c=capture(s);expect_count(&c,0,0,640,320,265,"S-TS4 T");pixel(&c,6,13,77,7,7,126);pixel(&c,10,10,192,0,0,192);save(prefix,"ts4",&c);release(&c);}
 /* S-TS5: text-shadow:2px 2px 0 (sin color: currentColor) -> 220 px MEDIDO (W5). */
 {const char* p="<html><body><p style=\"text-shadow:2px 2px 0;\">ab</p></body></html>";
  succeeds(s,p,&o,"S-TS5 currentColor");c=capture(s);expect_count(&c,0,0,640,320,220,"S-TS5 T");pixel(&c,20,18,5,5,5,37);pixel(&c,4,11,32,32,32,254);save(prefix,"ts5",&c);release(&c);}
 /* S-TS6: opacity:.5 + sombra -> 220 px MEDIDO (W6). */
 {const char* p="<html><body><p style=\"opacity:.5;text-shadow:2px 2px 0 #ff0000;\">ab</p></body></html>";
  succeeds(s,p,&o,"S-TS6 opacity shadow");c=capture(s);expect_count(&c,0,0,640,320,220,"S-TS6 T");pixel(&c,6,13,4,4,4,28);pixel(&c,4,11,0,0,127,127);save(prefix,"ts6",&c);release(&c);}
 /* S-TS7: text-shadow:0 0 0 #ff0000 -> 135 px MEDIDO (W7; mismo conteo que
  * el control, anclas distintas en los bordes parciales). */
 {const char* p="<html><body><p style=\"text-shadow:0 0 0 #ff0000;\">ab</p></body></html>";
  succeeds(s,p,&o,"S-TS7 shadow 0,0");c=capture(s);expect_count(&c,0,0,640,320,135,"S-TS7 T");pixel(&c,6,13,7,7,51,100);pixel(&c,18,16,5,5,37,69);save(prefix,"ts7",&c);release(&c);}
 /* S-TS8: div translate(50.5px,30px) + p con sombra -> D 223, O 0 (W8).
  * Regiones D (40,28)-(90,60) y O (0,0)-(40,28), patron G9/S-T1. */
 {const char* p="<html><body><div style=\"transform:translate(50.5px,30px);\"><p style=\"text-shadow:2px 2px 0 #ff0000;\">ab</p></div></body></html>";
  succeeds(s,p,&o,"S-TS8 shadow + translate");c=capture(s);expect_count(&c,40,28,90,60,223,"S-TS8 D");expect_count(&c,0,0,40,28,0,"S-TS8 O");pixel(&c,57,42,32,32,32,253);pixel(&c,59,44,0,0,253,253);save(prefix,"ts8",&c);release(&c);}
 /* S-TS9: tres sombras -> 306 px MEDIDO (W9). */
 {const char* p="<html><body><p style=\"text-shadow:2px 2px 0 #ff0000, -2px -2px 0 #0000ff, 0px 4px 0 #00ff00;\">ab</p></body></html>";
  succeeds(s,p,&o,"S-TS9 three shadows");c=capture(s);expect_count(&c,0,0,640,320,306,"S-TS9 T");pixel(&c,2,19,0,133,0,133);pixel(&c,18,16,5,223,5,255);save(prefix,"ts9",&c);release(&c);}
 /* S-TS10: text-shadow:none -> admite y pinta el control, 135 px (Q5). */
 {const char* p="<html><body><p style=\"text-shadow:none;\">ab</p></body></html>";
  succeeds(s,p,&o,"S-TS10 none");c=capture(s);expect_count(&c,0,0,640,320,135,"S-TS10 T");pixel(&c,6,13,7,7,7,56);save(prefix,"ts10",&c);release(&c);}
 /* S-TS11: body con sombra + p dentro (herencia) -> 220 px, anclas de S-TS1. */
 {const char* p="<html><body style=\"text-shadow:2px 2px 0 #ff0000;\"><p>ab</p></body></html>";
  succeeds(s,p,&o,"S-TS11 body shadow");c=capture(s);expect_count(&c,0,0,640,320,220,"S-TS11 T");pixel(&c,4,11,0,0,254,254);pixel(&c,8,15,11,11,47,126);pixel(&c,6,13,7,7,7,56);save(prefix,"ts11",&c);release(&c);}
 /* S-TS12: html con sombra + p dentro (herencia) -> 220 px, anclas de S-TS1. */
 {const char* p="<html style=\"text-shadow:2px 2px 0 #ff0000;\"><body><p>ab</p></body></html>";
  succeeds(s,p,&o,"S-TS12 html shadow");c=capture(s);expect_count(&c,0,0,640,320,220,"S-TS12 T");pixel(&c,4,11,0,0,254,254);pixel(&c,8,15,11,11,47,126);pixel(&c,6,13,7,7,7,56);save(prefix,"ts12",&c);release(&c);}
 /* S-TS13 (guardia): blur 4 -> -10 (la rebanada es blur == 0). */
 {const char* p="<html><body><p style=\"text-shadow:2px 2px 4px #ff0000;\">ab</p></body></html>";
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"S-TS13 blur 4");}
 /* S-TS14 (guardia): blur 64 (tope del kernel) -> -10. */
 {const char* p="<html><body><p style=\"text-shadow:2px 2px 64px #ff0000;\">ab</p></body></html>";
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"S-TS14 blur 64");}
 /* S-TS15 (guardia): blur 65 -> -10. */
 {const char* p="<html><body><p style=\"text-shadow:2px 2px 65px #ff0000;\">ab</p></body></html>";
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"S-TS15 blur 65");}
 /* S-TS16 (guardia): spread (4a longitud) -> -10. */
 {const char* p="<html><body><p style=\"text-shadow:2px 2px 0 1px #ff0000;\">ab</p></body></html>";
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"S-TS16 spread");}
 /* S-TS17 (guardia): inset -> -10. */
 {const char* p="<html><body><p style=\"text-shadow:inset 2px 2px 0 #ff0000;\">ab</p></body></html>";
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"S-TS17 inset");}
 /* S-TS18 (guardia): offset 9000px (sobre tope 8192) -> -10. */
 {const char* p="<html><body><p style=\"text-shadow:9000px 2px 0 #ff0000;\">ab</p></body></html>";
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"S-TS18 offset 9000");}
 /* S-TS19 (guardia): offset 50.1px (fuera de rejilla) -> -10 (kernel grid()). */
 {const char* p="<html><body><p style=\"text-shadow:50.1px 2px 0 #ff0000;\">ab</p></body></html>";
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"S-TS19 off-grid");}
 /* S-TS20 (guardia): blur 0.5px (en (0,1)) -> -10. */
 {const char* p="<html><body><p style=\"text-shadow:2px 2px 0.5px #ff0000;\">ab</p></body></html>";
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"S-TS20 blur 0.5");}
 /* S-TS21 (guardia): rgba() -> -10 (escaner de valores, parentesis). */
 {const char* p="<html><body><p style=\"text-shadow:2px 2px 0 rgba(255,0,0,0.5);\">ab</p></body></html>";
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"S-TS21 rgba");}
 /* S-TS22 (guardia): input value=ab con sombra -> -10 (perfil 2, patron S-T7). */
 {aether_html_ltr_options p2=o;p2.profile=AETHER_HTML_LTR_PROFILE_STATIC_CONTROLS_2;
  const char* p="<html><body><input type=\"text\" value=\"ab\" style=\"width:100px;text-shadow:2px 2px 0 #ff0000;\"></body></html>";
  fails(s,p,&p2,AETHER_ERROR_UNSUPPORTED,"S-TS22 input");}
 /* S-TS23 (guardia): button con sombra -> -10 (perfil 2). */
 {aether_html_ltr_options p2=o;p2.profile=AETHER_HTML_LTR_PROFILE_STATIC_CONTROLS_2;
  const char* p="<html><body><button style=\"text-shadow:2px 2px 0 #ff0000;\">ab</button></body></html>";
  fails(s,p,&p2,AETHER_ERROR_UNSUPPORTED,"S-TS23 button");}
 /* S-TS24 (guardia): sombra + translate(50.1px,30px) -> -10 (kernel grid()). */
 {const char* p="<html><body><p style=\"text-shadow:2px 2px 0 #ff0000;transform:translate(50.1px,30px);\">ab</p></body></html>";
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"S-TS24 shadow + off-grid translate");}
 /* S-TS25 (guardia, sonda §4.0b): span inline con sombra -> -10. La
  * ruta de superficie rechaza el span en general (el control sin
  * sombra tambien da -10); la sombra no se pierde en silencio. */
 {const char* p="<html><body><p>ab<span style=\"text-shadow:2px 2px 0 #ff0000;\">cd</span></p></body></html>";
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"S-TS25 span shadow");}
 /* S-TS26: text-shadow:-2.5px 2px 0 #ff0000 (offset fraccionario NEGATIVO)
  * -> 217 px MEDIDO (W12; raster_phase(-160)=32, no -32). */
 {const char* p="<html><body><p style=\"text-shadow:-2.5px 2px 0 #ff0000;\">ab</p></body></html>";
  succeeds(s,p,&o,"S-TS26 shadow -2.5,2");c=capture(s);expect_count(&c,0,0,640,320,217,"S-TS26 T");pixel(&c,4,11,0,0,192,192);pixel(&c,6,13,7,7,7,56);save(prefix,"ts26",&c);release(&c);}
 succeeds(s,"<html><body><p style=\"text-shadow:2px 2px 0 #ff0000;\">ab</p></body></html>",&o,"final recovery");
 free(regular);free(bold);c=capture(s);save(prefix,"final",&c);release(&c);OK(aether_surface_destroy(s));printf("PASS surface text-shadow checks=%u\n",checks);return 0;
}
