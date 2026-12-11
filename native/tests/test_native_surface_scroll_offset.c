/* Ciclo 18: contenedores de scroll con offset > 0 por la API publica de
   superficie (aether_surface_render_html_ltr_with_scroll). Espejo de
   test_native_surface_scroll.c (helpers CHECK/expected/pixel/save/capture/
   fails/succeeds; superficie 200x100; BGRA en los .bgra y en las
   aserciones), mas render_scroll/succeeds_scroll/fails_scroll y
   region_equal para SO-H5/SO-H7. Los conteos y anclas se fijan en §4.0e
   del plan (regla ±1px / STOP): los marcados §4.0e son MEDIDOS, no
   derivados. Total: 19 filas SO (G0 + H1-H7 + V1-V3 + G1-G6 + S1-S2). */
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
/* Ciclo 18: render por la API nueva con offsets por ordinal. */
static aether_status_t render_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n){return aether_surface_render_html_ltr_with_scroll(s,html,strlen(html),o,scrolls,n);}
static void succeeds_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n,const char* label){uint64_t seq=sequence_or_zero(s);expected(render_scroll(s,html,o,scrolls,n),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}
static void fails_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n,aether_status_t want,const char* label){Saved before=capture(s);expected(render_scroll(s,html,o,scrolls,n),want,label);unchanged(s,&before);release(&before);}
static aether_status_t render(aether_surface_t s,const char* html,const aether_html_ltr_options* o){return aether_surface_render_html_ltr(s,html,strlen(html),o);}
static void fails(aether_surface_t s,const char* html,const aether_html_ltr_options* o,aether_status_t want,const char* label){Saved before=capture(s);expected(render(s,html,o),want,label);unchanged(s,&before);release(&before);}
static void succeeds(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const char* label){uint64_t seq=sequence_or_zero(s);expected(render(s,html,o),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}
/* Ciclo 18: comparacion byte-exacta de una region entre dos frames. */
static void region_equal(const Saved* a,const Saved* b,int x0,int y0,int x1,int y1,const char* label){CHECK(a->i.width==b->i.width&&a->i.height==b->i.height&&a->i.stride==b->i.stride);++checks;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)a->i.stride+(size_t)x*4;if(memcmp(a->pixels+at,b->pixels+at,4)!=0){fprintf(stderr,"region %s: pixel %d,%d difiere: got %u,%u,%u,%u expected %u,%u,%u,%u\n",label,x,y,a->pixels[at],a->pixels[at+1],a->pixels[at+2],a->pixels[at+3],b->pixels[at],b->pixels[at+1],b->pixels[at+2],b->pixels[at+3]);CHECK(0);}}}
/* Ciclo 18: bbox de los pixeles de texto (no transparentes y distintos de
   rojo/thumb/azul/verde) en una region; cada borde se compara con ±2px.
   Devuelve 0 si la region no contiene ningun pixel de texto. */
static int text_bbox(const Saved* s,int x0,int y0,int x1,int y1,int* bx0,int* by0,int* bx1,int* by1){int mnx=x1,mny=y1,mxx=x0-1,mxy=y0-1;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;const uint8_t* p=s->pixels+at;if(p[3]==0)continue;if(p[0]==0&&p[1]==0&&p[2]==255)continue;if(p[0]==70&&p[1]==70&&p[2]==185)continue;if(p[0]==255&&p[1]==0&&p[2]==0)continue;if(p[0]==0&&p[1]==255&&p[2]==0)continue;if(x<mnx)mnx=x;if(x>mxx)mxx=x;if(y<mny)mny=y;if(y>mxy)mxy=y;}*bx0=mnx;*by0=mny;*bx1=mxx;*by1=mxy;return mxx>=x0;}
static void expect_text_bbox(const Saved* s,int x0,int y0,int x1,int y1,int ex0,int ey0,int ex1,int ey1,const char* label){int bx0,by0,bx1,by1;CHECK(text_bbox(s,x0,y0,x1,y1,&bx0,&by0,&bx1,&by1));++checks;if(abs(bx0-ex0)>2||abs(by0-ey0)>2||abs(bx1-ex1)>2||abs(by1-ey1)>2){fprintf(stderr,"text bbox %s: got (%d,%d)-(%d,%d) expected (%d,%d)-(%d,%d) ±2\n",label,bx0,by0,bx1,by1,ex0,ey0,ex1,ey1);CHECK(0);}}
/* Ciclo 18: las bbox de texto de dos frames coinciden dentro de ±2px por
   borde (criterio "bbox igual" de SO-H5/SO-H7). Dos bbox vacias coinciden;
   por eso SO-H7 lleva ademas aserciones absolutas expect_text_bbox en
   ambos frames (§4.0e R-H7 Rev 3): si el texto cayera fuera de la ventana,
   la fila fallaria en voz alta en vez de pasar vacuamente. */
static void expect_text_bboxes_equal(const Saved* a,const Saved* b,int x0,int y0,int x1,int y1,const char* label){int ax0,ay0,ax1,ay1,bx0,by0,bx1,by1;int fa=text_bbox(a,x0,y0,x1,y1,&ax0,&ay0,&ax1,&ay1);int fb=text_bbox(b,x0,y0,x1,y1,&bx0,&by0,&bx1,&by1);++checks;if(fa!=fb||(fa&&(abs(ax0-bx0)>2||abs(ay0-by0)>2||abs(ax1-bx1)>2||abs(ay1-by1)>2))){fprintf(stderr,"text bbox %s: got (%d,%d)-(%d,%d) vs (%d,%d)-(%d,%d)\n",label,ax0,ay0,ax1,ay1,bx0,by0,bx1,by1);CHECK(0);}}
static aether_scroll_container_offset_t sc(uint32_t ord,double x,double y){aether_scroll_container_offset_t o;o.container_ordinal=ord;o.x=x;o.y=y;return o;}
static const char* kParas =
    "<p style=\"background-color:#ff0000;\">ab</p>"
    "<p style=\"background-color:#ff0000;\">ab</p>"
    "<p style=\"background-color:#ff0000;\">ab</p>";
static const char* kFhBlue =
    "<html><body><div style=\"width:60px;height:40px;overflow-x:scroll;\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px;\">"
    "<div style=\"width:20px;height:40px;margin-left:100px;background-color:#0000ff\"></div>"
    "</div></div></body></html>";
static const char* kFhGreen =
    "<html><body><div style=\"width:60px;height:40px;overflow-x:scroll;\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px;\">"
    "<div style=\"width:20px;height:40px;margin-left:125px;background-color:#00ff00\"></div>"
    "</div></div></body></html>";
static const char* kFv =
    "<html><body><div style=\"width:100px;height:40px;overflow-y:scroll;\">"
    "<p style=\"background-color:#ff0000;\">ab</p>"
    "<p style=\"background-color:#ff0000;\">ab</p>"
    "<p style=\"background-color:#ff0000;\">ab</p></div></body></html>";
static const char* kFvf =
    "<html><body><div style=\"width:100px;height:40px;overflow-y:scroll;\">"
    "<p style=\"background-color:#ff0000;\">ab</p>"
    "<p style=\"background-color:#ff0000;\">ab</p>"
    "<div style=\"background-color:#0000ff;width:100px;height:16px;\"></div>"
    "</div></body></html>";
static const char* kFnA =
    "<html><body><div style=\"width:100px;overflow-x:scroll;\">"
    "<div style=\"width:60px;overflow-x:scroll;\">"
    "<div style=\"background-color:#ff0000;width:200px;padding-top:20px;padding-bottom:20px;\"></div>"
    "</div></div></body></html>";
static const char* kFnB =
    "<html><body><div style=\"width:100px;height:40px;overflow-x:scroll;\">"
    "<div style=\"width:150px;height:40px;overflow-x:scroll;\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px;\"></div>"
    "</div></div></body></html>";
static const char* kFt =
    "<html><body><div style=\"width:60px;height:40px;overflow-x:scroll;\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px;\">"
    "<p style=\"margin-left:60px;\">ab</p></div></div></body></html>";
static const char* kFtGemelo =
    "<html><body><div style=\"width:60px;height:40px;overflow-x:scroll;\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px;transform:translate(-50px,0px);\">"
    "<p style=\"margin-left:60px;\">ab</p></div></div></body></html>";
static const char* kFc =
    "<html><body><div style=\"width:60px;height:40px;overflow-x:scroll;\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px;transform:translate(50.5px,0px);\">"
    "<p style=\"margin-left:10px;\">ab</p></div></div></body></html>";
static const char* kFcGemelo =
    "<html><body><div style=\"width:60px;height:40px;overflow-x:scroll;\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px;transform:translate(0.5px,0px);\">"
    "<p style=\"margin-left:10px;\">ab</p></div></div></body></html>";
static const char* kFb =
    "<html><body><div style=\"width:60px;height:40px;overflow:scroll;\">"
    "<div style=\"background-color:#ff0000;width:200px;height:72px;\"></div>"
    "</div></body></html>";
static const char* kG4 =
    "<html><body><div style=\"width:60px;height:40px;overflow-x:scroll;\">"
    "<div style=\"background-color:#ff0000;width:60px;height:40px;\"></div>"
    "</div></body></html>";

int main(int argc,char** argv){
 size_t regular_size,bold_size;uint8_t* regular;uint8_t* bold;aether_surface_t s=NULL;aether_html_ltr_options o;const char* prefix;Saved c,d;
 CHECK(argc==4);prefix=argv[3];regular=read_file(argv[1],&regular_size);bold=read_file(argv[2],&bold_size);
 memset(&o,0,sizeof(o));o.struct_size=sizeof(o);o.profile=AETHER_HTML_LTR_PROFILE_1;o.regular_font=regular;o.regular_font_size=regular_size;o.bold_font=bold;o.bold_font_size=bold_size;
 CHECK(aether_abi_version()==AETHER_ABI_VERSION_CURRENT&&AETHER_ABI_VERSION_GET_MINOR(aether_abi_version())==39);CHECK(aether_html_ltr_options_size()==sizeof(o));CHECK(sizeof(o)==72);CHECK(offsetof(aether_html_ltr_options,images)==56);
 OK(aether_surface_create(200,100,&s));
 /* SO-H1: F-H azul, (0,50,0). Thumb 12.857..36.857 (y 34..38); azul
  * visible 50..60; total 2400. Anclas §4.0e (medidas): thumb exacto
  * 14..35 (bordes 12.857/36.857 son blends: px(12,36)=(5,5,250,255),
  * px(36,36)=(54,54,201,255)). */
 {aether_scroll_container_offset_t v[1]={sc(0,50,0)};
  succeeds_scroll(s,kFhBlue,&o,v,1,"SO-H1 scroll 50");c=capture(s);expect_count(&c,0,0,200,100,2400,"SO-H1 T");pixel(&c,24,36,70,70,185,255);pixel(&c,11,36,0,0,255,255);pixel(&c,37,36,0,0,255,255);pixel(&c,50,10,255,0,0,255);pixel(&c,59,10,255,0,0,255);pixel(&c,49,10,0,0,255,255);save(prefix,"so-h1",&c);release(&c);}
 /* SO-H2: F-H azul, (0,70,0). Thumb 18..42; azul visible 30..50; total
  * 2400. Anclas §4.0e: thumb exacto 19..29 (30..42 es thumb SOBRE azul:
  * px(30,36)=(185,70,70,255)); px(43,36) es azul puro. */
 {aether_scroll_container_offset_t v[1]={sc(0,70,0)};
  succeeds_scroll(s,kFhBlue,&o,v,1,"SO-H2 scroll 70");c=capture(s);expect_count(&c,0,0,200,100,2400,"SO-H2 T");pixel(&c,24,36,70,70,185,255);pixel(&c,30,36,185,70,70,255);pixel(&c,17,36,0,0,255,255);pixel(&c,43,36,255,0,0,255);pixel(&c,30,10,255,0,0,255);pixel(&c,49,10,255,0,0,255);pixel(&c,29,10,0,0,255,255);save(prefix,"so-h2",&c);release(&c);}
 /* SO-H3: F-H verde, (0,140,0). Thumb 36..60 (maximo); verde visible
  * 0..5 (ventana; contenido 140..145); total 2400. Anclas §4.0e Rev 3
  * (D1, DERIVADO): el marcador es margin-left:125px (180 era
  * inadmisible: tope 128 de admission.cpp:571, medido 128 OK / 129
  * -11); px(2,10)/px(4,10) verdes, px(5,10)/px(10,10) rojos — el par
  * 4/5 pinnea el borde derecho del marcador y discrimina el offset. */
 {aether_scroll_container_offset_t v[1]={sc(0,140,0)};
  succeeds_scroll(s,kFhGreen,&o,v,1,"SO-H3 scroll 140");c=capture(s);expect_count(&c,0,0,200,100,2400,"SO-H3 T");pixel(&c,48,36,70,70,185,255);pixel(&c,35,36,0,0,255,255);pixel(&c,2,10,0,255,0,255);pixel(&c,4,10,0,255,0,255);pixel(&c,5,10,0,0,255,255);pixel(&c,10,10,0,0,255,255);save(prefix,"so-h3",&c);release(&c);}
 /* SO-H4a: F-N(a), interior 50, exterior 0. Anclas §4.0e (R-H4):
  * thumb interior 12.857..36.857 (doble blend 24..30, borde
  * fraccionario en 12: px(12,36)=(72,72,183,255)); thumb exterior sin
  * cambio (0..99); total 2560 como S-11. */
 {aether_scroll_container_offset_t v[2]={sc(0,0,0),sc(1,50,0)};
  succeeds_scroll(s,kFnA,&o,v,2,"SO-H4a nested a");c=capture(s);expect_count(&c,0,0,200,100,2560,"SO-H4a T");pixel(&c,6,13,0,0,255,255);pixel(&c,24,36,102,102,153,255);pixel(&c,48,36,70,70,185,255);pixel(&c,70,36,70,70,70,140);pixel(&c,95,10,0,0,0,0);save(prefix,"so-h4a",&c);release(&c);}
 /* SO-H4b: F-N(b), exterior 30, interior 20. Anclas §4.0e (R-H4):
  * doble blend 24..80, thumb simple en 12 y 95; total 4000. */
 {aether_scroll_container_offset_t v[2]={sc(0,30,0),sc(1,20,0)};
  succeeds_scroll(s,kFnB,&o,v,2,"SO-H4b nested b");c=capture(s);expect_count(&c,0,0,200,100,4000,"SO-H4b T");pixel(&c,6,13,0,0,255,255);pixel(&c,12,36,70,70,185,255);pixel(&c,48,36,102,102,153,255);pixel(&c,95,36,70,70,185,255);pixel(&c,95,10,0,0,255,255);save(prefix,"so-h4b",&c);release(&c);}
 /* SO-H5: F-T, (0,50,0) vs gemelo translate(-50px,0) sin scroll.
  * Region (0,0)-(60,30) byte-identica; bbox(texto) igual ±2px.
  * Medido §4.0e: bbox (10,5)-(29,17) en ambos. */
 {aether_scroll_container_offset_t v[1]={sc(0,50,0)};
  succeeds_scroll(s,kFt,&o,v,1,"SO-H5 scroll 50");c=capture(s);
  succeeds(s,kFtGemelo,&o,"SO-H5 gemelo");d=capture(s);
  region_equal(&c,&d,0,0,60,30,"SO-H5 region");
  expect_text_bbox(&c,0,0,60,30,10,5,29,17,"SO-H5 bbox scroll");
  expect_text_bbox(&d,0,0,60,30,10,5,29,17,"SO-H5 bbox gemelo");
  expect_text_bboxes_equal(&c,&d,0,0,60,30,"SO-H5 bbox igual");
  save(prefix,"so-h5",&c);save(prefix,"so-h5-gemelo",&d);release(&c);release(&d);}
 /* SO-H6: F-B, (0,30,16). Thumb H 6.43..30.43 (y 34..38); thumb V
  * y 5..29 (x 54..58); esquina (54,34,4,4) .28; total 2400. */
 {aether_scroll_container_offset_t v[1]={sc(0,30,16)};
  succeeds_scroll(s,kFb,&o,v,1,"SO-H6 ambos ejes");c=capture(s);expect_count(&c,0,0,200,100,2400,"SO-H6 T");pixel(&c,18,36,70,70,185,255);pixel(&c,56,17,70,70,185,255);pixel(&c,56,36,36,36,220,255);pixel(&c,50,10,0,0,255,255);save(prefix,"so-h6",&c);release(&c);}
 /* SO-V1: F-V, (0,0,16). Thumb 8..32 (x 94..98); total 4000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,16)};
  succeeds_scroll(s,kFv,&o,v,1,"SO-V1 scroll 16");c=capture(s);expect_count(&c,0,0,200,100,4000,"SO-V1 T");pixel(&c,96,20,70,70,185,255);pixel(&c,96,7,0,0,255,255);pixel(&c,96,33,0,0,255,255);pixel(&c,50,30,0,0,255,255);save(prefix,"so-v1",&c);release(&c);}
 /* SO-V2: F-V, (0,0,32). Thumb 16..40 (maximo); total 4000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,32)};
  succeeds_scroll(s,kFv,&o,v,1,"SO-V2 scroll 32");c=capture(s);expect_count(&c,0,0,200,100,4000,"SO-V2 T");pixel(&c,96,28,70,70,185,255);pixel(&c,96,15,0,0,255,255);pixel(&c,50,30,0,0,255,255);save(prefix,"so-v2",&c);release(&c);}
 /* SO-V3: F-VF, (0,0,12) y (0,0,24). Thumb 7.5..32.5 / 15..40; azul
  * visible 36..40 / 24..40. Anclas §4.0e: a 24 el thumb sobre azul es
  * blend (px(96,28)=(185,70,70,255)); el thumb exacto es 16..23. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,12)};
  succeeds_scroll(s,kFvf,&o,v,1,"SO-V3a scroll 12");c=capture(s);pixel(&c,96,20,70,70,185,255);pixel(&c,50,38,255,0,0,255);save(prefix,"so-v3a",&c);release(&c);}
 {aether_scroll_container_offset_t v[1]={sc(0,0,24)};
  succeeds_scroll(s,kFvf,&o,v,1,"SO-V3b scroll 24");c=capture(s);pixel(&c,96,20,70,70,185,255);pixel(&c,96,28,185,70,70,255);pixel(&c,50,30,255,0,0,255);save(prefix,"so-v3b",&c);release(&c);}
 /* SO-H7: F-C, (0,50,0) con translate 50.5px; gemelo translate(0.5px,0)
  * sin scroll. Region (0,0)-(60,30) byte-identica; bbox ±2px. Anclas
  * §4.0e Rev 3 (D2, DERIVADO): texto con margin-left:10 en ambos
  * gemelos (con 60 caia en x=60.5, fuera de la ventana en ambos: la
  * bbox era vacua); texto en ventana 10.5..~29.5 en ambos, bbox
  * (10,5)-(29,17) ±2px con aserciones absolutas en ambos frames — si
  * el texto volviera a caer fuera, la fila falla en voz alta. Rev 4
  * (D4, MEDIDO): las aserciones absolutas se hacen sobre la region
  * (1,0)-(60,30) — la columna x=0 es el borde fraccionario del bloque
  * rojo (0,0,128,128), no texto, y text_bbox la contaba; bbox medida
  * (11,5)-(29,17) en ambos gemelos, a ±2px del esperado. La comparacion
  * entre gemelos sigue sobre (0,0)-(60,30). No se estrecha (D14 no
  * aplica: la region pasa sin tocar el kernel). */
 {aether_scroll_container_offset_t v[1]={sc(0,50,0)};
  succeeds_scroll(s,kFc,&o,v,1,"SO-H7 scroll 50");c=capture(s);
  succeeds(s,kFcGemelo,&o,"SO-H7 gemelo");d=capture(s);
  region_equal(&c,&d,0,0,60,30,"SO-H7 region");
  expect_text_bbox(&c,1,0,60,30,10,5,29,17,"SO-H7 bbox scroll");
  expect_text_bbox(&d,1,0,60,30,10,5,29,17,"SO-H7 bbox gemelo");
  expect_text_bboxes_equal(&c,&d,0,0,60,30,"SO-H7 bbox igual");
  save(prefix,"so-h7",&c);save(prefix,"so-h7-gemelo",&d);release(&c);release(&d);}
 /* SO-G0: F-H azul, (0,0,0) por la API nueva == API vieja. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFhBlue,&o,v,1,"SO-G0 nuevo");c=capture(s);
  succeeds(s,kFhBlue,&o,"SO-G0 viejo");d=capture(s);
  region_equal(&c,&d,0,0,200,100,"SO-G0 frame");
  save(prefix,"so-g0",&c);save(prefix,"so-g0-viejo",&d);release(&c);release(&d);}
 /* SO-G1: (0,141,0) > rango 140 -> -14, frame preservado. */
 {aether_scroll_container_offset_t v[1]={sc(0,141,0)};
  fails_scroll(s,kFhBlue,&o,v,1,AETHER_ERROR_INTERNAL,"SO-G1 over range");}
 /* SO-G2: (0,-1,0) -> -14, frame preservado. */
 {aether_scroll_container_offset_t v[1]={sc(0,-1,0)};
  fails_scroll(s,kFhBlue,&o,v,1,AETHER_ERROR_INTERNAL,"SO-G2 negativo");}
 /* SO-G3: (0,NaN,0) -> -14, frame preservado. */
 {aether_scroll_container_offset_t v[1]={sc(0,NAN,0)};
  fails_scroll(s,kFhBlue,&o,v,1,AETHER_ERROR_INTERNAL,"SO-G3 NaN");}
 /* SO-G4: contenedor rango 0, (0,5,0) y (0,0,5) -> -14, frame
  * preservado. */
 {aether_scroll_container_offset_t v[1]={sc(0,5,0)};
  fails_scroll(s,kG4,&o,v,1,AETHER_ERROR_INTERNAL,"SO-G4a rango 0 x");}
 {aether_scroll_container_offset_t v[1]={sc(0,0,5)};
  fails_scroll(s,kG4,&o,v,1,AETHER_ERROR_INTERNAL,"SO-G4b rango 0 y");}
 /* SO-G5: ordinal 1 inexistente (N=1) -> -14, frame preservado. */
 {aether_scroll_container_offset_t v[1]={sc(1,0,0)};
  fails_scroll(s,kFhBlue,&o,v,1,AETHER_ERROR_INTERNAL,"SO-G5 ordinal");}
 /* SO-G6: ordinal 0 dos veces (50 y 70) -> -6, frame preservado. */
 {aether_scroll_container_offset_t v[2]={sc(0,50,0),sc(0,70,0)};
  fails_scroll(s,kFhBlue,&o,v,2,AETHER_ERROR_INVALID_ARGUMENT,"SO-G6 duplicado");}
 /* SO-S1/SO-S2: escalas, superficie propia (create_scaled). Medido
  * §4.0e: a escala 2 la banda del thumb es y=74..77 (no 72: el thumb
  * tiene esquinas redondeadas); a 1.25 el azul exacto empieza en 63
  * (px(62,10)=(128,0,127,255) es borde fraccionario). */
 {aether_surface_t s2=NULL;OK(aether_surface_create_scaled(200,100,8,&s2));
  aether_scroll_container_offset_t v[1]={sc(0,50,0)};
  succeeds_scroll(s2,kFhBlue,&o,v,1,"SO-S1 escala 2");c=capture(s2);expect_count(&c,0,0,400,200,9600,"SO-S1 T");pixel(&c,48,75,70,70,185,255);pixel(&c,100,20,255,0,0,255);pixel(&c,119,20,255,0,0,255);pixel(&c,99,20,0,0,255,255);save(prefix,"so-s1",&c);release(&c);OK(aether_surface_destroy(s2));}
 {aether_surface_t s2=NULL;OK(aether_surface_create_scaled(200,100,5,&s2));
  aether_scroll_container_offset_t v[1]={sc(0,50,0)};
  succeeds_scroll(s2,kFhBlue,&o,v,1,"SO-S2 escala 1.25");c=capture(s2);expect_count(&c,0,0,250,125,3750,"SO-S2 T");pixel(&c,30,45,70,70,185,255);pixel(&c,68,10,255,0,0,255);pixel(&c,74,10,255,0,0,255);save(prefix,"so-s2",&c);release(&c);OK(aether_surface_destroy(s2));}
 OK(aether_surface_destroy(s));
 fprintf(stderr,"scroll-offset checks=%u\n",checks);
 return 0;
}
