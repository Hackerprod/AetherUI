/* Ciclo 25: text-transform:capitalize por la API publica de superficie.
   Espejo de test_native_surface_text_transform.c (ciclo 24): mismos helpers
   CHECK/expected/pixel/save/capture/fails/succeeds; BGRA en los .bgra y en
   las aserciones; escalas 2 y 1.25 con aether_surface_create_scaled;
   controles con perfil 2; scroll con succeeds_scroll/fails_scroll/sc;
   identical para CP-S11 (memcmp de frame, C2 Rev 2). Superficie 200x100
   (plan §2). Los conteos y anclas son MEDIDOS (§4.0e del plan Rev 2: R-TWIN
   con criterio gemelo byte-identico contra el literal transformado).
   Total: 37 filas CP-S (26 del ciclo 25 + 11 nuevas del ciclo 26, Cambio 3
   Rev 3: CP-S3c, CP-S3s, D-ADM1..D-ADM8 y CP-G6; literales DOM tal cual,
   sin espacio fantasma en la frontera del span). CP-SC1: scroll de raiz (ordinal 0),
   linea de 40 `a` con text-transform:capitalize en `p`; thumb horizontal
   y=95..96, color (70,70,70,140), medido por escaneo de las filas
   y=95..96 (C11); solo offsets enteros (C10). */
#include <aether/aether.h>
#include <aether/aether_b0_source.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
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
/* Ciclo 23: frame byte-identico entre dos fixtures (TT-17/TT-G8). */
static void identical(aether_surface_t s,const char* html_a,const char* html_b,const aether_html_ltr_options* o,int total,const char* label){Saved a,b;succeeds(s,html_a,o,label);a=capture(s);succeeds(s,html_b,o,label);b=capture(s);++checks;if(a.i.byte_count!=b.i.byte_count||memcmp(a.pixels,b.pixels,(size_t)a.i.byte_count)!=0){fprintf(stderr,"identical %s: frames differ (byte_count %llu vs %llu)\n",label,(unsigned long long)a.i.byte_count,(unsigned long long)b.i.byte_count);CHECK(0);}expect_count(&b,0,0,(int)b.i.width,(int)b.i.height,total,label);save(g_prefix,label,&b);release(&a);release(&b);}
/* Ciclo 24 (TT-SC1): banda del thumb horizontal en las filas y=95..96
   (C11): pixeles con el color exacto del thumb (70,70,70,140); la banda
   es el min/max x en ambas filas. */
static void expect_thumb_band(const Saved* s,int ex0,int ex1,const char* label){int mnx=s->i.width,mxx=-1;for(int y=95;y<=96;++y)for(int x=0;x<s->i.width;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;const uint8_t* p=s->pixels+at;if(p[0]==70&&p[1]==70&&p[2]==70&&p[3]==140){if(x<mnx)mnx=x;if(x>mxx)mxx=x;}}++checks;if(mnx!=ex0||mxx!=ex1){fprintf(stderr,"thumb %s: got x%d..x%d expected x%d..x%d\n",label,mnx,mxx,ex0,ex1);CHECK(0);}}

int main(int argc,char** argv){
 size_t regular_size,bold_size;uint8_t* regular;uint8_t* bold;aether_surface_t s=NULL,s2=NULL,s125=NULL;aether_html_ltr_options o,p2;const char* prefix;Saved c;
 CHECK(argc==4);prefix=argv[3];g_prefix=prefix;regular=read_file(argv[1],&regular_size);bold=read_file(argv[2],&bold_size);
 memset(&o,0,sizeof(o));o.struct_size=sizeof(o);o.profile=AETHER_HTML_LTR_PROFILE_1;o.regular_font=regular;o.regular_font_size=regular_size;o.bold_font=bold;o.bold_font_size=bold_size;
 p2=o;p2.profile=AETHER_HTML_LTR_PROFILE_STATIC_CONTROLS_2;
 CHECK(aether_abi_version()==AETHER_ABI_VERSION_CURRENT&&AETHER_ABI_VERSION_GET_MINOR(aether_abi_version())==39);CHECK(aether_html_ltr_options_size()==sizeof(o));CHECK(sizeof(o)==72);CHECK(offsetof(aether_html_ltr_options,images)==56);
 OK(aether_surface_create(200,100,&s));
 OK(aether_surface_create_scaled(200,100,8,&s2));
 OK(aether_surface_create_scaled(200,100,5,&s125));
 /* Control: <p>abcd</p> total 254 bbox (0..37,5..17). */
 row(s,"<html><body><p>abcd</p></body></html>",&o,254,0,0,5,37,17,"CP-S0");
 /* CP-S1..CP-S17 (§2.1, escala 1; gemelos de §0, MEDIDOS en §4.0e).
  * CP-S11 va por memcmp (identical), no por row() (C2 Rev 2). */
 row(s,"<html><body><p style=\"text-transform:capitalize;\">ab cd ef</p></body></html>",&o,391,0,0,5,68,17,"CP-S1");
 row(s,"<html><body><p style=\"text-transform:capitalize;\">ab<span>cd</span>ef</p></body></html>",&o,367,0,0,5,55,17,"CP-S2");
 row(s,"<html><body><p style=\"text-transform:capitalize;\">ab <span style=\"text-transform:none;\">cd</span> ef gh</p></body></html>",&o,534,0,0,5,92,17,"CP-S3");
 row(s,"<html><body><p style=\"text-transform:capitalize;\">AB CD EF</p></body></html>",&o,446,0,0,5,73,17,"CP-S4");
 row(s,"<html><body><h1 style=\"text-transform:capitalize;\">ab cd</h1></body></html>",&o,283,0,0,5,46,17,"CP-S5");
 row(s,"<html><body><div style=\"text-transform:capitalize;\"><p>ab cd</p></div></body></html>",&o,283,0,0,5,46,17,"CP-S6");
 row(s,"<html><body><p style=\"font-style:italic;text-transform:capitalize;\">ab cd</p></body></html>",&o,286,0,0,5,48,17,"CP-S7");
 row(s,"<html><body><p style=\"text-transform:capitalize;\">caf\xc3\xa9 au lait</p></body></html>",&o,576,0,0,4,96,17,"CP-S8");
 row(s,"<html><body><p style=\"text-transform:capitalize;\">ab-cd ef_gh</p></body></html>",&o,563,0,0,5,93,21,"CP-S9");
 row(s,"<html><body><p style=\"text-transform:capitalize;\">abcdef</p></body></html>",&o,367,0,0,5,55,17,"CP-S10");
 identical(s,"<html><body><p style=\"text-transform:capitalize;\">ab<span style=\"text-transform:uppercase;\">cd</span>ef</p></body></html>","<html><body><p>AbCDef</p></body></html>",&o,406,"CP-S11");
 row(s,"<html><body><p style=\"text-transform:capitalize;\">ab<span style=\"text-transform:lowercase;\">CD</span>ef</p></body></html>",&o,367,0,0,5,55,17,"CP-S12");
 row(s,"<html><body><p style=\"text-transform:capitalize;\">ab<span style=\"text-transform:capitalize;\">cd ef</span>gh</p></body></html>",&o,521,0,0,5,79,20,"CP-S13");
 row(s,"<html><body><p style=\"text-transform:capitalize;\">ab<span>cd</span> <span>ef</span>gh</p></body></html>",&o,521,0,0,5,79,20,"CP-S14");
 row(s,"<html><body><div style=\"text-transform:capitalize;\"><p>ab cd</p><p>ef gh</p></div></body></html>",&o,561,0,0,5,46,41,"CP-S15");
 row(s,"<html><body><p style=\"text-transform:capitalize;\">ab<span>cd<span>ef</span>gh</span>ij</p></body></html>",&o,584,0,0,5,83,20,"CP-S16");
 row(s,"<html><body><p style=\"text-transform:capitalize;\">ab1 cd2</p></body></html>",&o,403,0,0,5,66,17,"CP-S17");
 /* Ciclo 26 (Cambio 3, Rev 3, §2.1/§2.3): admision y atribucion de texto.
  * Literales DOM tal cual, sin espacio fantasma en la frontera del span;
  * CP-S3c = 383 (no 391) y D-ADM8 por identical vs "abcd efgh" 507. */
 identical(s,"<html><body><p style=\"text-transform:capitalize;\">ab<span>cd</span> ef</p></body></html>","<html><body><p>Abcd Ef</p></body></html>",&o,383,"CP-S3c");
 identical(s,"<html><body><p>ab <span>cd</span> ef</p></body></html>","<html><body><p>ab cd ef</p></body></html>",&o,364,"CP-S3s");
 identical(s,"<html><body><p>ab <span>cd</span> ef gh</p></body></html>","<html><body><p>ab cd ef gh</p></body></html>",&o,508,"D-ADM1");
 fails(s,"<html><body><p><span>ab</span> cd</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"D-ADM2");
 fails(s,"<html><body><p><span>ab</span> <span>cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"D-ADM3");
 identical(s,"<html><body><p>ab <span>cd</span>ef</p></body></html>","<html><body><p>ab cdef</p></body></html>",&o,361,"D-ADM4");
 fails(s,"<html><body><p>ab <span>cd</span></p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"D-ADM5");
 identical(s,"<html><body><p>ab<span>cd</span>  ef</p></body></html>","<html><body><p>abcd ef</p></body></html>",&o,364,"D-ADM6");
 identical(s,"<html><body><p>ab <span>cd</span>  ef</p></body></html>","<html><body><p>ab cd ef</p></body></html>",&o,364,"D-ADM7");
 identical(s,"<html><body><p>ab<span>cd</span> <span>ef</span>gh</p></body></html>","<html><body><p>abcd efgh</p></body></html>",&o,507,"D-ADM8");
 /* CP-S18/CP-S19 (§2.2, escalas 2 y 1.25). */
 row(s2,"<html><body><p style=\"text-transform:capitalize;\">ab cd ef</p></body></html>",&o,1281,0,0,10,137,35,"CP-S18");
 row(s125,"<html><body><p style=\"text-transform:capitalize;\">ab cd ef</p></body></html>",&o,569,0,0,6,85,22,"CP-S19");
 /* CP-S20/CP-S21/CP-S22 (§2.2, controles, perfil 2). */
 row(s,"<html><body><input type=\"text\" value=\"ab cd\" style=\"text-transform:capitalize;\"></body></html>",&p2,283,0,0,5,46,17,"CP-S20");
 row(s,"<html><body><input type=\"text\" placeholder=\"ab cd\" style=\"text-transform:capitalize;\"></body></html>",&p2,283,0,0,5,46,17,"CP-S21");
 row(s,"<html><body><button type=\"button\" style=\"text-transform:capitalize;\">ab cd</button></body></html>",&p2,283,0,0,5,46,17,"CP-S22");
 /* CP-SC1 (§2.2, scroll de raiz ordinal 0, linea de 40 `a`; totales y
  * thumb MEDIDOS en R-SC1; solo offsets enteros, C10). */
 {const char* page="<html><body><p style=\"text-transform:capitalize;\">aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa</p></body></html>";
  const char* low="<html><body><p>aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa</p></body></html>";
  const aether_scroll_container_offset_t v0[1]={sc(0,0,0)};
  const aether_scroll_container_offset_t v200[1]={sc(0,200,0)};
  const aether_scroll_container_offset_t v300[1]={sc(0,300,0)};
  succeeds_scroll(s,page,&o,v0,1,"CP-SC1 offset 0");c=capture(s);expect_count(&c,0,0,(int)c.i.width,(int)c.i.height,1701,"CP-SC1 offset 0");expect_thumb_band(&c,1,100,"CP-SC1 offset 0");pixel(&c,50,95,70,70,70,140);pixel(&c,150,95,0,0,0,0);save(prefix,"cp-sc1a",&c);release(&c);
  fails_scroll(s,page,&o,v200,1,AETHER_ERROR_INTERNAL,"CP-SC1 offset 200");
  fails_scroll(s,page,&o,v300,1,AETHER_ERROR_INTERNAL,"CP-SC1 offset 300");
  succeeds_scroll(s,low,&o,v0,1,"CP-SC1 low offset 0");c=capture(s);expect_count(&c,0,0,(int)c.i.width,(int)c.i.height,1693,"CP-SC1 low offset 0");expect_thumb_band(&c,1,100,"CP-SC1 low offset 0");save(prefix,"cp-sc1c",&c);release(&c);
  fails_scroll(s,low,&o,v200,1,AETHER_ERROR_INTERNAL,"CP-SC1 low offset 200");
 }
 /* CP-G1..CP-G5 (§2.3, guardias). */
 fails(s,"<html><body><p style=\"text-transform:CAPITALIZE;\">abcd</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"CP-G1");
 fails(s,"<html><body><p style=\"text-transform:Capitalize;\">abcd</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"CP-G2");
 fails(s,"<html><body><p style=\"text-transform:capitalize;\">ab\tcd\nef</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"CP-G3");
 fails(s,"<html><body><p style=\"text-transform:capitalize;\">ab  cd</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"CP-G4");
 fails(s,"<html><body><p style=\"text-transform:capitalize;\"> ab cd</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"CP-G5");
 fails(s,"<html><body><p style=\"text-transform:capitalize;\">ab </p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"CP-G6");
 fprintf(stderr,"native-surface-text-capitalize: 37 filas CP-S PASS\n");
 return 0;
}
