/* Imagenes de referencia del render propio por la ABI publica (roadmap T0.9).
 *
 * Uso: test Regular.ttf Bold.ttf <dir-golden> <dir-salida> [--update]
 *
 * Cada escena cubre una fila de la matriz de compatibilidad que el render propio
 * pinta hoy en modo estricto, mas un caso limite. Se pinta en las cuatro escalas
 * de pantalla. El resultado de cada escena y escala se compara con una linea de
 * <dir-golden>/own-renderer.hashes: el hash de la imagen o, si el modo estricto
 * la rechaza, el estado y el motivo. A escala 1 se compara ademas byte a byte con
 * <dir-golden>/<escena>.bmp; si difiere, la imagen obtenida se escribe en
 * <dir-salida> y se imprimen las metricas, para poder verla y compararla con
 * aether_golden_diff.
 *
 * Las escenas pasan por el estilo y el layout reales del motor. Un cambio legitimo
 * del motor (por ejemplo, en la medida del texto) mueve pixeles sin que el render
 * haya cambiado: en ese caso se revisan las imagenes obtenidas y se regeneran.
 *
 * --update vuelve a escribir los hashes y las imagenes. Solo se usa tras revisar
 * a ojo que el cambio de pixeles es el esperado.
 */
#include <aether/aether.h>
#include <aether/aether_text_host.h>
#include "golden_image.h"

#define DIE(...) do{fprintf(stderr,__VA_ARGS__);fprintf(stderr,"\n");exit(2);}while(0)
#define OK(x) do{aether_status_t s_=(x);if(s_!=AETHER_OK)DIE("estado %d en la linea %d",(int)s_,__LINE__);}while(0)
static int failures;
#define CHECK(c,...) do{if(!(c)){++failures;fprintf(stderr,"FALLO: ");fprintf(stderr,__VA_ARGS__);fprintf(stderr,"\n");}}while(0)

enum { CSS_WIDTH=128, CSS_HEIGHT=80 };
static const unsigned quarters_list[]={4,5,6,8};
typedef struct { const char* name; const char* html; const char* css; } Scene;
#define ABC "<body><div class='o'><div class='a'></div><div class='b'></div><div class='c'></div></div></body>"
#define TXT "<body><div class='o'><p class='a'>Hola, AetherUI</p><p class='b'>Env\xc3\xado 19 \xc3\xb1</p><p class='c'>fijo AV To</p></div></body>"
static const Scene scenes[]={
    {"relleno",ABC,"body{background:#fff}.o{padding:6px}.a{height:14px;background:#36c}.b{margin:3.5px 5.25px;height:12.5px;background:rgba(200,30,30,.6)}.c{height:10px;width:40.75px;background:#0a0}"},
    {"relleno-redondeado",ABC,"body{background:#fff}.o{padding:6px}.a{height:18px;border-radius:6px;background:#36c}.b{margin:3.5px 5.25px;height:16.5px;border-radius:8.25px;background:rgba(200,30,30,.6)}.c{height:14px;width:14px;border-radius:7px;background:#0a0}"},
    {"trazo",ABC,"body{background:#fff}.o{padding:6px}.a{height:14px;border:2px solid #36c}.b{margin:3.5px 5.25px;height:16.5px;border:1.5px solid rgba(200,30,30,.6);border-radius:6px}.c{height:14px;border:3px solid #0a0;border-radius:7px;background:#fc0}"},
    {"bordes-por-lado",ABC,"body{background:#fff}.o{padding:6px;width:100px}.a{height:16px;border-style:solid;border-width:1px 6px 3px 9px;border-color:red green blue orange}.b{margin:4px 6px;height:14.5px;border-style:solid;border-width:2.5px;border-color:rgba(255,0,0,.5) rgba(0,128,0,.5) rgba(0,0,255,.5) rgba(0,0,0,.5)}.c{height:10px;border-style:solid;border-width:0 0 0 4px;border-color:#36c;background:#eee}"},
    {"gradiente",ABC,"body{background:#fff}.o{padding:6px}.a{height:18px;background:linear-gradient(90deg,#4f46e5,#06b6d4)}.b{margin:3.5px 5.25px;height:16.5px;background:linear-gradient(30deg,red 10%,blue 10%,blue 60%,#0c0 60%)}.c{height:14px;background:linear-gradient(180deg,rgba(255,0,0,.5),rgba(0,0,255,.9))}"},
    {"sombra",ABC,"body{background:#f4f4f5}.o{padding:10px}.a{height:12px;background:#fff;box-shadow:0 2px 6px rgba(0,0,0,.4)}.b{margin-top:9px;height:10px;background:#fff;box-shadow:3px 2px 0 1px #36c}.c{margin-top:10px;height:9.5px;background:#fff;box-shadow:-2.5px 3.5px 4px 2px rgba(200,30,30,.5)}"},
    {"recorte",ABC,"body{background:#fff}.o{padding:6px;height:60px;border-radius:14px;overflow:hidden;background:#eee}.a{height:20px;margin:-6px -6px 4px -6px;background:linear-gradient(90deg,#4f46e5,#06b6d4)}.b{height:16px;width:160px;background:#36c}.c{margin-top:4px;height:30px;background:#0a0}"},
    {"texto",TXT,"body{background:#fff;color:#123;font-family:sans-serif;font-size:13px}.o{padding:6px}.b{font-weight:700;font-size:16px;color:#36c}.c{font-size:9px;color:rgba(0,0,0,.6)}"},
    {"texto-sombra",TXT,"body{background:#111;color:#fff;font-family:sans-serif;font-size:13px}.o{padding:6px}.a{text-shadow:1px 2px 0 #36c}.b{font-weight:700;font-size:16px;width:70px;height:18px;overflow:hidden;white-space:nowrap;background:#333;color:#fc0}.c{text-shadow:-1px 0 0 rgba(255,0,0,.7)}"},
    {"traslacion",ABC,"body{background:#fff}.o{padding:10px}.a{height:12px;background:#36c;transform:translate(3.5px,2.25px)}.b{margin-top:5px;height:12px;border:2px solid #c30;transform:translate(-4.25px,1px)}.c{margin-top:5px;height:12px;background:linear-gradient(90deg,#fc0,#090);transform:translate(.5px,.5px)}"},
    {"escala-uniforme",ABC,"body{background:#fff}.o{padding:10px}.a{height:12px;width:40px;background:#36c;transform:scale(1.5)}.b{margin-top:14px;height:12px;width:40px;border:2px solid #c30;transform:scale(.75)}.c{margin-top:5px;height:12px;width:60px;border-radius:6px;background:#0a0;transform:scale(1.02)}"},
    {"opacidad",TXT,"body{background:#fff;color:#123;font-family:sans-serif;font-size:13px}.o{padding:6px}.a{opacity:.5;background:#36c;color:#fff}.b{opacity:.25;border:2px solid #c30}.c{opacity:.8;background:linear-gradient(90deg,#fc0,#090)}"},
    {"limites",ABC,"body{background:#fff}.o{padding:0}.a{height:0;background:red}.b{margin:-5px -9px 0 100.5px;height:20.25px;background:#36c}.c{margin:50px 0 0 -6.5px;width:20px;height:40px;border-radius:9px;background:rgba(0,160,0,.7)}"},
    {"rotacion",ABC,"body{background:#fff}.o{padding:10px}.a{height:12px;width:40px;background:#36c;transform:rotate(15deg)}.b{height:12px;background:#0a0}.c{height:12px;background:#fc0}"},
};
enum { SCENE_COUNT=sizeof scenes/sizeof scenes[0], QUARTERS_COUNT=sizeof quarters_list/sizeof quarters_list[0], ENTRY_COUNT=SCENE_COUNT*QUARTERS_COUNT };

static unsigned char* slurp(const char* path,size_t* n) {
    FILE* f=fopen(path,"rb");if(!f)DIE("no se puede abrir %s",path);fseek(f,0,SEEK_END);long size=ftell(f);fseek(f,0,SEEK_SET);
    unsigned char* b=malloc((size_t)size);if(!b||fread(b,1,(size_t)size,f)!=(size_t)size)DIE("no se puede leer %s",path);fclose(f);*n=(size_t)size;return b;
}

/* Pinta una escena en modo estricto. Devuelve 1 y la imagen si se pinta; 0 y el rechazo en `value` si no. */
static int render_scene(const Scene* scene,unsigned quarters,aether_text_host_t host,GoldenImage* image,char* value,size_t value_size) {
    const float w=(float)CSS_WIDTH,h=(float)CSS_HEIGHT;
    aether_doc_t doc=NULL;aether_style_runtime_t runtime=NULL;aether_style_map_t styles=NULL;aether_layout_engine_t engine=NULL;aether_layout_result_t layout=NULL;
    aether_display_list_builder_t builder=NULL;aether_display_list_t list=NULL;aether_surface_t surface=NULL;
    OK(aether_doc_create(&doc));OK(aether_doc_parse_html(doc,scene->html));
    aether_style_runtime_options_t options={0};aether_style_environment_t env={w,h,1,16,0,0,0};int64_t sheet=0;aether_style_update_t* updates=NULL;
    OK(aether_style_runtime_create(&options,&env,NULL,NULL,&runtime));
    OK(aether_style_runtime_add_stylesheet(runtime,"*{margin:0;padding:0;border:0;box-sizing:border-box}html,body,div,p{display:block;}",0,"reset",&sheet,NULL));
    OK(aether_style_runtime_add_stylesheet(runtime,scene->css,2,"consumer",&sheet,NULL));
    const int32_t count=aether_style_runtime_resolve_subtree(runtime,aether_doc_get_document_element(doc),&updates);if(count<0)DIE("resolve_subtree");aether_style_updates_free(updates,count);
    OK(aether_style_runtime_create_resolved_style_map(runtime,doc,&styles));
    OK(aether_layout_create(aether_text_host_measure,host,&engine));
    aether_layout_set_contextual_text_measurer(engine,aether_text_host_measure_contextual,host);
    aether_layout_set_text_measure_options(engine,AETHER_TEXT_MEASURE_NORMAL_LINE_HEIGHT_NEGATIVE);
    OK(aether_layout_set_font_metrics(engine,aether_text_host_font_metrics,host));
    OK(aether_layout_layout(engine,doc,styles,w,h,NULL,NULL,&layout));
    OK(aether_display_list_builder_create(aether_text_host_measure,host,&builder));
    aether_display_list_builder_set_contextual_text_measurer(builder,aether_text_host_measure_contextual,host);
    OK(aether_display_list_build(builder,layout,NULL,&list));
    OK(aether_surface_create_scaled(CSS_WIDTH,CSS_HEIGHT,quarters,&surface));
    aether_surface_render_report_t report;memset(&report,0,sizeof report);report.size=sizeof report;
    const aether_status_t status=aether_surface_render_with_text(surface,list,host,0,&report);
    int painted=0;memset(image,0,sizeof *image);
    if(status!=AETHER_OK) snprintf(value,value_size,"rechazo:%d:%u",(int)status,(unsigned)report.first_issue_reason);
    else {
        aether_surface_frame_info info;memset(&info,0,sizeof info);info.struct_size=sizeof info;OK(aether_surface_copy_frame(surface,&info,NULL,0));
        uint8_t* raw=malloc((size_t)info.byte_count);if(!raw)DIE("memoria");OK(aether_surface_copy_frame(surface,&info,raw,(size_t)info.byte_count));
        if(info.format!=AETHER_PIXEL_FORMAT_BGRA8_PREMULTIPLIED||info.width<=0||info.height<=0||info.stride<(uint64_t)info.width*4)DIE("formato de cuadro inesperado");
        image->width=info.width;image->height=info.height;image->pixels=malloc((size_t)info.width*(size_t)info.height*4);if(!image->pixels)DIE("memoria");
        for(int32_t y=0;y<info.height;++y)memcpy(image->pixels+(size_t)y*(size_t)info.width*4,raw+(size_t)y*(size_t)info.stride,(size_t)info.width*4);
        free(raw);snprintf(value,value_size,"%016llx",(unsigned long long)golden_hash(image->width,image->height,image->pixels));painted=1;
    }
    OK(aether_surface_destroy(surface));aether_display_list_destroy(list);aether_display_list_builder_destroy(builder);aether_layout_result_destroy(layout);
    aether_layout_destroy(engine);aether_style_map_destroy(styles);aether_style_runtime_destroy(runtime);aether_doc_destroy(doc);
    return painted;
}

typedef struct { char name[48]; unsigned quarters; int width,height; char value[48]; } Entry;

/* El comparador se prueba con imagenes alteradas a proposito: un solo byte distinto
 * tiene que hacer fallar la politica exacta, y la tolerante tiene que obedecer sus dos limites. */
static void self_test(const GoldenImage* image,const char* out_dir) {
    GoldenImage copy={image->width,image->height,malloc((size_t)image->width*(size_t)image->height*4)};if(!copy.pixels)DIE("memoria");
    const size_t bytes=(size_t)image->width*(size_t)image->height*4;memcpy(copy.pixels,image->pixels,bytes);
    GoldenMetrics m=golden_compare(image,&copy);CHECK(golden_passes_exact(&m),"comparador: dos copias iguales no pasan la politica exacta");
    const size_t at=((size_t)(image->height/2)*(size_t)image->width+(size_t)(image->width/3))*4+1;copy.pixels[at]=(uint8_t)(copy.pixels[at]^1u);
    m=golden_compare(image,&copy);
    CHECK(!golden_passes_exact(&m),"comparador: un byte alterado pasa la politica exacta");
    CHECK(m.distinct_pixels==1&&m.max_channel_difference==1&&m.first_x==image->width/3&&m.first_y==image->height/2,"comparador: metricas erroneas con un byte alterado");
    CHECK(golden_hash(image->width,image->height,image->pixels)!=golden_hash(copy.width,copy.height,copy.pixels),"comparador: el hash no cambia con un byte alterado");
    CHECK(golden_passes_tolerant(&m,1,1.0),"comparador: la politica tolerante rechaza una diferencia dentro de sus limites");
    CHECK(!golden_passes_tolerant(&m,0,100.0),"comparador: la politica tolerante ignora el limite por canal");
    CHECK(!golden_passes_tolerant(&m,255,0.0),"comparador: la politica tolerante ignora el limite de pixeles distintos");
    char path[1024];snprintf(path,sizeof path,"%s/comparador-ida-y-vuelta.bmp",out_dir);
    GoldenImage back;CHECK(golden_write_bmp(path,copy.width,copy.height,copy.pixels)==0&&golden_read_bmp(path,&back)==0,"comparador: no se puede escribir y volver a leer %s",path);
    if(back.pixels){m=golden_compare(&copy,&back);CHECK(golden_passes_exact(&m),"comparador: la imagen cambia al escribirla y leerla");}
    GoldenImage shorter={copy.width,copy.height-1,copy.pixels};m=golden_compare(image,&shorter);
    CHECK(!golden_passes_exact(&m)&&!golden_passes_tolerant(&m,255,100.0),"comparador: dos tamanos distintos pasan");
    golden_free(&back);golden_free(&copy);
}

int main(int argc,char** argv) {
    if(argc<5)DIE("uso: %s Regular.ttf Bold.ttf <dir-golden> <dir-salida> [--update]",argv[0]);
    const char* golden_dir=argv[3];const char* out_dir=argv[4];const int update=argc>5&&!strcmp(argv[5],"--update");
    size_t regular_size=0,bold_size=0;unsigned char* regular=slurp(argv[1],&regular_size);unsigned char* bold=slurp(argv[2],&bold_size);
    aether_text_host_t host=NULL;OK(aether_text_host_create(&host));
    OK(aether_text_host_add_font(host,"DejaVu Sans",400,regular,regular_size));OK(aether_text_host_add_font(host,"DejaVu Sans",700,bold,bold_size));
    OK(aether_text_host_add_alias(host,"sans-serif","DejaVu Sans"));free(regular);free(bold);

    char path[1024];snprintf(path,sizeof path,"%s/own-renderer.hashes",golden_dir);
    static Entry expected[ENTRY_COUNT+8];int expected_count=0;FILE* out=NULL;
    if(update) {
        out=fopen(path,"wb");if(!out)DIE("no se puede escribir %s",path);
        fprintf(out,"# Imagenes de referencia del render propio. Lo escribe test_native_surface_golden.c --update.\n# escena cuartos-de-escala ancho alto hash-o-rechazo(estado:motivo)\n");
    } else {
        FILE* in=fopen(path,"rb");if(!in)DIE("no se puede abrir %s",path);char line[256];
        while(fgets(line,sizeof line,in)) {
            if(line[0]=='#'||line[0]=='\n'||line[0]=='\r')continue;
            if(expected_count>=ENTRY_COUNT+8)DIE("%s tiene mas lineas de las esperadas",path);
            Entry* e=&expected[expected_count];if(sscanf(line,"%47s %u %d %d %47s",e->name,&e->quarters,&e->width,&e->height,e->value)!=5)DIE("linea invalida en %s: %s",path,line);
            ++expected_count;
        }
        fclose(in);
        CHECK(expected_count==ENTRY_COUNT,"%s tiene %d lineas y la prueba pinta %d imagenes",path,expected_count,(int)ENTRY_COUNT);
    }
    int painted_count=0,rejected_count=0,self_tested=0;
    for(int s=0;s<SCENE_COUNT;++s) for(int q=0;q<QUARTERS_COUNT;++q) {
        const Scene* scene=&scenes[s];const unsigned quarters=quarters_list[q];GoldenImage image;char value[48];
        const int painted=render_scene(scene,quarters,host,&image,value,sizeof value);
        if(painted)++painted_count;else ++rejected_count;
        if(update) {
            fprintf(out,"%s %u %d %d %s\n",scene->name,quarters,image.width,image.height,value);
            if(painted&&quarters==4){snprintf(path,sizeof path,"%s/%s.bmp",golden_dir,scene->name);if(golden_write_bmp(path,image.width,image.height,image.pixels))DIE("no se puede escribir %s",path);}
        } else {
            const Entry* e=NULL;for(int i=0;i<expected_count;++i)if(!strcmp(expected[i].name,scene->name)&&expected[i].quarters==quarters){e=&expected[i];break;}
            int same=e&&!strcmp(e->value,value)&&e->width==image.width&&e->height==image.height;
            CHECK(e!=NULL,"%s x%.2f: no tiene linea de referencia",scene->name,quarters/4.0);
            if(e&&!same)CHECK(0,"%s x%.2f: se esperaba %s (%dx%d) y se obtiene %s (%dx%d)",scene->name,quarters/4.0,e->value,e->width,e->height,value,image.width,image.height);
            if(painted&&quarters==4) {
                GoldenImage reference;snprintf(path,sizeof path,"%s/%s.bmp",golden_dir,scene->name);const int read=golden_read_bmp(path,&reference);
                CHECK(read==0,"%s: no se puede leer la imagen de referencia %s",scene->name,path);
                if(read==0) {
                    const GoldenMetrics m=golden_compare(&reference,&image);
                    if(!golden_passes_exact(&m)) {
                        same=0;
                        CHECK(0,"%s: la imagen difiere de %s: %llu pixeles distintos (%.4f %%), diferencia maxima por canal %d, primero en (%d, %d)%s",scene->name,path,
                            (unsigned long long)m.distinct_pixels,golden_distinct_percent(&m),m.max_channel_difference,m.first_x,m.first_y,m.size_mismatch?", tamano distinto":"");
                    }
                    golden_free(&reference);
                }
            }
            if(painted&&!same){snprintf(path,sizeof path,"%s/%s-x%u-obtenida.bmp",out_dir,scene->name,quarters);if(!golden_write_bmp(path,image.width,image.height,image.pixels))fprintf(stderr,"  imagen obtenida: %s\n",path);}
        }
        if(painted&&!self_tested&&!update){self_test(&image,out_dir);self_tested=1;}
        golden_free(&image);
    }
    if(out&&fclose(out))DIE("no se puede cerrar el archivo de hashes");
    if(!update)CHECK(self_tested,"ninguna escena se pinto: el comparador no se ha probado");
    OK(aether_text_host_destroy(host));
    printf("imagenes de referencia: %d pintadas, %d rechazadas en modo estricto, %d fallos%s\n",painted_count,rejected_count,failures,update?" (actualizadas)":"");
    return failures?1:0;
}
