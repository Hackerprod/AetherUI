/* External C11 surface opacity consumer: public header + production DSO only.
   Ciclo 07: opacity por la API pública de superficie (Etapa 3).
   Espejo de test_native_surface_translate.c (helpers CHECK/expected/
   pixel/save/capture/fails/succeeds). BGRA en los .bgra y en las aserciones.
   Div rojo #ff0000 para contraste máximo; body blanco. */
#include <aether/aether.h>
#include <aether/aether_b0_source.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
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
static aether_status_t render(aether_surface_t s,const char* html,const aether_html_ltr_options* o){return aether_surface_render_html_ltr(s,html,strlen(html),o);}
static void fails(aether_surface_t s,const char* html,const aether_html_ltr_options* o,aether_status_t want,const char* label){Saved before=capture(s);expected(render(s,html,o),want,label);unchanged(s,&before);release(&before);}
static void succeeds(aether_surface_t s,const char* html,const aether_html_ltr_options* o,const char* label){uint64_t seq=sequence_or_zero(s);expected(render(s,html,o),AETHER_OK,label);CHECK(query(s).sequence==seq+1);}

/* O4: dos frames byte-idénticos en píxeles (la secuencia difiere en 1:
 * cada render con éxito incrementa; NO usar unchanged(), que exige la
 * misma secuencia y es para renders rechazados). Suma 1 check. */
static void require_same_pixels(const Saved* a,const Saved* b,const char* label){
 ++checks;
 if(a->i.byte_count!=b->i.byte_count||memcmp(a->pixels,b->pixels,(size_t)a->i.byte_count)){
  fprintf(stderr,"FAIL %s: frames differ (bytes %llu vs %llu)\n",label,
          (unsigned long long)a->i.byte_count,(unsigned long long)b->i.byte_count);
  exit(1);
 }
}
/* O6: escanea todo el frame buscando al menos min_count píxeles exactos
 * (b,g,r,a). Suma 1 check. Si no hay ninguno, reporta el píxel más oscuro
 * encontrado (decisión Q4: la posición exacta del glifo depende del layout;
 * no se debilita la fila en silencio). */
static void require_scan_pixel(aether_surface_t s,unsigned b,unsigned g,unsigned r,unsigned a,unsigned min_count,const char* label){
 ++checks;Saved c=capture(s);unsigned found=0;unsigned darkest=255u*4;unsigned db=0,dg=0,dr=0,da=0;
 for(size_t k=0;k<(size_t)c.i.byte_count;k+=4){
  if(c.pixels[k]==b&&c.pixels[k+1]==g&&c.pixels[k+2]==r&&c.pixels[k+3]==a)++found;
  unsigned sum=(unsigned)c.pixels[k]+(unsigned)c.pixels[k+1]+(unsigned)c.pixels[k+2];
  if(sum<darkest){darkest=sum;db=c.pixels[k];dg=c.pixels[k+1];dr=c.pixels[k+2];da=c.pixels[k+3];}
 }
 if(found<min_count){
  fprintf(stderr,"FAIL %s: found %u pixels (%u,%u,%u,%u), want >= %u; darkest (%u,%u,%u,%u)\n",
          label,found,b,g,r,a,min_count,db,dg,dr,da);
  exit(1);
 }
 release(&c);
}

/* Body de todas las páginas O: blanco, padding 24, ancho 480. Div rojo
 * 100x40 en (24,24), SIN texto salvo O6. */
static char* o_page(const char* div_style,const char* div_inner){char* html=(char*)malloc(4096);CHECK(html);CHECK(snprintf(html,4096,"<html><body style=\"background-color:#ffffff;padding-left:24px;padding-top:24px;width:480px\"><div style=\"%s\">%s</div></body></html>",div_style,div_inner)>0);return html;}
static char* o_div_style(const char* opacity_value){char* style=(char*)malloc(1024);CHECK(style);CHECK(snprintf(style,1024,"background-color:#ff0000;opacity:%s;width:100px;padding-top:20px;padding-bottom:20px",opacity_value)>0);return style;}
/* Ciclo 07 (m13 del ciclo 05): g8_admitted toma el píxel (50,40) fijo —
 * todas las filas G8 usan el mismo div 100x40 en (24,24). */
static void o8_admitted(aether_surface_t s,const aether_html_ltr_options* o,const char* value,unsigned b,unsigned g,unsigned r){char* style=o_div_style(value);char* html=o_page(style,"");Saved c;succeeds(s,html,o,value);c=capture(s);pixel(&c,50,40,b,g,r,255);release(&c);free(style);free(html);}
static void o8_rejected(aether_surface_t s,const aether_html_ltr_options* o,const char* value){char* style=o_div_style(value);char* html=o_page(style,"");fails(s,html,o,AETHER_ERROR_UNSUPPORTED,value);free(style);free(html);}
static void page_rejected(aether_surface_t s,const aether_html_ltr_options* o,const char* html,const char* label){fails(s,html,o,AETHER_ERROR_UNSUPPORTED,label);}
/* O5: div rojo .5 con div verde .5 dentro (verde 50x20 en (24,44)). */
static const char* o5_page="<html><body style=\"background-color:#ffffff;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#ff0000;opacity:.5;width:100px;padding-top:20px;padding-bottom:20px\"><div style=\"background-color:#00ff00;opacity:.5;width:50px;padding-top:10px;padding-bottom:10px\"></div></div></body></html>";
/* O6: div .5 con texto (color #202020 por defecto). */
static const char* o6_page="<html><body style=\"background-color:#ffffff;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#ff0000;opacity:.5;width:100px;padding-top:20px;padding-bottom:20px\"><p>Correo electrónico</p></div></body></html>";
/* O7: gradiente + sombra en grupo (sin texto); geometría 100x40 en (24,24),
 * píxeles de K8 (§2.3). El div NO lleva background-color (el gradiente
 * opaco cubre el div). */
static const char* o7_page="<html><body style=\"background-color:#ffffff;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-image:linear-gradient(in srgb 90deg, red, blue);background-repeat:no-repeat;box-shadow:4px 4px 8px #000000;opacity:.5;width:100px;padding-top:20px;padding-bottom:20px\"></div></body></html>";
/* O8: n niveles opacity:.5 anidados + div rojo interior 100x40 en (24,24). */
static char* nested_page(int levels){
 char* html=(char*)malloc(8192);CHECK(html);
 int n=snprintf(html,8192,"<html><body style=\"background-color:#ffffff;padding-left:24px;padding-top:24px;width:480px\">");
 for(int k=0;k<levels;++k)n+=snprintf(html+n,8192-(size_t)n,"<div style=\"opacity:.5\">");
 n+=snprintf(html+n,8192-(size_t)n,"<div style=\"background-color:#ff0000;width:100px;padding-top:20px;padding-bottom:20px\"></div>");
 for(int k=0;k<levels;++k)n+=snprintf(html+n,8192-(size_t)n,"</div>");
 n+=snprintf(html+n,8192-(size_t)n,"</body></html>");
 CHECK(n>0&&(size_t)n<8192);
 return html;
}
/* G8 opacity en <html>: no es propiedad heredada, se rechaza. */
static const char* g8_html_page="<html style=\"opacity:.5\"><body style=\"background-color:#ffffff;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#ff0000;width:100px;padding-top:20px;padding-bottom:20px\"></div></body></html>";
/* G8 opacity en <body>: la raíz del layout; se rechaza en css() (Q2). */
static const char* g8_body_page="<html><body style=\"opacity:.5;background-color:#ffffff;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#ff0000;width:100px;padding-top:20px;padding-bottom:20px\"></div></body></html>";
/* G8 área cero: div vacío sin padding (480x0) con opacity:.5. */
static const char* g8_zero_page="<html><body style=\"background-color:#ffffff;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#ff0000;opacity:.5\"></div></body></html>";
/* G-B0: misma página que el G-B0 de translate, con opacity:.5 en lugar de
 * transform. La ruta B0 YA admite opacity (ciclo 08); la página sigue sin
 * fondo en body (marco transparente). */
static const char* g_b0_page=
    "<!doctype html><html lang=\"es\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">"
    "<title>bg opacity</title><style>"
    "html{font-family:AetherB0;font-size:16px;font-weight:400;line-height:24px;"
    "color:#202020;white-space:nowrap}"
    "body{display:block}"
    ".box{display:block;width:100px;padding-top:20px;padding-bottom:20px;"
    "background-color:#ff0000;opacity:.5}"
    "</style></head><body><div class=\"box\"></div></body></html>";

int main(int argc,char** argv){
 size_t regular_size,bold_size;uint8_t* regular;uint8_t* bold;aether_surface_t s=NULL;aether_html_ltr_options o,v1;const char* prefix;Saved c;
 CHECK(argc==4);prefix=argv[3];regular=read_file(argv[1],&regular_size);bold=read_file(argv[2],&bold_size);
 memset(&o,0,sizeof(o));o.struct_size=sizeof(o);o.profile=AETHER_HTML_LTR_PROFILE_1;o.regular_font=regular;o.regular_font_size=regular_size;o.bold_font=bold;o.bold_font_size=bold_size;
 CHECK(aether_abi_version()==AETHER_ABI_VERSION_CURRENT&&AETHER_ABI_VERSION_GET_MINOR(aether_abi_version())==39);CHECK(aether_html_ltr_options_size()==sizeof(o));CHECK(sizeof(o)==72);CHECK(offsetof(aether_html_ltr_options,images)==56);
 v1=o;v1.struct_size=(uint32_t)offsetof(aether_html_ltr_options,images);
 OK(aether_surface_create(640,320,&s));
 /* O1 — opacity:.5. */
 static const char* o1_page="<html><body style=\"background-color:#ffffff;padding-left:24px;padding-top:24px;width:480px\"><div style=\"background-color:#ff0000;opacity:.5;width:100px;padding-top:20px;padding-bottom:20px\"></div></body></html>";
 succeeds(s,o1_page,&o,"O1 opacity .5");c=capture(s);pixel(&c,50,40,127,127,255,255);pixel(&c,150,20,255,255,255,255);save(prefix,"o1",&c);release(&c);
 /* O2a — opacity:.25. */
 {char* style=o_div_style(".25");char* html=o_page(style,"");succeeds(s,html,&o,"O2a opacity .25");c=capture(s);pixel(&c,50,40,191,191,255,255);save(prefix,"o2a",&c);release(&c);free(style);free(html);}
 /* O2b — opacity:.75. */
 {char* style=o_div_style(".75");char* html=o_page(style,"");succeeds(s,html,&o,"O2b opacity .75");c=capture(s);pixel(&c,50,40,64,64,255,255);save(prefix,"o2b",&c);release(&c);free(style);free(html);}
 /* O3 — opacity:0 (invisible). */
 {char* style=o_div_style("0");char* html=o_page(style,"");succeeds(s,html,&o,"O3 opacity 0");c=capture(s);pixel(&c,50,40,255,255,255,255);save(prefix,"o3",&c);release(&c);free(style);free(html);}
 /* O4 — opacity:1 idéntica a sin opacity (frames byte-idénticos). */
 {char* html1=o_page("background-color:#ff0000;width:100px;padding-top:20px;padding-bottom:20px","");
  char* html2=o_page("background-color:#ff0000;opacity:1;width:100px;padding-top:20px;padding-bottom:20px","");
  succeeds(s,html1,&o,"O4 sin opacity");Saved a=capture(s);pixel(&a,50,40,0,0,255,255);
  succeeds(s,html2,&o,"O4 opacity:1");Saved b=capture(s);pixel(&b,50,40,0,0,255,255);
  require_same_pixels(&a,&b,"O4 frames byte-identicos");release(&a);release(&b);free(html1);free(html2);}
 /* O5 — anidados .5/.5. */
 succeeds(s,o5_page,&o,"O5 anidados");c=capture(s);pixel(&c,49,54,127,191,191,255);pixel(&c,90,40,127,127,255,255);save(prefix,"o5",&c);release(&c);
 /* O6 — texto en grupo (escaneo, no coordenada fija: decisión Q4). */
 succeeds(s,o6_page,&o,"O6 texto en grupo");c=capture(s);pixel(&c,10,10,255,255,255,255);save(prefix,"o6",&c);release(&c);
 require_scan_pixel(s,143,143,143,255,1,"O6 glifo #202020 a .5");
 /* O7 — gradiente + sombra en grupo. */
 succeeds(s,o7_page,&o,"O7 gradiente+sombra");c=capture(s);pixel(&c,74,44,192,127,190,255);pixel(&c,130,50,221,221,221,255);pixel(&c,128,64,208,208,208,255);pixel(&c,126,30,194,194,194,255);save(prefix,"o7",&c);release(&c);
 /* O8a — 8 niveles .5. */
 {char* html=nested_page(8);succeeds(s,html,&o,"O8a 8 niveles");c=capture(s);pixel(&c,50,40,254,254,255,255);save(prefix,"o8a",&c);release(&c);free(html);}
 /* O8b — 9 niveles: LIMIT_EXCEEDED (-11) en PREPARATION. */
 {char* html=nested_page(9);fails(s,html,&o,AETHER_ERROR_LIMIT_EXCEEDED,"O8b 9 niveles");free(html);}
 /* G7 — compatibilidad v1 y perfil 2 (la opacidad no necesita imágenes). */
 {char* style=o_div_style(".5");char* html=o_page(style,"");aether_html_ltr_options p2=o;p2.profile=AETHER_HTML_LTR_PROFILE_STATIC_CONTROLS_2;succeeds(s,html,&v1,"G7a o1 v1");c=capture(s);pixel(&c,50,40,127,127,255,255);release(&c);succeeds(s,html,&p2,"G7b o1 profile 2");c=capture(s);pixel(&c,50,40,127,127,255,255);save(prefix,"g7",&c);release(&c);free(style);free(html);}
 /* G8 — coherencia admisión/compilador: 14 admitidos. */
 o8_admitted(s,&o,"1",0,0,255);
 o8_admitted(s,&o,".5",127,127,255);
 o8_admitted(s,&o,"0.5",127,127,255);
 o8_admitted(s,&o,"50%",127,127,255);
 o8_admitted(s,&o,"2",0,0,255);
 o8_admitted(s,&o,"-1",255,255,255);
 o8_admitted(s,&o,"150%",0,0,255);
 o8_admitted(s,&o,"-50%",255,255,255);
 o8_admitted(s,&o,"+.5",127,127,255);
 o8_admitted(s,&o,"5e-1",127,127,255);
 o8_admitted(s,&o,"1e-999",255,255,255);
 o8_admitted(s,&o,"0",255,255,255);
 o8_admitted(s,&o,"0%",255,255,255);
 o8_admitted(s,&o,"100%",0,0,255);
 /* G8 — 12 rechazados (-10 UNSUPPORTED). */
 {const char* bad_opacity[]={"inherit","initial","unset","NaN","inf","1e999","calc(.5)",".5 .5","50 %","5.",".5px","50px"};
  for(size_t k=0;k<sizeof(bad_opacity)/sizeof(bad_opacity[0]);++k)o8_rejected(s,&o,bad_opacity[k]);}
 /* G8 — valor vacío: -6 INVALID_ARGUMENT (patrón del ciclo 05). */
 {char* style=o_div_style("");char* html=o_page(style,"");fails(s,html,&o,AETHER_ERROR_INVALID_ARGUMENT,"G8 empty value");free(style);free(html);}
 page_rejected(s,&o,g8_html_page,"G8 opacity on html");
 page_rejected(s,&o,g8_body_page,"G8 opacity on body");
 /* G8 — área cero: div vacío sin padding, OK. */
 succeeds(s,g8_zero_page,&o,"G8 zero area");c=capture(s);pixel(&c,24,24,255,255,255,255);save(prefix,"g8-zero",&c);release(&c);
 /* G-B0 — ciclo 08 (Cambio 7): la ruta B0 YA admite opacity. El ciclo 07
  * fijo aqui el rechazo (CSS_LOSS); los Cambios 1-2 de este ciclo lo
  * abren, asi que la fila pasa a exigir exito con los pixeles de marco
  * transparente (S-O6t, plan §2.3): la pagina NO cambia (sigue sin fondo
  * en body), asi que sus pixeles son (0,0,128,128), NO los de B-O1
  * (cuerpo blanco). */
 {
  aether_b0_source_options_v2 bo;memset(&bo,0,sizeof(bo));bo.struct_size=sizeof(bo);bo.version=2;bo.regular_font=regular;bo.regular_font_size=regular_size;bo.bold_font=bold;bo.bold_font_size=bold_size;
  aether_b0_source_diagnostic_v1 d;memset(&d,0,sizeof(d));d.struct_size=sizeof(d);d.version=1;
  aether_b0_source_t bs=NULL;
  int rc=aether_b0_source_create_v2(200,100,g_b0_page,strlen(g_b0_page),&bo,&bs,&d);
  fprintf(stderr,"G-B0 diag: rc=%d status=%d stage=%u reason=%u\n",rc,d.status,d.stage,d.reason);
  CHECK(rc==AETHER_OK&&bs!=NULL);
  CHECK(d.status==AETHER_OK&&d.stage==0&&d.reason==0);
  OK(aether_b0_source_render(bs,&d));
  aether_b0_source_frame_info_v1 fi;memset(&fi,0,sizeof(fi));fi.struct_size=sizeof(fi);fi.version=1;
  OK(aether_b0_source_copy_frame(bs,&fi,NULL,0));
  CHECK(fi.width==200&&fi.height==100&&fi.stride==800&&fi.byte_count==80000&&fi.sequence==1&&fi.format==AETHER_PIXEL_FORMAT_BGRA8_PREMULTIPLIED);
  {Saved b0;memset(&b0,0,sizeof(b0));b0.i.struct_size=sizeof(b0.i);b0.i.width=fi.width;b0.i.height=fi.height;b0.i.format=fi.format;b0.i.stride=fi.stride;b0.i.byte_count=fi.byte_count;b0.i.sequence=fi.sequence;
   b0.pixels=(uint8_t*)malloc((size_t)fi.byte_count);CHECK(b0.pixels);
   OK(aether_b0_source_copy_frame(bs,&fi,b0.pixels,(size_t)fi.byte_count));
   ++checks;pixel(&b0,50,20,0,0,128,128);pixel(&b0,0,0,0,0,128,128);pixel(&b0,150,50,0,0,0,0);
   save(prefix,"g-b0",&b0);release(&b0);}
  OK(aether_b0_source_destroy(bs));
 }
 succeeds(s,o1_page,&o,"final recovery");
 free(regular);free(bold);c=capture(s);save(prefix,"final",&c);release(&c);OK(aether_surface_destroy(s));printf("PASS surface opacity checks=%u\n",checks);return 0;
}
