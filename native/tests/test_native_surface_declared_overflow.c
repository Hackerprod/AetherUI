/* Ciclo 20: `overflow` declarado en body/html, por la API publica de
   superficie (aether_surface_render_html_ltr_with_scroll). Espejo de
   test_native_surface_root_scroll.c (ciclo 19): mismos helpers
   (CHECK/expected/pixel/save/capture/fails/succeeds; superficie 200x100;
   BGRA en los .bgra y en las aserciones) + render_scroll/succeeds_scroll/
   fails_scroll, region_equal, text_bbox, expect_text_bbox,
   expect_text_bboxes_equal + alpha_sum/count_color/blue_sum (de
   test_native_surface_scale_frac.c, ciclo 17) para las coberturas.
   Los conteos y anclas se fijan en §4.0e del plan (regla ±1px / STOP):
   los marcados §4.0e son MEDIDOS, no derivados. Total: 28 filas DO
   (V1-V3 + H1-H2 + B1 + T1 + S1-S2 + CLIP + CLIPH + M1-M2 + N1-N3 + VIS
   + HV1-HV2 + HB1 + O1-O1b + G0-G4 + BG). La raiz es el ordinal 0 del
   API del ciclo 18; los anidados se desplazan +1. Sin `<head>`, estilos
   en linea en `<body>` / `<html>`, como toda la suite de scroll. */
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
/* Ciclo 20: conteo exacto de un color BGRA en una region (para los
   conteos "puros" de thumb: el color exacto depende del fondo — rojo o
   transparente — y el conteo de todo el frame no distingue regiones). */
static int count_color_region(const Saved* s,int x0,int y0,int x1,int y1,unsigned b,unsigned g,unsigned r,unsigned a){int n=0;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;const uint8_t* p=s->pixels+at;if(p[0]==b&&p[1]==g&&p[2]==r&&p[3]==a)++n;}return n;}
static void expect_color_count_region(const Saved* s,int x0,int y0,int x1,int y1,unsigned b,unsigned g,unsigned r,unsigned a,int expected,const char* label){int n=count_color_region(s,x0,y0,x1,y1,b,g,r,a);if(n!=expected)fprintf(stderr,"color_count_region %s: got %d expected %d\n",label,n,expected);++checks;CHECK(n==expected);}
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
static void fails(aether_surface_t s,const char* html,const aether_html_ltr_options* o,aether_status_t want,const char* label){Saved before=capture(s);expected(render(s,html,o),want,label);unchanged(s,&before);release(&before);}
/* Ciclo 18: comparacion byte-exacta de una region entre dos frames. */
static void region_equal(const Saved* a,const Saved* b,int x0,int y0,int x1,int y1,const char* label){CHECK(a->i.width==b->i.width&&a->i.height==b->i.height&&a->i.stride==b->i.stride);++checks;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)a->i.stride+(size_t)x*4;if(memcmp(a->pixels+at,b->pixels+at,4)!=0){fprintf(stderr,"region %s: pixel %d,%d difiere: got %u,%u,%u,%u expected %u,%u,%u,%u\n",label,x,y,a->pixels[at],a->pixels[at+1],a->pixels[at+2],a->pixels[at+3],b->pixels[at],b->pixels[at+1],b->pixels[at+2],b->pixels[at+3]);CHECK(0);}}}
/* Ciclo 18: bbox de los pixeles de texto (no transparentes y distintos de
   rojo/thumb/azul/verde) en una region; cada borde se compara con ±2px.
   Devuelve 0 si la region no contiene ningun pixel de texto. */
static int text_bbox(const Saved* s,int x0,int y0,int x1,int y1,int* bx0,int* by0,int* bx1,int* by1){int mnx=x1,mny=y1,mxx=x0-1,mxy=y0-1;for(int y=y0;y<y1;++y)for(int x=x0;x<x1;++x){size_t at=(size_t)y*(size_t)s->i.stride+(size_t)x*4;const uint8_t* p=s->pixels+at;if(p[3]==0)continue;if(p[0]==0&&p[1]==0&&p[2]==255)continue;if(p[0]==70&&p[1]==70&&p[2]==185)continue;if(p[0]==255&&p[1]==0&&p[2]==0)continue;if(p[0]==0&&p[1]==255&&p[2]==0)continue;if(x<mnx)mnx=x;if(x>mxx)mxx=x;if(y<mny)mny=y;if(y>mxy)mxy=y;}*bx0=mnx;*by0=mny;*bx1=mxx;*by1=mxy;return mxx>=x0;}
static void expect_text_bbox(const Saved* s,int x0,int y0,int x1,int y1,int ex0,int ey0,int ex1,int ey1,const char* label){int bx0,by0,bx1,by1;CHECK(text_bbox(s,x0,y0,x1,y1,&bx0,&by0,&bx1,&by1));++checks;if(abs(bx0-ex0)>2||abs(by0-ey0)>2||abs(bx1-ex1)>2||abs(by1-ey1)>2){fprintf(stderr,"text bbox %s: got (%d,%d)-(%d,%d) expected (%d,%d)-(%d,%d) ±2\n",label,bx0,by0,bx1,by1,ex0,ey0,ex1,ey1);CHECK(0);}}
static aether_scroll_container_offset_t sc(uint32_t ord,double x,double y){aether_scroll_container_offset_t o;o.container_ordinal=ord;o.x=x;o.y=y;return o;}
/* F-DV (DO-V1/V2/V3, DO-S1/S2): igual que F-RV del ciclo 19 + estilo en
   body. Contenido 200 de alto -> rango 100. Marcador azul en contenido
   (0..190, 100..120), ancho 190 para que la columna del thumb
   (x=194..198) quede siempre sobre rojo. */
static const char* kFDV =
    "<html><body style=\"overflow-y:scroll\">"
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div></div>"
    "</body></html>";
/* F-DH (DO-H1/H2): igual que F-RH del ciclo 19 + `overflow-x:scroll` en
   body. Contenido 300 de ancho -> rango 100. Marcador azul en contenido
   (100..120, 0..90), alto 90 para que la fila del thumb (y=94..98) quede
   sobre rojo. */
static const char* kFDH =
    "<html><body style=\"overflow-x:scroll\">"
    "<div style=\"background-color:#ff0000;width:300px;height:100px\">"
    "<div style=\"background-color:#0000ff;width:20px;height:90px;margin-left:100px\"></div>"
    "</div></body></html>";
/* F-DB (DO-B1): igual que F-RB del ciclo 19 + `overflow:scroll` en body.
   Contenido 300x200 -> rango (100,100). */
static const char* kFDB =
    "<html><body style=\"overflow:scroll\">"
    "<div style=\"background-color:#ff0000;width:300px;height:200px\">"
    "<div style=\"background-color:#0000ff;width:20px;height:90px;margin-left:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div>"
    "</div></body></html>";
/* F-DT (DO-T1): igual que F-RT del ciclo 19 (espaciador 100px +
   `<p>ab</p>`) + `overflow-y:scroll` en body. */
static const char* kFDT =
    "<html><body style=\"overflow-y:scroll\">"
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div><p>ab</p></div></body></html>";
/* F-DVS (DO-HV1/HV2): F-RV + `overflow-y:scroll` en `<html>`. */
static const char* kFDVS =
    "<html style=\"overflow-y:scroll\"><body>"
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div></div>"
    "</body></html>";
/* F-DBS (DO-HB1): F-RB + `overflow:scroll` en `<html>`. */
static const char* kFDBS =
    "<html style=\"overflow:scroll\"><body>"
    "<div style=\"background-color:#ff0000;width:300px;height:200px\">"
    "<div style=\"background-color:#0000ff;width:20px;height:90px;margin-left:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div>"
    "</div></body></html>";
/* F-DSHORT (DO-CLIP): contenido 40, rango 0. */
static const char* kFDSHORT =
    "<html><body style=\"overflow-y:scroll\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px\"></div>"
    "</body></html>";
/* F-DSHORT-H (DO-CLIPH): como F-DSHORT con `overflow-x:scroll` en body. */
static const char* kFDSHORT_H =
    "<html><body style=\"overflow-x:scroll\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px\"></div>"
    "</body></html>";
/* F-DM1 (DO-M1): F-RB + `overflow-x:hidden;overflow-y:scroll` en body. */
static const char* kFDM1 =
    "<html><body style=\"overflow-x:hidden;overflow-y:scroll\">"
    "<div style=\"background-color:#ff0000;width:300px;height:200px\">"
    "<div style=\"background-color:#0000ff;width:20px;height:90px;margin-left:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div>"
    "</div></body></html>";
/* F-DM2 (DO-M2): F-RB + `overflow-x:visible;overflow-y:scroll` en body. */
static const char* kFDM2 =
    "<html><body style=\"overflow-x:visible;overflow-y:scroll\">"
    "<div style=\"background-color:#ff0000;width:300px;height:200px\">"
    "<div style=\"background-color:#0000ff;width:20px;height:90px;margin-left:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div>"
    "</div></body></html>";
/* F-DN1 (DO-N1): F-RV + `overflow:visible scroll` en body. */
static const char* kFDN1 =
    "<html><body style=\"overflow:visible scroll\">"
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div></div>"
    "</body></html>";
/* F-DN2 (DO-N2): F-RV + `overflow:scroll hidden` en body. */
static const char* kFDN2 =
    "<html><body style=\"overflow:scroll hidden\">"
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div></div>"
    "</body></html>";
/* F-DN3 (DO-N3): F-RV + `overflow:hidden scroll` en body. */
static const char* kFDN3 =
    "<html><body style=\"overflow:hidden scroll\">"
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div></div>"
    "</body></html>";
/* F-DVIS (DO-VIS): F-RV + `overflow:visible` en `<html>`. */
static const char* kFDVIS =
    "<html style=\"overflow:visible\"><body>"
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div></div>"
    "</body></html>";
/* F-RV (control de DO-VIS): F-RV del ciclo 19, sin declarar. */
static const char* kFRV =
    "<html><body><div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div>"
    "</div></body></html>";
/* F-DORD (DO-O1/O1b): raiz rango 0; anidado rango 100. */
static const char* kFDORD =
    "<html><body style=\"overflow-y:scroll\">"
    "<div style=\"width:100px;height:100px;overflow-y:scroll\">"
    "<div style=\"width:100px;height:200px;background-color:#ff0000\"></div>"
    "</div></body></html>";
/* F-DCLIP-B (DO-G0): F-RV + `overflow:clip` en body.
   F-DCLIP-H (DO-G1): F-RV + `overflow:clip` en `<html>`.
   F-DCLIP-B2 (DO-G2): F-DSHORT + `overflow:clip` en body.
   F-DCLIP-B3 (DO-G3): F-RV + `overflow-x:clip` en body.
   F-DCLIP-H2 (DO-G4): F-RV + `overflow-y:clip` en `<html>`. */
static const char* kFDCLIP_B =
    "<html><body style=\"overflow:clip\">"
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div></div>"
    "</body></html>";
static const char* kFDCLIP_H =
    "<html style=\"overflow:clip\"><body>"
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div></div>"
    "</body></html>";
static const char* kFDCLIP_B2 =
    "<html><body style=\"overflow:clip\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px\"></div>"
    "</body></html>";
static const char* kFDCLIP_B3 =
    "<html><body style=\"overflow-x:clip\">"
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div></div>"
    "</body></html>";
static const char* kFDCLIP_H2 =
    "<html style=\"overflow-y:clip\"><body>"
    "<div style=\"background-color:#ff0000;width:200px;height:200px\">"
    "<div style=\"width:200px;height:100px\"></div>"
    "<div style=\"background-color:#0000ff;width:190px;height:20px\"></div></div>"
    "</body></html>";
/* F-DBG (DO-BG): fondo de canvas azul en body + bloque rojo 200x40. */
static const char* kFDBG =
    "<html><body style=\"overflow-y:scroll;background-color:#0000ff\">"
    "<div style=\"background-color:#ff0000;width:200px;height:40px\"></div>"
    "</body></html>";

int main(int argc,char** argv){
 size_t regular_size,bold_size;uint8_t* regular;uint8_t* bold;aether_surface_t s=NULL;aether_html_ltr_options o;const char* prefix;Saved c,d;
 CHECK(argc==4);prefix=argv[3];regular=read_file(argv[1],&regular_size);bold=read_file(argv[2],&bold_size);
 memset(&o,0,sizeof(o));o.struct_size=sizeof(o);o.profile=AETHER_HTML_LTR_PROFILE_1;o.regular_font=regular;o.regular_font_size=regular_size;o.bold_font=bold;o.bold_font_size=bold_size;
 CHECK(aether_abi_version()==AETHER_ABI_VERSION_CURRENT&&AETHER_ABI_VERSION_GET_MINOR(aether_abi_version())==39);CHECK(aether_html_ltr_options_size()==sizeof(o));CHECK(sizeof(o)==72);CHECK(offsetof(aether_html_ltr_options,images)==56);
 OK(aether_surface_create(200,100,&s));
 /* DO-V1: F-DV, offset 0. Thumb x=194..198, y=0..50. Total 20000.
  * Puro en x=194..198,y=0..50: 188 (sobre rojo). */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDV,&o,v,1,"DO-V1 scroll 0");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-V1 T");expect_color_count_region(&c,194,0,198,50,70,70,185,255,188,"DO-V1 puro");pixel(&c,196,25,70,70,185,255);pixel(&c,196,75,0,0,255,255);pixel(&c,100,50,0,0,255,255);save(prefix,"do-v1",&c);release(&c);}
 /* DO-V2: F-DV, offset 50. Thumb y=25..75. Marcador azul en ventana
  * (0..190, 50..70). Total 20000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,50)};
  succeeds_scroll(s,kFDV,&o,v,1,"DO-V2 scroll 50");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-V2 T");pixel(&c,196,50,70,70,185,255);pixel(&c,196,10,0,0,255,255);pixel(&c,196,90,0,0,255,255);pixel(&c,100,60,255,0,0,255);save(prefix,"do-v2",&c);release(&c);}
 /* DO-V3: F-DV, offset 100. Thumb y=50..100. Marcador azul en ventana
  * (0..190, 0..20). Total 20000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,100)};
  succeeds_scroll(s,kFDV,&o,v,1,"DO-V3 scroll 100");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-V3 T");pixel(&c,196,75,70,70,185,255);pixel(&c,196,25,0,0,255,255);pixel(&c,100,10,255,0,0,255);save(prefix,"do-v3",&c);release(&c);}
 /* DO-H1: F-DH, offset 0. Thumb y=94..98, x=0..133.33. Marcador azul en
  * ventana (100..120, 0..90). Total 20000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDH,&o,v,1,"DO-H1 scroll 0");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-H1 T");pixel(&c,50,96,70,70,185,255);pixel(&c,150,96,0,0,255,255);pixel(&c,110,50,255,0,0,255);save(prefix,"do-h1",&c);release(&c);}
 /* DO-H2: F-DH, offset 50. Thumb x=33.33..166.67. Marcador azul en
  * ventana (50..70, 0..90). Total 20000. */
 {aether_scroll_container_offset_t v[1]={sc(0,50,0)};
  succeeds_scroll(s,kFDH,&o,v,1,"DO-H2 scroll 50");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-H2 T");pixel(&c,100,96,70,70,185,255);pixel(&c,10,96,0,0,255,255);pixel(&c,60,50,255,0,0,255);save(prefix,"do-h2",&c);release(&c);}
 /* DO-B1: F-DB, offset (0,0). Thumb vertical x=194..198, y=0..45.55;
  * horizontal y=94..98, x=0..128.01 (R-FRAC). Esquina (196,96)
  * (36,36,220,255) sobre rojo (R-CORNER). px(60,96) thumb sobre azul
  * (185,70,70,255); px(160,96) azul (Rev 3, D1: la fila y=96 cruza la
  * banda azul horizontal de F-DB). Total 20000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDB,&o,v,1,"DO-B1 ambos ejes");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-B1 T");pixel(&c,196,20,70,70,185,255);pixel(&c,196,60,0,0,255,255);pixel(&c,60,96,185,70,70,255);pixel(&c,160,96,255,0,0,255);pixel(&c,196,96,36,36,220,255);save(prefix,"do-b1",&c);release(&c);}
 /* DO-T1: F-DT, offset 50. Bbox del texto (1,55)-(19,67) ±2px (R-TEXT).
  * Thumb px(196,50). */
 {aether_scroll_container_offset_t v[1]={sc(0,0,50)};
  succeeds_scroll(s,kFDT,&o,v,1,"DO-T1 scroll 50");c=capture(s);
  expect_text_bbox(&c,0,0,194,100,1,55,19,67,"DO-T1 bbox");
  pixel(&c,196,50,70,70,185,255);save(prefix,"do-t1",&c);release(&c);}
 /* DO-S1: F-DV a escala 2 (viewport fisico 400x200, quarters 8), offset
  * CSS (0,0,0). Thumb fisico 100, 0..100, columna x=394..398. Total
  * 80000. Puro en x=394..398,y=0..100: 388. */
 {aether_surface_t s2=NULL;OK(aether_surface_create_scaled(200,100,8,&s2));
  aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s2,kFDV,&o,v,1,"DO-S1 escala 2");c=capture(s2);expect_count(&c,0,0,400,200,80000,"DO-S1 T");expect_color_count_region(&c,394,0,398,100,70,70,185,255,388,"DO-S1 puro");pixel(&c,396,50,70,70,185,255);pixel(&c,396,150,0,0,255,255);save(prefix,"do-s1",&c);release(&c);OK(aether_surface_destroy(s2));}
 /* DO-S2: F-DV a escala 1.25 (viewport fisico 250x125, quarters 5),
  * offset CSS (0,0,0). Thumb fisico 62.5, filas 0..61 exactas + fila 62
  * parcial (R-SCALE125), columna x=244..248. Total 31250. */
 {aether_surface_t s2=NULL;OK(aether_surface_create_scaled(200,100,5,&s2));
  aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s2,kFDV,&o,v,1,"DO-S2 escala 1.25");c=capture(s2);expect_count(&c,0,0,250,125,31250,"DO-S2 T");pixel(&c,246,30,70,70,185,255);pixel(&c,246,100,0,0,255,255);save(prefix,"do-s2",&c);release(&c);OK(aether_surface_destroy(s2));}
 /* DO-CLIP: F-DSHORT, offset 0. Fila D-CHROME-CLIP. Thumb completo
  * y=0..100 (Cambio 4). Total 8240. Puro en x=194..198,y=0..100: 388
  * (154 sobre rojo + 234 sobre transparente). Pre-Cambio-4 es
  * transparente en px(196,50) (R-DCLIP-PRE). */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDSHORT,&o,v,1,"DO-CLIP corto");c=capture(s);expect_count(&c,0,0,200,100,8240,"DO-CLIP T");expect_color_count_region(&c,194,0,198,100,70,70,185,255,154,"DO-CLIP puro rojo");expect_color_count_region(&c,194,0,198,100,70,70,70,140,234,"DO-CLIP puro transparente");pixel(&c,196,50,70,70,70,140);pixel(&c,196,96,70,70,70,140);pixel(&c,100,20,0,0,255,255);pixel(&c,100,50,0,0,0,0);save(prefix,"do-clip",&c);release(&c);}
 /* DO-CLIPH: F-DSHORT-H, offset 0. Fila D-CHROME-CLIP (eje horizontal).
  * Thumb completo y=94..98, x=0..200. Total 8800. Puro en
  * y=94..98,x=0..200: 788 (sobre transparente). */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDSHORT_H,&o,v,1,"DO-CLIPH corto");c=capture(s);expect_count(&c,0,0,200,100,8800,"DO-CLIPH T");expect_color_count_region(&c,0,94,200,98,70,70,70,140,788,"DO-CLIPH puro");pixel(&c,100,96,70,70,70,140);pixel(&c,100,20,0,0,255,255);pixel(&c,100,50,0,0,0,0);save(prefix,"do-cliph",&c);release(&c);}
 /* DO-M1: F-DM1, offset 0. Solo chrome vertical ((1,3)). Thumb
  * x=194..198, y=0..50. Sin thumb horizontal pese a rango 100:
  * px(100,96) azul (Rev 3, D1: la fila y=96 cruza la banda azul
  * de F-DB). Total 20000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDM1,&o,v,1,"DO-M1 mixto");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-M1 T");pixel(&c,196,25,70,70,185,255);pixel(&c,100,96,255,0,0,255);save(prefix,"do-m1",&c);release(&c);}
 /* DO-M2: F-DM2, offset 0. Ambos ejes ((auto,scroll) + rango 100): igual
  * geometria que DO-B1. px(60,96) thumb sobre azul (Rev 3, D1).
  * Total 20000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDM2,&o,v,1,"DO-M2 mixto");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-M2 T");pixel(&c,196,20,70,70,185,255);pixel(&c,60,96,185,70,70,255);pixel(&c,196,96,36,36,220,255);save(prefix,"do-m2",&c);release(&c);}
 /* DO-N1: F-DN1, offset 0. Normalizado (auto,scroll): solo vertical.
  * Igual que DO-V1. Total 20000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDN1,&o,v,1,"DO-N1 visible scroll");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-N1 T");pixel(&c,196,25,70,70,185,255);pixel(&c,196,75,0,0,255,255);save(prefix,"do-n1",&c);release(&c);}
 /* DO-N2: F-DN2, offset 0. Normalizado (scroll,hidden): solo horizontal
  * forzado (rango 0, thumb completo 0..200). Total 20000. Puro en
  * y=94..98,x=0..200: 788 (sobre rojo). */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDN2,&o,v,1,"DO-N2 scroll hidden");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-N2 T");expect_color_count_region(&c,0,94,200,98,70,70,185,255,788,"DO-N2 puro");pixel(&c,100,96,70,70,185,255);pixel(&c,196,50,0,0,255,255);save(prefix,"do-n2",&c);release(&c);}
 /* DO-N3: F-DN3, offset 0. Normalizado (hidden,scroll): solo vertical.
  * Igual que DO-V1. Total 20000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDN3,&o,v,1,"DO-N3 hidden scroll");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-N3 T");pixel(&c,196,25,70,70,185,255);pixel(&c,196,75,0,0,255,255);save(prefix,"do-n3",&c);release(&c);}
 /* DO-VIS: F-DVIS, html `overflow:visible`, contenido 200x200. Frame
  * identico al control sin declarar (D14): thumb 0..50, px(196,25)
  * thumb; px(196,75) rojo. Total 20000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDVIS,&o,v,1,"DO-VIS html visible");c=capture(s);
  succeeds(s,kFRV,&o,"DO-VIS control");d=capture(s);
  region_equal(&c,&d,0,0,200,100,"DO-VIS frame");
  expect_count(&c,0,0,200,100,20000,"DO-VIS T");
  pixel(&c,196,25,70,70,185,255);pixel(&c,196,75,0,0,255,255);
  save(prefix,"do-vis",&c);release(&c);release(&d);}
 /* DO-HV1: F-DVS, html y-scroll, offset 0. Igual que DO-V1 (html como
  * fuente). Total 20000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDVS,&o,v,1,"DO-HV1 html scroll 0");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-HV1 T");pixel(&c,196,25,70,70,185,255);pixel(&c,196,75,0,0,255,255);save(prefix,"do-hv1",&c);release(&c);}
 /* DO-HV2: F-DVS, html y-scroll, offset 50. Igual que DO-V2. Total
  * 20000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,50)};
  succeeds_scroll(s,kFDVS,&o,v,1,"DO-HV2 html scroll 50");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-HV2 T");pixel(&c,196,50,70,70,185,255);pixel(&c,100,60,255,0,0,255);save(prefix,"do-hv2",&c);release(&c);}
 /* DO-HB1: F-DBS, html scroll, offset (0,0). Igual que DO-B1.
  * px(60,96) thumb sobre azul (Rev 3, D1). Total 20000. */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDBS,&o,v,1,"DO-HB1 html scroll");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-HB1 T");pixel(&c,196,20,70,70,185,255);pixel(&c,60,96,185,70,70,255);pixel(&c,196,96,36,36,220,255);save(prefix,"do-hb1",&c);release(&c);}
 /* DO-O1: F-DORD, offsets raiz 0 + anidado 50. Raiz ordinal 0 (rango 0,
  * thumb completo): px(196,50) thumb sobre transparente. Anidado
  * ordinal 1 (rango 100, offset 50): thumb x=94..98, y=25..75:
  * px(96,50) thumb sobre rojo; px(50,50) rojo. Total 10400. */
 {aether_scroll_container_offset_t v[2]={sc(0,0,0),sc(1,0,50)};
  succeeds_scroll(s,kFDORD,&o,v,2,"DO-O1 raiz+anidado");c=capture(s);expect_count(&c,0,0,200,100,10400,"DO-O1 T");pixel(&c,196,50,70,70,70,140);pixel(&c,96,50,70,70,185,255);pixel(&c,50,50,0,0,255,255);save(prefix,"do-o1",&c);release(&c);}
 /* DO-O1b: F-DORD, offset 50 en raiz (ordinal 0, rango 0) -> -14, frame
  * preservado. La comprobacion de rango es precondicion (§0.4 D-ORD). */
 {aether_scroll_container_offset_t v[1]={sc(0,50,0)};
  fails_scroll(s,kFDORD,&o,v,1,AETHER_ERROR_INTERNAL,"DO-O1b raiz 50");}
 /* DO-G0 (guardia): body `overflow:clip`, alto -> -10, frame
  * preservado (fails). */
 {fails(s,kFDCLIP_B,&o,AETHER_ERROR_UNSUPPORTED,"DO-G0 body clip");}
 /* DO-G1 (guardia): html `overflow:clip`, alto -> -10, frame
  * preservado. */
 {fails(s,kFDCLIP_H,&o,AETHER_ERROR_UNSUPPORTED,"DO-G1 html clip");}
 /* DO-G2 (guardia): body `overflow:clip`, corto -> -10, frame
  * preservado. */
 {fails(s,kFDCLIP_B2,&o,AETHER_ERROR_UNSUPPORTED,"DO-G2 body clip corto");}
 /* DO-G3 (guardia): body `overflow-x:clip`, alto -> -10, frame
  * preservado (C14: clip en un eje). */
 {fails(s,kFDCLIP_B3,&o,AETHER_ERROR_UNSUPPORTED,"DO-G3 body x-clip");}
 /* DO-G4 (guardia): html `overflow-y:clip`, alto -> -10, frame
  * preservado. */
 {fails(s,kFDCLIP_H2,&o,AETHER_ERROR_UNSUPPORTED,"DO-G4 html y-clip");}
 /* DO-BG: F-DBG, body y-scroll + `background-color:#0000ff`, contenido
  * rojo 200x40. px(100,20) rojo; px(100,60) azul (255,0,0,255);
  * px(196,50) thumb sobre el fondo azul de `body` (y>=40).
  * Conteo azul (255,0,0,255) en x=0..194,y=40..100:
  * 11640 (§4.0e). Total 20000. (Rev 4, D3: el blend era
  * (70,70,70,140) derivado en Rev 3 — falso; medido en F-DBG.) */
 {aether_scroll_container_offset_t v[1]={sc(0,0,0)};
  succeeds_scroll(s,kFDBG,&o,v,1,"DO-BG fondo azul");c=capture(s);expect_count(&c,0,0,200,100,20000,"DO-BG T");expect_color_count_region(&c,0,40,194,100,255,0,0,255,11640,"DO-BG azul");pixel(&c,100,20,0,0,255,255);pixel(&c,100,60,255,0,0,255);pixel(&c,196,50,185,70,70,255);save(prefix,"do-bg",&c);release(&c);}
 OK(aether_surface_destroy(s));
 fprintf(stderr,"declared-overflow checks=%u\n",checks);
 return 0;
}
