/* Consumidor C11 externo: solo cabeceras publicas y el DSO.
 * Paridad de las dos rutas del render propio (T1.4): la misma lista publica del
 * motor, sin texto, pintada con aether_surface_render() (captura de
 * preparation/aether_command_source.cpp) y con aether_surface_render_with_text()
 * (captura de general/general_render.cpp). Mientras haya dos traductores, esta
 * prueba fija en que casos coinciden byte a byte y en cuales no.
 * argv[1] = DejaVuSans.ttf, argv[2] = DejaVuSans-Bold.ttf (fixtures del repo). */
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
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
static Scene scene(aether_text_host_t host,const char* html,const char* css,int w,int h) {
    Scene s={0}; OK(aether_doc_create(&s.doc));OK(aether_doc_parse_html(s.doc,html));
    aether_style_runtime_options_t options={0};aether_style_environment_t env={(float)w,(float)h,1,16,0,0,0};int64_t sheet=0;aether_style_update_t* updates=NULL;
    OK(aether_style_runtime_create(&options,&env,NULL,NULL,&s.runtime));
    OK(aether_style_runtime_add_stylesheet(s.runtime,"*{margin:0;padding:0;border:0;}html,body,div{display:block;}",0,"reset",&sheet,NULL));
    OK(aether_style_runtime_add_stylesheet(s.runtime,css,2,"consumer",&sheet,NULL));
    int32_t count=aether_style_runtime_resolve_subtree(s.runtime,aether_doc_get_document_element(s.doc),&updates);CHECK(count>=0);aether_style_updates_free(updates,count);
    OK(aether_style_runtime_create_resolved_style_map(s.runtime,s.doc,&s.styles));
    OK(aether_layout_create(aether_text_host_measure,host,&s.engine));
    aether_layout_set_contextual_text_measurer(s.engine,aether_text_host_measure_contextual,host);
    OK(aether_layout_set_font_metrics(s.engine,aether_text_host_font_metrics,host));
    OK(aether_layout_layout(s.engine,s.doc,s.styles,(float)w,(float)h,NULL,NULL,&s.layout));
    OK(aether_display_list_builder_create(aether_text_host_measure,host,&s.builder));
    aether_display_list_builder_set_contextual_text_measurer(s.builder,aether_text_host_measure_contextual,host);
    OK(aether_display_list_build(s.builder,s.layout,NULL,&s.list));return s;
}
static void release(Scene* s) {aether_display_list_destroy(s->list);aether_display_list_builder_destroy(s->builder);aether_layout_result_destroy(s->layout);aether_layout_destroy(s->engine);aether_style_map_destroy(s->styles);aether_style_runtime_destroy(s->runtime);aether_doc_destroy(s->doc);}
static unsigned char* frame(aether_surface_t s,int w,int h) {
    aether_surface_frame_info i;memset(&i,0,sizeof(i));i.struct_size=sizeof(i);OK(aether_surface_copy_frame(s,&i,NULL,0));CHECK(i.width==w&&i.height==h);
    unsigned char* px=malloc((size_t)i.byte_count);CHECK(px!=NULL);OK(aether_surface_copy_frame(s,&i,px,(size_t)i.byte_count));return px;
}
/* expect_render y expect_general: estado esperado de cada ruta en modo estricto.
 * Si las dos aceptan, los cuadros tienen que ser identicos byte a byte. */
typedef struct { const char* name; const char* css; aether_status_t expect_render; aether_status_t expect_general; } Case;
#define U AETHER_ERROR_UNSUPPORTED
/* Pagina comun: cuatro cajas sin texto sobre fondo claro. */
static const char* HTML="<html><body><div class='a'></div><div class='b'><div class='c'></div></div><div class='d'></div></body></html>";
#define BOX "html{overflow:clip}body{background:#f4f4f4;width:240px;height:200px}.a,.b,.d{width:150px;height:40px;margin:8px}.c{width:60px;height:20px;margin:6px}"
static const Case CASES[]={
    {"planos",BOX ".a{background:#c03}.b{background:#06c}.c{background:#fff}.d{background:#393}",0,0},
    {"radio_uniforme",BOX ".a{background:#c03;border-radius:12px}",0,0},
    {"radio_por_esquina",BOX ".b{background:#06c;border-radius:6px 14px 3px 0}",0,0},
    {"radio_eliptico",BOX ".c{background:#fff;border-radius:50%}",0,0},
    {"borde_uniforme",BOX ".a{border:3px solid #222}.b{border:2px solid #06c;border-radius:8px;background:#fff}",0,0},
    /* Borde de un color con radios por esquina (T4.2, cuarto paso): un trazo. */
    {"borde_por_esquina",BOX ".a{border:3px solid #222;border-radius:12px 4px 18px 0/8px 10px 14px 0;background:#fff}",0,0},
    {"borde_por_lado",BOX ".a{border-top:4px solid #c03;border-right:2px solid #06c;border-bottom:6px solid #393;border-left:1px solid #222}",0,0},
    /* Bordes por lado con radios (T4.2, quinto paso): las dos rutas los pintan. */
    {"borde_lado_radio",BOX ".a{border-top:4px solid #c03;border-left:4px solid #06c;border-radius:10px;background:#fff}",0,0},
    {"borde_lado_esquina",BOX ".a{border-top:6px solid #c03;border-right:2px solid #06c;border-bottom:3px solid #393;border-left:1px solid #222;border-radius:14px 4px 20px 0/10px 8px 16px 0}",0,0},
    {"sombra",BOX ".a{background:#fff;box-shadow:2px 3px 6px rgba(0,0,0,.4)}",0,0},
    /* Sombra con radios (T4.2, septimo paso): las dos rutas la pintan, igual. */
    {"sombra_radio_extension",BOX ".b{background:#fff;box-shadow:0 0 12px 2px rgba(0,0,80,.5);border-radius:8px}",0,0},
    {"sombra_radio_por_esquina",BOX ".a{background:#fff;box-shadow:3px 5px 10px -2px rgba(0,0,0,.5);border-radius:14px 4px 20px 0/10px 8px 16px 0}",0,0},
    {"sombra_radio_nitida",BOX ".a{background:#fff;box-shadow:4px 4px 0 3px #c03;border-radius:10px}",0,0},
    {"sombra_interior",BOX ".a{background:#fff;box-shadow:inset 0 2px 5px rgba(0,0,0,.5)}",0,0},
    {"degradado_vertical",BOX ".a{background:linear-gradient(#c03,#06c)}",U,0},
    {"degradado_horizontal",BOX ".a{background:linear-gradient(to right,#c03,#06c)}",U,0},
    {"degradado_inverso",BOX ".a{background:linear-gradient(to left,#c03,#06c)}.b{background:linear-gradient(to top,#393,#fff)}",U,0},
    {"degradado_angulo",BOX ".a{background:linear-gradient(30deg,#c03,#06c 40%,#393)}",U,0},
    {"degradado_radio",BOX ".a{background:linear-gradient(to right,#c03,#06c);border-radius:10px}",U,0},
    /* Degradado con radios por esquina (T4.2, tercer paso): la ruta general lo pinta. */
    {"degradado_por_esquina",BOX ".a{background:linear-gradient(to right,#c03,#06c);border-radius:14px 3px 20px 0/8px 12px 16px 0}",U,0},
    {"opacidad",BOX ".a{background:#c03;opacity:.5}.b{background:#06c;opacity:.7}",0,0},
    {"recorte",BOX ".b{background:#06c;overflow:hidden;border-radius:10px}.c{width:300px;background:#fff}",U,0},
    /* Recorte con radios por esquina (T4.2): el unico radio desigual de la lista es el del recorte. */
    {"recorte_por_esquina",BOX ".b{overflow:hidden;border-radius:20px 4px 12px 0/10px 16px 12px 0}.c{background:#f80;margin:0}",0,0},
    {"recorte_esquina_ancho",BOX ".b{overflow:hidden;border-radius:20px 4px 12px 0/10px 16px 12px 0}.c{background:#f80;margin:0;width:200px}",U,0},
    {"traslacion",BOX ".a{background:#c03;transform:translate(10px,5px)}",0,0},
    {"escala",BOX ".a{background:#c03;transform:scale(1.5)}",U,0},
    /* Giro (T4.1): la ruta general lo pinta con una capa remuestreada; la del kernel sigue sin saber. */
    {"giro",BOX ".a{background:#c03;transform:rotate(10deg)}",U,0},
};
int main(int argc,char** argv) {
    CHECK(argc>=3);
    aether_text_host_t host=NULL;OK(aether_text_host_create(&host));size_t n=0;
    unsigned char* r=slurp(argv[1],&n);OK(aether_text_host_add_font(host,"DejaVu Sans",400,r,n));free(r);
    unsigned char* b=slurp(argv[2],&n);OK(aether_text_host_add_font(host,"DejaVu Sans",700,b,n));free(b);
    OK(aether_text_host_add_alias(host,"sans-serif","DejaVu Sans"));
    const int W=240,H=200;int same=0;
    for(size_t k=0;k<sizeof CASES/sizeof CASES[0];++k) {
        Scene sc=scene(host,HTML,CASES[k].css,W,H);
        aether_surface_t s1=NULL,s2=NULL;OK(aether_surface_create(W,H,&s1));OK(aether_surface_create(W,H,&s2));
        const aether_status_t a=aether_surface_render(s1,sc.list);
        aether_surface_render_report_t rep;memset(&rep,0,sizeof rep);rep.size=sizeof rep;
        const aether_status_t g=aether_surface_render_with_text(s2,sc.list,host,0,&rep);
        long diff=-1,maxd=0;
        if(a==AETHER_OK&&g==AETHER_OK) {
            unsigned char* p1=frame(s1,W,H);unsigned char* p2=frame(s2,W,H);diff=0;
            for(long i=0;i<(long)W*H*4;++i){int d=abs((int)p1[i]-(int)p2[i]);if(d){++diff;if(d>maxd)maxd=d;}}
            free(p1);free(p2);
        }
        printf("%-22s render=%d con_texto=%d motivo=%d etiqueta=%d bytes_distintos=%ld dif_max=%ld\n",CASES[k].name,(int)a,(int)g,(int)rep.first_issue_reason,(int)rep.first_issue_tag,diff,maxd);
        CHECK(a==CASES[k].expect_render);CHECK(g==CASES[k].expect_general);
        if(a==AETHER_OK&&g==AETHER_OK){CHECK(diff==0);++same;}
        OK(aether_surface_destroy(s1));OK(aether_surface_destroy(s2));release(&sc);
    }
    aether_text_host_destroy(host);
    printf("ok paridad: %d casos identicos en las dos rutas\n",same);
    return 0;
}
