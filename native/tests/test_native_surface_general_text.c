/* Consumidor C11 externo: solo cabeceras publicas instaladas y el DSO.
 * Render propio, ruta general con texto: host de texto propio +
 * aether_surface_render_with_text() sobre la lista publica del motor
 * (flex/grid/bloque), sin DirectWrite, Pango ni FreeType.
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
static int count_tag(aether_display_list_t list,aether_paint_command_tag_t tag) {
    int n=aether_display_list_get_count(list),found=0;
    for(int i=0;i<n;++i){aether_paint_command_t c;memset(&c,0,sizeof(c));OK(aether_display_list_get_command(list,i,&c));if(c.tag==tag)++found;aether_paint_command_free(&c);}
    return found;
}
/* Rectangulo de la primera linea de texto de la lista. */
static aether_rectf first_text_rect(aether_display_list_t list) {
    int n=aether_display_list_get_count(list);aether_rectf r={0,0,0,0};
    for(int i=0;i<n;++i){aether_paint_command_t c;memset(&c,0,sizeof(c));OK(aether_display_list_get_command(list,i,&c));
        if(c.tag==AETHER_PAINT_DRAW_TEXT){r=c.data.draw_text.rect;aether_paint_command_free(&c);return r;}aether_paint_command_free(&c);}
    CHECK(!"la lista no tiene DRAW_TEXT");return r;
}
static unsigned char* frame(aether_surface_t s,int* w,int* h) {
    aether_surface_frame_info i;memset(&i,0,sizeof(i));i.struct_size=sizeof(i);OK(aether_surface_copy_frame(s,&i,NULL,0));
    unsigned char* px=malloc((size_t)i.byte_count);CHECK(px!=NULL);OK(aether_surface_copy_frame(s,&i,px,(size_t)i.byte_count));*w=i.width;*h=i.height;return px;
}
/* Pixeles oscuros (tinta) dentro de un rectangulo, sobre fondo claro. BGRA premultiplicado. */
static int ink(const unsigned char* px,int w,int h,float x,float y,float rw,float rh) {
    int x0=(int)floorf(x),y0=(int)floorf(y),x1=(int)ceilf(x+rw),y1=(int)ceilf(y+rh),n=0;
    if(x0<0)x0=0;if(y0<0)y0=0;if(x1>w)x1=w;if(y1>h)y1=h;
    for(int yy=y0;yy<y1;++yy)for(int xx=x0;xx<x1;++xx){const unsigned char* p=px+4*(yy*w+xx);if(p[0]<96&&p[1]<96&&p[2]<96)++n;}
    return n;
}
static int is_color(const unsigned char* px,int w,int x,int y,int b,int g,int r) {const unsigned char* p=px+4*(y*w+x);return p[0]==b&&p[1]==g&&p[2]==r&&p[3]==255;}
static aether_surface_render_report_t report(void) {aether_surface_render_report_t r;memset(&r,0xa5,sizeof(r));r.size=sizeof(r);r.issue_capacity=0;r.issues=NULL;return r;}
static aether_computed_style_t style(float size,int weight) {
    aether_computed_style_t s;memset(&s,0,sizeof(s));s.font_size=size;s.font_weight=weight;strcpy(s.font_family,"sans-serif");return s;
}
/* Host nuevo con las dos caras de prueba (las lineas colocadas empiezan vacias). */
static aether_text_host_t fresh_host(const char* regular_path,const char* bold_path) {
    aether_text_host_t h=NULL;OK(aether_text_host_create(&h));
    size_t n=0;unsigned char* r=slurp(regular_path,&n);OK(aether_text_host_add_font(h,"DejaVu Sans",400,r,n));free(r);
    unsigned char* b=slurp(bold_path,&n);OK(aether_text_host_add_font(h,"DejaVu Sans",700,b,n));free(b);
    OK(aether_text_host_add_alias(h,"sans-serif","DejaVu Sans"));return h;
}
/* Pinta la escena con el host dado y devuelve el cuadro. */
static unsigned char* paint(aether_text_host_t host,const char* html,const char* css,int w,int h) {
    Scene sc=scene(host,html,css,w,h);aether_surface_t s=NULL;OK(aether_surface_create(w,h,&s));
    aether_surface_render_report_t r=report();OK(aether_surface_render_with_text(s,sc.list,host,AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE,&r));CHECK(r.glyphs>0);
    int fw=0,fh=0;unsigned char* px=frame(s,&fw,&fh);CHECK(fw==w&&fh==h);OK(aether_surface_destroy(s));release(&sc);return px;
}
int main(int argc,char** argv) {
    CHECK(argc>=3);
    size_t regular_size=0,bold_size=0;unsigned char* regular=slurp(argv[1],&regular_size);unsigned char* bold=slurp(argv[2],&bold_size);
    aether_text_host_t host=NULL;
    /* --- Contrato del host ------------------------------------------------- */
    CHECK(aether_text_host_create(NULL)==AETHER_ERROR_NULL_ARG);OK(aether_text_host_create(&host));CHECK(host!=NULL);
    CHECK(aether_text_host_add_font(NULL,"DejaVu Sans",400,regular,regular_size)==AETHER_ERROR_NULL_ARG);
    CHECK(aether_text_host_add_font(host,NULL,400,regular,regular_size)==AETHER_ERROR_NULL_ARG);
    CHECK(aether_text_host_add_font(host,"DejaVu Sans",400,NULL,regular_size)==AETHER_ERROR_NULL_ARG);
    CHECK(aether_text_host_add_font(host,"DejaVu Sans",0,regular,regular_size)==AETHER_ERROR_INVALID_ARGUMENT);
    {unsigned char junk[64];memset(junk,0x5a,sizeof(junk));CHECK(aether_text_host_add_font(host,"Basura",400,junk,sizeof(junk))==AETHER_ERROR_UNSUPPORTED);}
    CHECK(aether_text_host_add_alias(host,"sans-serif","DejaVu Sans")==AETHER_ERROR_INVALID_ARGUMENT); /* aun no registrada */
    OK(aether_text_host_add_font(host,"DejaVu Sans",400,regular,regular_size));
    OK(aether_text_host_add_font(host,"DejaVu Sans",700,bold,bold_size));
    OK(aether_text_host_add_alias(host,"sans-serif","DejaVu Sans"));
    /* Los bytes se copian: el llamador puede liberar los suyos. */
    memset(regular,0,regular_size);memset(bold,0,bold_size);free(regular);free(bold);
    /* --- Medida: regla de linea de Chrome y anchos aditivos ------------------ */
    {
        aether_computed_style_t s16=style(16,400),b16=style(16,700);
        aether_text_metrics_t a=aether_text_host_measure_contextual("Hola",&s16,-1,0,host);
        /* DejaVu Sans a 16px: A=round(14.85)=15, D=round(3.77)=4, G=0. */
        CHECK(a.width>20&&a.width<60);CHECK(a.height==19);CHECK(a.baseline==15);
        aether_text_metrics_t tall=aether_text_host_measure_contextual("Hola",&s16,30,0,host);
        CHECK(tall.width==a.width);CHECK(tall.height==30);CHECK(tall.baseline==15+5); /* 15 + floor((30-19)/2) */
        aether_text_metrics_t h=aether_text_host_measure_contextual("H",&s16,-1,0,host),o=aether_text_host_measure_contextual("ola",&s16,-1,0,host);
        CHECK(fabsf(h.width+o.width-a.width)<0.01f); /* sin kerning: el motor puede partir por palabras */
        aether_text_metrics_t heavy=aether_text_host_measure_contextual("Hola",&b16,-1,0,host);CHECK(heavy.width>a.width); /* la negrita es otra cara */
        aether_text_metrics_t accents=aether_text_host_measure_contextual("ni\xc3\xb1o",&s16,-1,0,host),plain=aether_text_host_measure_contextual("nino",&s16,-1,0,host);
        CHECK(fabsf(accents.width-plain.width)<0.01f); /* UTF-8: cuatro glifos, no cinco bytes */
        aether_text_metrics_t empty=aether_text_host_measure_contextual("",&s16,-1,0,host);CHECK(empty.width==0&&empty.height==19);
        aether_text_metrics_t legacy=aether_text_host_measure("Hola",&s16,0,host);CHECK(legacy.width==a.width&&legacy.height==19);
        aether_font_metrics_t fm;memset(&fm,0,sizeof(fm));fm.size=sizeof(fm);OK(aether_text_host_font_metrics(&s16,&fm,host));
        CHECK(fm.ascent>14&&fm.ascent<16&&fm.descent>3&&fm.descent<5&&fm.x_height>7&&fm.x_height<10);
    }
    /* --- Texto de la lista general ------------------------------------------ */
    const char* html="<body><div class='card'><p>Hola mundo</p><p class='b'>AetherUI \xc3\xb1</p></div></body>";
    const char* css="body{background:#fff;color:#000;font-family:sans-serif;font-size:16px}.card{width:200px;padding:10px}.b{font-weight:700}";
    Scene a=scene(host,html,css,240,80);
    const int texts=count_tag(a.list,AETHER_PAINT_DRAW_TEXT);CHECK(texts>=2);
    const aether_rectf first=first_text_rect(a.list);CHECK(first.width>0&&first.height==19);
    aether_surface_t s=NULL;OK(aether_surface_create(240,80,&s));
    /* La entrada vieja no cambia: sigue rechazando el texto. */
    CHECK(aether_surface_render(s,a.list)==AETHER_ERROR_UNSUPPORTED);
    aether_surface_render_report_t r=report();
    /* Argumentos. */
    CHECK(aether_surface_render_with_text(NULL,a.list,host,0,&r)==AETHER_ERROR_NULL_ARG);
    CHECK(aether_surface_render_with_text(s,NULL,host,0,&r)==AETHER_ERROR_NULL_ARG);
    CHECK(aether_surface_render_with_text(s,a.list,host,UINT32_C(0x80000000),&r)==AETHER_ERROR_INVALID_ARGUMENT);
    r.size=4;CHECK(aether_surface_render_with_text(s,a.list,host,0,&r)==AETHER_ERROR_INVALID_ARGUMENT);
    /* Sin host: estricto rechaza, tolerante pinta el resto y cuenta lo omitido. */
    r=report();CHECK(aether_surface_render_with_text(s,a.list,NULL,0,&r)==AETHER_ERROR_UNSUPPORTED);
    CHECK(r.first_issue_tag==AETHER_PAINT_DRAW_TEXT&&r.first_issue_reason==AETHER_RENDER_REASON_TEXT_NOT_RESOLVED&&r.issue_count==1&&r.degraded==0&&r.dropped==0);
    /* El modo diagnostico pinta frames que no son fieles: no se acepta sin informe. */
    CHECK(aether_surface_render_with_text(s,a.list,NULL,AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE,NULL)==AETHER_ERROR_INVALID_ARGUMENT);
    r=report();r.issue_capacity=4;CHECK(aether_surface_render_with_text(s,a.list,NULL,0,&r)==AETHER_ERROR_INVALID_ARGUMENT);
    r=report();OK(aether_surface_render_with_text(s,a.list,NULL,AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE,&r));
    CHECK(r.dropped==(uint32_t)texts&&r.text_commands==0&&r.glyphs==0&&r.first_issue_tag==AETHER_PAINT_DRAW_TEXT);
    CHECK(r.first_issue_reason==AETHER_RENDER_REASON_TEXT_NOT_RESOLVED&&r.issue_count==(uint32_t)texts);
    {   /* La lista de incidencias enumera cada comando afectado, con motivo y accion. */
        aether_surface_render_issue_t issues[8];memset(issues,0xa5,sizeof(issues));
        r=report();r.issues=issues;r.issue_capacity=1;OK(aether_surface_render_with_text(s,a.list,NULL,AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE,&r));
        CHECK(r.issue_count==(uint32_t)texts&&issues[0].command_index==r.first_issue_index&&issues[1].command_index==(int32_t)0xa5a5a5a5);
        r=report();r.issues=issues;r.issue_capacity=8;OK(aether_surface_render_with_text(s,a.list,NULL,AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE,&r));
        for(int k=0;k<texts&&k<8;++k)CHECK(issues[k].command_tag==AETHER_PAINT_DRAW_TEXT&&issues[k].reason==AETHER_RENDER_REASON_TEXT_NOT_RESOLVED&&issues[k].action==AETHER_RENDER_ACTION_OMITTED&&(k==0||issues[k].command_index>issues[k-1].command_index));
    }
    int w=0,h=0;unsigned char* blank=frame(s,&w,&h);CHECK(w==240&&h==80);
    CHECK(is_color(blank,w,5,5,255,255,255));CHECK(ink(blank,w,h,0,0,240,80)==0);
    /* Con host, estricto: todo el texto, sin degradar nada. */
    r=report();OK(aether_surface_render_with_text(s,a.list,host,0,&r));
    CHECK(r.commands==(uint32_t)aether_display_list_get_count(a.list));CHECK(r.text_commands==(uint32_t)texts);
    CHECK(r.glyphs==9+8+1);CHECK(r.missing_glyphs==0&&r.degraded==0&&r.dropped==0&&r.retries==0);CHECK(r.first_issue_index==-1&&r.first_issue_tag==-1&&r.first_issue_reason==AETHER_RENDER_REASON_NONE&&r.issue_count==0);
    unsigned char* text=frame(s,&w,&h);
    const int inside=ink(text,w,h,first.x,first.y,first.width,first.height);CHECK(inside>40); /* "Hola" tiene tinta dentro de su caja */
    CHECK(ink(text,w,h,first.x,0,first.width,first.y)==0);                                     /* y nada por encima de ella */
    CHECK(is_color(text,w,230,70,255,255,255));
    /* Determinista: mismo frame al repetir, con y sin informe. */
    OK(aether_surface_render_with_text(s,a.list,host,0,NULL));
    {int w2=0,h2=0;unsigned char* again=frame(s,&w2,&h2);CHECK(memcmp(text,again,(size_t)w*(size_t)h*4)==0);free(again);}
    /* Glifo ausente: se pinta .notdef y se cuenta, el frame no se rechaza. */
    {
        Scene m=scene(host,"<body><p>a\xe4\xb8\xad</p></body>",css,240,80);r=report();
        OK(aether_surface_render_with_text(s,m.list,host,0,&r));CHECK(r.missing_glyphs==1);release(&m);
    }
    /* Alineacion centrada y espaciado entre letras siguen dentro de su caja. */
    {
        Scene c=scene(host,"<body><p class='c'>centro</p></body>","body{background:#fff;color:#000;font-family:sans-serif;font-size:16px}.c{width:200px;text-align:center;letter-spacing:2px}",240,80);
        r=report();OK(aether_surface_render_with_text(s,c.list,host,0,&r));CHECK(r.glyphs==6&&r.degraded==0);
        int cw=0,ch=0;unsigned char* px=frame(s,&cw,&ch);
        CHECK(ink(px,cw,ch,0,0,60,80)==0);CHECK(ink(px,cw,ch,140,0,100,80)==0);CHECK(ink(px,cw,ch,60,0,80,80)>40);free(px);release(&c);
    }
    /* Texto bajo un recorte redondeado (overflow:hidden + border-radius): exacto. */
    {
        Scene c=scene(host,"<body><div class='r'><p>Recorte</p></div></body>","body{background:#fff;color:#000;font-family:sans-serif;font-size:16px}.r{width:160px;height:40px;overflow:hidden;border-radius:10px;background:#0f0}",240,80);
        CHECK(count_tag(c.list,AETHER_PAINT_PUSH_CLIP)>=1);
        r=report();OK(aether_surface_render_with_text(s,c.list,host,0,&r));CHECK(r.glyphs==7&&r.degraded==0&&r.dropped==0);
        int cw=0,ch=0;unsigned char* px=frame(s,&cw,&ch);
        CHECK(is_color(px,cw,0,0,255,255,255));CHECK(is_color(px,cw,80,30,0,255,0));CHECK(ink(px,cw,ch,0,0,160,40)>40);free(px);release(&c);
    }
    /* --- Escala uniforme: exacta, tambien en estricto ------------------------- */
    {
        Scene z=scene(host,"<body><div class='z'><p>M</p></div></body>",
            "body{background:#fff;color:#000;font-family:sans-serif;font-size:16px}.z{margin-left:100px;margin-top:40px;width:100px;height:40px;background:#00f;transform:scale(2)}",360,140);
        aether_surface_t big=NULL;OK(aether_surface_create(360,140,&big));
        CHECK(aether_surface_render(big,z.list)==AETHER_ERROR_UNSUPPORTED);
        r=report();OK(aether_surface_render_with_text(big,z.list,host,0,&r));CHECK(r.degraded==0&&r.dropped==0&&r.glyphs==1);
        int zw=0,zh=0;unsigned char* px=frame(big,&zw,&zh);
        /* Caja (100,40)-(200,80) escalada x2 sobre su centro: (50,20)-(250,100). */
        CHECK(is_color(px,zw,52,22,255,0,0));CHECK(is_color(px,zw,248,98,255,0,0));CHECK(is_color(px,zw,46,60,255,255,255));CHECK(is_color(px,zw,254,60,255,255,255));
        free(px);OK(aether_surface_destroy(big));release(&z);
    }
    /* --- Escala de dispositivo: misma lista CSS sobre superficie x2 ----------- */
    {
        aether_surface_t hi=NULL;OK(aether_surface_create_scaled(240,80,8,&hi));
        r=report();OK(aether_surface_render_with_text(hi,a.list,host,0,&r));CHECK(r.degraded==0&&r.glyphs==9+8+1);
        int hw=0,hh=0;unsigned char* px=frame(hi,&hw,&hh);CHECK(hw==480&&hh==160);
        const int doubled=ink(px,hw,hh,first.x*2,first.y*2,first.width*2,first.height*2);
        CHECK(doubled>3*inside&&doubled<5*inside); /* el texto se rasteriza al doble, no se estira */
        free(px);OK(aether_surface_destroy(hi));
    }
    /* --- Sombra con radios (T4.2, septimo paso): el modo estricto la pinta ---- */
    {
        Scene k=scene(host,"<body><div class='k'><p>Sombra</p></div></body>",
            "body{background:#fff;color:#000;font-family:sans-serif;font-size:16px}.k{margin:20px;width:120px;height:30px;background:#eee;border-radius:12px;box-shadow:0 4px 12px rgba(0,0,0,.4)}",240,80);
        r=report();OK(aether_surface_render_with_text(s,k.list,host,0,&r));
        CHECK(r.issue_count==0&&r.degraded==0&&r.dropped==0&&r.glyphs==6);
        release(&k);
    }
    /* --- Estricto falla entero y conserva el frame; tolerante aproxima -------- */
    /* Un desenfoque de 140px pasa del limite de la CPU (64): estricto lo rechaza
     * con su motivo; el diagnostico lo pinta con 64 y lo cuenta como degradado. */
    {
        Scene k=scene(host,"<body><div class='k'><p>Sombra</p></div></body>",
            "body{background:#fff;color:#000;font-family:sans-serif;font-size:16px}.k{margin:20px;width:120px;height:30px;background:#eee;border-radius:12px;box-shadow:0 4px 140px rgba(0,0,0,.4)}",240,80);
        OK(aether_surface_render_with_text(s,a.list,host,0,NULL));
        r=report();CHECK(aether_surface_render_with_text(s,k.list,host,0,&r)==AETHER_ERROR_UNSUPPORTED);CHECK(r.first_issue_tag==AETHER_PAINT_DRAW_BOX_SHADOW);
        CHECK(r.first_issue_reason==AETHER_RENDER_REASON_BOX_SHADOW_RANGE&&r.issue_count==1&&r.degraded==0&&r.dropped==0);
        {int kw=0,kh=0;unsigned char* kept=frame(s,&kw,&kh);CHECK(memcmp(text,kept,(size_t)w*(size_t)h*4)==0);free(kept);}
        r=report();OK(aether_surface_render_with_text(s,k.list,host,AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE,&r));
        CHECK(r.degraded==1&&r.dropped==0&&r.glyphs==6&&r.first_issue_tag==AETHER_PAINT_DRAW_BOX_SHADOW);
        CHECK(r.first_issue_reason==AETHER_RENDER_REASON_BOX_SHADOW_RANGE&&r.issue_count==1);
        {int kw=0,kh=0;unsigned char* px=frame(s,&kw,&kh);CHECK(memcmp(text,px,(size_t)w*(size_t)h*4)!=0);CHECK(ink(px,kw,kh,20,20,120,30)>40);free(px);}
        release(&k);
    }
    /* --- Cada cosa que el render no sabe pintar fielmente se rechaza con su motivo.
     * El modo normal nunca devuelve AETHER_OK con una aproximacion: ni rotaciones
     * pintadas sin girar, ni radios cambiados, ni sombras omitidas. El frame
     * confirmado no cambia. Si la lista de un caso no trae el comando esperado,
     * el caso falla: no se da por bueno lo que no se ha ejercitado. */
    {
        static const struct { const char* name; const char* css; int tag; uint32_t reason; } cases[]={
            /* Giros, sesgos y escalas por eje ya se pintan (T4.1): ver el bloque de abajo. */
            /* Rellenos, recortes, degradados y trazos con radios por esquina ya se pintan (T4.2, pasos 1 a 4); un borde
             * grueso cuyas esquinas interiores no caben en el hueco, no: su figura no es la de CSS. */
            {"borde grueso con radios por esquina que no caben dentro",".q{margin:20px;width:20px;height:10px;border:20px solid #c00;border-radius:60px 2px 60px 2px/30px 2px 30px 2px}",AETHER_PAINT_STROKE_ROUNDED_RECT,AETHER_RENDER_REASON_NONUNIFORM_RADII},
            {"sombra de texto con desenfoque",".q{margin:20px;width:120px;text-shadow:1px 1px 3px rgba(0,0,0,.6)}",AETHER_PAINT_DRAW_TEXT_SHADOW,AETHER_RENDER_REASON_TEXT_SHADOW_BLUR},
            {"backdrop-filter dentro de un giro",".q{margin:20px;width:80px;height:30px;background:rgba(255,255,255,.4);backdrop-filter:blur(4px);transform:rotate(5deg)}",AETHER_PAINT_APPLY_BACKDROP_FILTER,AETHER_RENDER_REASON_BACKDROP_FILTER},
            /* T4.4: los estilos de borde se pintan exactos, rectos (hoja 6 de abajo) y con radios (hojas 7 y 8), punteado incluido. */
        };
        OK(aether_surface_render_with_text(s,a.list,host,0,NULL));
        for(size_t t=0;t<sizeof(cases)/sizeof(cases[0]);++t) {
            char css2[512];snprintf(css2,sizeof(css2),"body{background:#fff;color:#000;font-family:sans-serif;font-size:16px}%s",cases[t].css);
            Scene q=scene(host,"<body><div class='q'>Texto</div></body>",css2,240,80);
            if(count_tag(q.list,(aether_paint_command_tag_t)cases[t].tag)<1){fprintf(stderr,"FAIL caso '%s': la lista no trae el comando esperado\n",cases[t].name);exit(1);}
            aether_surface_render_issue_t one;memset(&one,0,sizeof(one));
            r=report();r.issues=&one;r.issue_capacity=1;
            const aether_status_t status=aether_surface_render_with_text(s,q.list,host,0,&r);
            if(status==AETHER_OK||r.first_issue_reason!=cases[t].reason||r.first_issue_tag!=cases[t].tag||r.issue_count!=1||
               one.action!=AETHER_RENDER_ACTION_REJECTED||one.reason!=cases[t].reason||one.command_index!=r.first_issue_index||r.degraded!=0||r.dropped!=0) {
                fprintf(stderr,"FAIL caso '%s': status=%d tag=%d motivo=%u incidencias=%u\n",cases[t].name,(int)status,(int)r.first_issue_tag,(unsigned)r.first_issue_reason,(unsigned)r.issue_count);exit(1);
            }
            {int kw=0,kh=0;unsigned char* kept=frame(s,&kw,&kh);CHECK(memcmp(text,kept,(size_t)w*(size_t)h*4)==0);free(kept);}
            /* Diagnostico: mismo comando y mismo motivo, pero contado como aproximado u omitido. */
            r=report();r.issues=&one;r.issue_capacity=1;OK(aether_surface_render_with_text(s,q.list,host,AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE,&r));
            if(r.degraded+r.dropped<1||r.first_issue_reason!=cases[t].reason||one.action==AETHER_RENDER_ACTION_REJECTED) {
                fprintf(stderr,"FAIL caso '%s' (diagnostico): motivo=%u aprox=%u omit=%u\n",cases[t].name,(unsigned)r.first_issue_reason,(unsigned)r.degraded,(unsigned)r.dropped);exit(1);
            }
            OK(aether_surface_render_with_text(s,a.list,host,0,NULL));
            release(&q);
        }
    }
    /* --- T4.1: giro, sesgo y escala por eje se pintan sin incidencias: el texto y
     * la caja girados dejan tinta distinta de la del cuadro sin transformar. */
    {
        static const char* transforms[]={"rotate(20deg)","skewX(20deg)","scale(1.5,1)","matrix(.8,.3,-.2,1.1,4,2)"};
        Scene plain=scene(host,"<body><div class='q'>Texto</div></body>","body{background:#fff;color:#000;font-family:sans-serif;font-size:16px}.q{margin:20px;width:80px;height:30px;background:#c00}",240,80);
        aether_surface_t t=NULL;OK(aether_surface_create(240,80,&t));OK(aether_surface_render_with_text(t,plain.list,host,0,NULL));
        int pw=0,ph=0;unsigned char* base=frame(t,&pw,&ph);
        for(size_t k=0;k<sizeof(transforms)/sizeof(transforms[0]);++k) {
            char css2[512];snprintf(css2,sizeof(css2),"body{background:#fff;color:#000;font-family:sans-serif;font-size:16px}.q{margin:20px;width:80px;height:30px;background:#c00;transform:%s}",transforms[k]);
            Scene q=scene(host,"<body><div class='q'>Texto</div></body>",css2,240,80);
            CHECK(count_tag(q.list,AETHER_PAINT_PUSH_TRANSFORM)>=1);
            aether_surface_render_report_t rr=report();
            if(aether_surface_render_with_text(t,q.list,host,0,&rr)!=AETHER_OK||rr.issue_count!=0){fprintf(stderr,"FAIL transform '%s': incidencias=%u motivo=%u\n",transforms[k],(unsigned)rr.issue_count,(unsigned)rr.first_issue_reason);exit(1);}
            int kw=0,kh=0;unsigned char* px=frame(t,&kw,&kh);CHECK(memcmp(base,px,(size_t)pw*(size_t)ph*4)!=0);CHECK(ink(px,kw,kh,0,0,240,80)>100);free(px);
            release(&q);
        }
        free(base);OK(aether_surface_destroy(t));release(&plain);
    }
    /* --- Rasterizado por tramos: identico byte a byte al de referencia --------
     * El rasterizador pinta por tramos lo que puede decidir sin muestrear y deja
     * el resto al cuerpo pixel a pixel. AETHER_SURFACE_RENDER_REFERENCE fuerza ese
     * cuerpo para todo. Si un solo byte difiere, el rapido tiene un fallo. */
    {
        static const char* const html="<body><div class='o'><div class='p'><p>Tramos y p\xc3\xadxeles: \xc3\xb1, 1.234,56</p></div><div class='q'><p>Borde</p></div><div class='r'></div><div class='t'><p>Recorte redondeado con texto largo que se sale</p></div></div></body>";
        static const char* const sheets[]={
            /* rellenos enteros y fraccionarios, alfa parcial */
            "body{background:#fff;color:#123;font-family:sans-serif;font-size:15px}.o{padding:7.3px;background:#e8eef7}.p{margin:3.3px 7.7px;padding:6px;background:rgba(20,90,200,.35)}.q{width:133.4px;height:27.25px;background:#fc0}.r{height:18px;margin-left:-12.5px;background:rgba(0,0,0,.5)}.t{width:120px;height:20px;background:#0a7}",
            /* radios, trazo uniforme, bordes por lado solidos y discontinuos */
            "body{background:#fff;color:#123;font-family:sans-serif;font-size:15px}.o{padding:8px;background:#eef;border-radius:14px}.p{padding:6px;border-radius:9px;border:2px solid #36c;background:#fff}.q{margin-top:5px;border-width:1px 9px 3px 14px;border-style:solid;border-color:red green blue orange;background:#ffd}.r{height:22px;margin-top:5px;border:4px solid rgba(200,30,30,.6);border-bottom:12px solid rgba(0,120,0,.5);border-right:3px dashed #000}.t{width:150px;height:24px;margin-top:5px;border:1px solid #888;border-radius:6px}",
            /* gradientes: vertical, horizontal, diagonal, con paradas duras y con radio */
            "body{background:#fff;color:#fff;font-family:sans-serif;font-size:15px}.o{padding:8px;background:linear-gradient(180deg,#123,#456)}.p{padding:6px;border-radius:10px;background:linear-gradient(90deg,#4f46e5,#06b6d4)}.q{margin-top:5px;height:30.5px;background:linear-gradient(30deg,red 10%,gold 10%,gold 50%,blue)}.r{height:25px;margin-top:5px;border-radius:12px;background:linear-gradient(0deg,rgba(255,0,0,.5),transparent)}.t{width:170.6px;height:24px;margin-top:5px;background:linear-gradient(180deg,#f00,#0f0 30%,#00f 70%,rgba(0,0,0,.2))}",
            /* sombras, recorte redondeado, escala y sombra de texto */
            "body{background:#f4f4f5;color:#111;font-family:sans-serif;font-size:15px}.o{padding:14px}.p{padding:6px;background:#fff;box-shadow:0 4px 12px rgba(0,0,0,.4)}.q{margin-top:12px;background:#fff;box-shadow:3px 2px 0 1px #36c;transform:scale(1.07)}.r{height:20px;margin-top:12px;background:#fff;border-radius:8px;box-shadow:0 0 20px 4px rgba(200,0,0,.5)}.t{width:150px;height:24px;margin-top:12px;overflow:hidden;border-radius:10px;background:#dfe;text-shadow:1px 1px 0 #999}",
            /* radios por esquina y elipticos (T4.2): rellenos, borde, degradado y recorte con texto que se sale */
            "body{background:#fff;color:#123;font-family:sans-serif;font-size:15px}.o{padding:9px;background:#eef;border-radius:22px 4px 16px 0/12px 18px 8px 0}.p{padding:6px;border-radius:40% 10% / 20% 50%;background:rgba(20,90,200,.35);border:2px solid #36c}.q{margin-top:5px;height:21.5px;background:linear-gradient(90deg,#fc0,#f60);border-radius:0 12px}.r{height:18px;margin-top:5px;background:rgba(0,0,0,.5);border-radius:9px 2px 9px 2px/4px 9px 4px 9px}.t{width:150px;height:24px;margin-top:5px;overflow:hidden;border-radius:18px 3px 10px 0/12px 3px 10px 0;background:#dfe}",
            /* estilos de borde en lados rectos (T4.4): punteado, doble, groove, ridge, inset y outset, con texto dentro y bajo un recorte redondeado */
            "body{background:#fff;color:#123;font-family:sans-serif;font-size:15px}.o{padding:7.5px;overflow:hidden;border-radius:16px 6px 22px 10px/12px 8px 18px 14px;background:#f6f6f0}.p{padding:5px;border:4.5px dotted #36c}.q{margin-top:4px;border-width:7.5px 6px 9px 2px;border-style:double groove ridge double;border-color:#c33 #393 #339 #963}.r{height:16px;margin-top:4px;border-width:3.25px 1.5px 5px 4px;border-style:inset outset outset inset;border-color:#888 #4a7 #a47 #47a}.t{width:150px;height:24px;margin-top:4px;border-width:3px 1.5px 6.5px 5px;border-style:dotted groove double ridge;border-color:rgba(200,0,0,.6) #06c #0a0 rgba(0,0,0,.5)}",
            /* doble, groove, ridge, inset y outset con radios por esquina y elipticos (T4.4, tercer paso), con texto dentro y bajo un recorte redondeado */
            "body{background:#fff;color:#123;font-family:sans-serif;font-size:15px}.o{padding:7.5px;overflow:hidden;border-radius:16px 6px 22px 10px/12px 8px 18px 14px;background:#f6f6f0}.p{padding:5px;border:7.5px double #36c;border-radius:14px}.q{margin-top:4px;border-width:7.5px 6px 9px 2px;border-style:double groove ridge double;border-color:#c33 #393 #339 #963;border-radius:20px 4px 12px 9px/10px 14px 6px 16px}.r{height:16px;margin-top:4px;border-width:3.25px 1.5px 5px 4px;border-style:inset outset outset inset;border-color:#888 #4a7 #a47 #47a;border-radius:9px}.t{width:150px;height:24px;margin-top:4px;border-width:8px 1.5px 6.5px 5px;border-style:groove solid ridge outset;border-color:rgba(200,0,0,.6) #06c #0a0 rgba(0,0,0,.5);border-radius:2px 24px}",
            /* punteado con radios por esquina y elipticos (T4.4, cuarto paso), mezclado con otros estilos, con texto dentro y bajo un recorte redondeado */
            "body{background:#fff;color:#123;font-family:sans-serif;font-size:15px}.o{padding:7.5px;overflow:hidden;border-radius:16px 6px 22px 10px/12px 8px 18px 14px;background:#f6f6f0}.p{padding:5px;border:4.5px dotted #36c;border-radius:14px}.q{margin-top:4px;border-width:6px 3px 9px 2px;border-style:dotted groove dotted double;border-color:#c33 #393 #339 #963;border-radius:20px 4px 12px 0/10px 14px 6px 0}.r{height:16px;margin-top:4px;border-width:3.25px 1.5px 5px 4px;border-style:dotted solid dotted inset;border-color:#888 #4a7 rgba(160,40,120,.6) #47a;border-radius:9px}.t{width:150px;height:24px;margin-top:4px;border:3px dotted rgba(200,0,0,.6);border-radius:2px 24px}"};
        aether_surface_t fast=NULL,reference=NULL;OK(aether_surface_create(320,200,&fast));OK(aether_surface_create_scaled(320,200,6,&reference)); /* x1 y x1,5 */
        aether_surface_t targets[2];targets[0]=fast;targets[1]=reference;
        CHECK(aether_surface_render_with_text(fast,a.list,host,4,NULL)==AETHER_ERROR_INVALID_ARGUMENT);
        int compared=0;
        for(size_t i=0;i<sizeof(sheets)/sizeof(sheets[0]);++i) {
            Scene q=scene(host,html,sheets[i],320,200);
            for(int t=0;t<2;++t) {
                aether_surface_render_report_t ra=report(),rb=report();
                OK(aether_surface_render_with_text(targets[t],q.list,host,AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE,&ra));
                int aw=0,ah=0;unsigned char* by_spans=frame(targets[t],&aw,&ah);
                OK(aether_surface_render_with_text(targets[t],q.list,host,AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE|AETHER_SURFACE_RENDER_REFERENCE,&rb));
                int bw=0,bh=0;unsigned char* by_pixels=frame(targets[t],&bw,&bh);
                CHECK(aw==bw&&ah==bh&&ra.glyphs==rb.glyphs&&ra.degraded==rb.degraded&&ra.dropped==rb.dropped&&ra.dropped==0);
                CHECK(memcmp(by_spans,by_pixels,(size_t)aw*(size_t)ah*4)==0);
                if(i>=4)CHECK(ra.degraded==0); /* radios por esquina y estilos de borde, rectos o con radios: nada aproximado */
                CHECK(ra.glyphs>20&&ink(by_spans,aw,ah,0,0,(float)aw,(float)ah)>0); /* se pinto de verdad */
                free(by_spans);free(by_pixels);++compared;
            }
            release(&q);
        }
        CHECK(compared==16);
        OK(aether_surface_destroy(fast));OK(aether_surface_destroy(reference));
    }
    /* --- Lineas colocadas conservadas entre cuadros (T2.3) -------------------
     * Un host que ya coloco una linea la reutiliza en el cuadro siguiente si
     * todas sus entradas coinciden. El cuadro debe ser identico byte a byte al
     * de un host nuevo, tambien al mover el texto una fraccion de pixel, al
     * cambiar el texto y al volver al estado anterior. */
    {
        const char* page="<body><div class='card'><p>Hola mundo</p><p class='b'>AetherUI \xc3\xb1 123</p><p>Hola mundo</p></div></body>";
        const char* other="<body><div class='card'><p>Hola mundo!</p><p class='b'>AetherUI \xc3\xb1 124</p><p>Hola mundo</p></div></body>";
        const char* base_css="body{background:#fff;color:#000;font-family:sans-serif;font-size:16px}.card{width:220px;padding:10px}.b{font-weight:700}";
        const char* shifted_css="body{background:#fff;color:#000;font-family:sans-serif;font-size:16px}.card{width:220px;padding:10px 10px 10px 10.3px}.b{font-weight:700}";
        const char* pages[]={page,page,page,page,other,page};
        const char* sheets[]={base_css,base_css,shifted_css,base_css,base_css,shifted_css};
        aether_text_host_t kept=fresh_host(argv[1],argv[2]);
        for(int i=0;i<6;++i) {
            unsigned char* reused=paint(kept,pages[i],sheets[i],260,110);
            aether_text_host_t clean=fresh_host(argv[1],argv[2]);
            unsigned char* fresh=paint(clean,pages[i],sheets[i],260,110);
            CHECK(memcmp(reused,fresh,(size_t)260*110*4)==0);
            CHECK(ink(fresh,260,110,0,0,260,110)>0);
            free(reused);free(fresh);OK(aether_text_host_destroy(clean));
        }
        /* El desplazamiento de 0,3 px cambia de verdad el cuadro. */
        unsigned char* p0=paint(kept,page,base_css,260,110);unsigned char* p1=paint(kept,page,shifted_css,260,110);
        CHECK(memcmp(p0,p1,(size_t)260*110*4)!=0);free(p0);free(p1);
        OK(aether_text_host_destroy(kept));
    }
    /* --- Desalojo por uso reciente (T1.6) --------------------------------------
     * Seis paginas de 60 tamanos de letra distintos (360 en total, mas que el
     * limite de 256 instancias; cada cuadro se queda bajo el presupuesto de
     * fuentes por cuadro). Recorrerlas y volver a algunas obliga a desalojar
     * entre cuadros; cada cuadro debe ser identico al de un host nuevo. */
    {
        enum { W=900, H=900, N=60, PAGES=6 };
        char* css=(char*)malloc(48*N*PAGES+256);CHECK(css!=NULL);
        size_t c=(size_t)sprintf(css,"body{background:#fff;color:#000;font-family:sans-serif;margin:0}");
        for(int k=0;k<N*PAGES;++k)c+=(size_t)sprintf(css+c,".s%d{font-size:%.2fpx}",k,6.0+0.25*k);
        char* page_html[PAGES];
        for(int p=0;p<PAGES;++p) {
            page_html[p]=(char*)malloc(40*N+64);CHECK(page_html[p]!=NULL);
            size_t a=(size_t)sprintf(page_html[p],"<body><p>");
            for(int k=0;k<N;++k)a+=(size_t)sprintf(page_html[p]+a,"<span class='s%d'>ag</span>",p*N+k);
            sprintf(page_html[p]+a,"</p></body>");
        }
        const int order[]={0,1,2,3,4,5,0,3,5,1};
        aether_text_host_t kept=fresh_host(argv[1],argv[2]);
        for(size_t i=0;i<sizeof(order)/sizeof(order[0]);++i) {
            unsigned char* reused=paint(kept,page_html[order[i]],css,W,H);
            aether_text_host_t clean=fresh_host(argv[1],argv[2]);
            unsigned char* fresh=paint(clean,page_html[order[i]],css,W,H);
            CHECK(memcmp(reused,fresh,(size_t)W*H*4)==0);
            CHECK(ink(fresh,W,H,0,0,W,H)>0);
            free(reused);free(fresh);OK(aether_text_host_destroy(clean));
        }
        OK(aether_text_host_destroy(kept));free(css);
        for(int p=0;p<PAGES;++p)free(page_html[p]);
    }
    /* --- Muchos tamanos en un solo cuadro (T1.6) -------------------------------
     * 200 tamanos distintos de la misma fuente en un cuadro. Cada tamano es una
     * instancia nueva, pero todas comparten el archivo: el presupuesto lo cobra
     * una vez. Antes se cobraba por tamano y el cuadro se rechazaba pasados unos
     * 88 tamanos con DejaVu. */
    {
        enum { W=900, H=900, N=200 };
        char* css=(char*)malloc(48*N+256);CHECK(css!=NULL);
        size_t c=(size_t)sprintf(css,"body{background:#fff;color:#000;font-family:sans-serif;margin:0}");
        for(int k=0;k<N;++k)c+=(size_t)sprintf(css+c,".m%d{font-size:%.2fpx}",k,5.0+0.125*k);
        char* html=(char*)malloc(40*N+64);CHECK(html!=NULL);
        size_t a2=(size_t)sprintf(html,"<body><p>");
        for(int k=0;k<N;++k)a2+=(size_t)sprintf(html+a2,"<span class='m%d'>ag</span>",k);
        sprintf(html+a2,"</p></body>");
        aether_text_host_t many=fresh_host(argv[1],argv[2]);
        Scene sc=scene(many,html,css,W,H);aether_surface_t ms=NULL;OK(aether_surface_create(W,H,&ms));
        aether_surface_render_report_t r=report();
        CHECK(aether_surface_render_with_text(ms,sc.list,many,AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE,&r)==AETHER_OK);
        CHECK(r.glyphs>=(uint32_t)(2*N));
        int fw=0,fh=0;unsigned char* px=frame(ms,&fw,&fh);CHECK(ink(px,fw,fh,0,0,W,H)>0);free(px);
        OK(aether_surface_destroy(ms));release(&sc);OK(aether_text_host_destroy(many));free(css);free(html);
    }
    free(blank);free(text);
    OK(aether_surface_destroy(s));release(&a);
    CHECK(aether_text_host_destroy(NULL)==AETHER_OK);OK(aether_text_host_destroy(host));
    puts("native surface general text: ok");
    return 0;
}
