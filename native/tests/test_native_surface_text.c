/* Ciclo 23: italicas (font-style: italic / oblique / normal) por la API
   publica de superficie. Espejo de test_native_surface_span.c (helpers
   CHECK/expected/pixel/save/capture/fails/succeeds; BGRA en los .bgra y en
   las aserciones) + test_native_surface_scroll_offset.c (render_scroll/
   succeeds_scroll/fails_scroll/sc). Superficie 200x100 (plan §2); escalas
   2 y 1.25 con aether_surface_create_scaled. Los conteos y anclas son
   MEDIDOS (§4.0e del plan Rev 3: R-TWIN con la banda ±20/±30/±18, D2
   top escala 2 = control+5, total 798; SHIFT125 = 3). Total: 24 filas IT
   (10 exito + 1 escala 2 + 1 escala 1.25 + 1 scroll + 11 guardias).
   IT-5/IT-7/IT-G8 usan comparacion de frame completo (byte-identico,
   memcmp como unchanged() en el test de span). Las filas de exito
   pinnean ademas top-row-left y base-row-left EXACTOS (helper
   top_base_edges, misma logica que row_edges de probe-plan23.cpp):
   el top desplaza SHIFT y la base no se mueve (§0.5.2-3). */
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
/* Ciclo 23 (§2.7): borde izquierdo de tinta de la fila superior (y=y0) y
   de la fila inferior (y=y1). EXACTOS (sin la tolerancia ±2 de
   expect_bbox, que se tragaría un SHIFT16=2). Misma lógica que row_edges
   de probe-plan23.cpp. */
static void top_base_edges(const Saved* s,int* top_left,int* base_left){int y0=-1,y1=-1;for(int y=0;y<s->i.height;++y)for(int x=0;x<s->i.width;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;if(s->pixels[at+3]!=0){if(y0<0)y0=y;y1=y;}}CHECK(y0>=0);*top_left=-1;for(int x=0;x<s->i.width;++x){size_t at=(size_t)y0*(size_t)s->i.stride+(size_t)x*4;if(s->pixels[at+3]!=0){*top_left=x;break;}}*base_left=-1;for(int x=0;x<s->i.width;++x){size_t at=(size_t)y1*(size_t)s->i.stride+(size_t)x*4;if(s->pixels[at+3]!=0){*base_left=x;break;}}CHECK(*top_left>=0&&*base_left>=0);}
static void expect_top_base(const Saved* s,int top,int base,const char* label){int tl,bl;top_base_edges(s,&tl,&bl);++checks;if(tl!=top||bl!=base){fprintf(stderr,"top/base %s: got top=%d base=%d expected top=%d base=%d\n",label,tl,bl,top,base);CHECK(0);}}
/* Ciclo 23: clusters de tinta de la fila superior (runs separados por
   >=1 px vacio). Para IT-3/IB-3: el cluster central es la `d` del run
   `cd`; para IT-4/IB-4: el cluster central del mixto va 2 px a la
   izquierda del gemelo todo-italico. Misma lógica que top_clusters_px
   de probe-c23.cpp. */
static int top_clusters(const Saved* s,int c0a,int c0b,int c1a,int c1b,int c2a,int c2b,const char* label){int y0=-1;for(int y=0;y<s->i.height&&y0<0;++y)for(int x=0;x<s->i.width;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;if(s->pixels[at+3]!=0){y0=y;break;}}CHECK(y0>=0);int got[3][2];int n=0;int start=-1;for(int x=0;x<=s->i.width;++x){int ink=0;if(x<s->i.width){size_t at=(size_t)y0*(size_t)s->i.stride+(size_t)x*4;ink=s->pixels[at+3]!=0;}if(ink&&start<0)start=x;if(!ink&&start>=0){if(n<3){got[n][0]=start;got[n][1]=x-1;}++n;start=-1;}}++checks;if(n!=3||got[0][0]!=c0a||got[0][1]!=c0b||got[1][0]!=c1a||got[1][1]!=c1b||got[2][0]!=c2a||got[2][1]!=c2b){fprintf(stderr,"clusters %s: got n=%d [(%d,%d),(%d,%d),(%d,%d)] expected [(%d,%d),(%d,%d),(%d,%d)]\n",label,n,got[0][0],got[0][1],got[1][0],got[1][1],got[2][0],got[2][1],c0a,c0b,c1a,c1b,c2a,c2b);CHECK(0);}return n;}
static aether_status_t render(aether_surface_t s,const char* html,const aether_html_ltr_options* o){return aether_surface_render_html_ltr(s,html,strlen(html),o);}
static void fails(aether_surface_t s,const char* html,const aether_html_ltr_options* o,aether_status_t want,const char* label){Saved before=capture(s);expected(render(s,html,o),want,label);unchanged(s,&before);release(&before);}
static void succeeds(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const char* label){uint64_t seq=sequence_or_zero(s);expected(render(s,html,o),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}
/* Ciclo 18: render por la API nueva con offsets por ordinal. */
static aether_status_t render_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n){return aether_surface_render_html_ltr_with_scroll(s,html,strlen(html),o,scrolls,n);}
static void succeeds_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n,const char* label){uint64_t seq=sequence_or_zero(s);expected(render_scroll(s,html,o,scrolls,n),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}
static void fails_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n,aether_status_t want,const char* label){Saved before=capture(s);expected(render_scroll(s,html,o,scrolls,n),want,label);unchanged(s,&before);release(&before);}
static aether_scroll_container_offset_t sc(uint32_t ord,double x,double y){aether_scroll_container_offset_t o;o.container_ordinal=ord;o.x=x;o.y=y;return o;}
/* Ciclo 23: total + rojo + bbox + top/base de una fila de exito en una
   sola llamada. Los literales de total son los MEDIDOS en R-TWIN (§4.0e);
   el plan acepta la fila si el total esta dentro de la banda de fase
   (±20 esc.1 / ±30 esc.2 / ±18 a 1.25) — el test assertiona el exacto. */
static const char* g_prefix;
static void row_tb(aether_surface_t s,const char* html,const aether_html_ltr_options* o,int total,int red,int x0,int y0,int x1,int y1,int top,int base,const char* label){Saved c;succeeds(s,html,o,label);c=capture(s);expect_count(&c,0,0,(int)c.i.width,(int)c.i.height,total,label);expect_red(&c,0,0,(int)c.i.width,(int)c.i.height,red,label);expect_bbox(&c,0,0,(int)c.i.width,(int)c.i.height,x0,y0,x1,y1,label);expect_top_base(&c,top,base,label);save(g_prefix,label,&c);release(&c);}
/* Ciclo 23: frame byte-identico entre dos fixtures (IT-5/IT-7/IT-G8).
   Renderiza A, captura, renderiza B, captura; compara byte_count y
   memcmp. El total es el literal de la fila (medido en R-TWIN). */
static void identical(aether_surface_t s,const char* html_a,const char* html_b,const aether_html_ltr_options* o,int total,const char* label){Saved a,b;succeeds(s,html_a,o,label);a=capture(s);succeeds(s,html_b,o,label);b=capture(s);++checks;if(a.i.byte_count!=b.i.byte_count||memcmp(a.pixels,b.pixels,(size_t)a.i.byte_count)!=0){fprintf(stderr,"identical %s: frames differ (byte_count %llu vs %llu)\n",label,(unsigned long long)a.i.byte_count,(unsigned long long)b.i.byte_count);CHECK(0);}expect_count(&b,0,0,(int)b.i.width,(int)b.i.height,total,label);save(g_prefix,label,&b);release(&a);release(&b);}

int main(int argc,char** argv){
 size_t regular_size,bold_size;uint8_t* regular;uint8_t* bold;aether_surface_t s=NULL,s2=NULL,s125=NULL;aether_html_ltr_options o;const char* prefix;Saved c;
 CHECK(argc==4);prefix=argv[3];g_prefix=prefix;regular=read_file(argv[1],&regular_size);bold=read_file(argv[2],&bold_size);
 memset(&o,0,sizeof(o));o.struct_size=sizeof(o);o.profile=AETHER_HTML_LTR_PROFILE_1;o.regular_font=regular;o.regular_font_size=regular_size;o.bold_font=bold;o.bold_font_size=bold_size;
 CHECK(aether_abi_version()==AETHER_ABI_VERSION_CURRENT&&AETHER_ABI_VERSION_GET_MINOR(aether_abi_version())==39);CHECK(aether_html_ltr_options_size()==sizeof(o));CHECK(sizeof(o)==72);CHECK(offsetof(aether_html_ltr_options,images)==56);
 OK(aether_surface_create(200,100,&s));
 OK(aether_surface_create_scaled(200,100,8,&s2));
 OK(aether_surface_create_scaled(200,100,5,&s125));
 /* IT-1..IT-10 (§2.1, escala 1; gemelos de §0.5, MEDIDOS en §4.0e).
  * Control: <p>abcd</p> total 254 bbox (0..37,5..17) top 11 base 1. */
 row_tb(s,"<html><body><p style=\"font-style:italic;\">abcd</p></body></html>",&o,259,0,1,5,39,17,13,1,"IT-1");
 row_tb(s,"<html><body><p style=\"font-style:italic;\">H</p></body></html>",&o,80,0,1,5,12,17,3,1,"IT-2");
 {succeeds(s,"<html><body><p>ab<span style=\"font-style:italic;\">cd</span>ef</p></body></html>",&o,"IT-3");c=capture(s);expect_count(&c,0,0,(int)c.i.width,(int)c.i.height,361,"IT-3");expect_red(&c,0,0,(int)c.i.width,(int)c.i.height,0,"IT-3");expect_bbox(&c,0,0,(int)c.i.width,(int)c.i.height,0,5,54,17,"IT-3");top_clusters(&c,11,12,38,39,51,54,"IT-3");save(prefix,"IT-3",&c);release(&c);}
 {succeeds(s,"<html><body><p style=\"font-style:italic;\">ab<span style=\"font-style:normal;\">cd</span>ef</p></body></html>",&o,"IT-4");c=capture(s);expect_count(&c,0,0,(int)c.i.width,(int)c.i.height,366,"IT-4");expect_red(&c,0,0,(int)c.i.width,(int)c.i.height,0,"IT-4");expect_bbox(&c,0,0,(int)c.i.width,(int)c.i.height,1,5,57,17,"IT-4");top_clusters(&c,13,15,36,37,53,57,"IT-4");save(prefix,"IT-4",&c);release(&c);}
 identical(s,"<html><body><p style=\"font-style:italic;\">abcd</p></body></html>","<html><body><p style=\"font-style:oblique;\">abcd</p></body></html>",&o,259,"IT-5");
 row_tb(s,"<html><body><h1 style=\"font-style:italic;\">abcd</h1></body></html>",&o,259,0,1,5,39,17,13,1,"IT-6a");
 row_tb(s,"<html><body><div style=\"font-style:italic;\"><p>abcd</p></div></body></html>",&o,259,0,1,5,39,17,13,1,"IT-6b");
 row_tb(s,"<html><body style=\"font-style:italic;\"><p>abcd</p></body></html>",&o,259,0,1,5,39,17,13,1,"IT-6c");
 identical(s,"<html><body><p>abcd</p></body></html>","<html><body><p style=\"font-style:normal;\">abcd</p></body></html>",&o,254,"IT-7");
 row_tb(s,"<html><body><p style=\"font-style:italic;font-weight:700;\">abcd</p></body></html>",&o,356,0,1,5,44,17,14,1,"IT-8");
 row_tb(s,"<html><body><p style=\"font-style:italic;color:#ff0000;\">abcd</p></body></html>",&o,259,17,1,5,39,17,13,1,"IT-9");
 row_tb(s,"<html><body><p style=\"font-style:italic;font-size:20px;\">abcd</p></body></html>",&o,366,0,1,3,49,19,17,3,"IT-10");
 /* IT-S2 (§2.2, escala 2; D2: top = control esc.2 + 5, total 798). */
 row_tb(s2,"<html><body><p style=\"font-style:italic;\">abcd</p></body></html>",&o,798,0,2,10,79,35,27,5,"IT-S2");
 /* IT-S125 (§2.2, escala 1.25; SHIFT125 = 3). */
 row_tb(s125,"<html><body><p style=\"font-style:italic;\">abcd</p></body></html>",&o,366,0,1,6,49,22,17,3,"IT-S125");
 /* IT-SC1 (§2.2, scroll; forma SC1 del ciclo 22, span italico
  * fs:40px/lh:40px; totales MEDIDOS en R-SC1: 1532/1529; chrome
  * identico a R-SC1-FIX del ciclo 22). */
 {const char* page="<html><body><div style=\"overflow-y:scroll;height:100px;\"><p>aa</p><p>bb</p><p>cc<span style=\"font-size:40px;line-height:40px;font-style:italic;\">dd</span>ee</p><p>dd</p><p>ee</p></div></body></html>";
  const aether_scroll_container_offset_t v0[1]={sc(0,0,0)};
  const aether_scroll_container_offset_t v36[1]={sc(0,0,36)};
  const aether_scroll_container_offset_t v37[1]={sc(0,0,37)};
  succeeds_scroll(s,page,&o,v0,1,"IT-SC1 offset 0");c=capture(s);expect_count(&c,0,0,(int)c.i.width,(int)c.i.height,1532,"IT-SC1 offset 0");pixel(&c,196,50,70,70,70,140);pixel(&c,194,0,22,22,22,44);save(prefix,"it-sc1a",&c);release(&c);
  succeeds_scroll(s,page,&o,v36,1,"IT-SC1 offset 36");c=capture(s);expect_count(&c,0,0,(int)c.i.width,(int)c.i.height,1529,"IT-SC1 offset 36");pixel(&c,196,50,70,70,70,140);pixel(&c,196,0,0,0,0,0);save(prefix,"it-sc1b",&c);release(&c);
  fails_scroll(s,page,&o,v37,1,AETHER_ERROR_INTERNAL,"IT-SC1 offset 37");}
 /* IT-G1..IT-G11 (§2.3, guardias). */
 fails(s,"<html><body><p style=\"font-style:garbage;\">abcd</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"IT-G1");
 fails(s,"<html><body><p style=\"letter-spacing:1px;\">abcd</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"IT-G2");
 fails(s,"<html><body><p style=\"font-style:italic;letter-spacing:1px;\">abcd</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"IT-G5");
 fails(s,"<html><body><p style=\"font-style:oblique 10deg;\">abcd</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"IT-G6");
 {succeeds(s,"<html><body><p>ab<span style=\"font-style:italic;\"></span>cd</p></body></html>",&o,"IT-G7");c=capture(s);expect_count(&c,0,0,(int)c.i.width,(int)c.i.height,254,"IT-G7");save(prefix,"IT-G7",&c);release(&c);}
 identical(s,"<html><body><p style=\"font-style:italic;\">abcdef</p></body></html>","<html><body><p><span style=\"font-style:italic;\">ab<span style=\"font-style:italic;\">cd</span>ef</span></p></body></html>",&o,372,"IT-G8");
 fails(s,"<html><body><p style=\"font-style:italic;font-size:20px;line-height:16px;\">abcd</p></body></html>",&o,AETHER_ERROR_UNSUPPORTED,"IT-G9");
 fails(s,"<html><body><p style=\"font-style:italic;font-size:49px;\">abcd</p></body></html>",&o,AETHER_ERROR_LIMIT_EXCEEDED,"IT-G10");
 row_tb(s,"<html><body><p style=\"font-style:italic;\">g</p></body></html>",&o,82,0,1,8,10,20,4,1,"IT-G11");
 succeeds(s,"<html><body><p>abcd</p></body></html>",&o,"final recovery");
 free(regular);free(bold);c=capture(s);save(prefix,"final",&c);release(&c);OK(aether_surface_destroy(s));OK(aether_surface_destroy(s2));OK(aether_surface_destroy(s125));printf("PASS surface text checks=%u\n",checks);return 0;
}
