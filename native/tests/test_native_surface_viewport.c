/* P0-01a: unidades de altura de viewport (dvh/svh/lvh + vh/vw en sesion/B0
   + height en body/html + calc() en width/height) por la API publica de
   superficie. Espejo de test_native_surface_span.c (helpers CHECK/expected/
   pixel/save/capture/fails/succeeds + render_scroll/succeeds_scroll/sc +
   with_red para VA-S8 img). Superficie 1280x720 CSS (plan §2.1); escalas
   1.25 y 1.5 con aether_surface_create_scaled; 2x SOLO en 800x600 (VA-S7,
   D3: el marco 1280x720 a 2x topa en 2048). Los conteos y anclas son
   MEDIDOS (§4.0e del plan, probe-c4.cpp). Total: 11 filas VA-S + escalas
   (VA-S1 1.25/1.5, VA-S2/S3/S4/S5 1.25/1.5, VA-S6 1.5, VA-S7 800x600 +
   2x) + 6+6+2 guardias. VA-S6 a 1.25 es guardia -14 (D1c). */
#include <aether/aether.h>
#include <aether/aether_b0_source.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include "background_image_fixtures.h"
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
static int count_red(const Saved* s,int x0,int y0,int x1,int y1){int n=0;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;const uint8_t* p=s->pixels+at;if(p[2]==255&&p[1]==0&&p[0]==0)++n;}return n;}
static void expect_red(const Saved* s,int x0,int y0,int x1,int y1,int expected,const char* label){int n=count_red(s,x0,y0,x1,y1);if(n!=expected)fprintf(stderr,"red %s: got %d expected %d\n",label,n,expected);++checks;CHECK(n==expected);}
static int frame_bbox(const Saved* s,int x0,int y0,int x1,int y1,int* bx0,int* by0,int* bx1,int* by1){int mnx=x1,mny=y1,mxx=x0-1,mxy=y0-1;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;if(s->pixels[at+3]==0)continue;if(x<mnx)mnx=x;if(x>mxx)mxx=x;if(y<mny)mny=y;if(y>mxy)mxy=y;}*bx0=mnx;*by0=mny;*bx1=mxx;*by1=mxy;return mxx>=x0;}
static void expect_bbox(const Saved* s,int x0,int y0,int x1,int y1,int ex0,int ey0,int ex1,int ey1,const char* label){int bx0,by0,bx1,by1;CHECK(frame_bbox(s,x0,y0,x1,y1,&bx0,&by0,&bx1,&by1));++checks;if(abs(bx0-ex0)>2||abs(by0-ey0)>2||abs(bx1-ex1)>2||abs(by1-ey1)>2){fprintf(stderr,"bbox %s: got (%d,%d)-(%d,%d) expected (%d,%d)-(%d,%d) ±2\n",label,bx0,by0,bx1,by1,ex0,ey0,ex1,ey1);CHECK(0);}}
static aether_status_t render(aether_surface_t s,const char* html,const aether_html_ltr_options* o){return aether_surface_render_html_ltr(s,html,strlen(html),o);}
static void fails(aether_surface_t s,const char* html,const aether_html_ltr_options* o,aether_status_t want,const char* label){Saved before=capture(s);expected(render(s,html,o),want,label);unchanged(s,&before);release(&before);}
static void succeeds(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const char* label){uint64_t seq=sequence_or_zero(s);expected(render(s,html,o),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}
static aether_status_t render_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n){return aether_surface_render_html_ltr_with_scroll(s,html,strlen(html),o,scrolls,n);}
static void succeeds_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n,const char* label){uint64_t seq=sequence_or_zero(s);expected(render_scroll(s,html,o,scrolls,n),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}
static aether_scroll_container_offset_t sc(uint32_t ord,double x,double y){aether_scroll_container_offset_t o;o.container_ordinal=ord;o.x=x;o.y=y;return o;}
/* Total + rojo + bbox de una fila de exito en una sola llamada (ciclo 22). */
static const char* g_prefix;
static void row(aether_surface_t s,const char* html,const aether_html_ltr_options* o,int total,int red,int x0,int y0,int x1,int y1,const char* label){Saved c;succeeds(s,html,o,label);c=capture(s);expect_count(&c,0,0,(int)c.i.width,(int)c.i.height,total,label);expect_red(&c,0,0,(int)c.i.width,(int)c.i.height,red,label);expect_bbox(&c,0,0,(int)c.i.width,(int)c.i.height,x0,y0,x1,y1,label);save(g_prefix,label,&c);release(&c);}
/* Gemelo: dos paginas deben renderizar byte-identicas (memcmp) con el mismo total. */
static void twin(aether_surface_t s,const char* a,const char* b,const aether_html_ltr_options* o,int total,const char* label){Saved ca,cb;succeeds(s,a,o,label);ca=capture(s);succeeds(s,b,o,label);cb=capture(s);expect_count(&ca,0,0,(int)ca.i.width,(int)ca.i.height,total,label);expect_count(&cb,0,0,(int)cb.i.width,(int)cb.i.height,total,label);CHECK(ca.i.byte_count==cb.i.byte_count&&!memcmp(ca.pixels,cb.pixels,(size_t)ca.i.byte_count));++checks;save(g_prefix,label,&ca);release(&ca);release(&cb);}
static aether_html_ltr_image_v1 red1_image={"red1.png",kRed1Png,sizeof(kRed1Png)};

int main(int argc,char** argv){
 size_t regular_size,bold_size;uint8_t* regular;uint8_t* bold;aether_surface_t s=NULL,s125=NULL,s15=NULL,s800=NULL,s8002=NULL;aether_html_ltr_options o,o2,with_red;const char* prefix;Saved c;
 CHECK(argc==4);prefix=argv[3];g_prefix=prefix;regular=read_file(argv[1],&regular_size);bold=read_file(argv[2],&bold_size);
 memset(&o,0,sizeof(o));o.struct_size=sizeof(o);o.profile=AETHER_HTML_LTR_PROFILE_1;o.regular_font=regular;o.regular_font_size=regular_size;o.bold_font=bold;o.bold_font_size=bold_size;
 o2=o;o2.profile=AETHER_HTML_LTR_PROFILE_STATIC_CONTROLS_2;
 with_red=o;with_red.images=&red1_image;with_red.image_count=1;
 OK(aether_surface_create(1280,720,&s));
 OK(aether_surface_create_scaled(1280,720,5,&s125));
 OK(aether_surface_create_scaled(1280,720,6,&s15));
 OK(aether_surface_create(800,600,&s800));
 OK(aether_surface_create_scaled(800,600,8,&s8002));
 /* VA-S2 (§2.1, escala 1 + 1.25 + 1.5; sin 2x: D3). */
 row(s,"<html><body><div style=\"background-color:#ff0000;height:55dvh;width:200px;\"></div></body></html>",&o,79200,79200,0,0,199,395,"VA-S2");
 row(s125,"<html><body><div style=\"background-color:#ff0000;height:55dvh;width:200px;\"></div></body></html>",&o,123750,123750,0,0,249,494,"VA-S2-125");
 row(s15,"<html><body><div style=\"background-color:#ff0000;height:55dvh;width:200px;\"></div></body></html>",&o,178200,178200,0,0,299,593,"VA-S2-15");
 /* VA-S3 (L4: svh/lvh/vh == 720px; los tres frames byte-identicos). */
 row(s,"<html><body><div style=\"background-color:#ff0000;height:100svh;width:200px;\"></div></body></html>",&o,144000,144000,0,0,199,719,"VA-S3a");
 row(s,"<html><body><div style=\"background-color:#ff0000;height:100lvh;width:200px;\"></div></body></html>",&o,144000,144000,0,0,199,719,"VA-S3b");
 row(s,"<html><body><div style=\"background-color:#ff0000;height:100vh;width:200px;\"></div></body></html>",&o,144000,144000,0,0,199,719,"VA-S3c");
 twin(s,"<html><body><div style=\"background-color:#ff0000;height:100svh;width:200px;\"></div></body></html>",
        "<html><body><div style=\"background-color:#ff0000;height:100lvh;width:200px;\"></div></body></html>",&o,144000,"VA-S3-twin-svh-lvh");
 twin(s,"<html><body><div style=\"background-color:#ff0000;height:100lvh;width:200px;\"></div></body></html>",
        "<html><body><div style=\"background-color:#ff0000;height:100vh;width:200px;\"></div></body></html>",&o,144000,"VA-S3-twin-lvh-vh");
 row(s125,"<html><body><div style=\"background-color:#ff0000;height:100dvh;width:200px;\"></div></body></html>",&o,225000,225000,0,0,249,899,"VA-S3-125");
 row(s15,"<html><body><div style=\"background-color:#ff0000;height:100dvh;width:200px;\"></div></body></html>",&o,324000,324000,0,0,299,1079,"VA-S3-15");
 /* VA-S4 (§2.1, escala 1 + 1.25 + 1.5). */
 row(s,"<html><body><div style=\"background-color:#ff0000;width:50vw;height:100px;\"></div></body></html>",&o,64000,64000,0,0,639,99,"VA-S4a");
 row(s,"<html><body><div style=\"background-color:#ff0000;height:50vh;width:200px;\"></div></body></html>",&o,72000,72000,0,0,199,359,"VA-S4b");
 row(s125,"<html><body><div style=\"background-color:#ff0000;width:50vw;height:100px;\"></div></body></html>",&o,100000,100000,0,0,799,124,"VA-S4a-125");
 row(s15,"<html><body><div style=\"background-color:#ff0000;width:50vw;height:100px;\"></div></body></html>",&o,144000,144000,0,0,959,149,"VA-S4a-15");
 row(s125,"<html><body><div style=\"background-color:#ff0000;height:50vh;width:200px;\"></div></body></html>",&o,112500,112500,0,0,249,449,"VA-S4b-125");
 row(s15,"<html><body><div style=\"background-color:#ff0000;height:50vh;width:200px;\"></div></body></html>",&o,162000,162000,0,0,299,539,"VA-S4b-15");
 /* VA-S5 (§2.1, calc con dvh; gemelo calc-vh byte-identico). */
 row(s,"<html><body><div style=\"background-color:#ff0000;height:calc(100dvh - 21rem);width:200px;\"></div></body></html>",&o,76800,76800,0,0,199,383,"VA-S5");
 twin(s,"<html><body><div style=\"background-color:#ff0000;height:calc(100dvh - 21rem);width:200px;\"></div></body></html>",
        "<html><body><div style=\"background-color:#ff0000;height:calc(100vh - 21rem);width:200px;\"></div></body></html>",&o,76800,"VA-S5-twin");
 row(s125,"<html><body><div style=\"background-color:#ff0000;height:calc(100dvh - 21rem);width:200px;\"></div></body></html>",&o,120000,120000,0,0,249,479,"VA-S5-125");
 row(s15,"<html><body><div style=\"background-color:#ff0000;height:calc(100dvh - 21rem);width:200px;\"></div></body></html>",&o,172800,172800,0,0,299,575,"VA-S5-15");
 /* VA-S6 (§2.1, calc con vh; gemelo px; 1.5x; a 1.25 es GUARDIA -14 por D1c). */
 row(s,"<html><body><div style=\"background-color:#ff0000;height:calc(100vh - 50px);width:200px;\"></div></body></html>",&o,134000,134000,0,0,199,669,"VA-S6");
 twin(s,"<html><body><div style=\"background-color:#ff0000;height:calc(100vh - 50px);width:200px;\"></div></body></html>",
        "<html><body><div style=\"background-color:#ff0000;height:670px;width:200px;\"></div></body></html>",&o,134000,"VA-S6-twin");
 row(s15,"<html><body><div style=\"background-color:#ff0000;height:calc(100vh - 50px);width:200px;\"></div></body></html>",&o,301500,301500,0,0,299,1004,"VA-S6-15");
 fails(s125,"<html><body><div style=\"background-color:#ff0000;height:calc(100vh - 50px);width:200px;\"></div></body></html>",&o,AETHER_ERROR_INTERNAL,"VA-S6-125");
 /* VA-S1 (L1, scroll de raiz; offsets 0/200; thumb MEDIDO en §4.0e:
  * off0 y=1..517, off200 y=145..661, x=1274..1277 en ambas rutas). */
 {const char* dvh="<html><body style=\"height:100dvh;\"><div style=\"background-color:#ff0000;width:200px;height:1000px;\"></div></body></html>";
  const char* px="<html><body style=\"height:720px;\"><div style=\"background-color:#ff0000;width:200px;height:1000px;\"></div></body></html>";
  const aether_scroll_container_offset_t v0[1]={sc(0,0,0)};
  const aether_scroll_container_offset_t v200[1]={sc(0,0,200)};
  Saved ca,cb;
  succeeds_scroll(s,dvh,&o,v0,1,"VA-S1 off0 dvh");ca=capture(s);expect_count(&ca,0,0,1280,720,146076,"VA-S1 off0 T");pixel(&ca,1275,300,70,70,70,140);pixel(&ca,1275,600,0,0,0,0);save(prefix,"va-s1-off0",&ca);
  succeeds_scroll(s,px,&o,v0,1,"VA-S1 off0 px");cb=capture(s);expect_count(&cb,0,0,1280,720,146076,"VA-S1 off0 px T");CHECK(ca.i.byte_count==cb.i.byte_count&&!memcmp(ca.pixels,cb.pixels,(size_t)ca.i.byte_count));++checks;release(&ca);release(&cb);
  succeeds_scroll(s,dvh,&o,v200,1,"VA-S1 off200 dvh");ca=capture(s);expect_count(&ca,0,0,1280,720,146076,"VA-S1 off200 T");pixel(&ca,1275,400,70,70,70,140);pixel(&ca,1275,100,0,0,0,0);save(prefix,"va-s1-off200",&ca);
  succeeds_scroll(s,px,&o,v200,1,"VA-S1 off200 px");cb=capture(s);expect_count(&cb,0,0,1280,720,146076,"VA-S1 off200 px T");CHECK(ca.i.byte_count==cb.i.byte_count&&!memcmp(ca.pixels,cb.pixels,(size_t)ca.i.byte_count));++checks;release(&ca);release(&cb);
  /* Rev 5: los totales a 1.25x/1.5x NO son el rojo (225000/324000):
     expect_count cuenta NO-transparentes = rojo + thumb. El thumb a
     escala fraccionaria NO se deriva por geometria (§0.0f); totales
     MEDIDOS en R-SCROLL/R-D9(f) de probe-c4.cpp: 1.25x 227592
     (225000 + 2592), 1.5x 327112 (324000 + 3112), gemelos dvh/px
     byte-identicos a cada escala. */
  succeeds_scroll(s125,dvh,&o,v0,1,"VA-S1 1.25x");ca=capture(s125);expect_count(&ca,0,0,1600,900,227592,"VA-S1 1.25x T");release(&ca);
  succeeds_scroll(s15,dvh,&o,v0,1,"VA-S1 1.5x");ca=capture(s15);expect_count(&ca,0,0,1920,1080,327112,"VA-S1 1.5x T");release(&ca);}
 /* VA-S7 (L5, resize: misma hoja a 1280x720 y a 800x600; 2x solo 800x600). */
 row(s,"<html><body><div style=\"background-color:#ff0000;height:100dvh;width:200px;\"></div></body></html>",&o,144000,144000,0,0,199,719,"VA-S7");
 row(s800,"<html><body><div style=\"background-color:#ff0000;height:100dvh;width:200px;\"></div></body></html>",&o,120000,120000,0,0,199,599,"VA-S7-800");
 row(s8002,"<html><body><div style=\"background-color:#ff0000;height:100dvh;width:200px;\"></div></body></html>",&o,480000,480000,0,0,399,1199,"VA-S7-2x");
 /* VA-S11 (caso: 100DVH). */
 row(s,"<html><body><div style=\"background-color:#ff0000;height:100DVH;width:200px;\"></div></body></html>",&o,144000,144000,0,0,199,719,"VA-S11");
 /* VA-S8 (guardias, atomico y rango). */
 fails(s,"<html><body><img src=\"red1.png\" style=\"width:100dvh;height:40px\"></body></html>",&with_red,AETHER_ERROR_UNSUPPORTED,"VA-S8 img");
 fails(s,"<html><body><input type=\"text\" style=\"height:100dvh;\"></body></html>",&o2,AETHER_ERROR_UNSUPPORTED,"VA-S8 input");
 fails(s,"<html><body><button type=\"button\" style=\"height:100dvh;\">ok</button></body></html>",&o2,AETHER_ERROR_UNSUPPORTED,"VA-S8 button");
 fails(s,"<html><body><div style=\"background-color:#ff0000;width:1200dvh;height:100px;\"></div></body></html>",&o,AETHER_ERROR_LIMIT_EXCEEDED,"VA-S8 width:1200dvh");
 fails(s,"<html><body><div style=\"background-color:#ff0000;height:500dvh;width:200px;\"></div></body></html>",&o,AETHER_ERROR_LIMIT_EXCEEDED,"VA-S8 height:500dvh");
 fails(s,"<html><body><div style=\"background-color:#ff0000;height:-10dvh;width:200px;\"></div></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"VA-S8 height:-10dvh");
 /* VA-S9 (guardias, fuera de rebanada). */
 fails(s,"<html><body><div style=\"background-color:#ff0000;width:calc(50% + 10px);height:100px;\"></div></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"VA-S9 calc-%");
 fails(s,"<html><body><div style=\"background-color:#ff0000;height:calc(100vh-21rem);width:200px;\"></div></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"VA-S9 calc-sin-espacios");
 fails(s,"<html><body><div style=\"background-color:#ff0000;margin-top:calc(10vh);width:200px;height:100px;\"></div></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"VA-S9 margin-calc");
 fails(s,"<html><body><p style=\"font-size:10vh;\">Hi</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"VA-S9 font-size-vh");
 fails(s,"<html><body><div style=\"background-color:#ff0000;width:50vmin;height:100px;\"></div></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"VA-S9 vmin");
 fails(s,"<html><body><div style=\"background-color:#ff0000;max-height:100dvh;width:200px;height:100px;\"></div></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"VA-S9 max-height");
 /* VA-S10 (entero fisico). */
 fails(s,"<html><body><div style=\"background-color:#ff0000;width:33dvh;height:100px;\"></div></body></html>",&o,AETHER_ERROR_INTERNAL,"VA-S10 width:33dvh");
 fails(s,"<html><body><div style=\"background-color:#ff0000;height:calc(33dvh);width:200px;\"></div></body></html>",&o,AETHER_ERROR_INTERNAL,"VA-S10 calc(33dvh)");
 OK(aether_surface_destroy(s));OK(aether_surface_destroy(s125));OK(aether_surface_destroy(s15));OK(aether_surface_destroy(s800));OK(aether_surface_destroy(s8002));
 printf("viewport surface checks=%u\n",checks);
 return 0;
}
