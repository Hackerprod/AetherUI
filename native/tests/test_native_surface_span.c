/* Ciclo 22: span inline con estilo de texto por la API publica de superficie.
   Espejo de test_native_surface_text_shadow.c (helpers CHECK/expected/
   pixel/save/capture/fails/succeeds; BGRA en los .bgra y en las
   aserciones) + test_native_surface_scroll_offset.c (render_scroll/
   succeeds_scroll/fails_scroll/sc) + test_native_surface_background_image.c
   (with_red para SP-G17). Superficie 200x100 (plan §2.5); escalas 2 y 1.25
   con aether_surface_create_scaled. Los conteos y anclas son MEDIDOS
   (§4.0e del plan). Total: 49 filas SP (19 exito + 4 escala 2 + 4 escala
   1.25 + 1 scroll + 20 guardias). SP-18 lo decide §4.0e (R-SHADOW-PARENT-S).
   SP-G22 era guardia hasta el ciclo 26 (D3): ahora fila de éxito (row 364).
   SP-SC1 usa el fixture del plan Rev 3 (D1: line-height:40px en el span;
   ver c-implementation-2.md). */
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
/* Ciclo 22: bbox de los pixeles no transparentes en una region; cada borde
   se compara con ±2px (regla de texto del plan §4.0). */
static int frame_bbox(const Saved* s,int x0,int y0,int x1,int y1,int* bx0,int* by0,int* bx1,int* by1){int mnx=x1,mny=y1,mxx=x0-1,mxy=y0-1;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;if(s->pixels[at+3]==0)continue;if(x<mnx)mnx=x;if(x>mxx)mxx=x;if(y<mny)mny=y;if(y>mxy)mxy=y;}*bx0=mnx;*by0=mny;*bx1=mxx;*by1=mxy;return mxx>=x0;}
static void expect_bbox(const Saved* s,int x0,int y0,int x1,int y1,int ex0,int ey0,int ex1,int ey1,const char* label){int bx0,by0,bx1,by1;CHECK(frame_bbox(s,x0,y0,x1,y1,&bx0,&by0,&bx1,&by1));++checks;if(abs(bx0-ex0)>2||abs(by0-ey0)>2||abs(bx1-ex1)>2||abs(by1-ey1)>2){fprintf(stderr,"bbox %s: got (%d,%d)-(%d,%d) expected (%d,%d)-(%d,%d) ±2\n",label,bx0,by0,bx1,by1,ex0,ey0,ex1,ey1);CHECK(0);}}
static aether_status_t render(aether_surface_t s,const char* html,const aether_html_ltr_options* o){return aether_surface_render_html_ltr(s,html,strlen(html),o);}
static void fails(aether_surface_t s,const char* html,const aether_html_ltr_options* o,aether_status_t want,const char* label){Saved before=capture(s);expected(render(s,html,o),want,label);unchanged(s,&before);release(&before);}
static void succeeds(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const char* label){uint64_t seq=sequence_or_zero(s);expected(render(s,html,o),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}
/* Ciclo 18: render por la API nueva con offsets por ordinal. */
static aether_status_t render_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n){return aether_surface_render_html_ltr_with_scroll(s,html,strlen(html),o,scrolls,n);}
static void succeeds_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n,const char* label){uint64_t seq=sequence_or_zero(s);expected(render_scroll(s,html,o,scrolls,n),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}
static void fails_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n,aether_status_t want,const char* label){Saved before=capture(s);expected(render_scroll(s,html,o,scrolls,n),want,label);unchanged(s,&before);release(&before);}
static aether_scroll_container_offset_t sc(uint32_t ord,double x,double y){aether_scroll_container_offset_t o;o.container_ordinal=ord;o.x=x;o.y=y;return o;}
/* Ciclo 22: total + rojo + bbox de una fila de exito en una sola llamada. */
static const char* g_prefix;
static void row(aether_surface_t s,const char* html,const aether_html_ltr_options* o,int total,int red,int x0,int y0,int x1,int y1,const char* label){Saved c;succeeds(s,html,o,label);c=capture(s);expect_count(&c,0,0,(int)c.i.width,(int)c.i.height,total,label);expect_red(&c,0,0,(int)c.i.width,(int)c.i.height,red,label);expect_bbox(&c,0,0,(int)c.i.width,(int)c.i.height,x0,y0,x1,y1,label);save(g_prefix,label,&c);release(&c);}
static aether_html_ltr_image_v1 red1_image={"red1.png",kRed1Png,sizeof(kRed1Png)};

int main(int argc,char** argv){
 size_t regular_size,bold_size;uint8_t* regular;uint8_t* bold;aether_surface_t s=NULL,s2=NULL,s125=NULL;aether_html_ltr_options o,with_red;const char* prefix;Saved c;
 CHECK(argc==4);prefix=argv[3];g_prefix=prefix;regular=read_file(argv[1],&regular_size);bold=read_file(argv[2],&bold_size);
 memset(&o,0,sizeof(o));o.struct_size=sizeof(o);o.profile=AETHER_HTML_LTR_PROFILE_1;o.regular_font=regular;o.regular_font_size=regular_size;o.bold_font=bold;o.bold_font_size=bold_size;
 CHECK(aether_abi_version()==AETHER_ABI_VERSION_CURRENT&&AETHER_ABI_VERSION_GET_MINOR(aether_abi_version())==39);CHECK(aether_html_ltr_options_size()==sizeof(o));CHECK(sizeof(o)==72);CHECK(offsetof(aether_html_ltr_options,images)==56);
 with_red=o;with_red.images=&red1_image;with_red.image_count=1;
 OK(aether_surface_create(200,100,&s));
 OK(aether_surface_create_scaled(200,100,8,&s2));
 OK(aether_surface_create_scaled(200,100,5,&s125));
 /* SP-1..SP-17 (§2.1, escala 1; gemelos de §0.5, MEDIDOS en §4.0e). */
 row(s,"<html><body><p>ab<span>cd</span></p></body></html>",&o,254,0,0,5,37,17,"SP-1");
 row(s,"<html><body><p>ab<span style=\"color:#ff0000;\">cd</span></p></body></html>",&o,254,9,0,5,37,17,"SP-2");
 row(s,"<html><body><p>ab<span style=\"font-size:20px;\">cd</span></p></body></html>",&o,298,0,0,3,41,19,"SP-3");
 row(s,"<html><body><p>ab<span style=\"font-weight:700;\">cd</span></p></body></html>",&o,301,0,0,5,39,17,"SP-4");
 row(s,"<html><body><p>ab<span>cd<span>ef</span>gh</span></p></body></html>",&o,501,0,0,5,73,20,"SP-5");
 row(s,"<html><body><div><span>cd</span></div></body></html>",&o,118,0,0,5,17,17,"SP-6");
 row(s,"<html><body><h1>ab<span>cd</span></h1></body></html>",&o,254,0,0,5,37,17,"SP-7");
 row(s,"<html><body><h1>ab<span style=\"color:#ff0000;\">cd</span></h1></body></html>",&o,254,9,0,5,37,17,"SP-8");
 row(s,"<html><body><p>ab<span></span>cd</p></body></html>",&o,254,0,0,5,37,17,"SP-9");
 row(s,"<html><body><p>ab<span style=\"line-height:32px;\">cd</span></p></body></html>",&o,254,0,0,9,37,21,"SP-10");
 row(s,"<html><body><p style=\"font-size:20px;\">ab<span style=\"font-size:2em;line-height:48px;\">cd</span>ef</p></body></html>",&o,873,0,1,7,92,38,"SP-11");
 row(s,"<html><body><p style=\"font-size:20px;line-height:48px;\">ab<span style=\"font-size:2em;\">cd</span>ef</p></body></html>",&o,873,0,1,7,92,38,"SP-12");
 row(s,"<html><body><p>ab<span style=\"font-size:1rem;\">cd</span></p></body></html>",&o,254,0,0,5,37,17,"SP-13");
 row(s,"<html><body><p>ab<span>caf\xc3\xa9</span></p></body></html>",&o,364,0,0,4,53,17,"SP-14");
 row(s,"<html><body><p>ab<span style=\"color:#ff0000;\">cd<span style=\"font-size:20px;\">ef</span>gh</span>ij</p></body></html>",&o,623,63,0,3,85,22,"SP-15");
 row(s,"<html><body><p>ab<span style=\"background-color:transparent;\">cd</span></p></body></html>",&o,254,0,0,5,37,17,"SP-16");
 row(s,"<html><body><p>ab<span style=\"opacity:1;\">cd</span></p></body></html>",&o,254,0,0,5,37,17,"SP-17");
 /* SP-18 (§2.1, C5): sombra heredada del p. §4.0e R-SHADOW-PARENT-S
  * midio salida (a): rc=0 con total/rojo/bbox iguales al gemelo sin
  * span (586/14, (0..56,5..19)) — fila de exito con esos valores. La
  * divergencia con B0 (que rechaza con (-14,5,7), BP-G14) se documenta
  * como item nuevo del pool (§6 de c-implementation.md). */
 row(s,"<html><body><p style=\"text-shadow:2px 2px 0 #ff0000;\">ab<span>cd</span>ef</p></body></html>",&o,586,14,0,5,56,19,"SP-18");
 /* SP-S1..SP-S4 (§2.2, escala 2). */
 row(s2,"<html><body><p>ab<span>cd</span></p></body></html>",&o,771,0,1,10,74,35,"SP-S1");
 row(s2,"<html><body><p>ab<span style=\"color:#ff0000;\">cd</span></p></body></html>",&o,771,127,1,10,74,35,"SP-S2");
 row(s2,"<html><body><p>ab<span style=\"font-size:20px;\">cd</span></p></body></html>",&o,955,0,1,7,83,38,"SP-S3");
 row(s2,"<html><body><p>ab<span style=\"font-weight:700;\">cd</span></p></body></html>",&o,984,0,1,10,79,35,"SP-S4");
 /* SP-F1..SP-F4 (§2.2, escala 1.25). */
 row(s125,"<html><body><p>ab<span>cd</span></p></body></html>",&o,350,0,1,6,46,22,"SP-F1");
 row(s125,"<html><body><p>ab<span style=\"color:#ff0000;\">cd</span></p></body></html>",&o,350,27,1,6,46,22,"SP-F2");
 row(s125,"<html><body><p>ab<span style=\"font-size:20px;\">cd</span></p></body></html>",&o,425,0,1,4,52,24,"SP-F3");
 fails(s125,"<html><body><p>ab<span style=\"font-size:0.6rem;\">cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-F4");
 /* SP-SC1 (§2.3, scroll; fixture del plan Rev 3 con line-height:40px en
  * el span, D1). Anclas del thumb MEDIDAS en §4.0e (R-SC1-FIX): banda
  * y1..y72 a offset 0, y27..y98 a offset 36, thumb x=194..197; el ancla
  * de borde es px(194,0) (D2: la columna 196 es el interior del thumb,
  * (64,64,64,128) en y=0 por el radio de esquina). */
 {const char* page="<html><body><div style=\"overflow-y:scroll;height:100px;\"><p>aa</p><p>bb</p><p>cc<span style=\"font-size:40px;line-height:40px;\">dd</span>ee</p><p>dd</p><p>ee</p></div></body></html>";
  const char* ctrl="<html><body><div style=\"overflow-y:scroll;height:100px;\"><p>aa</p><p>bb</p><p>cc<span style=\"font-size:16px;\">dd</span>ee</p><p>dd</p><p>ee</p></div></body></html>";
  const aether_scroll_container_offset_t v0[1]={sc(0,0,0)};
  const aether_scroll_container_offset_t v36[1]={sc(0,0,36)};
  const aether_scroll_container_offset_t v37[1]={sc(0,0,37)};
  const aether_scroll_container_offset_t v20[1]={sc(0,0,20)};
  const aether_scroll_container_offset_t v21[1]={sc(0,0,21)};
  succeeds_scroll(s,page,&o,v0,1,"SP-SC1a offset 0");c=capture(s);pixel(&c,196,50,70,70,70,140);pixel(&c,194,0,22,22,22,44);save(prefix,"sp-sc1a",&c);release(&c);
  succeeds_scroll(s,page,&o,v36,1,"SP-SC1b offset 36");c=capture(s);pixel(&c,196,50,70,70,70,140);pixel(&c,196,0,0,0,0,0);save(prefix,"sp-sc1b",&c);release(&c);
  fails_scroll(s,page,&o,v37,1,AETHER_ERROR_INTERNAL,"SP-SC1c offset 37");
  succeeds_scroll(s,ctrl,&o,v20,1,"SP-SC1d control offset 20");c=capture(s);save(prefix,"sp-sc1d",&c);release(&c);
  fails_scroll(s,ctrl,&o,v21,1,AETHER_ERROR_INTERNAL,"SP-SC1d control offset 21");}
 /* SP-G2..SP-G21 (§2.4, guardias; todas -10 salvo G11 —`row` 298 desde el ciclo 24— y G18/G20 -11).
    SP-G22 era guardia hasta el ciclo 26 (D3): ahora fila de éxito
    (row 364, §2.1 del ciclo 26). */
 /* Ciclo 23 (Cambio 9): SP-G1 (span italic) BORRADA — la italica se admite (IT-3). */
 fails(s,"<html><body><p>ab<span style=\"background-color:#0000ff;\">cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G2");
 fails(s,"<html><body><p>ab<span style=\"text-shadow:2px 2px 0 #ff0000;\">cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G3");
 fails(s,"<html><body><p>ab<span style=\"box-shadow:2px 2px 0 #ff0000;\">cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G4");
 fails(s,"<html><body><p>ab<span style=\"display:block;\">cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G5");
 fails(s,"<html><body><p>ab<span style=\"transform:translate(10px,0);\">cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G6");
 fails(s,"<html><body><p>ab<span style=\"opacity:0.5;\">cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G7");
 fails(s,"<html><body><p>ab<span style=\"position:absolute;\">cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G8");
 fails(s,"<html><body><p>ab<span style=\"width:10px;\">cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G9");
 fails(s,"<html><body><p>ab<span style=\"padding:1px;\">cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G10");
 row(s,"<html><body><p>ab<span style=\"text-transform:uppercase;\">cd</span></p></body></html>",&o,298,0,0,5,42,17,"SP-G11");
 fails(s,"<html><body><p>ab<span style=\"white-space:normal;\">cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G12");
 fails(s,"<html><body><p style=\"font-size:20px;\">ab<span style=\"font-size:2em;\">cd</span>ef</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G13");
 fails(s,"<html><body><div>ab<span>cd</span>ef</div></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G14");
 fails(s,"<html><body>ab<span>cd</span>ef</body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G15");
 fails(s,"<html><body><p>ab<span><div>cd</div></span>ef</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G16");
 fails(s,"<html><body><p>ab<span><img src=\"red1.png\" style=\"width:10px;height:10px;\"></span>ef</p></body></html>",&with_red,AETHER_ERROR_UNSUPPORTED,"SP-G17");
 {char p14[8192];int n=snprintf(p14,sizeof(p14),"<html><body><p>");for(int k=0;k<14;++k)n+=snprintf(p14+n,sizeof(p14)-(size_t)n,"<span>");n+=snprintf(p14+n,sizeof(p14)-(size_t)n,"ab");for(int k=0;k<14;++k)n+=snprintf(p14+n,sizeof(p14)-(size_t)n,"</span>");(void)snprintf(p14+n,sizeof(p14)-(size_t)n,"</p></body></html>");
  fails(s,p14,&o,AETHER_ERROR_LIMIT_EXCEEDED,"SP-G18");}
 fails(s,"<html><body><p>ab<span style=\"font-size:0.1rem;\">cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G19");
 fails(s,"<html><body><p>ab<span style=\"font-size:4rem;\">cd</span></p></body></html>",&o,AETHER_ERROR_LIMIT_EXCEEDED,"SP-G20");
 fails(s,"<html><body><p>ab<span> </span>cd</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"SP-G21");
 row(s,"<html><body><p>ab <span>cd</span> ef</p></body></html>",&o,364,0,0,5,64,17,"SP-G22");
 succeeds(s,"<html><body><p>ab<span>cd</span></p></body></html>",&o,"final recovery");
 free(regular);free(bold);c=capture(s);save(prefix,"final",&c);release(&c);OK(aether_surface_destroy(s));OK(aether_surface_destroy(s2));OK(aether_surface_destroy(s125));printf("PASS surface span checks=%u\n",checks);return 0;
}
