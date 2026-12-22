/* Consumidor C11 externo: solo cabeceras publicas instaladas y el DSO.
 *
 * Exactitud del rasterizado por tramos del render propio (roadmap T0.6).
 * El rasterizador pinta por tramos lo que puede decidir sin muestrear y deja el
 * resto al cuerpo pixel a pixel (el oraculo). AETHER_SURFACE_RENDER_REFERENCE
 * fuerza el oraculo para todo. Esta prueba pinta cada escena de las dos formas,
 * en las cuatro escalas de dispositivo, y exige que no difiera ni un byte.
 *
 *  - Casos dirigidos: uno o mas por ruta rapida (relleno, trazo con hueco,
 *    gradiente, bordes por lado, sombra, glifos). Se pintan en modo estricto y
 *    tienen que pintarse: si el modo estricto rechaza uno, la prueba falla.
 *  - Escenas generadas: generador determinista con semilla fija. Una escena que
 *    el modo estricto rechaza se compara en modo diagnostico (las dos pasadas
 *    aproximan lo mismo, asi que la comparacion sigue siendo valida).
 *
 * Que cada ruta rapida tiene un caso que la vigila se comprueba con
 * scripts/span_equivalence_mutations.py, que rompe cada ruta por separado y
 * exige que esta prueba falle.
 *
 * argv[1] = DejaVuSans.ttf, argv[2] = DejaVuSans-Bold.ttf (fixtures del repo).
 * argv[3] = numero de escenas generadas (opcional, por defecto 48).
 * argv[4] = semilla (opcional, por defecto 0x41455448).
 * AETHER_SPAN_EQUIVALENCE_VERBOSE=1 imprime el modo y el motivo de cada escena. */
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); exit(1); } } while(0)
#define OK(x) CHECK((x)==AETHER_OK)
enum { VIEW_W=320, VIEW_H=240 };
typedef struct { aether_doc_t doc; aether_style_runtime_t runtime; aether_style_map_t styles; aether_layout_engine_t engine; aether_layout_result_t layout; aether_display_list_builder_t builder; aether_display_list_t list; } Scene;
static unsigned char* slurp(const char* path,size_t* size) {
    FILE* f=fopen(path,"rb");CHECK(f!=NULL);CHECK(fseek(f,0,SEEK_END)==0);long n=ftell(f);CHECK(n>0);CHECK(fseek(f,0,SEEK_SET)==0);
    unsigned char* bytes=malloc((size_t)n);CHECK(bytes!=NULL);CHECK(fread(bytes,1,(size_t)n,f)==(size_t)n);fclose(f);*size=(size_t)n;return bytes;
}
static Scene scene(aether_text_host_t host,const char* html,const char* css) {
    Scene s={0}; OK(aether_doc_create(&s.doc));OK(aether_doc_parse_html(s.doc,html));
    aether_style_runtime_options_t options={0};aether_style_environment_t env={(float)VIEW_W,(float)VIEW_H,1,16,0,0,0};int64_t sheet=0;aether_style_update_t* updates=NULL;
    OK(aether_style_runtime_create(&options,&env,NULL,NULL,&s.runtime));
    OK(aether_style_runtime_add_stylesheet(s.runtime,"*{margin:0;padding:0;border:0;}html,body,div,p{display:block;}",0,"reset",&sheet,NULL));
    OK(aether_style_runtime_add_stylesheet(s.runtime,css,2,"consumer",&sheet,NULL));
    int32_t count=aether_style_runtime_resolve_subtree(s.runtime,aether_doc_get_document_element(s.doc),&updates);CHECK(count>=0);aether_style_updates_free(updates,count);
    OK(aether_style_runtime_create_resolved_style_map(s.runtime,s.doc,&s.styles));
    OK(aether_layout_create(aether_text_host_measure,host,&s.engine));
    aether_layout_set_contextual_text_measurer(s.engine,aether_text_host_measure_contextual,host);
    aether_layout_set_text_measure_options(s.engine,AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
    OK(aether_layout_set_font_metrics(s.engine,aether_text_host_font_metrics,host));
    OK(aether_layout_layout(s.engine,s.doc,s.styles,(float)VIEW_W,(float)VIEW_H,NULL,NULL,&s.layout));
    OK(aether_display_list_builder_create(aether_text_host_measure,host,&s.builder));
    aether_display_list_builder_set_contextual_text_measurer(s.builder,aether_text_host_measure_contextual,host);
    OK(aether_display_list_build(s.builder,s.layout,NULL,&s.list));return s;
}
static void release(Scene* s) {aether_display_list_destroy(s->list);aether_display_list_builder_destroy(s->builder);aether_layout_result_destroy(s->layout);aether_layout_destroy(s->engine);aether_style_map_destroy(s->styles);aether_style_runtime_destroy(s->runtime);aether_doc_destroy(s->doc);}
static unsigned char* frame(aether_surface_t s,size_t* bytes) {
    aether_surface_frame_info i;memset(&i,0,sizeof(i));i.struct_size=sizeof(i);OK(aether_surface_copy_frame(s,&i,NULL,0));
    unsigned char* px=malloc((size_t)i.byte_count);CHECK(px!=NULL);OK(aether_surface_copy_frame(s,&i,px,(size_t)i.byte_count));*bytes=(size_t)i.byte_count;return px;
}
static aether_surface_render_report_t report(void) {aether_surface_render_report_t r;memset(&r,0,sizeof(r));r.size=sizeof(r);return r;}

/* ---- Generador determinista ------------------------------------------------ */
static uint32_t rng_state;
static uint32_t rnd(uint32_t n) {uint32_t x=rng_state;x^=x<<13;x^=x>>17;x^=x<<5;rng_state=x;return n?x%n:x;}
typedef struct { char text[4096]; size_t used; } Buf;
static void put(Buf* b,const char* format,...) {
    va_list args;va_start(args,format);int n=vsnprintf(b->text+b->used,sizeof(b->text)-b->used,format,args);va_end(args);
    CHECK(n>=0&&(size_t)n<sizeof(b->text)-b->used);b->used+=(size_t)n;
}
/* Cada sorteo va en su propia sentencia. El orden en que se evaluan los
 * argumentos de una llamada no esta fijado en C, y con los sorteos dentro de
 * los argumentos GCC y MSVC generaban escenas distintas con la misma semilla
 * (en MSVC la generada 41 salia del modo estricto). El orden de aqui es el que
 * seguia GCC, asi que las 48 escenas de Linux no cambian. */
typedef struct { char text[16]; } Len;
typedef struct { char text[32]; } Color;
/* Longitudes con y sin parte fraccionaria: los cantos fraccionarios son los que
 * separan los pixeles enteros (tramo) de los parciales (oraculo). */
static Len len(uint32_t max) {
    static const char* const fractions[]={"",".25",".5",".3",".75",".0625","",""};
    Len l;const char* fraction=fractions[rnd(8)];const unsigned whole=(unsigned)rnd(max+1);
    snprintf(l.text,sizeof(l.text),"%u%spx",whole,fraction);return l;
}
static Color color(void) {
    static const char* const alphas[]={"1","1",".5",".35",".8",".04"};
    Color c;const char* alpha=alphas[rnd(6)];
    const unsigned blue=(unsigned)rnd(256);const unsigned green=(unsigned)rnd(256);const unsigned red=(unsigned)rnd(256);
    snprintf(c.text,sizeof(c.text),"rgba(%u,%u,%u,%s)",red,green,blue,alpha);return c;
}
enum { KINDS=13 };
static void box(Buf* b,const char* cls,uint32_t kind) {
    {const Len height=len(40);const Len side=len(14);const Len top=len(9);put(b,".%s{margin:%s %s;height:%s;",cls,top.text,side.text,height.text);}
    if(rnd(3)==0){const Len width=len(260);put(b,"width:%s;",width.text);}
    switch(kind) {
    case 0: {const Color fill=color();const Len padding=len(8);put(b,"padding:%s;background:%s;",padding.text,fill.text);break;}
    case 1: {const Len radius=len(18);const Color fill=color();put(b,"background:%s;border-radius:%s;",fill.text,radius.text);break;}
    case 2: {const Color edge=color();const Len width=len(9);put(b,"border:%s solid %s;",width.text,edge.text);
             if(rnd(2)){const Color fill=color();put(b,"background:%s;",fill.text);}break;}
    case 3: {const Len radius=len(16);const Color edge=color();const Len width=len(7);put(b,"border:%s solid %s;border-radius:%s;",width.text,edge.text,radius.text);break;}
    case 4: {const Color left=color();const Color bottom=color();const Color right=color();const Color top=color();
             const Len wl=len(14);const Len wb=len(6);const Len wr=len(12);const Len wt=len(9);
             put(b,"border-style:solid;border-width:%s %s %s %s;border-color:%s %s %s %s;",wt.text,wr.text,wb.text,wl.text,top.text,right.text,bottom.text,left.text);
             if(rnd(2)){const Color fill=color();put(b,"background:%s;",fill.text);}break;}
    case 5: {static const char* const axes[]={"0deg","90deg","180deg","270deg","to right","to bottom"};
             const Color second=color();const Color first=color();const char* axis=axes[rnd(6)];
             put(b,"background:linear-gradient(%s,%s,%s",axis,first.text,second.text);
             if(rnd(2)){const Color third=color();put(b,",%s",third.text);}put(b,");");break;}
    case 6: {const unsigned stop=10+rnd(80);const Color third=color();const Color second=color();const Color first=color();const unsigned angle=(unsigned)rnd(360);
             put(b,"background:linear-gradient(%udeg,%s %u%%,%s %u%%,%s);",angle,first.text,stop,second.text,stop,third.text);break;}
    case 7: {const Len radius=len(14);const Color second=color();const Color first=color();
             const unsigned quarter=(unsigned)rnd(4)*90;const unsigned tilt=(unsigned)rnd(2)*30;
             put(b,"background:linear-gradient(%udeg,%s,%s);border-radius:%s;",quarter+tilt,first.text,second.text,radius.text);break;}
    case 8: {const Color shade=color();const Len spread=len(5);const Len blur=len(18);const int dy=(int)rnd(13)-6;
             const unsigned half=(unsigned)rnd(2)*5;const int dx=(int)rnd(13)-6;const Color fill=color();
             put(b,"background:%s;box-shadow:%d.%upx %dpx %s %s %s;",fill.text,dx,half,dy,blur.text,spread.text,shade.text);
             if(rnd(2)){const Len radius=len(16);put(b,"border-radius:%s;",radius.text);}break;}
    case 9: {const unsigned tenths=(unsigned)(2+rnd(7));const Color fill=color();put(b,"background:%s;opacity:.%u;",fill.text,tenths);break;}
    case 10: {const Color fill=color();put(b,"overflow:hidden;background:%s;",fill.text);
              if(rnd(2)){const Len radius=len(12);put(b,"border-radius:%s;",radius.text);}break;}
    case 11: {const int dy=(int)rnd(9)-4;const unsigned half=(unsigned)rnd(2)*5;const int dx=(int)rnd(15)-7;const Color fill=color();
              put(b,"background:%s;transform:translate(%d.%upx,%d.25px);",fill.text,dx,half,dy);break;}
    default: {const Color shade=color();const int dy=(int)rnd(5)-2;const int dx=(int)rnd(5)-2;const Color ink=color();
              put(b,"color:%s;text-shadow:%dpx %dpx 0 %s;",ink.text,dx,dy,shade.text);break;}
    }
    put(b,"}");
}
static const char* const generated_html="<body><div class='o'><div class='a'><p>Texto uno: \xc3\xb1, 1.234,56</p></div><div class='b'></div><div class='c'><p>Dos</p></div><div class='d'></div><div class='e'><div class='f'><p>Texto largo dentro de una caja que puede recortar</p></div></div><div class='g'></div><div class='h'><p>Fin</p></div></div></body>";
static void generate(Buf* b) {
    static const char* const classes[]={"a","b","c","d","e","f","g","h"};
    b->used=0;b->text[0]=0;
    const Len padding=len(10);const unsigned size=11+(unsigned)rnd(9);const Color ink=color();
    const int white=rnd(2)!=0;Color page={"#fff"};if(!white)page=color();
    put(b,"body{background:%s;color:%s;font-family:sans-serif;font-size:%upx}.o{padding:%s;}",page.text,ink.text,size,padding.text);
    for(size_t i=0;i<sizeof(classes)/sizeof(classes[0]);++i)box(b,classes[i],rnd(KINDS));
}

/* ---- Comparacion ------------------------------------------------------------ */
static const uint32_t quarters[]={4,5,6,8}; /* x1, x1.25, x1.5, x2 */
enum { SCALES=4 };
static aether_surface_t surfaces[SCALES];
static int verbose;
typedef struct { int comparisons,strict,diagnostic; uint64_t bytes; } Totals;
/* Devuelve 1 si la escena se pinto en modo estricto. */
static int compare(aether_text_host_t host,const char* html,const char* css,int must_be_strict,const char* name,Totals* totals) {
    Scene q=scene(host,html,css);int strict_everywhere=1;
    for(int t=0;t<SCALES;++t) {
        aether_surface_render_report_t ra=report(),rb=report();
        uint32_t flags=0;
        aether_status_t status=aether_surface_render_with_text(surfaces[t],q.list,host,flags,&ra);
        if(status!=AETHER_OK) {
            if(verbose||must_be_strict)fprintf(stderr,"%s x%.2f: estricto rechaza (estado %d, comando %d, etiqueta %d, motivo %u)\n",name,quarters[t]/4.0,(int)status,(int)ra.first_issue_index,(int)ra.first_issue_tag,(unsigned)ra.first_issue_reason);
            CHECK(!must_be_strict);
            strict_everywhere=0;flags=AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE;ra=report();
            OK(aether_surface_render_with_text(surfaces[t],q.list,host,flags,&ra));
        }
        size_t an=0,bn=0;unsigned char* by_spans=frame(surfaces[t],&an);
        OK(aether_surface_render_with_text(surfaces[t],q.list,host,flags|AETHER_SURFACE_RENDER_REFERENCE,&rb));
        unsigned char* by_pixels=frame(surfaces[t],&bn);
        CHECK(an==bn&&an>0);
        CHECK(ra.commands==rb.commands&&ra.glyphs==rb.glyphs&&ra.degraded==rb.degraded&&ra.dropped==rb.dropped&&ra.issue_count==rb.issue_count);
        /* El presupuesto se cobra por tramos con el mismo recuento que el oraculo. */
        if(ra.raster_work!=rb.raster_work){fprintf(stderr,"FAIL %s x%.2f: trabajo cobrado %llu por tramos y %llu por el oraculo\nCSS: %s\n",name,quarters[t]/4.0,(unsigned long long)ra.raster_work,(unsigned long long)rb.raster_work,css);exit(1);}
        CHECK(ra.raster_work>0);
        if(memcmp(by_spans,by_pixels,an)!=0) {
            size_t at=0;while(by_spans[at]==by_pixels[at])++at;
            const size_t pixel=at/4,width=an/4/(size_t)((VIEW_H*quarters[t]+2)/4);
            fprintf(stderr,"FAIL %s x%.2f: tramos y oraculo difieren en el pixel (%zu,%zu), canal %zu: %u frente a %u\nCSS: %s\n",name,quarters[t]/4.0,pixel%width,pixel/width,at%4,(unsigned)by_spans[at],(unsigned)by_pixels[at],css);
            exit(1);
        }
        /* Se pinto de verdad: el frame no es un unico color. */
        int varied=0;for(size_t i=4;i<an&&!varied;i+=4)varied=memcmp(by_spans,by_spans+i,4)!=0;
        if(must_be_strict)CHECK(varied);
        free(by_spans);free(by_pixels);
        ++totals->comparisons;totals->bytes+=an;if(flags)++totals->diagnostic;else ++totals->strict;
    }
    if(verbose)fprintf(stderr,"%s: %s\n",name,strict_everywhere?"estricto":"diagnostico");
    release(&q);return strict_everywhere;
}

/* Casos dirigidos: cada uno apunta a una ruta rapida de render_kernel.h. */
typedef struct { const char* name; const char* html; const char* css; } Directed;
#define BOXES "<body><div class='o'><div class='a'></div><div class='b'></div><div class='c'></div><div class='d'></div></div></body>"
#define TEXTS "<body><div class='o'><div class='a'><p>Tramos y p\xc3\xadxeles: \xc3\xb1, 1.234,56</p></div><div class='b'><p>Segunda l\xc3\xadnea con m\xc3\xa1s texto para cruzar la caja</p></div></div></body>"
static const Directed directed[]={
    {"relleno entero y fraccionario",BOXES,"body{background:#fff}.o{padding:7.3px;background:#e8eef7}.a{height:20px;background:#36c}.b{margin:3.3px 7.7px;height:17.25px;background:rgba(20,90,200,.35)}.c{width:133.4px;height:27.25px;background:#fc0}.d{height:18px;margin-left:-12.5px;background:rgba(0,0,0,.5)}"},
    {"relleno redondeado",BOXES,"body{background:#fff}.o{padding:8px;background:#eef;border-radius:14px}.a{height:30px;border-radius:9px;background:#36c}.b{margin:4.5px;height:22.5px;border-radius:11.25px;background:rgba(200,30,30,.6)}.c{height:12px;border-radius:40px;background:#090}.d{height:9.5px;border-radius:2.5px;background:#222}"},
    {"trazo uniforme con hueco",BOXES,"body{background:#fff}.o{padding:8px}.a{height:30px;border:2px solid #36c}.b{margin:5.5px 3.25px;height:21.5px;border:3.5px solid rgba(200,30,30,.6);background:rgba(0,0,0,.1)}.c{height:14px;border:7px solid #090}.d{margin-top:4px;height:0;border:1px solid #222}"},
    {"trazo redondeado con hueco redondeado",BOXES,"body{background:#fff}.o{padding:8px}.a{height:34px;border:2px solid #36c;border-radius:9px}.b{margin:5.5px 3.25px;height:25.5px;border:3.5px solid rgba(200,30,30,.6);border-radius:12.5px}.c{height:20px;border:6px solid #090;border-radius:4px}.d{margin-top:4px;height:16px;border:1px solid #222;border-radius:30px}"},
    {"gradiente vertical y horizontal",BOXES,"body{background:#fff}.o{padding:8px;background:linear-gradient(180deg,#123,#456)}.a{height:30px;background:linear-gradient(90deg,#4f46e5,#06b6d4)}.b{margin:4.5px 6.25px;height:25.5px;background:linear-gradient(0deg,rgba(255,0,0,.5),rgba(0,0,255,.9))}.c{height:20px;background:linear-gradient(270deg,#fc0,#090,#036)}.d{margin-top:3px;height:18px;background:linear-gradient(to right,#000 50%,#fff 50%)}"},
    {"gradiente diagonal, paradas duras y radio",BOXES,"body{background:#fff}.o{padding:8px}.a{height:40px;background:linear-gradient(30deg,red 10%,blue 10%,blue 60%,#0c0 60%)}.b{margin:4.5px 6.25px;height:30.5px;border-radius:10px;background:linear-gradient(90deg,#4f46e5,#06b6d4)}.c{height:26px;border-radius:13px;background:linear-gradient(135deg,rgba(0,0,0,.2),rgba(0,0,0,.9))}.d{margin-top:3px;height:21.5px;border-radius:6.5px;background:linear-gradient(180deg,#fc0,#c30)}"},
    {"bordes por lado con hueco entero",BOXES,"body{background:#fff}.o{padding:8px}.a{height:20px;border-style:solid;border-width:1px 9px 3px 14px;border-color:red green blue orange}.b{margin:6px 10px;height:18px;border-style:solid;border-width:4px;border-color:rgba(255,0,0,.5) rgba(0,128,0,.5) rgba(0,0,255,.5) rgba(0,0,0,.5);background:#eee}.c{height:16px;border-style:solid;border-width:0 6px 5px 0;border-color:#000 #36c #c30 #000}.d{margin-top:4px;height:12px;border-style:solid;border-width:8px 2px;border-color:#090 #909}"},
    {"bordes por lado con hueco fraccionario",BOXES,"body{background:#fff}.o{padding:7.3px;width:170px}.a{height:20.5px;border-style:solid;border-width:1.5px 9.25px 3.75px 14.5px;border-color:red green blue orange}.b{margin:5.5px 3.25px;height:18.25px;border-style:solid;border-width:4.5px;border-color:rgba(255,0,0,.5) rgba(0,128,0,.5) rgba(0,0,255,.5) rgba(0,0,0,.5)}.c{width:133.4px;height:16px;border-style:solid;border-width:2px 6.5px 5px 1px;border-color:#000 #36c #c30 #fc0}.d{margin-top:4px;height:12px;border-style:solid;border-width:8.3px 2.7px;border-color:#090 #909}"},
    {"sombra sin desenfoque y con desenfoque",BOXES,"body{background:#f4f4f5}.o{padding:16px}.a{height:24px;background:#fff;box-shadow:0 4px 12px rgba(0,0,0,.4)}.b{margin-top:14px;height:20px;background:#fff;box-shadow:3px 2px 0 1px #36c}.c{margin-top:16px;height:18.5px;background:#fff;box-shadow:-2.5px 3.5px 6px 2px rgba(200,0,0,.5)}.d{margin-top:18px;height:30px;background:#fff;box-shadow:0 0 30px 4px rgba(0,0,0,.8)}"},
    /* Sombras con radios (T4.2, septimo paso): uniforme, por esquina y eliptica,
     * nitida, con extension negativa y desplazamientos fraccionarios. */
    {"sombra con radios",BOXES,"body{background:#f4f4f5}.o{padding:18px}.a{height:26px;background:#fff;border-radius:10px;box-shadow:0 4px 12px rgba(0,0,0,.4)}.b{margin-top:16px;height:22.5px;background:#fff;border-radius:14px 3px 20px 0/9px 12px 15px 0;box-shadow:2.5px 3.5px 7px -2px rgba(200,0,0,.6)}.c{margin-top:18px;height:20px;background:#fff;border-radius:8px;box-shadow:3px 3px 0 2px #36c}.d{margin-top:20px;width:100px;height:30px;background:rgba(255,255,255,.5);border-radius:50%;box-shadow:0 0 10px 2px rgba(0,0,0,.7)}"},
    {"sombra con desenfoque menor que 1 px",BOXES,"body{background:#f4f4f5}.o{padding:14px}.a{height:22px;background:#fff;box-shadow:1.5px 2.25px .5px 1px rgba(0,0,0,.6)}.b{margin-top:12px;height:20.5px;background:#fff;border-radius:9px;box-shadow:-2.3px 3px .25px 2px rgba(200,0,0,.7)}.c{margin-top:14px;height:18.25px;background:#fff;box-shadow:.3px .7px .0625px 0 #36c}.d{margin-top:16px;width:90px;height:28px;background:#fff;border-radius:12px/8px;box-shadow:2px 2px .75px 1.5px rgba(0,0,0,.8)}"},
    {"sombra con desenfoque grande",BOXES,"body{background:#f4f4f5}.o{padding:30px}.a{height:24px;background:#fff;box-shadow:4px 6px 70px 3px rgba(0,0,0,.7)}.b{margin-top:20px;height:22.5px;background:#fff;border-radius:11px 4px 16px 2px/8px 5px 12px 2px;box-shadow:-3.5px 2px 33px 6px rgba(200,0,0,.8)}.c{margin-top:22px;width:80px;height:30px;background:#fff;border-radius:50%;box-shadow:0 0 33.5px -4px #36c}.d{margin-top:24px;height:18px;background:#fff;box-shadow:12px 0 110px 0 rgba(0,0,0,.9)}"},
    /* La sombra de .player-card del reproductor de los ejemplos (MusicPlayerView): 100 px de desenfoque de dispositivo a escala 2. */
    {"tarjeta con sombra 0 25px 50px -12px",BOXES,"body{background:#09090b}.o{padding:16px}.a{width:250px;height:150px;background:#18181b;border:1px solid #27272a;border-radius:24px;box-shadow:0 25px 50px -12px rgba(0,0,0,.5)}.b{margin-top:6px;width:200px;height:10px;background:#3b82f6;border-radius:16px;box-shadow:0 25px 50px -12px rgba(0,0,0,.25)}"},
    {"glifos en posicion entera y fraccionaria",TEXTS,"body{background:#fff;color:#123;font-family:sans-serif;font-size:15px}.o{padding:8px}.a{padding:6px;background:#e8eef7}.b{margin:3.3px 7.7px;padding:2.25px;color:rgba(200,0,0,.6);font-weight:700;font-size:13.5px}"},
    {"glifos con sombra de texto y recorte",TEXTS,"body{background:#111;color:#fff;font-family:sans-serif;font-size:17px}.o{padding:8px}.a{padding:6px;text-shadow:1px 2px 0 #36c}.b{width:120px;height:20px;overflow:hidden;background:#333;color:#fc0}"},
    {"recorte redondeado sobre relleno, gradiente y glifos","<body><div class='o'><div class='a'><div class='b'></div></div><div class='c'><p>Texto pegado a la esquina del recorte redondeado</p></div><div class='d'></div></div></body>",
        "body{background:#fff;color:#123;font-family:sans-serif;font-size:19px}.o{padding:8px}.a{height:40px;border-radius:14px;overflow:hidden}.b{height:60px;background:#36c}.c{margin-top:6.5px;height:30px;border-radius:15px;overflow:hidden;background:#fc0;line-height:15px}.d{margin-top:6px;height:34.5px;border-radius:12.5px;background:linear-gradient(180deg,#123,#9cf)}"},
    /* T4.7: recortes redondeados anidados (uniforme dentro de eliptico), borde
     * solido y discontinuo bajo ellos, texto bajo los dos. El arco inferior
     * derecho del exterior corta la banda central del interior. */
    {"recortes redondeados anidados y bordes bajo recorte",
        "<body><div class='o'><div class='a'><div class='b'><div class='c'><p>Texto bajo dos recortes</p></div><div class='d'></div></div></div></div></body>",
        "body{background:#fff;color:#123;font-family:sans-serif;font-size:17px}.o{padding:7.5px}.a{height:110px;overflow:hidden;border-radius:30px 8px 60px 4px/18px 26px 70px 12px;background:#eef}"
        ".b{margin:4.25px 9.5px;height:96px;overflow:hidden;border-radius:14.5px;background:rgba(0,80,200,.25)}.c{height:40px;border:3.5px solid rgba(200,30,30,.8);background:#fc0}"
        ".d{margin-top:5px;height:30px;border-style:dashed solid;border-width:2.5px 6px;border-color:#090 #36c}"},
    /* T4.2, octavo paso: discontinuos con radios (uniforme, por esquina y
     * elipticos con lados mezclados, un lado mas grueso que su radio y bajo
     * un recorte redondeado). */
    {"discontinuos con radios",BOXES,"body{background:#fff}.o{padding:9px;width:120px}.a{height:24px;border:2.5px dashed #36c;border-radius:7px}"
        ".b{margin:6.5px 3.25px;height:28px;border-style:dashed solid dashed dashed;border-width:3px 5.5px 2px 7px;border-color:#c30 #090 rgba(0,0,200,.6) #fc0;border-radius:10px 3px 7px 12px/6px 9px 4px 8px}"
        ".c{margin-top:5px;height:18px;border:4px dashed #909;border-radius:2px}.d{margin-top:5px;height:24px;overflow:hidden;border-radius:8px;border:2px dashed rgba(0,0,0,.7);background:#eef}"},
    /* T4.4: estilos de borde punteado, doble, groove, ridge, inset y outset,
     * con grosores fraccionarios, por debajo de los umbrales (doble de 2 px,
     * groove de 1.5 px), mezclados por lado y bajo un recorte redondeado. */
    {"estilos de borde",BOXES,"body{background:#fff}.o{padding:3.5px;width:150px;overflow:hidden;border-radius:16px 6px 22px 10px/12px 8px 18px 14px;background:#f6f6f0}.a{height:24px;border:4.5px dotted #36c}"
        ".b{margin:6.5px 3.25px;height:30px;border-style:double groove ridge double;border-width:7.5px 6px 9px 2px;border-color:#c30 #9ab rgba(0,120,0,.6) #fc0}"
        ".c{margin-top:5px;height:20px;border-style:inset outset outset inset;border-width:3.25px 1.5px 5px 4px;border-color:#888 #4a7 #c60 rgba(30,30,200,.7)}"
        ".d{margin-top:5px;height:26px;border-style:dotted groove double ridge;border-width:3px 1.5px 6.5px 5px;border-color:#909 #0aa #333 #e80;background:#eef}"},
    /* T4.4, tercer paso: doble, groove, ridge, inset y outset con radios por
     * esquina y elipticos, grosores fraccionarios y distintos por lado, alguno
     * por debajo de su umbral, y bajo un recorte redondeado. */
    {"estilos de borde con radios",BOXES,"body{background:#fff}.o{padding:3.5px;width:150px;overflow:hidden;border-radius:16px 6px 22px 10px/12px 8px 18px 14px;background:#f6f6f0}"
        ".a{height:28px;border:7.5px double #36c;border-radius:18px}"
        ".b{margin:6.5px 3.25px;height:30px;border-style:double groove ridge double;border-width:7.5px 6px 9px 2px;border-color:#c30 #9ab rgba(0,120,0,.6) #fc0;border-radius:20px 4px 12px 9px/10px 14px 6px 16px}"
        ".c{margin-top:5px;height:22px;border-style:inset outset outset inset;border-width:3.25px 1.5px 5px 4px;border-color:#888 #4a7 #c60 rgba(30,30,200,.7);border-radius:11px}"
        ".d{margin-top:5px;height:26px;border-style:groove solid ridge outset;border-width:8px 1.5px 6.5px 5px;border-color:#909 #0aa #333 #e80;border-radius:2px 30px;background:#eef}"},
    /* T4.4, cuarto paso: punteado con radios por esquina y elipticos, solo o junto
     * a otros estilos, con transparencia y bajo un recorte redondeado. */
    {"punteado con radios",BOXES,"body{background:#fff}.o{padding:3.5px;width:150px;overflow:hidden;border-radius:16px 6px 22px 10px/12px 8px 18px 14px;background:#f6f6f0}"
        ".a{height:28px;border:4.5px dotted #36c;border-radius:18px}"
        ".b{margin:6.5px 3.25px;height:30px;border-style:dotted groove dotted double;border-width:6px 3px 9px 2px;border-color:#c30 #9ab rgba(0,120,0,.6) #fc0;border-radius:20px 4px 12px 0/10px 14px 6px 0}"
        ".c{margin-top:5px;height:22px;border-style:dotted solid dotted inset;border-width:3.25px 1.5px 5px 4px;border-color:#888 #4a7 #c60 rgba(30,30,200,.7);border-radius:11px}"
        ".d{margin-top:5px;height:26px;border:3px dotted rgba(200,0,0,.6);border-radius:2px 24px;background:#eef}"},
    /* T4.7, segundo paso: sombras rectangulares bajo un recorte con radios por
     * esquina y elipticos, bajo dos recortes anidados y sin desenfoque. */
    {"sombras bajo recorte redondeado",
        "<body><div class='o'><div class='a'></div><div class='b'><div class='c'></div></div><div class='d'></div></div></body>",
        "body{background:#f4f4f5}.o{margin:3.5px;padding:6.25px;overflow:hidden;border-radius:26px 8px 40px 14px/20px 30px 24px 10px;background:#fff}"
        ".a{height:22px;background:#eef;box-shadow:-3.5px 4px 14px 2px rgba(0,0,0,.6)}.b{margin-top:9px;padding:5px;height:44px;overflow:hidden;border-radius:12.5px;background:#ddf}"
        ".c{height:30px;background:#fff;box-shadow:4px 3px 9px 6px rgba(200,30,30,.7)}.d{margin-top:9px;height:20px;background:#eee;box-shadow:0 0 0 7.5px #36c}"},
    /* T4.7, tercer paso: sombras con radios (uniformes, por esquina y elipticos,
     * con y sin desenfoque) bajo recortes redondeados, uno de ellos anidado. */
    {"sombras con radio bajo recorte redondeado",
        "<body><div class='o'><div class='a'></div><div class='b'><div class='c'></div></div><div class='d'></div></div></body>",
        "body{background:#f4f4f5}.o{margin:2.5px;padding:5.75px;overflow:hidden;border-radius:30px 10px 36px 16px/22px 28px 26px 12px;background:#fff}"
        ".a{height:24px;background:#eef;border-radius:9px 3px 14px 6px/5px 8px 10px 4px;box-shadow:-4.5px 3px 12px 3px rgba(0,0,0,.6)}"
        ".b{margin-top:8px;padding:5px;height:46px;overflow:hidden;border-radius:14.5px;background:#ddf}"
        ".c{height:32px;background:#fff;border-radius:11px;box-shadow:5px 4px 10px 5px rgba(200,30,30,.7)}"
        ".d{margin-top:8px;height:22px;background:#eee;border-radius:7px;box-shadow:0 0 0 6.5px #36c}"},
    {"traslacion fraccionaria",BOXES,"body{background:#fff}.o{padding:12px}.a{height:20px;background:#36c;transform:translate(3.5px,2.25px)}.b{margin-top:6px;height:20px;border:2px solid #c30;transform:translate(-4.25px,1px)}.c{margin-top:6px;height:22px;background:linear-gradient(90deg,#fc0,#090);transform:translate(.5px,.5px)}.d{margin-top:6px;height:16px;border-style:solid;border-width:2px 5px 3px 7px;border-color:red green blue orange;transform:translate(1.75px,-.75px)}"},
};

int main(int argc,char** argv) {
    CHECK(argc>=3);
    const int scenes=argc>=4?atoi(argv[3]):48;CHECK(scenes>=0);
    const uint32_t seed=argc>=5?(uint32_t)strtoul(argv[4],NULL,0):UINT32_C(0x41455448);CHECK(seed!=0);
    verbose=getenv("AETHER_SPAN_EQUIVALENCE_VERBOSE")!=NULL;
    size_t regular_size=0,bold_size=0;unsigned char* regular=slurp(argv[1],&regular_size);unsigned char* bold=slurp(argv[2],&bold_size);
    aether_text_host_t host=NULL;OK(aether_text_host_create(&host));
    OK(aether_text_host_add_font(host,"DejaVu Sans",400,regular,regular_size));OK(aether_text_host_add_font(host,"DejaVu Sans",700,bold,bold_size));
    for(int t=0;t<SCALES;++t)OK(aether_surface_create_scaled(VIEW_W,VIEW_H,quarters[t],&surfaces[t]));

    Totals fixed={0,0,0,0},generated={0,0,0,0};
    const int directed_count=(int)(sizeof(directed)/sizeof(directed[0]));
    for(int i=0;i<directed_count;++i)CHECK(compare(host,directed[i].html,directed[i].css,1,directed[i].name,&fixed)==1);
    CHECK(fixed.comparisons==directed_count*SCALES&&fixed.diagnostic==0);

    rng_state=seed;Buf css;int strict_scenes=0;
    for(int i=0;i<scenes;++i) {
        char name[32];snprintf(name,sizeof(name),"generada %d",i);
        generate(&css);strict_scenes+=compare(host,generated_html,css.text,0,name,&generated);
    }
    CHECK(generated.comparisons==scenes*SCALES);
    /* Con la semilla y el numero de escenas por defecto el generador es fijo: si
     * el modo estricto deja de pintar una escena que pintaba, se ve aqui. */
    if(argc<4)CHECK(strict_scenes>=EXPECTED_STRICT_SCENES);
    printf("tramos = oraculo: %d comparaciones dirigidas y %d generadas (%d escenas en estricto, %d comparaciones en diagnostico), %llu bytes, 0 diferencias\n",
        fixed.comparisons,generated.comparisons,strict_scenes,generated.diagnostic,(unsigned long long)(fixed.bytes+generated.bytes));
    for(int t=0;t<SCALES;++t)OK(aether_surface_destroy(surfaces[t]));
    OK(aether_text_host_destroy(host));free(regular);free(bold);return 0;
}
