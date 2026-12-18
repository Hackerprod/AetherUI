/* Consumidor C11 externo: solo cabeceras publicas instaladas y el DSO.
 * Render propio, cache de integrales de borde de sombras entre cuadros: la ruta
 * por tramos guarda en la superficie los valores por columna y fila de cada
 * sombra y los reutiliza cuando la geometria se repite bit a bit. Esta prueba
 * pinta una secuencia de escenas con sombras en la misma superficie (aciertos,
 * fallos, escenas que vuelven tras faltar un cuadro y desalojo) y exige en cada
 * cuadro los mismos bytes que una superficie nueva, sin cache, y que el oraculo.
 * argv[1] = DejaVuSans.ttf, argv[2] = DejaVuSans-Bold.ttf (fixtures del repo). */
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); exit(1); } } while(0)
#define OK(x) CHECK((x)==AETHER_OK)
typedef struct { aether_doc_t doc; aether_style_runtime_t runtime; aether_style_map_t styles; aether_layout_engine_t engine; aether_layout_result_t layout; aether_display_list_builder_t builder; aether_display_list_t list; } Scene;
static unsigned char* slurp(const char* path,size_t* size) {
    FILE* f=fopen(path,"rb");CHECK(f!=NULL);CHECK(fseek(f,0,SEEK_END)==0);long n=ftell(f);CHECK(n>0);CHECK(fseek(f,0,SEEK_SET)==0);
    unsigned char* bytes=malloc((size_t)n);CHECK(bytes!=NULL);CHECK(fread(bytes,1,(size_t)n,f)==(size_t)n);fclose(f);*size=(size_t)n;return bytes;
}
/* Mismo recorrido que cualquier host: el motor mide con el host de texto y el
 * render pinta con el mismo host, asi que medida y pintura no pueden divergir. */
static Scene scene(aether_text_host_t host,const char* html,const char* css,int w,int h) {
    Scene s={0}; OK(aether_doc_create(&s.doc));OK(aether_doc_parse_html(s.doc,html));
    aether_style_runtime_options_t options={0};aether_style_environment_t env={(float)w,(float)h,1,16,0,0,0};int64_t sheet=0;aether_style_update_t* updates=NULL;
    OK(aether_style_runtime_create(&options,&env,NULL,NULL,&s.runtime));
    OK(aether_style_runtime_add_stylesheet(s.runtime,"*{margin:0;padding:0;border:0;}html,body,div,p{display:block;}",0,"reset",&sheet,NULL));
    OK(aether_style_runtime_add_stylesheet(s.runtime,css,2,"consumer",&sheet,NULL));
    int32_t count=aether_style_runtime_resolve_subtree(s.runtime,aether_doc_get_document_element(s.doc),&updates);CHECK(count>=0);aether_style_updates_free(updates,count);
    OK(aether_style_runtime_create_resolved_style_map(s.runtime,s.doc,&s.styles));
    OK(aether_layout_create(aether_text_host_measure,host,&s.engine));
    aether_layout_set_contextual_text_measurer(s.engine,aether_text_host_measure_contextual,host);
    aether_layout_set_text_measure_options(s.engine,AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
    OK(aether_layout_set_font_metrics(s.engine,aether_text_host_font_metrics,host));
    OK(aether_layout_layout(s.engine,s.doc,s.styles,(float)w,(float)h,NULL,NULL,&s.layout));
    OK(aether_display_list_builder_create(aether_text_host_measure,host,&s.builder));
    aether_display_list_builder_set_contextual_text_measurer(s.builder,aether_text_host_measure_contextual,host);
    OK(aether_display_list_build(s.builder,s.layout,NULL,&s.list));return s;
}
static void release(Scene* s) {aether_display_list_destroy(s->list);aether_display_list_builder_destroy(s->builder);aether_layout_result_destroy(s->layout);aether_layout_destroy(s->engine);aether_style_map_destroy(s->styles);aether_style_runtime_destroy(s->runtime);aether_doc_destroy(s->doc);}
static unsigned char* frame(aether_surface_t s,int* w,int* h) {
    aether_surface_frame_info i;memset(&i,0,sizeof(i));i.struct_size=sizeof(i);OK(aether_surface_copy_frame(s,&i,NULL,0));
    unsigned char* px=malloc((size_t)i.byte_count);CHECK(px!=NULL);OK(aether_surface_copy_frame(s,&i,px,(size_t)i.byte_count));*w=i.width;*h=i.height;return px;
}
/* Host nuevo con las dos caras de prueba (las lineas colocadas empiezan vacias). */
static aether_text_host_t fresh_host(const char* regular_path,const char* bold_path) {
    aether_text_host_t h=NULL;OK(aether_text_host_create(&h));
    size_t n=0;unsigned char* r=slurp(regular_path,&n);OK(aether_text_host_add_font(h,"DejaVu Sans",400,r,n));free(r);
    unsigned char* b=slurp(bold_path,&n);OK(aether_text_host_add_font(h,"DejaVu Sans",700,b,n));free(b);
    OK(aether_text_host_add_alias(h,"sans-serif","DejaVu Sans"));return h;
}

static aether_surface_render_report_t report(void) {aether_surface_render_report_t r;memset(&r,0xa5,sizeof(r));r.size=sizeof(r);r.issue_capacity=0;r.issues=NULL;return r;}
#define W 113
#define H 77
static const char* const html[]={
 "<body><div class='a'></div><div class='b'></div></body>",
 "<body><div class='a'></div><div class='b'></div></body>",
 "<body><div class='a'></div><div class='b'></div><div class='c'></div></body>",
 "<body><div class='a'><p>Texto</p></div></body>",
 "<body><div class='a'></div><div class='b'></div></body>",
 "<body><div class='a'></div></body>",
};
static const char* const css[]={
 /* 0: dos sombras enteras */
 "body{padding:12px}.a{width:40px;height:20px;background:#fff;box-shadow:0 4px 10px rgba(0,0,0,.5)}.b{margin-top:16px;width:60px;height:14px;background:#fff;box-shadow:2px 2px 6px #1e3a8a}",
 /* 1: las mismas sombras desplazadas medio pixel: otra clave */
 "body{padding:12.5px}.a{width:40px;height:20px;background:#fff;box-shadow:0 4px 10px rgba(0,0,0,.5)}.b{margin-top:16px;width:60px;height:14px;background:#fff;box-shadow:2px 2px 6px #1e3a8a}",
 /* 2: posiciones, tamanos y desenfoques fraccionarios, una sin caja encima */
 "body{padding:7.25px}.a{width:33.5px;height:18.75px;background:#fef3c7;box-shadow:1.5px 3.25px 7.5px rgba(127,29,29,.8)}.b{margin-top:9.5px;width:50.25px;height:9px;box-shadow:0 0 14px #065f46}.c{margin-top:6px;margin-left:30.5px;width:20px;height:6.5px;background:#e0e7ff;box-shadow:-3px -2px 4px rgba(0,0,0,.35)}",
 /* 3: sombra grande que sale de la superficie, con texto encima */
 "body{font-family:sans-serif;font-size:13px}.a{margin-left:-20px;margin-top:40px;width:150px;height:30px;background:#0f172a;color:#f8fafc;box-shadow:0 -6px 18px rgba(14,165,233,.9)}",
 /* 4: mismo tamano que 0 con otro desenfoque: la clave incluye sigma */
 "body{padding:12px}.a{width:40px;height:20px;background:#fff;box-shadow:0 4px 11px rgba(0,0,0,.5)}.b{margin-top:16px;width:60px;height:14px;background:#fff;box-shadow:2px 2px 7px #1e3a8a}",
 /* 5: sin desenfoque (sigma 0) */
 "body{padding:20px}.a{width:30px;height:30px;background:#fff;box-shadow:5px 5px 0 #7c3aed}",
};
#define SCENES (int)(sizeof(html)/sizeof(html[0]))
static unsigned char* render_on(aether_surface_t s,aether_text_host_t host,int i,uint32_t flags) {
    Scene sc=scene(host,html[i],css[i],W,H);
    aether_surface_render_report_t r=report();OK(aether_surface_render_with_text(s,sc.list,host,flags,&r));
    int fw=0,fh=0;unsigned char* px=frame(s,&fw,&fh);CHECK(fw==W&&fh==H);release(&sc);return px;
}
int main(int argc,char** argv) {
    CHECK(argc>=3);
    aether_text_host_t host=fresh_host(argv[1],argv[2]);
    unsigned char* fresh[16];unsigned char* oracle[16];CHECK(SCENES<=16);
    for(int i=0;i<SCENES;++i){
        aether_surface_t s=NULL;OK(aether_surface_create(W,H,&s));fresh[i]=render_on(s,host,i,0);OK(aether_surface_destroy(s));
        OK(aether_surface_create(W,H,&s));oracle[i]=render_on(s,host,i,AETHER_SURFACE_RENDER_REFERENCE);OK(aether_surface_destroy(s));
        if(memcmp(fresh[i],oracle[i],(size_t)W*H*4)!=0){fprintf(stderr,"FAIL escena %d: tramos y oraculo difieren en superficie nueva\n",i);return 1;}
    }
    /* Secuencia con repeticiones seguidas (acierto), vueltas tras un cuadro
     * (la entrada sigue), vueltas tras dos o mas (desalojada) y cuadros del
     * oraculo intercalados, que no tocan la cache. */
    static const int order[]={0,0,0,1,0,2,2,3,0,4,0,5,5,1,1,2,0,3,3,4,4,0};
    const int frames=(int)(sizeof(order)/sizeof(order[0]));
    aether_surface_t s=NULL;OK(aether_surface_create(W,H,&s));
    for(int k=0;k<frames;++k){
        const int i=order[k];
        unsigned char* a=render_on(s,host,i,0);
        if(memcmp(a,fresh[i],(size_t)W*H*4)!=0){fprintf(stderr,"FAIL cuadro %d (escena %d): distinto de una superficie nueva\n",k,i);return 1;}
        free(a);
        if(k%5==4){unsigned char* o=render_on(s,host,i,AETHER_SURFACE_RENDER_REFERENCE);
            if(memcmp(o,oracle[i],(size_t)W*H*4)!=0){fprintf(stderr,"FAIL oraculo en cuadro %d\n",k);return 1;}free(o);}
    }
    OK(aether_surface_destroy(s));
    /* Las escenas 0, 1 y 4 deben diferir entre si: si la clave ignorara la
     * posicion o el desenfoque, un acierto falso daria otro cuadro. */
    CHECK(memcmp(fresh[0],fresh[1],(size_t)W*H*4)!=0);
    CHECK(memcmp(fresh[0],fresh[4],(size_t)W*H*4)!=0);
    for(int i=0;i<SCENES;++i){free(fresh[i]);free(oracle[i]);}
    aether_text_host_destroy(host);
    printf("cache de sombras: %d cuadros en la misma superficie, iguales a superficie nueva y al oraculo\n",frames);
    return 0;
}
