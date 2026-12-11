/* Ciclo 17: escalas fraccionarias 1.25/1.5 por la API publica de superficie
   (aether_surface_create_scaled). Espejo de test_native_surface_scale.c
   (helpers CHECK/expected/pixel/capture/fails/succeeds) + bbox, alpha_sum
   (cobertura) y pixel_tol. Pixeles BGRA. Todas las paginas usan
   background-color (nunca `background:` abreviado) y gradientes con la
   sintaxis `linear-gradient(in srgb 90deg, red, blue)`. Totales, bbox y
   anclas MEDIDOS con el metodo del gemelo por cobertura (§0.4 del plan).
   SF-9: bbox = texto a la escala fraccionaria + sombra (precedente SC-6
   del ciclo 16: texto (3..29,10..35) extendido (+4,+4)). Lectura 2
   fijada en Rev 2 (§0.8 D-SF9): texto a tamano fraccionario ∪ sombra
   con offset escalado (2*s): (1..21,6..24) a 1.25 y (2..25,8..29) a
   1.5 (MEDIDOS). La lectura 1 (oraculo 1x con sombra escalado por s)
   da (1..20,6..23) y (2..24,8..28), 1px corta por borde; ambas caen
   dentro de ±2, asi que el test no discrimina las dos lecturas. */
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
static void pixel_tol(const Saved* s,int x,int y,unsigned b,unsigned g,unsigned r,unsigned a,int tol){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;const uint8_t* p=s->pixels+at;CHECK(x>=0&&y>=0&&x<s->i.width&&y<s->i.height);int db=abs((int)p[0]-(int)b),dg=abs((int)p[1]-(int)g),dr=abs((int)p[2]-(int)r),da=abs((int)p[3]-(int)a);if(!(db<=tol&&dg<=tol&&dr<=tol&&da<=tol))fprintf(stderr,"pixel_tol %d,%d got %u,%u,%u,%u expected %u,%u,%u,%u tol %d\n",x,y,p[0],p[1],p[2],p[3],b,g,r,a,tol);++checks;CHECK(db<=tol&&dg<=tol&&dr<=tol&&da<=tol);}
static void save(const char* prefix,const char* suffix,const Saved* s){char path[4096];FILE* f;CHECK(snprintf(path,sizeof(path),"%s-%s.bgra",prefix,suffix)>0);f=fopen(path,"wb");CHECK(f);CHECK(fwrite(s->pixels,1,(size_t)s->i.byte_count,f)==(size_t)s->i.byte_count);CHECK(fclose(f)==0);}
static int count_region(const Saved* s,int x0,int y0,int x1,int y1){int n=0;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;if(s->pixels[at+3]!=0)++n;}return n;}
static void expect_count(const Saved* s,int x0,int y0,int x1,int y1,int expected,const char* label){int n=count_region(s,x0,y0,x1,y1);if(n!=expected)fprintf(stderr,"count %s: got %d expected %d\n",label,n,expected);++checks;CHECK(n==expected);}
static double alpha_sum(const Saved* s,int x0,int y0,int x1,int y1){double sum=0;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;sum+=(double)s->pixels[at+3]/255.0;}return sum;}
static void expect_alpha_sum(const Saved* s,int x0,int y0,int x1,int y1,double expected,double tol,const char* label){double got=alpha_sum(s,x0,y0,x1,y1);double d=got-expected;if(d<0)d=-d;if(!(d<tol))fprintf(stderr,"alpha_sum %s: got %f expected %f tol %f\n",label,got,expected,tol);++checks;CHECK(d<tol);}
static void bbox(const Saved* s,int* x0,int* y0,int* x1,int* y1){int lo_x=s->i.width,lo_y=s->i.height,hi_x=-1,hi_y=-1;for(int y=0;y<s->i.height;++y)for(int x=0;x<s->i.width;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;if(s->pixels[at+3]!=0){if(x<lo_x)lo_x=x;if(x>hi_x)hi_x=x;if(y<lo_y)lo_y=y;if(y>hi_y)hi_y=y;}}*x0=lo_x;*y0=lo_y;*x1=hi_x;*y1=hi_y;}
static void expect_bbox_tol(const Saved* s,int x0,int y0,int x1,int y1,int tol,const char* label){int ax0,ay0,ax1,ay1;bbox(s,&ax0,&ay0,&ax1,&ay1);int dx0=ax0-x0;if(dx0<0)dx0=-dx0;int dy0=ay0-y0;if(dy0<0)dy0=-dy0;int dx1=ax1-x1;if(dx1<0)dx1=-dx1;int dy1=ay1-y1;if(dy1<0)dy1=-dy1;if(!(dx0<=tol&&dy0<=tol&&dx1<=tol&&dy1<=tol))fprintf(stderr,"bbox_tol %s: got (%d..%d,%d..%d) expected (%d..%d,%d..%d) tol %d\n",label,ax0,ax1,ay0,ay1,x0,x1,y0,y1,tol);++checks;CHECK(dx0<=tol&&dy0<=tol&&dx1<=tol&&dy1<=tol);}
static void expect_bbox_near(const Saved* a,const Saved* b,int tol,const char* label){int ax0,ay0,ax1,ay1,bx0,by0,bx1,by1;bbox(a,&ax0,&ay0,&ax1,&ay1);bbox(b,&bx0,&by0,&bx1,&by1);int dx0=ax0-bx0;if(dx0<0)dx0=-dx0;int dy0=ay0-by0;if(dy0<0)dy0=-dy0;int dx1=ax1-bx1;if(dx1<0)dx1=-dx1;int dy1=ay1-by1;if(dy1<0)dy1=-dy1;if(!(dx0<=tol&&dy0<=tol&&dx1<=tol&&dy1<=tol))fprintf(stderr,"bbox_near %s: got (%d..%d,%d..%d) oracle (%d..%d,%d..%d) tol %d\n",label,ax0,ax1,ay0,ay1,bx0,bx1,by0,by1,tol);++checks;CHECK(dx0<=tol&&dy0<=tol&&dx1<=tol&&dy1<=tol);}
static int count_color(const Saved* s,unsigned b,unsigned g,unsigned r,unsigned a){int n=0;for(size_t i=0;i+3<(size_t)s->i.byte_count;i+=4)if(s->pixels[i]==b&&s->pixels[i+1]==g&&s->pixels[i+2]==r&&s->pixels[i+3]==a)++n;return n;}
static void expect_color_count(const Saved* s,unsigned b,unsigned g,unsigned r,unsigned a,int expected,const char* label){int n=count_color(s,b,g,r,a);if(n!=expected)fprintf(stderr,"color_count %s: got %d expected %d\n",label,n,expected);++checks;CHECK(n==expected);}
static void report_bbox(const Saved* s,const char* label){int x0,y0,x1,y1;bbox(s,&x0,&y0,&x1,&y1);fprintf(stderr,"%s: total=%d bbox=(%d..%d,%d..%d)\n",label,count_region(s,0,0,s->i.width,s->i.height),x0,x1,y0,y1);}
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
 /* SF-1 (solido gemelo por cobertura): div rojo 100x50 CSS ->
  * |suma-7812.5|<1.0 a 1.25 (rect 125x62.5); |suma-11250|<1.0 a 1.5
  * (rect 150x75 exacto). Bbox ±1px. Total no se pinnea. */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-1 solid 1.25");c=capture(s);expect_alpha_sum(&c,0,0,250,125,7812.5,1.0,"SF-1 A125");expect_bbox_tol(&c,0,0,124,62,1,"SF-1 bbox 1.25");save(prefix,"sf1-125",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-1 solid 1.5");c=capture(s);expect_alpha_sum(&c,0,0,300,150,11250.0,1.0,"SF-1 A15");expect_bbox_tol(&c,0,0,149,74,1,"SF-1 bbox 1.5");save(prefix,"sf1-15",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-2 (solido impar): div rojo 101x51 CSS -> |suma-8048.44|<1.0 a
  * 1.25 (126.25x63.75); |suma-11589.75|<1.0 a 1.5 (151.5x76.5). */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:101px;height:51px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-2 solid 1.25");c=capture(s);expect_alpha_sum(&c,0,0,250,125,8048.44,1.0,"SF-2 A125");expect_bbox_tol(&c,0,0,126,63,1,"SF-2 bbox 1.25");release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-2 solid 1.5");c=capture(s);expect_alpha_sum(&c,0,0,300,150,11589.75,1.0,"SF-2 A15");expect_bbox_tol(&c,0,0,151,76,1,"SF-2 bbox 1.5");release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-3 (texto gemelo 16px): <p>Hi</p> 16px/lh24 -> oraculo 20px/lh30
  * a 1.25 (total 148, bbox (1..18,6..21)) y 24px/lh36 a 1.5 (total 189,
  * bbox (2..22,8..26)). Criterio: bbox ±2px vs el oraculo; total
  * excluido. */
 {const char* p="<html><body><p>Hi</p></body></html>";
  const char* o125="<html><body><p style=\"font-size:20px;line-height:30px;\">Hi</p></body></html>";
  const char* o15="<html><body><p style=\"font-size:24px;line-height:36px;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-3 text 1.25");c=capture(s);save(prefix,"sf3-125",&c);
  OK(aether_surface_destroy(s));s=NULL;
 
 OK(aether_surface_create(200,100,&s));
  succeeds(s,o125,&o,"SF-3 oracle 20px");d=capture(s);report_bbox(&d,"SF-3 oracle 20px");expect_bbox_near(&c,&d,2,"SF-3 1.25");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-3 text 1.5");c=capture(s);save(prefix,"sf3-15",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,o15,&o,"SF-3 oracle 24px");d=capture(s);report_bbox(&d,"SF-3 oracle 24px");expect_bbox_near(&c,&d,2,"SF-3 1.5");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-4 (texto 15px, discriminante a 1.25): 15px/lh24 -> plano 19/30
  * (1.25) y 23/36 (1.5); oraculos half-up 19px/lh30 (total 130, bbox
  * (1..17,7..21)) y 23px/lh36 (total 184, bbox (2..21,8..25)). Las
  * alternativas floor (18px/lh30, 22px/lh36) solo se reportan. */
 {const char* p="<html><body><p style=\"font-size:15px;line-height:24px;\">Hi</p></body></html>";
  const char* o125="<html><body><p style=\"font-size:19px;line-height:30px;\">Hi</p></body></html>";
  const char* f125="<html><body><p style=\"font-size:18px;line-height:30px;\">Hi</p></body></html>";
  const char* o15="<html><body><p style=\"font-size:23px;line-height:36px;\">Hi</p></body></html>";
  const char* f15="<html><body><p style=\"font-size:22px;line-height:36px;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-4 text 1.25");c=capture(s);save(prefix,"sf4-125",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,o125,&o,"SF-4 oracle 19px");d=capture(s);report_bbox(&d,"SF-4 oracle 19px");expect_bbox_near(&c,&d,2,"SF-4 1.25");release(&d);
  succeeds(s,f125,&o,"SF-4 floor 18px");d=capture(s);report_bbox(&d,"SF-4 floor 18px (dato)");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-4 text 1.5");c=capture(s);save(prefix,"sf4-15",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,o15,&o,"SF-4 oracle 23px");d=capture(s);report_bbox(&d,"SF-4 oracle 23px");expect_bbox_near(&c,&d,2,"SF-4 1.5");release(&d);
  succeeds(s,f15,&o,"SF-4 floor 22px");d=capture(s);report_bbox(&d,"SF-4 floor 22px (dato)");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-5 (texto 17px, discriminante a 1.5): 17px/lh24 -> plano 21/30
  * (1.25) y 26/36 (1.5); oraculos 21px/lh30 (total 162, bbox
  * (2..19,6..22)) y 26px/lh36 (total 231, bbox (2..24,7..26)).
  * Alternativa floor 25px/lh36 a 1.5 solo se reporta. */
 {const char* p="<html><body><p style=\"font-size:17px;line-height:24px;\">Hi</p></body></html>";
  const char* o125="<html><body><p style=\"font-size:21px;line-height:30px;\">Hi</p></body></html>";
  const char* o15="<html><body><p style=\"font-size:26px;line-height:36px;\">Hi</p></body></html>";
  const char* f15="<html><body><p style=\"font-size:25px;line-height:36px;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-5 text 1.25");c=capture(s);save(prefix,"sf5-125",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,o125,&o,"SF-5 oracle 21px");d=capture(s);report_bbox(&d,"SF-5 oracle 21px");expect_bbox_near(&c,&d,2,"SF-5 1.25");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-5 text 1.5");c=capture(s);save(prefix,"sf5-15",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,o15,&o,"SF-5 oracle 26px");d=capture(s);report_bbox(&d,"SF-5 oracle 26px");expect_bbox_near(&c,&d,2,"SF-5 1.5");release(&d);
  succeeds(s,f15,&o,"SF-5 floor 25px");d=capture(s);report_bbox(&d,"SF-5 floor 25px (dato)");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-6 (texto 23px, discriminante en ambas): 23px/lh24 -> plano 29/30
  * (1.25) y 35/36 (1.5); oraculos 29px/lh30 (total 275, bbox
  * (2..27,3..25)) y 35px/lh36 (total 356, bbox (3..32,3..30)).
  * Alternativas floor (28px/lh30, 34px/lh36) solo se reportan. */
 {const char* p="<html><body><p style=\"font-size:23px;line-height:24px;\">Hi</p></body></html>";
  const char* o125="<html><body><p style=\"font-size:29px;line-height:30px;\">Hi</p></body></html>";
  const char* f125="<html><body><p style=\"font-size:28px;line-height:30px;\">Hi</p></body></html>";
  const char* o15="<html><body><p style=\"font-size:35px;line-height:36px;\">Hi</p></body></html>";
  const char* f15="<html><body><p style=\"font-size:34px;line-height:36px;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-6 text 1.25");c=capture(s);save(prefix,"sf6-125",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,o125,&o,"SF-6 oracle 29px");d=capture(s);report_bbox(&d,"SF-6 oracle 29px");expect_bbox_near(&c,&d,2,"SF-6 1.25");release(&d);
  succeeds(s,f125,&o,"SF-6 floor 28px");d=capture(s);report_bbox(&d,"SF-6 floor 28px (dato)");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-6 text 1.5");c=capture(s);save(prefix,"sf6-15",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,o15,&o,"SF-6 oracle 35px");d=capture(s);report_bbox(&d,"SF-6 oracle 35px");expect_bbox_near(&c,&d,2,"SF-6 1.5");release(&d);
  succeeds(s,f15,&o,"SF-6 floor 34px");d=capture(s);report_bbox(&d,"SF-6 floor 34px (dato)");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-7 (gradiente 100x100): div 100x100 con linear-gradient(in srgb
  * 90deg, red, blue) -> |suma-15625|<2.0 a 1.25 (125x125) y
  * |suma-22500|<2.0 a 1.5 (150x150); pixeles de borde pinneados ±2 por
  * canal; el pixel central se reporta; el mismatch NO se pinnea. */
 {const char* p="<html><body><div style=\"background-image:linear-gradient(in srgb 90deg, red, blue);width:100px;height:100px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-7 gradient 1.25");c=capture(s);expect_alpha_sum(&c,0,0,250,125,15625.0,2.0,"SF-7 A125");pixel_tol(&c,0,0,1,0,254,255,2);pixel_tol(&c,124,62,254,0,1,255,2);fprintf(stderr,"SF-7 centro 1.25: px(62,62)=%u,%u,%u,%u\n",c.pixels[(size_t)62*c.i.stride+62*4],c.pixels[(size_t)62*c.i.stride+62*4+1],c.pixels[(size_t)62*c.i.stride+62*4+2],c.pixels[(size_t)62*c.i.stride+62*4+3]);save(prefix,"sf7-125",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-7 gradient 1.5");c=capture(s);expect_alpha_sum(&c,0,0,300,150,22500.0,2.0,"SF-7 A15");pixel_tol(&c,0,0,1,0,254,255,2);pixel_tol(&c,149,75,254,0,1,255,2);fprintf(stderr,"SF-7 centro 1.5: px(75,75)=%u,%u,%u,%u\n",c.pixels[(size_t)75*c.i.stride+75*4],c.pixels[(size_t)75*c.i.stride+75*4+1],c.pixels[(size_t)75*c.i.stride+75*4+2],c.pixels[(size_t)75*c.i.stride+75*4+3]);save(prefix,"sf7-15",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-8 (img gemelo): <img> red1 100x40 @ 1.25 -> rojo puro 6250
  * (125x50, rect integral) y 9000 a 1.5 (150x60). Gemelo byte-exacto:
  * todo el contenido es rojo puro. Control 1x: rojo 4000. */
 {const char* p="<html><body><img src=\"red1.png\" style=\"width:100px;height:40px\"></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&with_red,"SF-8 img 1.25");c=capture(s);expect_color_count(&c,0,0,255,255,6250,"SF-8 rojo 1.25");expect_count(&c,0,0,250,125,6250,"SF-8 total 1.25");save(prefix,"sf8-125",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&with_red,"SF-8 img 1.5");c=capture(s);expect_color_count(&c,0,0,255,255,9000,"SF-8 rojo 1.5");expect_count(&c,0,0,300,150,9000,"SF-8 total 1.5");save(prefix,"sf8-15",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,p,&with_red,"SF-8 img 1x");d=capture(s);expect_color_count(&d,0,0,255,255,4000,"SF-8 rojo 1x");expect_count(&d,0,0,200,100,4000,"SF-8 total 1x");save(prefix,"sf8-1x",&d);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-9 (text-shadow gemelo): <p style="text-shadow:2px 2px #000000;">
  * Hi</p> -> bbox ±2px: texto a la escala fraccionaria + sombra
  * (20px/lh30 (1..18,6..21) + (+2.5,+2.5) a 1.25; 24px/lh36
  * (2..22,8..26) + (+3,+3) a 1.5). El total se reporta, no se pinnea. */
 {const char* p="<html><body><p style=\"text-shadow:2px 2px #000000;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-9 shadow 1.25");c=capture(s);expect_bbox_tol(&c,1,6,21,24,2,"SF-9 bbox 1.25");report_bbox(&c,"SF-9 1.25 (dato)");save(prefix,"sf9-125",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-9 shadow 1.5");c=capture(s);expect_bbox_tol(&c,2,8,25,29,2,"SF-9 bbox 1.5");report_bbox(&c,"SF-9 1.5 (dato)");save(prefix,"sf9-15",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-10 (translate gemelo): div rojo 100x40 + translate(10px,5px) ->
  * |suma-6250|<1.0 a 1.25 (rect 125x50 en (12.5,6.25)); |suma-9000|<1.0
  * a 1.5 (rect 150x60 en (15,7.5)). Bbox ±1px. */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:40px;transform:translate(10px,5px);\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-10 translate 1.25");c=capture(s);expect_alpha_sum(&c,0,0,250,125,6250.0,1.0,"SF-10 A125");expect_bbox_tol(&c,12,6,137,56,1,"SF-10 bbox 1.25");save(prefix,"sf10-125",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-10 translate 1.5");c=capture(s);expect_alpha_sum(&c,0,0,300,150,9000.0,1.0,"SF-10 A15");expect_bbox_tol(&c,15,7,164,67,1,"SF-10 bbox 1.5");save(prefix,"sf10-15",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-11 (control 1x sin cambio): create(200,100) + las paginas
  * SF-1/SF-3/SF-8 en su forma 1x -> totales 5000/112/4000. Pinnea la
  * neutralidad de K2 a escala 1. */
 {OK(aether_surface_create(200,100,&s));
  succeeds(s,"<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>",&o,"SF-11 solid");c=capture(s);expect_count(&c,0,0,200,100,5000,"SF-11 T1");release(&c);
  succeeds(s,"<html><body><p>Hi</p></body></html>",&o,"SF-11 text");c=capture(s);expect_count(&c,0,0,200,100,112,"SF-11 T2");release(&c);
  succeeds(s,"<html><body><img src=\"red1.png\" style=\"width:100px;height:40px\"></body></html>",&with_red,"SF-11 img");c=capture(s);expect_color_count(&c,0,0,255,255,4000,"SF-11 T3");release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-12 (guardia transform:scale): pagina con transform:scale(2) @
  * 1.25 y @ 1.5 -> -10 (sin cambio). */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;transform:scale(2);\"></div></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,setup,&o,"SF-12 setup 1.25");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SF-12 scale 1.25");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,setup,&o,"SF-12 setup 1.5");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SF-12 scale 1.5");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-13 (tope fisico): create_scaled(1025,1024,5) + render del
  * gradiente 1024 -> rc=0 (fisico 1281x1280 <= 2048);
  * create_scaled(1639,1024,5) -> -11 (fisico 2049x1280);
  * create_scaled(1366,1024,6) -> -11 (fisico 2049x1536). La creacion
  * misma es valida en los tres casos (regla 64 MiB). */
 {const char* p="<html><body><div style=\"background-image:linear-gradient(in srgb 90deg, red, blue);width:1024px;height:1024px;\"></div></body></html>";
  OK(aether_surface_create_scaled(1025,1024,5,&s));
  expected(render(s,p,&o),AETHER_OK,"SF-13 1025x1024 q5");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(1639,1024,5,&s));
  expected(render(s,p,&o),AETHER_ERROR_LIMIT_EXCEEDED,"SF-13 1639x1024 q5");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(1366,1024,6,&s));
  expected(render(s,p,&o),AETHER_ERROR_LIMIT_EXCEEDED,"SF-13 1366x1024 q6");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-14 (resize resetea, documentacion): create_scaled(200,100,5) ->
  * render solido -> resize(400,200) -> render del mismo HTML -> rc=0,
  * total 5000 (escala 1: el resize resetea a dpi 1, como SC-12). */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-14 solid 1.25");
  OK(aether_surface_resize(s,400,200));
  expected(render(s,p,&o),AETHER_OK,"SF-14 render tras resize");c=capture(s);expect_count(&c,0,0,400,200,5000,"SF-14 T1");release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-15 (scroll S-1, por reglas §0.5): pagina S-1 (contenedor 60x40,
  * hijo 200px + padding 20/20) -> rc=0, total 3750 a 1.25 (area del
  * contenedor 75x50) y 5400 a 1.5 (90x60); thumb interior
  * px(12,46)=(70,70,185,255) a 1.25 y px(13,56) a 1.5; rojo px(24,42)
  * a 1.25 y px(30,52) a 1.5. */
 {const char* p="<html><body><div style=\"width:60px;overflow-x:scroll;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-15 scroll 1.25");c=capture(s);expect_count(&c,0,0,250,125,3750,"SF-15 T125");pixel(&c,12,46,70,70,185,255);pixel(&c,24,42,0,0,255,255);save(prefix,"sf15-125",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-15 scroll 1.5");c=capture(s);expect_count(&c,0,0,300,150,5400,"SF-15 T15");pixel(&c,13,56,70,70,185,255);pixel(&c,30,52,0,0,255,255);save(prefix,"sf15-15",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-16 (scroll thumb fraccionario): contenedor 100x40 CSS, hijo
  * 200px -> rc=0, total 6250 a 1.25 (125x50) y 9000 a 1.5 (150x60);
  * thumb interior px(31,46)=(70,70,185,255) a 1.25 (thumb {0,44,62.5,4})
  * y px(37,56) a 1.5 (thumb {0,54,75,4}, integral); borde fraccionario
  * px(62,45)=(29,29,226,255) ±2 por canal a 1.25 (Rev 2: esquina
  * redondeada r=2, cobertura del arco 0.4132; la prediccion de Rev 1,
  * (35,35,220,255), asumia esquina cuadrada y era falsa). Segundo
  * fixture a 1.5: contenedor 61x40 CSS -> thumb {0,54,27.9,4}; borde
  * px(27,55)=(58,58,198,255) ±2 por canal (Rev 2, MEDIDO; ideal
  * (57,57,198,255), 1 LSB de diferencia). */
 {const char* p="<html><body><div style=\"width:100px;overflow-x:scroll;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-16 scroll 1.25");c=capture(s);expect_count(&c,0,0,250,125,6250,"SF-16 T125");pixel(&c,31,46,70,70,185,255);pixel_tol(&c,62,45,29,29,226,255,2);save(prefix,"sf16-125",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-16 scroll 1.5");c=capture(s);expect_count(&c,0,0,300,150,9000,"SF-16 T15");pixel(&c,37,56,70,70,185,255);save(prefix,"sf16-15",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  const char* p61="<html><body><div style=\"width:61px;overflow-x:scroll;\"><div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div></div></body></html>";
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p61,&o,"SF-16 scroll 61px 1.5");c=capture(s);report_bbox(&c,"SF-16 61px 1.5 (dato)");pixel_tol(&c,27,55,58,58,198,255,2);save(prefix,"sf16-61-15",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-17 (ciclo 21): div rojo width:1rem;height:1rem -> alpha_sum 400.0
  * (1.25; 20x20 fisicos), bbox (0..19,0..19) tol 1; alpha_sum 576.0
  * (1.5; 24x24), bbox (0..23,0..23) tol 1. */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:1rem;height:1rem;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-17 1rem 1.25");c=capture(s);expect_alpha_sum(&c,0,0,250,125,400.0,1.0,"SF-17 A125");expect_bbox_tol(&c,0,0,19,19,1,"SF-17 bbox 1.25");save(prefix,"sf17-125",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-17 1rem 1.5");c=capture(s);expect_alpha_sum(&c,0,0,300,150,576.0,1.0,"SF-17 A15");expect_bbox_tol(&c,0,0,23,23,1,"SF-17 bbox 1.5");save(prefix,"sf17-15",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-18 (ciclo 21): div rojo width:0.1rem;height:0.1rem -> alpha_sum 4.0
  * (1.25; 2x2 fisicos), bbox (0..1,0..1) tol 1. D-DECIMAL(b) admitido. */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:0.1rem;height:0.1rem;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-18 0.1rem 1.25");c=capture(s);expect_alpha_sum(&c,0,0,250,125,4.0,1.0,"SF-18 A125");expect_bbox_tol(&c,0,0,1,1,1,"SF-18 bbox 1.25");save(prefix,"sf18-125",&c);release(&c);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-19 (guardia, ciclo 21): mismo fixture que SF-18 -> -14 a 1.5
  * (2.4 fisico no entero; el rechazo es de verify_style, Cambio 2(b) —
  * NO -10). */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:0.1rem;height:0.1rem;\"></div></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,setup,&o,"SF-19 setup 1.5");
  fails(s,p,&o,AETHER_ERROR_INTERNAL,"SF-19 0.1rem 1.5");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-20 (guardia/divergencia, ciclo 21): <p
  * style="font-size:0.6rem;">Hi</p> -> -10 a 1.25 y a 1.5 (CSS 9.6 no
  * cabe en el inventario). La B0 lo admite (BF-14): divergencia
  * documentada del plan §0.2 (C4). */
 {const char* p="<html><body><p style=\"font-size:0.6rem;\">Hi</p></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,setup,&o,"SF-20 setup 1.25");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SF-20 0.6rem 1.25");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,setup,&o,"SF-20 setup 1.5");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SF-20 0.6rem 1.5");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-21 (ciclo 21): <p style="font-size:1rem;">Hi</p> -> oraculo
  * fs:20px/lh:30px a 1.25, fs:24px/lh:36px a 1.5; expect_bbox_near tol 2
  * en ambos. (M7: el lh del oraculo es el escalado.) */
 {const char* p="<html><body><p style=\"font-size:1rem;\">Hi</p></body></html>";
  const char* o125="<html><body><p style=\"font-size:20px;line-height:30px;\">Hi</p></body></html>";
  const char* o15="<html><body><p style=\"font-size:24px;line-height:36px;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-21 text 1.25");c=capture(s);save(prefix,"sf21-125",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,o125,&o,"SF-21 oracle 20px");d=capture(s);expect_bbox_near(&c,&d,2,"SF-21 1.25");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-21 text 1.5");c=capture(s);save(prefix,"sf21-15",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,o15,&o,"SF-21 oracle 24px");d=capture(s);expect_bbox_near(&c,&d,2,"SF-21 1.5");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-22 (ciclo 21): <p style="font-size:0.5rem;">Hi</p> -> oraculo
  * fs:10px/lh:30px a 1.25, fs:12px/lh:36px a 1.5; expect_bbox_near tol 2. */
 {const char* p="<html><body><p style=\"font-size:0.5rem;\">Hi</p></body></html>";
  const char* o125="<html><body><p style=\"font-size:10px;line-height:30px;\">Hi</p></body></html>";
  const char* o15="<html><body><p style=\"font-size:12px;line-height:36px;\">Hi</p></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,p,&o,"SF-22 text 1.25");c=capture(s);save(prefix,"sf22-125",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,o125,&o,"SF-22 oracle 10px");d=capture(s);expect_bbox_near(&c,&d,2,"SF-22 1.25");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,p,&o,"SF-22 text 1.5");c=capture(s);save(prefix,"sf22-15",&c);
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create(200,100,&s));
  succeeds(s,o15,&o,"SF-22 oracle 12px");d=capture(s);expect_bbox_near(&c,&d,2,"SF-22 1.5");release(&c);release(&d);
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-23 (guardia, M5): div rojo 100x50 border-width:0.1rem solido negro
  * -> -14 a 1.5 (fisico 2.4 no entero; Cambio 2(b)). Prueba que el
  * chequeo entero de border-width dispara. */
 {const char* p="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;border-width:0.1rem;border-style:solid;border-color:#000000;\"></div></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,setup,&o,"SF-23 setup 1.5");
  fails(s,p,&o,AETHER_ERROR_INTERNAL,"SF-23 0.1rem 1.5");
  OK(aether_surface_destroy(s));s=NULL;}
 /* SF-24 (guardia, n12): <p style="font-size:8px;line-height:0.6rem;">Hi</p>
  * -> -10 a 1.25 y a 1.5 (CSS 9.6; misma regla que SF-20 para el
  * line-height). La B0 lo admite (BF-18): divergencia documentada. */
 {const char* p="<html><body><p style=\"font-size:8px;line-height:0.6rem;\">Hi</p></body></html>";
  const char* setup="<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>";
  OK(aether_surface_create_scaled(200,100,5,&s));
  succeeds(s,setup,&o,"SF-24 setup 1.25");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SF-24 0.6rem 1.25");
  OK(aether_surface_destroy(s));s=NULL;
  OK(aether_surface_create_scaled(200,100,6,&s));
  succeeds(s,setup,&o,"SF-24 setup 1.5");
  fails(s,p,&o,AETHER_ERROR_UNSUPPORTED,"SF-24 0.6rem 1.5");
  OK(aether_surface_destroy(s));s=NULL;}
 OK(aether_surface_create(200,100,&s));
 succeeds(s,"<html><body><div style=\"background-color:#ff0000;width:100px;height:50px;\"></div></body></html>",&o,"final recovery");
 free(regular);free(bold);c=capture(s);save(prefix,"final",&c);release(&c);OK(aether_surface_destroy(s));printf("PASS surface scale frac checks=%u\n",checks);return 0;
}
