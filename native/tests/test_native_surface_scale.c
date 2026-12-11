/* Ciclo 16: escala entera 2 por la API publica de superficie
   (aether_surface_create_scaled). Espejo de
   test_native_surface_scroll.c (helpers CHECK/expected/pixel/
   capture/fails/succeeds) + bbox y mismatch upscale 2x2 (sondas
   del plan, §4.0). BGRA en los .bgra y en las aserciones. Todas las
   paginas usan background-color (nunca `background:` abreviado) y
   gradientes con la sintaxis `linear-gradient(in srgb 90deg, red,
   blue)`. Totales, bbox y anclas MEDIDOS con el metodo del gemelo
   (§0.4 del plan). SC-6: bbox medida en §4.0e R-sombra (regla ±1
   por borde). SC-3: thumb por reglas fisicas (§0.5 del plan). */
#include <aether/aether.h>
#include <aether/aether_b0_source.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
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
static void bbox(const Saved* s,int* x0,int* y0,int* x1,int* y1){int lo_x=s->i.width,lo_y=s->i.height,hi_x=-1,hi_y=-1;for(int y=0;y<s->i.height;++y)for(int x=0;x<s->i.width;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;if(s->pixels[at+3]!=0){if(x<lo_x)lo_x=x;if(x>hi_x)hi_x=x;if(y<lo_y)lo_y=y;if(y>hi_y)hi_y=y;}}*x0=lo_x;*y0=lo_y;*x1=hi_x;*y1=hi_y;}
static void expect_bbox(const Saved* s,int x0,int y0,int x1,int y1,const char* label){int ax0,ay0,ax1,ay1;bbox(s,&ax0,&ay0,&ax1,&ay1);if(ax0!=x0||ay0!=y0||ax1!=x1||ay1!=y1)fprintf(stderr,"bbox %s: got (%d..%d,%d..%d) expected (%d..%d,%d..%d)\n",label,ax0,ax1,ay0,ay1,x0,x1,y0,y1);++checks;CHECK(ax0==x0&&ay0==y0&&ax1==x1&&ay1==y1);}
/* Ciclo 21: bbox con tolerancia por borde (espejo de expect_bbox_tol de
   test_native_surface_scale_frac.c); SC-26 la usa con tol 2 (plan §2.1). */
static void expect_bbox_tol(const Saved* s,int x0,int y0,int x1,int y1,int tol,const char* label){int ax0,ay0,ax1,ay1;bbox(s,&ax0,&ay0,&ax1,&ay1);int dx0=ax0-x0;if(dx0<0)dx0=-dx0;int dy0=ay0-y0;if(dy0<0)dy0=-dy0;int dx1=ax1-x1;if(dx1<0)dx1=-dx1;int dy1=ay1-y1;if(dy1<0)dy1=-dy1;if(!(dx0<=tol&&dy0<=tol&&dx1<=tol&&dy1<=tol))fprintf(stderr,"bbox_tol %s: got (%d..%d,%d..%d) expected (%d..%d,%d..%d) tol %d\n",label,ax0,ax1,ay0,ay1,x0,x1,y0,y1,tol);++checks;CHECK(dx0<=tol&&dy0<=tol&&dx1<=tol&&dy1<=tol);}
static long mismatch_upscale2(const Saved* a,const Saved* b){long bad=0;CHECK(b->i.width==2*a->i.width&&b->i.height==2*a->i.height);for(int y=0;y<b->i.height;++y)for(int x=0;x<b->i.width;++x){size_t ia=(size_t)(y/2)*(size_t)a->i.stride+(size_t)(x/2)*4;size_t ib=(size_t)y*(size_t)b->i.stride+(size_t)x*4;if(memcmp(&a->pixels[ia],&b->pixels[ib],4))++bad;}return bad;}
static void expect_mismatch(const Saved* a,const Saved* b,long expected,const char* label){long n=mismatch_upscale2(a,b);if(n!=expected)fprintf(stderr,"mismatch %s: got %ld expected %ld\n",label,n,expected);++checks;CHECK(n==expected);}
static aether_status_t render(aether_surface_t s,const char* html,const aether_html_ltr_options* o){return aether_surface_render_html_ltr(s,html,strlen(html),o);}
static void fails(aether_surface_t s,const char* html,const aether_html_ltr_options* o,aether_status_t want,const char* label){Saved before=capture(s);expected(render(s,html,o),want,label);unchanged(s,&before);release(&before);}
static void succeeds(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const char* label){uint64_t seq=sequence_or_zero(s);expected(render(s,html,o),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}

int main(int argc,char** argv){
 size_t regular_size,bold_size;uint8_t* regular;uint8_t* bold;aether_surface_t s=NULL;aether_html_ltr_options o;const char* prefix;Saved c,d;
 CHECK(argc==4);prefix=argv[3];regular=read_file(argv[1],&regular_size);bold=read_file(argv[2],&bold_size);
 memset(&o,0,sizeof(o));o.struct_size=sizeof(o);o.profile=AETHER_HTML_LTR_PROFILE_1;o.regular_font=regular;o.regular_font_size=regular_size;o.bold_font=bold;o.bold_font_size=bold_size;
 CHECK(aether_abi_version()==AETHER_ABI_VERSION_CURRENT&&AETHER_ABI_VERSION_GET_MINOR(aether_abi_version())==39);CHECK(aether_html_ltr_options_size()==sizeof(o));CHECK(sizeof(o)==72);CHECK(offsetof(aether_html_ltr_options,images)==56);
 static aether_html_ltr_image_v1 red1_image={"red1.png",kRed1Png,sizeof(kRed1Png)};
 aether_html_ltr_options with_red=o;with_red.images=&red1_image;with_red.image_count=1;
 /* SC-1 (solido gemelo): div rojo 100x50 @ escala 2 -> total 20000.
  * Control 1x: total 5000. Mismatch upscale 2x2 = 0. */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-1 solid 2x");c=capture(s);expect_count(&c,0,0,400,200,20000,"SC-1 T");pixel(&c,100,50,0,0,255,255);save(prefix,"sc1",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-1 solid 1x");d=capture(s);expect_count(&d,0,0,200,100,5000,"SC-1 C");save(prefix,"sc1-1x",&d);
  expect_mismatch(&d,&c,0,"SC-1 mismatch");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-2 (texto gemelo): <p>Hi</p> 16px/lh24 @ escala 2 -> total 302,
  * bbox (3..29,10..35). Control 1x: total 112, bbox (1..14,5..17).
  * El mismatch (360) se reporta, no se pinnea. */
 {const char* p="<html><body><p>Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-2 text 2x");c=capture(s);expect_count(&c,0,0,400,200,302,"SC-2 T");expect_bbox(&c,3,10,29,35,"SC-2 bbox");save(prefix,"sc2",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-2 text 1x");d=capture(s);expect_count(&d,0,0,200,100,112,"SC-2 C");expect_bbox(&d,1,5,14,17,"SC-2 bbox 1x");save(prefix,"sc2-1x",&d);
  fprintf(stderr,"SC-2 mismatch (dato, no pinneado): %ld\n",mismatch_upscale2(&d,&c));release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-3 (scroll gemelo, por reglas §0.5): pagina S-1 @ escala 2
  * (contenedor 120x80, hijo 400x80 — tamanos fisicos; el CSS base es
  * contenedor 60x40, hijo 200x40) -> total 9600, thumb interior
  * px(18,75)=(70,70,185,255), px(100,72) rojo, px(24,72) rojo (el
  * thumb esta en y=74..77, no en 68..75). Control 1x: total 2400,
  * px(12,36) thumb. */
 {const char* p="<html><body><div style=\"width:60px;overflow-x:scroll;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-3 scroll 2x");c=capture(s);expect_count(&c,0,0,400,200,9600,"SC-3 T");pixel(&c,18,75,70,70,185,255);pixel(&c,100,72,0,0,255,255);pixel(&c,24,72,0,0,255,255);save(prefix,"sc3",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-3 scroll 1x");d=capture(s);expect_count(&d,0,0,200,100,2400,"SC-3 C");pixel(&d,12,36,70,70,185,255);save(prefix,"sc3-1x",&d);release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-4 (gradiente 1024 CSS): div 1024x1024 @ escala 2 (fisico
  * 2048x2048) -> rc=0, total 4194304. */
 {const char* p="<html><body><div style=\"background-image:linear-gradient(in srgb 90deg, red, blue);width:1024px;height:1024px;\"></div></body></html>";
  OK(aether_surface_create_scaled(1024,1024,8,&s));
  succeeds(s,p,&o,"SC-4 gradient 2x");c=capture(s);expect_count(&c,0,0,2048,2048,4194304,"SC-4 T");save(prefix,"sc4",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-5 (img gemelo): <img> red1 100x40 @ escala 2 -> rojo 16000,
  * mismatch 0 vs el control 1x (4000). */
 {const char* p="<html><body><img src=\"red1.png\" style=\"width:100px;height:40px\"></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&with_red,"SC-5 img 2x");c=capture(s);expect_count(&c,0,0,400,200,16000,"SC-5 T");save(prefix,"sc5",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&with_red,"SC-5 img 1x");d=capture(s);expect_count(&d,0,0,200,100,4000,"SC-5 C");save(prefix,"sc5-1x",&d);
  expect_mismatch(&d,&c,0,"SC-5 mismatch");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-6 (text-shadow gemelo): HTML de P13 @ escala 2 (UA 16px/lh24,
  * sombra 2px 2px -> fisico 32px/48px y sombra 4px) -> total 580.
  * Bbox medida en §4.0e R-sombra: texto (3..29,10..35) extendido por
  * la sombra (+4,+4). El mismatch (606) se reporta, no se pinnea. */
 {const char* p="<html><body><p style=\"text-shadow:2px 2px #000000;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-6 text-shadow 2x");c=capture(s);expect_count(&c,0,0,400,200,580,"SC-6 T");expect_bbox(&c,3,10,33,39,"SC-6 bbox");save(prefix,"sc6",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-6 text-shadow 1x");d=capture(s);expect_count(&d,0,0,200,100,194,"SC-6 C");save(prefix,"sc6-1x",&d);
  fprintf(stderr,"SC-6 mismatch (dato, no pinneado): %ld\n",mismatch_upscale2(&d,&c));release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-7 (translate gemelo): div rojo 100x40 + translate(10px,5px) @
  * escala 2 -> total 16000, bbox (20..219,10..89). */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:40px;transform:translate(10px,5px);\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-7 translate 2x");c=capture(s);expect_count(&c,0,0,400,200,16000,"SC-7 T");expect_bbox(&c,20,10,219,89,"SC-7 bbox");save(prefix,"sc7",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-8 (guardia quarters; T3 del ciclo 17): 3/7/9/0 -> -6
  * (INVALID_ARGUMENT); 5/6 son validos desde el ciclo 17. */
 {aether_surface_t t=NULL;
  expected(aether_surface_create_scaled(200,100,3,&t),AETHER_ERROR_INVALID_ARGUMENT,"SC-8 q3");CHECK(t==NULL);
  expected(aether_surface_create_scaled(200,100,7,&t),AETHER_ERROR_INVALID_ARGUMENT,"SC-8 q7");CHECK(t==NULL);
  expected(aether_surface_create_scaled(200,100,9,&t),AETHER_ERROR_INVALID_ARGUMENT,"SC-8 q9");CHECK(t==NULL);
  expected(aether_surface_create_scaled(200,100,0,&t),AETHER_ERROR_INVALID_ARGUMENT,"SC-8 q0");CHECK(t==NULL);}
 /* SC-9 (guardia transform:scale): pagina con transform:scale(2) @
  * escala 2 -> -10 (sin cambio). */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;transform:scale(2);\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,"<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>",&o,"SC-9 setup");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SC-9 scale");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-10 (guardia lh): <p style="font-size:32px;">Hi</p> @ escala 2
  * -> -10 (32px con lh 24 por defecto; el gate es CSS). */
 {const char* p="<html><body><p style=\"font-size:32px;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,"<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>",&o,"SC-10 setup");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SC-10 lh");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-11 (control 1x sin cambio): create(200,100) + las paginas
  * SC-1/SC-2/SC-3 en su forma 1x -> totales 5000/112/2400. */
 {OK(aether_surface_create(200,100,&s));
  succeeds(s,"<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>",&o,"SC-11 solid");c=capture(s);expect_count(&c,0,0,200,100,5000,"SC-11 T1");release(&c);
  succeeds(s,"<html><body><p>Hi</p></body></html>",&o,"SC-11 text");c=capture(s);expect_count(&c,0,0,200,100,112,"SC-11 T2");release(&c);
  succeeds(s,"<html><body><div style=\"width:60px;overflow-x:scroll;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>",&o,"SC-11 scroll");c=capture(s);expect_count(&c,0,0,200,100,2400,"SC-11 T3");release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-12 (resize resetea, documentacion): create_scaled(200,100,8)
  * -> render solido (total 20000) -> resize(400,200) -> render del
  * mismo HTML -> rc=0, total 5000 (escala 1). */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-12 solid 2x");c=capture(s);expect_count(&c,0,0,400,200,20000,"SC-12 T2");release(&c);
  OK(aether_surface_resize(s,400,200));
  expected(render(s,p,&o),AETHER_OK,"SC-12 render tras resize");c=capture(s);expect_count(&c,0,0,400,200,5000,"SC-12 T1");release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-13 (tope fisico): create_scaled(1025,1024,8) -> render del
  * gradiente 1024 -> -11 (fisico 2050x2048 > 2048);
  * create_scaled(2048,2048,8) -> render -> -11 (fisico 4096; la
  * creacion misma es valida por la regla 64 MiB). */
 {const char* p="<html><body><div style=\"background-image:linear-gradient(in srgb 90deg, red, blue);width:1024px;height:1024px;\"></div></body></html>";
  OK(aether_surface_create_scaled(1025,1024,8,&s));
  expected(render(s,p,&o),AETHER_ERROR_LIMIT_EXCEEDED,"SC-13 1025x1024");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(2048,2048,8,&s));
  expected(render(s,p,&o),AETHER_ERROR_LIMIT_EXCEEDED,"SC-13 2048x2048");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-14 (REESCRITA, ciclo 21: rem admitido): <p
  * style="font-size:1rem;">Hi</p> -> rc=0; total 112 (1x), bbox
  * (1..14,5..17); total 302 (2x), bbox (3..29,10..35). Gemelo de SC-2.
  * Mantiene el patron setup+fails de la guardia, con `succeeds` en vez
  * de `fails`. */
 {const char* p="<html><body><p style=\"font-size:1rem;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-14 rem 2x");c=capture(s);expect_count(&c,0,0,400,200,302,"SC-14 T2");expect_bbox(&c,3,10,29,35,"SC-14 bbox 2x");save(prefix,"sc14",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-14 rem 1x");d=capture(s);expect_count(&d,0,0,200,100,112,"SC-14 T1");expect_bbox(&d,1,5,14,17,"SC-14 bbox 1x");save(prefix,"sc14-1x",&d);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-15 (ciclo 21): <p style="font-size:2em;line-height:2em;">Hi</p> -> fs 32,
  * lh 64; total 302 (1x), bbox = gemelo fs:32px/lh:64px (R-TEXT). Solo 1x (M1):
  * a 2x el fisico es 64 > 48 -> -14 (pineado por SC-35). */
 {const char* p="<html><body><p style=\"font-size:2em;line-height:2em;\">Hi</p></body></html>";
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-15 2em 1x");c=capture(s);expect_count(&c,0,0,200,100,302,"SC-15 T");expect_bbox(&c,3,18,29,43,"SC-15 bbox"); /* R-TEXT medido (probe-c2): gemelo fs:32px/lh:64px (3..29,18..43) */
  save(prefix,"sc15",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-16 (ciclo 21): <html style="font-size:20px;"> + <p
  * style="font-size:1rem;">Hi</p> -> total 148 (1x) / 496 (2x). Gemelo de S18. */
 {const char* p="<html style=\"font-size:20px;\"><body><p style=\"font-size:1rem;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-16 rem 2x");c=capture(s);expect_count(&c,0,0,400,200,496,"SC-16 T2");save(prefix,"sc16",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-16 rem 1x");d=capture(s);expect_count(&d,0,0,200,100,148,"SC-16 T1");save(prefix,"sc16-1x",&d);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-17 (ciclo 21): div rojo width:1rem;height:50px -> total 800 (1x) /
  * 3200 (2x); px(8,25) rojo. */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:1rem;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-17 w:1rem 2x");c=capture(s);expect_count(&c,0,0,400,200,3200,"SC-17 T2");pixel(&c,8,25,0,0,255,255);save(prefix,"sc17",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-17 w:1rem 1x");d=capture(s);expect_count(&d,0,0,200,100,800,"SC-17 T1");pixel(&d,8,25,0,0,255,255);save(prefix,"sc17-1x",&d);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-18 (ciclo 21): div rojo width:100px;height:2rem -> total 3200 (1x) /
  * 12800 (2x). */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:2rem;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-18 h:2rem 2x");c=capture(s);expect_count(&c,0,0,400,200,12800,"SC-18 T2");save(prefix,"sc18",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-18 h:2rem 1x");d=capture(s);expect_count(&d,0,0,200,100,3200,"SC-18 T1");save(prefix,"sc18-1x",&d);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-19 (ciclo 21): dos divs rojos — primero 100x20, segundo 100x50 con
  * margin-top:1rem — -> total 7000, bbox (0..99,0..85) (1x); total 28000,
  * bbox (0..199,0..171) (2x). (D2 Rev 4: el margin-top del primer hijo no
  * desplaza la caja en la ruta de superficie — comportamiento preexistente,
  * medido identico en px —; en el segundo hijo el hueco de 16px es
  * observable: y1=85 = 20 + 16 + 50 - 1.) */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:20px;\"></div><div style=\"background-color:#ff0000;width:100px;height:50px;margin-top:1rem;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-19 mt:1rem 2x");c=capture(s);expect_count(&c,0,0,400,200,28000,"SC-19 T2");expect_bbox(&c,0,0,199,171,"SC-19 bbox 2x");save(prefix,"sc19",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-19 mt:1rem 1x");d=capture(s);expect_count(&d,0,0,200,100,7000,"SC-19 T1");expect_bbox(&d,0,0,99,85,"SC-19 bbox 1x");save(prefix,"sc19-1x",&d);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-20 (ciclo 21): div rojo 100x50 padding-left:1em;font-size:20px ->
  * total 6000 (1x) / 24000 (2x). */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;padding-left:1em;font-size:20px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-20 pl:1em 2x");c=capture(s);expect_count(&c,0,0,400,200,24000,"SC-20 T2");save(prefix,"sc20",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-20 pl:1em 1x");d=capture(s);expect_count(&d,0,0,200,100,6000,"SC-20 T1");save(prefix,"sc20-1x",&d);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-21 (ciclo 21): <p style="font-size:16px;line-height:2em;">Hi</p> ->
  * total 112 (1x) / 302 (2x); sub-caso line-height:2rem -> mismo total. */
 {const char* p="<html><body><p style=\"font-size:16px;line-height:2em;\">Hi</p></body></html>";
  const char* q="<html><body><p style=\"font-size:16px;line-height:2rem;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-21 lh:2em 2x");c=capture(s);expect_count(&c,0,0,400,200,302,"SC-21 T2");release(&c);
  succeeds(s,q,&o,"SC-21 lh:2rem 2x");c=capture(s);expect_count(&c,0,0,400,200,302,"SC-21 R2");release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-21 lh:2em 1x");d=capture(s);expect_count(&d,0,0,200,100,112,"SC-21 T1");release(&d);
  succeeds(s,q,&o,"SC-21 lh:2rem 1x");d=capture(s);expect_count(&d,0,0,200,100,112,"SC-21 R1");release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-22 (ciclo 21): div rojo 100x50 border-width:1rem solido negro ->
  * total 10824 (1x) / 43296 (2x); px(0,0) negro, px(16,16) rojo (2x: px(32,32)). */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;border-width:1rem;border-style:solid;border-color:#000000;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-22 bw:1rem 2x");c=capture(s);expect_count(&c,0,0,400,200,43296,"SC-22 T2");pixel(&c,0,0,0,0,0,255);pixel(&c,32,32,0,0,255,255);save(prefix,"sc22",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-22 bw:1rem 1x");d=capture(s);expect_count(&d,0,0,200,100,10824,"SC-22 T1");pixel(&d,0,0,0,0,0,255);pixel(&d,16,16,0,0,255,255);save(prefix,"sc22-1x",&d);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-23 (ciclo 21): <p style="font-size:1REM;">Hi</p> -> total 112 (1x) /
  * 302 (2x). D-CASE. */
 {const char* p="<html><body><p style=\"font-size:1REM;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-23 1REM 2x");c=capture(s);expect_count(&c,0,0,400,200,302,"SC-23 T2");save(prefix,"sc23",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-23 1REM 1x");d=capture(s);expect_count(&d,0,0,200,100,112,"SC-23 T1");save(prefix,"sc23-1x",&d);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-24 (ciclo 21): <html style="font-size:1.25rem;"> + div rojo
  * width:1rem -> total 1000 (1x) / 4000 (2x). D-ROOT. */
 {const char* p="<html style=\"font-size:1.25rem;\"><body><div style=\"background-color:#ff0000;width:1rem;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,p,&o,"SC-24 root 2x");c=capture(s);expect_count(&c,0,0,400,200,4000,"SC-24 T2");save(prefix,"sc24",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-24 root 1x");d=capture(s);expect_count(&d,0,0,200,100,1000,"SC-24 T1");save(prefix,"sc24-1x",&d);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-25 (ciclo 21): body{font-size:1.5em;line-height:1.5em} +
  * p{font-size:1.5em;line-height:1.5em} -> fs 36, lh 54; total 418 (1x),
  * bbox = gemelo fs:36px/lh:54px (R-TEXT). Solo 1x (M1): a 2x el fisico
  * es 72 > 48 -> -14 (mismo limite que SC-35). */
 {const char* p="<html><body style=\"font-size:1.5em;line-height:1.5em;\"><p style=\"font-size:1.5em;line-height:1.5em;\">Hi</p></body></html>";
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-25 1.5em 1x");c=capture(s);expect_count(&c,0,0,200,100,418,"SC-25 T");expect_bbox(&c,3,12,33,39,"SC-25 bbox"); /* R-TEXT medido (probe-c2): gemelo fs:36px/lh:54px (3..33,12..39) */
  save(prefix,"sc25",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-26 (ciclo 21, orden, par; M1 Rev 3): (a)
  * line-height:2em;font-size:20px y (b) font-size:20px;line-height:2em
  * -> ambos rc=0, total 148 (1x) / 496 (2x) y bbox (1..18,11..26) @1x /
  * (3..37,23..53) @2x, tol 2. El total solo NO discrimina el bug de orden:
  * sin el pre-paso, (a) daria la bbox de lh:32px (1..18,7..22)/(3..37,15..45). */
 {const char* pa="<html><body><p style=\"line-height:2em;font-size:20px;\">Hi</p></body></html>";
  const char* pb="<html><body><p style=\"font-size:20px;line-height:2em;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,pa,&o,"SC-26 (a) 2x");c=capture(s);expect_count(&c,0,0,400,200,496,"SC-26 (a) T2");expect_bbox_tol(&c,3,23,37,53,2,"SC-26 (a) bbox 2x");release(&c);
  succeeds(s,pb,&o,"SC-26 (b) 2x");c=capture(s);expect_count(&c,0,0,400,200,496,"SC-26 (b) T2");expect_bbox_tol(&c,3,23,37,53,2,"SC-26 (b) bbox 2x");release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,pa,&o,"SC-26 (a) 1x");d=capture(s);expect_count(&d,0,0,200,100,148,"SC-26 (a) T1");expect_bbox_tol(&d,1,11,18,26,2,"SC-26 (a) bbox 1x");release(&d);
  succeeds(s,pb,&o,"SC-26 (b) 1x");d=capture(s);expect_count(&d,0,0,200,100,148,"SC-26 (b) T1");expect_bbox_tol(&d,1,11,18,26,2,"SC-26 (b) bbox 1x");release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-27 (guardia, ciclo 21): <p style="font-size:0.1rem;">Hi</p> -> -10
  * (1x y 2x; CSS 1.6 no entero). */
 {const char* p="<html><body><p style=\"font-size:0.1rem;\">Hi</p></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,setup,&o,"SC-27 setup 2x");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SC-27 0.1rem 2x");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,setup,&o,"SC-27 setup 1x");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SC-27 0.1rem 1x");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-28 (P0-01a, Cambio 10): div width:calc(1rem) -> rc=0, rojo 800
  * a 1x (16x50) y 3200 a 2x (32x100); el Cambio 7 resuelve el calc a PX. */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:calc(1rem);height:50px;\"></div></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,setup,&o,"SC-28 setup 2x");
  succeeds(s,p,&o,"SC-28 calc 2x");c=capture(s);expect_count(&c,0,0,400,200,3200,"SC-28 T 2x");save(prefix,"sc28-2x",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,setup,&o,"SC-28 setup 1x");
  succeeds(s,p,&o,"SC-28 calc 1x");c=capture(s);expect_count(&c,0,0,200,100,800,"SC-28 T 1x");save(prefix,"sc28-1x",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-29 (guardia, ciclo 21): <img src="red1.png"
  * style="width:1rem;height:40px"> (con with_red) -> -10 (1x y 2x). D-IMG. */
 {const char* p="<html><body><img src=\"red1.png\" style=\"width:1rem;height:40px\"></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,setup,&o,"SC-29 setup 2x");
  fails(s,p,&with_red,AETHER_ERROR_UNSUPPORTED,"SC-29 img 2x");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,setup,&o,"SC-29 setup 1x");
  fails(s,p,&with_red,AETHER_ERROR_UNSUPPORTED,"SC-29 img 1x");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-30 (guardia, ciclo 21): div border-radius:1rem -> -10 (1x y 2x).
  * D-BORDERRADIUS. */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;border-radius:1rem;\"></div></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,setup,&o,"SC-30 setup 2x");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SC-30 radius 2x");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,setup,&o,"SC-30 setup 1x");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SC-30 radius 1x");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-31 (guardia, ciclo 21): <p style="font-size:4rem;">Hi</p> -> -11
  * (1x y 2x; 64 CSS > 48). */
 {const char* p="<html><body><p style=\"font-size:4rem;\">Hi</p></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,setup,&o,"SC-31 setup 2x");
  fails(s,p,&o,AETHER_ERROR_LIMIT_EXCEEDED,"SC-31 4rem 2x");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,setup,&o,"SC-31 setup 1x");
  fails(s,p,&o,AETHER_ERROR_LIMIT_EXCEEDED,"SC-31 4rem 1x");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-32 (guardia, ciclo 21): div height:3000rem -> -11 (1x y 2x;
  * 48000 CSS > 2048). */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:3000rem;\"></div></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,setup,&o,"SC-32 setup 2x");
  fails(s,p,&o,AETHER_ERROR_LIMIT_EXCEEDED,"SC-32 3000rem 2x");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,setup,&o,"SC-32 setup 1x");
  fails(s,p,&o,AETHER_ERROR_LIMIT_EXCEEDED,"SC-32 3000rem 1x");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-33 (guardia, ciclo 21): <p style="font-size:0rem;">Hi</p> -> -11
  * (1x y 2x; 0 < 8). */
 {const char* p="<html><body><p style=\"font-size:0rem;\">Hi</p></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,setup,&o,"SC-33 setup 2x");
  fails(s,p,&o,AETHER_ERROR_LIMIT_EXCEEDED,"SC-33 0rem 2x");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,setup,&o,"SC-33 setup 1x");
  fails(s,p,&o,AETHER_ERROR_LIMIT_EXCEEDED,"SC-33 0rem 1x");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-34 (guardia, ciclo 21): <p style="font-size:-1rem;">Hi</p> -> -10
  * (1x y 2x; coeficiente negativo). */
 {const char* p="<html><body><p style=\"font-size:-1rem;\">Hi</p></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,setup,&o,"SC-34 setup 2x");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SC-34 -1rem 2x");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,setup,&o,"SC-34 setup 1x");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SC-34 -1rem 1x");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-35 (guardia, M1): <p style="font-size:2rem;line-height:2rem;">Hi</p>
  * -> total 302 (1x); -14 a 2x (fisico 64 > 48, limite preexistente del
  * motor de texto — Q2-S1/Q2-S4 pinean el umbral: fisico 48 OK, 50 FAIL).
  * Misma pagina que SC-15 en 1x, con `rem`. */
 {const char* p="<html><body><p style=\"font-size:2rem;line-height:2rem;\">Hi</p></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&o,"SC-35 2rem 1x");c=capture(s);expect_count(&c,0,0,200,100,302,"SC-35 T1");save(prefix,"sc35",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,setup,&o,"SC-35 setup 2x");
  fails(s,p,&o,AETHER_ERROR_INTERNAL,"SC-35 2rem 2x");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SC-36 (guardia, n11): <p style="font-size:1e1rem;">Hi</p> -> -10
  * (1x y 2x; coeficiente con exponente, rechazado por la gramatica del
  * Cambio 1(a)). Paridad con BC-30. */
 {const char* p="<html><body><p style=\"font-size:1e1rem;\">Hi</p></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,setup,&o,"SC-36 setup 2x");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SC-36 1e1rem 2x");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,setup,&o,"SC-36 setup 1x");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SC-36 1e1rem 1x");
  OK(aether_surface_destroy(s));s=NULL;}
 OK(aether_surface_create(200,100,&s));
 succeeds(s,"<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>",&o,"final recovery");
 free(regular);free(bold);c=capture(s);save(prefix,"final",&c);release(&c);OK(aether_surface_destroy(s));printf("PASS surface scale checks=%u\n",checks);return 0;
}
