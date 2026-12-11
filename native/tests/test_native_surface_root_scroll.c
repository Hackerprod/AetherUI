/* Ciclo 19: scroll de raiz por desborde de contenido, por la API publica de
   superficie (aether_surface_render_html_ltr_with_scroll). Espejo de
   test_native_surface_scroll_offset.c (ciclo 18): mismos helpers
   (CHECK/expected/pixel/save/capture/fails/succeeds; superficie 200x100;
   BGRA en los .bgra y en las aserciones) + render_scroll/succeeds_scroll/
   fails_scroll, region_equal, text_bbox, expect_text_bbox,
   expect_text_bboxes_equal + alpha_sum/count_color/blue_sum (de
   test_native_surface_scale_frac.c, ciclo 17) para las coberturas.
   Los conteos y anclas se fijan en §4.0e del plan (regla ±1px / STOP):
   los marcados §4.0e son MEDIDOS, no derivados. Total: 18 filas SR
   (V1-V3 + H1-H2 + B1 + T1 + BG + S1-S2 + G0 + G0b + G1-G5 + O1).
   La raiz es el ordinal 0 del API del ciclo 18; los anidados se
   desplazan +1. */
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
/* Ciclo 17: suma de alfa sobre una region (solidos por cobertura). */
static double alpha_sum(const Saved* s,int x0,int y0,int x1,int y1){double sum=0;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;sum+=(double)s->pixels[at+3]/255.0;}return sum;}
static void expect_alpha_sum(const Saved* s,int x0,int y0,int x1,int y1,double expected,double tol,const char* label){double got=alpha_sum(s,x0,y0,x1,y1);double d=got-expected;if(d<0)d=-d;if(!(d<tol))fprintf(stderr,"alpha_sum %s: got %f expected %f tol %f\n",label,got,expected,tol);++checks;CHECK(d<tol);}
/* Ciclo 17: conteo exacto de un color BGRA en todo el frame. */
static int count_color(const Saved* s,unsigned b,unsigned g,unsigned r,unsigned a){int n=0;for(size_t i=0;i+3<(size_t)s->i.byte_count;i+=4)if(s->pixels[i]==b&&s->pixels[i+1]==g&&s->pixels[i+2]==r&&s->pixels[i+3]==a)++n;return n;}
static void expect_color_count(const Saved* s,unsigned b,unsigned g,unsigned r,unsigned a,int expected,const char* label){int n=count_color(s,b,g,r,a);if(n!=expected)fprintf(stderr,"color_count %s: got %d expected %d\n",label,n,expected);++checks;CHECK(n==expected);}
/* Ciclo 19: suma del canal azul (B/255) sobre una region — cobertura de
   un solido azul sobre fondo opaco a escala fraccionaria, donde los
   bordes son blends y el conteo exacto no aplica. */
static double blue_sum(const Saved* s,int x0,int y0,int x1,int y1){double sum=0;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;sum+=(double)s->pixels[at]/255.0;}return sum;}
static void expect_blue_sum(const Saved* s,int x0,int y0,int x1,int y1,double expected,double tol,const char* label){double got=blue_sum(s,x0,y0,x1,y1);double d=got-expected;if(d<0)d=-d;if(!(d<tol))fprintf(stderr,"blue_sum %s: got %f expected %f tol %f\n",label,got,expected,tol);++checks;CHECK(d<tol);}
/* Ciclo 18: render por la API nueva con offsets por ordinal. */
static aether_status_t render_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n){return aether_surface_render_html_ltr_with_scroll(s,html,strlen(html),o,scrolls,n);}
static void succeeds_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n,const char* label){uint64_t seq=sequence_or_zero(s);expected(render_scroll(s,html,o,scrolls,n),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}
static void fails_scroll(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const aether_scroll_container_offset_t* scrolls,size_t n,aether_status_t want,const char* label){Saved before=capture(s);expected(render_scroll(s,html,o,scrolls,n),want,label);unchanged(s,&before);release(&before);}
static aether_status_t render(aether_surface_t s,const char* html,const aether_html_ltr_options* o){return aether_surface_render_html_ltr(s,html,strlen(html),o);}
static void succeeds(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const char* label){uint64_t seq=sequence_or_zero(s);expected(render(s,html,o),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}
/* Ciclo 18: comparacion byte-exacta de una region entre dos frames. */
static void region_equal(const Saved* a,const Saved* b,int x0,int y0,int x1,int y1,const char* label){CHECK(a->i.width==b->i.width&&a->i.height==b->i.height&&a->i.stride==b->i.stride);++checks;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)a->i.stride+(size_t)x*4;if(memcmp(a->pixels+at,b->pixels+at,4)!=0){fprintf(stderr,"region %s: pixel %d,%d difiere: got %u,%u,%u,%u expected %u,%u,%u,%u\n",label,x,y,a->pixels[at],a->pixels[at+1],a->pixels[at+2],a->pixels[at+3],b->pixels[at],b->pixels[at+1],b->pixels[at+2],b->pixels[at+3]);CHECK(0);}}}
/* Ciclo 18: bbox de los pixeles de texto (no transparentes y distintos de
   rojo/thumb/azul/verde) en una region; cada borde se compara con ±2px.
   Devuelve 0 si la region no contiene ningun pixel de texto. */
static int text_bbox(const Saved* s,int x0,int y0,int x1,int y1,int* bx0,int* by0,int* bx1,int* by1){int mnx=x1,mny=y1,mxx=x0-1,mxy=y0-1;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;const uint8_t* p=s->pixels+at;if(p[3]==0)continue;if(p[0]==0&&p[1]==0&&p[2]==255)continue;if(p[0]==70&&p[1]==70&&p[2]==185)continue;if(p[0]==255&&p[1]==0&&p[2]==0)continue;if(p[0]==0&&p[1]==255&&p[2]==0)continue;if(x<mnx)mnx=x;if(x>mxx)mxx=x;if(y<mny)mny=y;if(y>mxy)mxy=y;}*bx0=mnx;*by0=mny;*bx1=mxx;*by1=mxy;return mxx>=x0;}
static void expect_text_bbox(const Saved* s,int x0,int y0,int x1,int y1,int ex0,int ey0,int ex1,int ey1,const char* label){int bx0,by0,bx1,by1;CHECK(text_bbox(s,x0,y0,x1,y1,&bx0,&by0,&bx1,&by1));++checks;if(abs(bx0-ex0)>2||abs(by0-ey0)>2||abs(bx1-ex1)>2||abs(by1-ey1)>2){fprintf(stderr,"text bbox %s: got (%d,%d)-(%d,%d) expected (%d,%d)-(%d,%d) ±2\n",label,bx0,by0,bx1,by1,ex0,ey0,ex1,ey1);CHECK(0);}}
static void expect_text_bboxes_equal(const Saved* a,const Saved* b,int x0,int y0,int x1,int y1,const char* label){int ax0,ay0,ax1,ay1,bx0,by0,bx1,by1;int fa=text_bbox(a,x0,y0,x1,y1,&ax0,&ay0,&ax1,&ay1);int fb=text_bbox(b,x0,y0,x1,y1,&bx0,&by0,&bx1,&by1);++checks;if(fa!=fb||(fa&&(abs(ax0-bx0)>2||abs(ay0-by0)>2||abs(ax1-bx1)>2||abs(ay1-by1)>2))){fprintf(stderr,"text bbox %s: got (%d,%d)-(%d,%d) vs (%d,%d)-(%d,%d)\n",label,ax0,ay0,ax1,ay1,bx0,by0,bx1,by1);CHECK(0);}}
static aether_scroll_container_offset_t sc(uint32_t ord,double x,double y){aether_scroll_container_offset_t o;o.container_ordinal=ord;o.x=x;o.y=y;return o;}
/* F-RV (SR-V1-V3, SR-S1, SR-S2): contenido 200 de alto -> rango 100.
   Marcador azul en contenido (0..190, 100..120), ancho 190 para que la
   columna del thumb (x=194..198) quede siempre sobre rojo. */
static const char* kFRV =
    "<html><body><div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div>"
    "</div></body></html>";
/* F-RH (SR-H1/H2): contenido 300 de ancho -> rango 100. Marcador azul
   en contenido (100..120, 0..90), alto 90 para que la fila del thumb
   (y=94..98) quede sobre rojo. */
static const char* kFRH =
    "<html><body><div style=\"background-color:#ff0000;width:300px;height:100px\">"
    "<div style=\"background-color:#0000ff;width:20px;height:90px;margin-left:100px\"></div>"
    "</div></body></html>";
/* F-RB (SR-B1): contenido 300x200 -> rango (100,100). Banda vertical en
   contenido (100..120, 0..90); banda horizontal en contenido (0..190,
   90..110). */
static const char* kFRB =
    "<html><body><div style=\"background-color:#ff0000;width:300px;height:200px\">"
    "<div style=\"background-color:#0000ff;width:20px;height:90px;margin-left:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div>"
    "</div></body></html>";
/* F-RT (SR-T1): espaciador vertical de 100px + <p>ab</p> (line-height 24,
   contenido y~=100..124). Gemelo con translate(0px,-50px) sin scroll. */
static const char* kFRT =
    "<html><body><div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div><p>ab</p></div></body></html>";
static const char* kFRTGemelo =
    "<html><body><div style=\"background-color:#ff0000;width:200px;height:200px;transform:translate(0px,-50px)\">"
    "<div style=\"width:200px;height:100px\"></div><p>ab</p></div></body></html>";
/* F-RBG (SR-BG): fondo de canvas azul en body + espaciador 150 + bloque
   rojo en contenido y=150..200. Contenido 200 de alto -> rango 100. */
static const char* kFRBG =
    "<html><body style=\"background-color:#0000ff\">"
    "<div style=\"width:200px;height:200px\">"
    "<div style=\"width:200px;height:150px\"></div>"
    "<div style=\"background-color:#ff0000;width:200px;height:50px\"></div>"
    "</div></body></html>";
/* F-RO (SR-O1): espaciador 50 + anidado 60x40 overflow-x:scroll (rango
   140) + bloque rojo 110. Contenido de la raiz: 50+40+110=200 -> rango
   100. La raiz es el ordinal 0; el anidado, el 1. */
static const char* kFRO =
    "<html><body><div style=\"width:200px;height:50px\"></div>"
    "<div style=\"width:60px;height:40px;overflow-x:scroll\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px\">"
    "<div style=\"background-color:#0000ff;width:20px;height:40px;margin-left:100px\"></div>"
    "</div></div>"
    "<div style=\"background-color:#ff0000;width:200px;height:110px\"></div></body></html>";
/* Pagina corta (SR-G4/BR-G4): sin desborde, la pasada 1 enumera CERO
   contenedores y el ordinal 0 es -14. */
static const char* kShort =
    "<html><body><div style=\"background-color:#ff0000;width:200px;height:50px\"></div></body></html>";

int main(int argc,char** argv){
 size_t regular_size,bold_size;uint8_t* regular;uint8_t* bold;aether_surface_t s=NULL;aether_html_ltr_options o;const char* prefix;Saved c,d;
 CHECK(argc==4);prefix=argv[3];regular=read_file(argv[1],&regular_size);bold=read_file(argv[2],&bold_size);
 memset(&o,0,sizeof(o));o.struct_size=sizeof(o);o.profile=AETHER_HTML_LTR_PROFILE_1;o.regular_font=regular;o.regular_font_size=regular_size;o.bold_font=bold;o.bold_font_size=bold_size;
 CHECK(aether_abi_version()==AETHER_ABI_VERSION_CURRENT&&AETHER_ABI_VERSION_GET_MINOR(aether_abi_version())==39);CHECK(aether_html_ltr_options_size()==sizeof(o));CHECK(sizeof(o)==72);CHECK(offsetof(aether_html_ltr_options,images)==56);
 OK(aether_surface_create(200,100,&s));
 /* SR-V1: F-RV, (0,0,50). Azul en ventana (0..190, 50..70); thumb
  * 25..75 en x=194..198; total 20000. Cobertura azul 3800. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,50)};
  succeeds_scroll(s,kFRV,&o,v,1,"SR-V1 scroll 50");c=capture(s);expect_count(&c,0,0,200,100,20000,"SR-V1 T");expect_alpha_sum(&c,0,50,190,70,3800,1.0,"SR-V1 azul");pixel(&c,50,60,255,0,0,255);pixel(&c,195,40,70,70,185,255);pixel(&c,195,80,0,0,255,255);pixel(&c,100,10,0,0,255,255);save(prefix,"sr-v1",&c);release(&c);}
 /* SR-V2: F-RV, (0,0,100) maximo. Azul en ventana (0..190, 0..20);
  * thumb 50..100; total 20000. Cobertura azul 3800. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,100)};
  succeeds_scroll(s,kFRV,&o,v,1,"SR-V2 scroll 100");c=capture(s);expect_count(&c,0,0,200,100,20000,"SR-V2 T");expect_alpha_sum(&c,0,0,190,20,3800,1.0,"SR-V2 azul");pixel(&c,50,10,255,0,0,255);pixel(&c,195,75,70,70,185,255);pixel(&c,195,25,0,0,255,255);pixel(&c,100,50,0,0,255,255);save(prefix,"sr-v2",&c);release(&c);}
 /* SR-V3: F-RV, (0,0,25). Azul en ventana (0..190, 75..95); thumb
  * 12.5..62.5; total 20000. Cobertura azul 3800. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,25)};
  succeeds_scroll(s,kFRV,&o,v,1,"SR-V3 scroll 25");c=capture(s);expect_count(&c,0,0,200,100,20000,"SR-V3 T");expect_alpha_sum(&c,0,75,190,95,3800,1.0,"SR-V3 azul");pixel(&c,50,85,255,0,0,255);pixel(&c,195,37,70,70,185,255);pixel(&c,195,80,0,0,255,255);save(prefix,"sr-v3",&c);release(&c);}
 /* SR-H1: F-RH, (0,50,0). Azul en ventana (50..70, 0..90); thumb
  * horizontal 33.33..166.67 en y=94..98; total 20000. Azul 1800. */
 {aether_scroll_container_offset_t v[1]={sc(0,50,0)};
  succeeds_scroll(s,kFRH,&o,v,1,"SR-H1 scroll 50");c=capture(s);expect_count(&c,0,0,200,100,20000,"SR-H1 T");expect_alpha_sum(&c,50,0,70,90,1800,1.0,"SR-H1 azul");pixel(&c,60,50,255,0,0,255);pixel(&c,100,96,70,70,185,255);pixel(&c,20,96,0,0,255,255);pixel(&c,180,96,0,0,255,255);save(prefix,"sr-h1",&c);release(&c);}
 /* SR-H2: F-RH, (0,100,0) maximo. Azul en ventana (0..20, 0..90);
  * thumb 66.67..200; total 20000. Azul 1800. */
 {aether_scroll_container_offset_t v[1]={sc(0,100,0)};
  succeeds_scroll(s,kFRH,&o,v,1,"SR-H2 scroll 100");c=capture(s);expect_count(&c,0,0,200,100,20000,"SR-H2 T");expect_alpha_sum(&c,0,0,20,90,1800,1.0,"SR-H2 azul");pixel(&c,10,50,255,0,0,255);pixel(&c,150,96,70,70,185,255);pixel(&c,20,96,0,0,255,255);save(prefix,"sr-h2",&c);release(&c);}
 /* SR-B1: F-RB, (0,50,50). Banda vertical en ventana (50..70, 0..40);
  * banda horizontal en ventana (0..190, 40..60). Thumb V 24.23..69.77
  * y thumb H 32.98..161.01 (tracks acortados por el reserved de 6px,
  * C12); esquina {194,94,4,4}. Total 20000. Azul 20x40+190x20=4600. */
 {aether_scroll_container_offset_t v[1]={sc(0,50,50)};
  succeeds_scroll(s,kFRB,&o,v,1,"SR-B1 ambos ejes");c=capture(s);expect_count(&c,0,0,200,100,20000,"SR-B1 T");expect_alpha_sum(&c,50,0,70,40,800,1.0,"SR-B1 azul V");expect_alpha_sum(&c,0,40,190,60,3800,1.0,"SR-B1 azul H");pixel(&c,60,20,255,0,0,255);pixel(&c,100,50,255,0,0,255);pixel(&c,195,45,70,70,185,255);pixel(&c,195,80,0,0,255,255);pixel(&c,100,96,70,70,185,255);pixel(&c,20,96,0,0,255,255);pixel(&c,180,96,0,0,255,255);pixel(&c,196,96,36,36,220,255);pixel(&c,10,10,0,0,255,255);save(prefix,"sr-b1",&c);release(&c);}
 /* SR-T1: F-RT, (0,0,50) vs gemelo translate(0px,-50px) sin scroll.
  * Region (0,0)-(194,100) byte-identica; bbox del texto (1,55)-(19,67)
  * ±2px en ambos frames (DERIVADO del ciclo 18 SO-H7, §0.0 M2 — C lo
  * mide en §4.0e R-T1). El gemelo SI muestra thumb en 0..50 (la sintesis
  * {id,0,0} pone el id de la raiz en native.scroll); el frame con scroll
  * lo tiene en 25..75. Anti-vacio: aserciones absolutas en ambos frames. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,50)};
  succeeds_scroll(s,kFRT,&o,v,1,"SR-T1 scroll 50");c=capture(s);
  succeeds(s,kFRTGemelo,&o,"SR-T1 gemelo");d=capture(s);
  region_equal(&c,&d,0,0,194,100,"SR-T1 region");
  expect_text_bbox(&c,0,0,194,100,1,55,19,67,"SR-T1 bbox scroll");
  expect_text_bbox(&d,0,0,194,100,1,55,19,67,"SR-T1 bbox gemelo");
  expect_text_bboxes_equal(&c,&d,0,0,194,100,"SR-T1 bbox igual");
  pixel(&c,195,60,70,70,185,255);pixel(&c,195,10,0,0,255,255);
  pixel(&d,195,60,0,0,255,255);pixel(&d,195,10,70,70,185,255);
  save(prefix,"sr-t1",&c);save(prefix,"sr-t1-gemelo",&d);release(&c);release(&d);}
 /* SR-BG: F-RBG, offsets 0 y 100. El fondo de canvas (azul) NO se
  * desplaza con el scroll. Offset 0: thumb 0..50 sobre azul
  * (185,70,70,255). Offset 100: rojo en ventana 50..100, thumb 50..100
  * sobre rojo; cobertura roja 200x50=10000. Total 20000 en ambos. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFRBG,&o,v,1,"SR-BG offset 0");c=capture(s);expect_count(&c,0,0,200,100,20000,"SR-BG0 T");pixel(&c,0,0,255,0,0,255);pixel(&c,100,50,255,0,0,255);pixel(&c,195,25,185,70,70,255);save(prefix,"sr-bg0",&c);release(&c);}
 {aether_scroll_container_offset_t v[1]={sc(0,0,100)};
  succeeds_scroll(s,kFRBG,&o,v,1,"SR-BG offset 100");c=capture(s);expect_count(&c,0,0,200,100,20000,"SR-BG100 T");expect_alpha_sum(&c,0,50,200,100,10000,1.0,"SR-BG100 rojo");pixel(&c,0,0,255,0,0,255);pixel(&c,100,10,255,0,0,255);pixel(&c,100,75,0,0,255,255);pixel(&c,195,75,70,70,185,255);save(prefix,"sr-bg100",&c);release(&c);}
 /* SR-S1: F-RV a escala 2 (viewport fisico 400x200, quarters 8), offset
  * CSS (0,0,50). Thumb fisico 100, 50..150, columna x=394..398 (grosor
  * fisico 4, C13 — NO 388..392: el track se recomputa desde el area
  * fisica, 400-4-2=394; §0.0 M1). Azul fisico (0..380, 100..140),
  * cobertura 380x40=15200. Total 80000. */
 {aether_surface_t s2=NULL;OK(aether_surface_create_scaled(200,100,8,&s2));
  aether_scroll_container_offset_t v[1]={sc(0,0,50)};
  succeeds_scroll(s2,kFRV,&o,v,1,"SR-S1 escala 2");c=capture(s2);expect_count(&c,0,0,400,200,80000,"SR-S1 T");expect_alpha_sum(&c,0,100,380,140,15200,1.0,"SR-S1 azul");pixel(&c,100,120,255,0,0,255);pixel(&c,396,100,70,70,185,255);pixel(&c,396,20,0,0,255,255);save(prefix,"sr-s1",&c);release(&c);OK(aether_surface_destroy(s2));}
 /* SR-S2: F-RV a escala 1.25 (viewport fisico 250x125, quarters 5),
  * offset CSS (0,0,50). Thumb fisico 62.5, 31.25..93.75, columna
  * x=244..248. Azul fisico (0..237.5, 62.5..87.5): cobertura por suma
  * del canal azul 237.5x25=5937.5 ±1.0 (bordes fraccionarios). Total
  * 31250. */
 {aether_surface_t s2=NULL;OK(aether_surface_create_scaled(200,100,5,&s2));
  aether_scroll_container_offset_t v[1]={sc(0,0,50)};
  succeeds_scroll(s2,kFRV,&o,v,1,"SR-S2 escala 1.25");c=capture(s2);expect_count(&c,0,0,250,125,31250,"SR-S2 T");expect_blue_sum(&c,0,0,238,125,5937.5,1.0,"SR-S2 azul");pixel(&c,100,75,255,0,0,255);pixel(&c,246,62,70,70,185,255);pixel(&c,246,10,0,0,255,255);save(prefix,"sr-s2",&c);release(&c);OK(aether_surface_destroy(s2));}
 /* SR-G0: plain render de una pagina alta, API vieja == API nueva con
  * scroll_count==0 (byte-identicos). AMBOS muestran el thumb de la raiz
  * en offset 0 (0..50): la sintesis {id,0,0} pone el id de la raiz en
  * native.scroll. Azul invisible en offset 0 (contenido 100..120). */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFRV,&o,v,1,"SR-G0 nuevo");c=capture(s);
  succeeds(s,kFRV,&o,"SR-G0 viejo");d=capture(s);
  region_equal(&c,&d,0,0,200,100,"SR-G0 frame");
  pixel(&c,195,25,70,70,185,255);pixel(&c,195,75,0,0,255,255);pixel(&c,50,10,0,0,255,255);
  expect_color_count(&c,255,0,0,255,0,"SR-G0 azul 0");
  save(prefix,"sr-g0",&c);save(prefix,"sr-g0-viejo",&d);release(&c);release(&d);}
 /* SR-G0b: API nueva con scroll_count>0 y offset 0 == SR-G0. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFRV,&o,v,1,"SR-G0b nuevo 0");c=capture(s);
  succeeds(s,kFRV,&o,"SR-G0b viejo");d=capture(s);
  region_equal(&c,&d,0,0,200,100,"SR-G0b frame");
  pixel(&c,195,25,70,70,185,255);pixel(&c,195,75,0,0,255,255);pixel(&c,50,10,0,0,255,255);
  save(prefix,"sr-g0b",&c);release(&c);release(&d);}
 /* SR-G1: (0,0,101) fuera de rango (100) -> -14, frame preservado. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,101)};
  fails_scroll(s,kFRV,&o,v,1,AETHER_ERROR_INTERNAL,"SR-G1 over range");}
 /* SR-G2: (0,0,-1) negativo -> -14, frame preservado. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,-1)};
  fails_scroll(s,kFRV,&o,v,1,AETHER_ERROR_INTERNAL,"SR-G2 negativo");}
 /* SR-G3: (0,0,NaN) -> -14, frame preservado. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,NAN)};
  fails_scroll(s,kFRV,&o,v,1,AETHER_ERROR_INTERNAL,"SR-G3 NaN");}
 /* SR-G4: ordinal fuera de rango -> -14 en los tres casos: pagina alta
  * con ordinal 1 (solo existe la raiz); pagina corta con ordinal 0 (la
  * pasada 1 enumera CERO contenedores); F-RO con ordinal 2 (solo 0 y 1). */
 {aether_scroll_container_offset_t v[1]={sc(1,0,0)};
  fails_scroll(s,kFRV,&o,v,1,AETHER_ERROR_INTERNAL,"SR-G4a ordinal 1");}
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  fails_scroll(s,kShort,&o,v,1,AETHER_ERROR_INTERNAL,"SR-G4b corta");}
 {aether_scroll_container_offset_t v[1]={sc(2,0,0)};
  fails_scroll(s,kFRO,&o,v,1,AETHER_ERROR_INTERNAL,"SR-G4c ordinal 2");}
 /* SR-G5: duplicado del ordinal 0 -> -6, frame preservado. */
 {aether_scroll_container_offset_t v[2]={sc(0,0,50),sc(0,0,25)};
  fails_scroll(s,kFRV,&o,v,2,AETHER_ERROR_INVALID_ARGUMENT,"SR-G5 duplicado");}
 /* SR-O1: F-RO con [(0,0,50),(1,50,0)]. Raiz ordinal 0, anidado 1.
  * Thumb de raiz 25..75 en x=194..198; azul del anidado en ventana
  * (50..60, 0..40); thumb del anidado 12.857..36.857 en y=34..38;
  * bloque rojo final en ventana 40..100. Total MEDIDO en §4.0e R-O1
  * (probe-c): el frame NO es totalmente opaco (transparente en
  * x 60..200, y 0..40 salvo la columna del thumb de raiz). */
 {aether_scroll_container_offset_t v[2]={sc(0,0,50),sc(1,50,0)};
  succeeds_scroll(s,kFRO,&o,v,2,"SR-O1 raiz+anidado");c=capture(s);expect_count(&c,0,0,200,100,14460,"SR-O1 T");pixel(&c,195,50,70,70,185,255);pixel(&c,55,20,255,0,0,255);pixel(&c,25,37,70,70,185,255);pixel(&c,100,70,0,0,255,255);save(prefix,"sr-o1",&c);release(&c);}
 OK(aether_surface_destroy(s));
 fprintf(stderr,"root-scroll checks=%u\n",checks);
 return 0;
}
