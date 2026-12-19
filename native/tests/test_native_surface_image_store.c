/* Consumidor C11 externo: solo cabeceras publicas instaladas y el DSO.
 * Render propio, T4.6: almacen de imagenes publico (aether_image_store_*) y
 * aether_surface_render_with_images() sobre la lista general del motor.
 * argv[1] = DejaVuSans.ttf (fixture del repo; el layout necesita un medidor). */
#include <aether/aether.h>
#include <aether/aether_contextual_layout.h>
#include <aether/aether_text_host.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { ++checks; if (!(x)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x); exit(1); } } while(0)
#define OK(x) CHECK((x)==AETHER_OK)
static int checks=0;
#ifndef AETHER_IMAGE_STORE_API_EXPERIMENTAL
#error "falta AETHER_IMAGE_STORE_API_EXPERIMENTAL"
#endif
typedef struct { aether_doc_t doc; aether_style_runtime_t runtime; aether_style_map_t styles; aether_layout_engine_t engine; aether_layout_result_t layout; aether_display_list_builder_t builder; aether_display_list_t list; } Scene;
static unsigned char* slurp(const char* path,size_t* size) {
    FILE* f=fopen(path,"rb");CHECK(f!=NULL);CHECK(fseek(f,0,SEEK_END)==0);long n=ftell(f);CHECK(n>0);CHECK(fseek(f,0,SEEK_SET)==0);
    unsigned char* bytes=malloc((size_t)n);CHECK(bytes!=NULL);CHECK(fread(bytes,1,(size_t)n,f)==(size_t)n);fclose(f);*size=(size_t)n;return bytes;
}
/* Texel de prueba (opaco, cada uno distinto) y su BMP de 24 bits. */
static unsigned char texel(int x,int y,int c){return (unsigned char)(c==0?(x*37+y*11)%256:c==1?(x*7+y*53)%256:(x*91+y*19)%256);}
static unsigned char* bmp(int w,int h,size_t* size) {
    const int row=(w*3+3)&~3;const uint32_t n=54u+(uint32_t)(row*h);unsigned char* b=calloc(n,1);CHECK(b!=NULL);
    #define PUT32(at,v) do{for(int i_=0;i_<4;++i_)b[(at)+i_]=(unsigned char)((uint32_t)(v)>>(8*i_));}while(0)
    b[0]='B';b[1]='M';PUT32(2,n);PUT32(10,54);PUT32(14,40);PUT32(18,w);PUT32(22,h);b[26]=1;b[28]=24;PUT32(34,row*h);
    for(int y=0;y<h;++y)for(int x=0;x<w;++x)for(int c=0;c<3;++c)b[54+(h-1-y)*row+x*3+c]=texel(x,y,c);
    *size=n;return b;
}
static Scene scene(aether_text_host_t host,aether_image_store_t images,const char* html,const char* css,int w,int h) {
    Scene s;memset(&s,0,sizeof(s));OK(aether_doc_create(&s.doc));OK(aether_doc_parse_html(s.doc,html));
    aether_style_runtime_options_t options;memset(&options,0,sizeof(options));aether_style_environment_t env={(float)w,(float)h,1,16,0,0,0};int64_t sheet=0;aether_style_update_t* updates=NULL;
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
    if(images)aether_display_list_builder_set_image_dimensions_callback(s.builder,aether_image_store_dimensions,images);
    OK(aether_display_list_build(s.builder,s.layout,NULL,&s.list));return s;
}
static void release(Scene* s) {aether_display_list_destroy(s->list);aether_display_list_builder_destroy(s->builder);aether_layout_result_destroy(s->layout);aether_layout_destroy(s->engine);aether_style_map_destroy(s->styles);aether_style_runtime_destroy(s->runtime);aether_doc_destroy(s->doc);}
static unsigned char* frame(aether_surface_t s,int w,int h) {
    aether_surface_frame_info i;memset(&i,0,sizeof(i));i.struct_size=sizeof(i);OK(aether_surface_copy_frame(s,&i,NULL,0));CHECK(i.width==w&&i.height==h);
    unsigned char* px=malloc((size_t)i.byte_count);CHECK(px!=NULL);OK(aether_surface_copy_frame(s,&i,px,(size_t)i.byte_count));return px;
}
static aether_surface_render_report_t report(void) {aether_surface_render_report_t r;memset(&r,0xa5,sizeof(r));r.size=sizeof(r);r.issue_capacity=0;r.issues=NULL;return r;}
static const unsigned char* px(const unsigned char* f,int w,int x,int y){return f+4*(y*w+x);}
/* La tesela de 8x6 sin escalar, con su esquina en (x0,y0). */
static int tile_at(const unsigned char* f,int w,int x0,int y0) {
    for(int y=0;y<6;++y)for(int x=0;x<8;++x){const unsigned char* p=px(f,w,x0+x,y0+y);
        if(p[3]!=255)return 0;for(int c=0;c<3;++c)if(p[c]!=texel(x,y,c))return 0;}
    return 1;
}
/* Imagen de un solo color, BGRA premultiplicado. */
static void solid(unsigned char* out,int w,int h,int b,int g,int r,int a){for(int i=0;i<w*h;++i){out[4*i]=(unsigned char)b;out[4*i+1]=(unsigned char)g;out[4*i+2]=(unsigned char)r;out[4*i+3]=(unsigned char)a;}}
int main(int argc,char** argv) {
    CHECK(argc>=2);
    size_t font_size=0;unsigned char* font=slurp(argv[1],&font_size);
    aether_text_host_t host=NULL;OK(aether_text_host_create(&host));OK(aether_text_host_add_font(host,"DejaVu Sans",400,font,font_size));free(font);
    size_t small_size=0;unsigned char* small=bmp(8,6,&small_size);
    /* --- Contrato del almacen -------------------------------------------- */
    aether_image_store_t store=NULL;
    CHECK(aether_image_store_create(NULL)==AETHER_ERROR_NULL_ARG);OK(aether_image_store_create(&store));CHECK(store!=NULL);
    OK(aether_image_store_destroy(NULL));CHECK(aether_image_store_count(NULL)==0);CHECK(aether_image_store_count(store)==0);
    CHECK(aether_image_store_add(NULL,"a.bmp",small,small_size)==AETHER_ERROR_NULL_ARG);
    CHECK(aether_image_store_add(store,NULL,small,small_size)==AETHER_ERROR_NULL_ARG);
    CHECK(aether_image_store_add(store,"a.bmp",NULL,small_size)==AETHER_ERROR_NULL_ARG);
    CHECK(aether_image_store_add(store,"",small,small_size)==AETHER_ERROR_INVALID_ARGUMENT);
    CHECK(aether_image_store_add(store,"a.bmp",small,0)==AETHER_ERROR_INVALID_ARGUMENT);
    {unsigned char junk[64];memset(junk,0x5a,sizeof(junk));CHECK(aether_image_store_add(store,"a.bmp",junk,sizeof(junk))==AETHER_ERROR_PARSE_FAILED);}
    CHECK(aether_image_store_count(store)==0);
    OK(aether_image_store_add(store,"img.bmp",small,small_size));CHECK(aether_image_store_count(store)==1);
    /* Un fallo no borra la entrada anterior. */
    {unsigned char junk[64];memset(junk,0x5a,sizeof(junk));CHECK(aether_image_store_add(store,"img.bmp",junk,sizeof(junk))==AETHER_ERROR_PARSE_FAILED);}
    {aether_sizef sz={0,0};CHECK(aether_image_store_dimensions("img.bmp",&sz,store)==AETHER_TRUE);CHECK(sz.width==8&&sz.height==6);
     CHECK(aether_image_store_dimensions("./img.bmp",&sz,store)==AETHER_FALSE); /* sin normalizar */
     CHECK(aether_image_store_dimensions("img.bmp",&sz,NULL)==AETHER_FALSE);CHECK(aether_image_store_dimensions(NULL,&sz,store)==AETHER_FALSE);
     CHECK(aether_image_store_dimensions("img.bmp",NULL,store)==AETHER_FALSE);}
    {
        unsigned char p[4*4*2];solid(p,4,2,10,20,30,255);
        CHECK(aether_image_store_add_pixels(NULL,"p",4,2,p,16)==AETHER_ERROR_NULL_ARG);
        CHECK(aether_image_store_add_pixels(store,"p",4,2,NULL,16)==AETHER_ERROR_NULL_ARG);
        CHECK(aether_image_store_add_pixels(store,"p",0,2,p,16)==AETHER_ERROR_INVALID_ARGUMENT);
        CHECK(aether_image_store_add_pixels(store,"p",4,-1,p,16)==AETHER_ERROR_INVALID_ARGUMENT);
        CHECK(aether_image_store_add_pixels(store,"p",4,2,p,15)==AETHER_ERROR_INVALID_ARGUMENT); /* stride < width*4 */
        CHECK(aether_image_store_add_pixels(store,"p",8193,1,p,8193*4)==AETHER_ERROR_LIMIT_EXCEEDED);
        CHECK(aether_image_store_add_pixels(store,"p",4096,2048,p,4096*4)==AETHER_ERROR_LIMIT_EXCEEDED); /* 32 MiB */
        solid(p,4,2,10,20,30,25);CHECK(aether_image_store_add_pixels(store,"p",4,2,p,16)==AETHER_ERROR_INVALID_ARGUMENT); /* no premultiplicado */
        CHECK(aether_image_store_count(store)==1);
        /* Filas con relleno: solo se leen width*4 bytes de cada una. */
        unsigned char padded[24*2];memset(padded,0xff,sizeof(padded));solid(padded,4,1,1,2,3,4);solid(padded+24,4,1,5,6,7,8);
        padded[16]=200;padded[19]=1; /* relleno no premultiplicado: no se mira */
        OK(aether_image_store_add_pixels(store,"p",4,2,padded,24));CHECK(aether_image_store_count(store)==2);
        aether_sizef sz={0,0};CHECK(aether_image_store_dimensions("p",&sz,store)&&sz.width==4&&sz.height==2);
        CHECK(aether_image_store_remove(NULL,"p")==AETHER_ERROR_NULL_ARG);
        CHECK(aether_image_store_remove(store,NULL)==AETHER_ERROR_NULL_ARG);
        CHECK(aether_image_store_remove(store,"falta")==AETHER_ERROR_INVALID_ARGUMENT);
        OK(aether_image_store_remove(store,"p"));CHECK(aether_image_store_count(store)==1);
        CHECK(aether_image_store_dimensions("p",&sz,store)==AETHER_FALSE);
    }
    /* --- Render ------------------------------------------------------------ */
    const int W=40,H=30;
    const char* html="<html><body><div class=\"b\"></div></body></html>";
    const char* css="body{width:40px;height:30px}.b{margin:3px 0 0 2px;width:8px;height:6px;background-image:url(img.bmp)}";
    {
        Scene sc=scene(host,store,html,css,W,H);aether_surface_t s=NULL;OK(aether_surface_create(W,H,&s));
        /* Sin almacen: se rechaza, como antes, con su motivo. */
        aether_surface_render_report_t r=report();
        CHECK(aether_surface_render_with_text(s,sc.list,host,0,&r)!=AETHER_OK);CHECK(r.first_issue_reason==AETHER_RENDER_REASON_BACKGROUND_IMAGE);
        r=report();CHECK(aether_surface_render_with_images(s,sc.list,host,NULL,0,&r)!=AETHER_OK);CHECK(r.first_issue_reason==AETHER_RENDER_REASON_BACKGROUND_IMAGE);
        r=report();OK(aether_surface_render_with_images(s,sc.list,host,NULL,AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE,&r));CHECK(r.dropped==1);
        /* Mismos argumentos invalidos que render_with_text. */
        CHECK(aether_surface_render_with_images(NULL,sc.list,host,store,0,NULL)==AETHER_ERROR_NULL_ARG);
        CHECK(aether_surface_render_with_images(s,NULL,host,store,0,NULL)==AETHER_ERROR_NULL_ARG);
        CHECK(aether_surface_render_with_images(s,sc.list,host,store,AETHER_SURFACE_RENDER_DIAGNOSTIC_APPROXIMATE,NULL)==AETHER_ERROR_INVALID_ARGUMENT);
        CHECK(aether_surface_render_with_images(s,sc.list,host,store,0x80,NULL)==AETHER_ERROR_INVALID_ARGUMENT);
        /* Con almacen: la tesela exacta en su sitio y nada fuera. */
        r=report();OK(aether_surface_render_with_images(s,sc.list,host,store,0,&r));CHECK(r.issue_count==0);
        unsigned char* f=frame(s,W,H);CHECK(tile_at(f,W,2,3));
        int painted=0;for(int y=0;y<H;++y)for(int x=0;x<W;++x)if(px(f,W,x,y)[3])++painted;CHECK(painted==48);free(f);
        /* El modo referencia (pixel a pixel) da lo mismo. */
        r=report();OK(aether_surface_render_with_images(s,sc.list,host,store,AETHER_SURFACE_RENDER_REFERENCE,&r));
        f=frame(s,W,H);CHECK(tile_at(f,W,2,3));free(f);
        /* Cambiar la entrada entre cuadros: la misma lista pinta los pixeles nuevos.
         * Se alterna muchas veces para que una direccion reutilizada no pase por
         * la misma imagen (las caches identifican las imagenes por direccion). */
        unsigned char colors[8*6*4];
        for(int k=0;k<24;++k) {
            const int b=(k*53)%256,g=(k*97+31)%256,red=(k*13+7)%256;
            if(k%3==2) {OK(aether_image_store_add(store,"img.bmp",small,small_size));}
            else {OK(aether_image_store_remove(store,"img.bmp"));solid(colors,8,6,b,g,red,255);OK(aether_image_store_add_pixels(store,"img.bmp",8,6,colors,32));}
            r=report();OK(aether_surface_render_with_images(s,sc.list,host,store,0,&r));CHECK(r.issue_count==0);
            f=frame(s,W,H);
            if(k%3==2)CHECK(tile_at(f,W,2,3));
            else {const unsigned char* p=px(f,W,5,5);CHECK(p[0]==b&&p[1]==g&&p[2]==red&&p[3]==255);}
            free(f);
        }
        /* Quitada: el cuadro siguiente se rechaza y conserva el confirmado. */
        OK(aether_image_store_remove(store,"img.bmp"));
        r=report();CHECK(aether_surface_render_with_images(s,sc.list,host,store,0,&r)!=AETHER_OK);CHECK(r.first_issue_reason==AETHER_RENDER_REASON_BACKGROUND_IMAGE);
        OK(aether_image_store_add(store,"img.bmp",small,small_size));
        OK(aether_surface_destroy(s));release(&sc);
    }
    /* Girada 90 grados (T4.1): la tesela traspuesta; cambiar la imagen se ve
     * aunque la capa girada se reutilice entre cuadros. */
    {
        const char* rotated="body{width:40px;height:30px}.b{margin:10px 0 0 10px;width:8px;height:6px;background-image:url(img.bmp);transform:rotate(90deg)}";
        Scene sc=scene(host,store,html,rotated,W,H);aether_surface_t s=NULL;OK(aether_surface_create(W,H,&s));
        unsigned char colors[8*6*4];
        for(int k=0;k<8;++k) {
            if(k%2==0) {OK(aether_image_store_add(store,"img.bmp",small,small_size));}
            else {solid(colors,8,6,(k*40)%256,200,(k*29)%256,255);OK(aether_image_store_add_pixels(store,"img.bmp",8,6,colors,32));}
            aether_surface_render_report_t r=report();OK(aether_surface_render_with_images(s,sc.list,host,store,0,&r));CHECK(r.issue_count==0);
            unsigned char* f=frame(s,W,H);
            for(int v=0;v<6;++v)for(int u=0;u<8;++u) {
                const unsigned char* p=px(f,W,16-v,9+u);
                for(int c=0;c<3;++c)CHECK(p[c]==(k%2==0?texel(u,v,c):c==0?(k*40)%256:c==1?200:(k*29)%256));
            }
            free(f);
        }
        OK(aether_surface_destroy(s));release(&sc);
    }
    /* Escala 2 de dispositivo: <img> de 8x6 px CSS, mitad izquierda roja y
     * derecha azul, lejos de la frontera el color es exacto. */
    {
        unsigned char halves[8*6*4];
        for(int y=0;y<6;++y)for(int x=0;x<8;++x){unsigned char* p=halves+4*(y*8+x);p[0]=x<4?0:255;p[1]=0;p[2]=x<4?255:0;p[3]=255;}
        OK(aether_image_store_add_pixels(store,"halves",8,6,halves,32));
        Scene sc=scene(host,store,"<html><body><img src=\"halves\"></body></html>","body{width:40px;height:30px}img{display:block;width:8px;height:6px}",W,H);
        aether_surface_t s=NULL;OK(aether_surface_create_scaled(W,H,8,&s));
        aether_surface_render_report_t r=report();OK(aether_surface_render_with_images(s,sc.list,host,store,0,&r));CHECK(r.issue_count==0);
        aether_surface_frame_info i;memset(&i,0,sizeof(i));i.struct_size=sizeof(i);OK(aether_surface_copy_frame(s,&i,NULL,0));
        unsigned char* f=malloc((size_t)i.byte_count);CHECK(f!=NULL);OK(aether_surface_copy_frame(s,&i,f,(size_t)i.byte_count));
        for(int y=1;y<11;++y){const unsigned char* a=px(f,i.width,2,y),*b=px(f,i.width,13,y);
            CHECK(a[2]==255&&a[0]==0&&a[3]==255);CHECK(b[0]==255&&b[2]==0&&b[3]==255);}
        CHECK(px(f,i.width,16,4)[3]==0);
        free(f);OK(aether_surface_destroy(s));release(&sc);
    }
    /* Un almacen puede servir a varias superficies, y destruirlo tras el render
     * no afecta al cuadro confirmado. */
    {
        OK(aether_image_store_add(store,"img.bmp",small,small_size));
        Scene sc=scene(host,store,html,css,W,H);aether_surface_t a=NULL,b=NULL;OK(aether_surface_create(W,H,&a));OK(aether_surface_create(W,H,&b));
        OK(aether_surface_render_with_images(a,sc.list,host,store,0,NULL));OK(aether_surface_render_with_images(b,sc.list,host,store,0,NULL));
        OK(aether_image_store_destroy(store));store=NULL;
        unsigned char* fa=frame(a,W,H),*fb=frame(b,W,H);CHECK(tile_at(fa,W,2,3)&&tile_at(fb,W,2,3));free(fa);free(fb);
        OK(aether_surface_destroy(a));OK(aether_surface_destroy(b));release(&sc);
    }
    free(small);OK(aether_text_host_destroy(host));
    printf("ok %d comprobaciones\n",checks);return 0;
}
