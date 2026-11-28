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
static long mismatch_upscale2(const Saved* a,const Saved* b){long bad=0;CHECK(b->i.width==2*a->i.width&&b->i.height==2*a->i.height);for(int y=0;y<b->i.height;++y)for(int x=0;x<b->i.width;++x){size_t ia=(size_t)(y/2)*(size_t)a->i.stride+(size_t)(x/2)*4;size_t ib=(size_t)y*(size_t)b->i.stride+(size_t)x*4;if(memcmp(&a->pixels[ia],&b->pixels[ib],4))++bad;}return bad;}
static void expect_mismatch(const Saved* a,const Saved* b,long expected,const char* label){long n=mismatch_upscale2(a,b);if(n!=expected)fprintf(stderr,"mismatch %s: got %ld expected %ld\n",label,n,expected);++checks;CHECK(n==expected);}
static aether_status_t render(aether_surface_t s,const char* html,const aether_html_ltr_options* o){return aether_surface_render_html_ltr(s,html,strlen(html),o);}
static void fails(aether_surface_t s,const char* html,const aether_html_ltr_options* o,aether_status_t want,const char* label){Saved before=capture(s);expected(render(s,html,o),want,label);unchanged(s,&before);release(&before);}
static void succeeds(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const char* label){uint64_t seq=sequence_or_zero(s);expected(render(s,html,o),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}

int main(int argc,char** argv){
 size_t regular_size,bold_size;uint8_t* regular;uint8_t* bold;aether_surface_t s=NULL;aether_html_ltr_options o;const char* prefix;Saved c,d;
 CHECK(argc==4);prefix=argv[3];regular=read_file(argv[1],&regular_size);bold=read_file(argv[2],&bold_size);
 memset(&o,0,sizeof(o));o.struct_size=sizeof(o);o.profile=AETHER_HTML_LTR_PROFILE_1;o.regular_font=regular;o.regular_font_size=regular_size;o.bold_font=bold;o.bold_font_size=bold_size;
 CHECK(aether_abi_version()==AETHER_ABI_VERSION_CURRENT&&AETHER_ABI_VERSION_GET_MINOR(aether_abi_version())==38);CHECK(aether_html_ltr_options_size()==sizeof(o));CHECK(sizeof(o)==72);CHECK(offsetof(aether_html_ltr_options,images)==56);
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
 /* SC-14 (GUARDIA de rechazo honesto de rem, Rev 5): <p
  * style="font-size:1rem;">Hi</p> -> rc=-10 a escala 2 Y a escala 1.
  * rem queda fuera de la rebanada (decision (a), plan §1.5): la puerta
  * de admision es px-only en ambas rutas (superficie admission.cpp:544,
  * pixels(value,8,48); B0 style_source_compiler.cpp:688,
  * number(8,48,true,true)). El 16px equivalente da rc=0 en ambas
  * escalas (SC-1/SC-2 lo cubren). No se tocan admission.cpp ni
  * style_source_compiler.cpp para esta fila. */
 {const char* p="<html><body><p style=\"font-size:1rem;\">Hi</p></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,8,&s));
  succeeds(s,setup,&o,"SC-14 setup 2x");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SC-14 rem 2x");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,setup,&o,"SC-14 setup 1x");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SC-14 rem 1x");
  OK(aether_surface_destroy(s));s=NULL;}
 OK(aether_surface_create(200,100,&s));
 succeeds(s,"<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>",&o,"final recovery");
 free(regular);free(bold);c=capture(s);save(prefix,"final",&c);release(&c);OK(aether_surface_destroy(s));printf("PASS surface scale checks=%u\n",checks);return 0;
}
